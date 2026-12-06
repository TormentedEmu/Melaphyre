#include "mppch.h"
#include "ParticleSceneSystem.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Particles/ParticleSimulation.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace Melaphyre {

	namespace {

		ParticleSceneSystem::GravityProvider s_GravityProvider;

		Scope<ISceneSystem> CreateParticleSceneSystem(Scene& scene)
		{
			return CreateScope<ParticleSceneSystem>(scene);
		}

		bool IsParticleSystem(const ComponentInfo& component)
		{
			return component.TypeID == entt::type_hash<ParticleSystemComponent>::value();
		}

		bool IsActive(const Entity& entity)
		{
			// Cached by the scene's transform update (every frame starts with one); computed otherwise.
			if (const WorldTransformComponent* world = entity.TryGetComponent<WorldTransformComponent>())
				return world->ActiveInHierarchy;
			return entity.IsActiveInHierarchy();
		}

	}

	void ParticleSceneSystem::Register()
	{
		SceneSystemDescriptor descriptor;
		descriptor.Name = std::string(Name);
		descriptor.Order = Order;
		descriptor.RunsInSimulation = true;
		descriptor.Create = CreateParticleSceneSystem;
		SceneSystemRegistry::Register(std::move(descriptor));
	}

	void ParticleSceneSystem::Unregister()
	{
		SceneSystemRegistry::Unregister(Name);
	}

	void ParticleSceneSystem::SetGravityProvider(GravityProvider provider)
	{
		s_GravityProvider = std::move(provider);
	}

	glm::vec3 ParticleSceneSystem::GetGravity(Scene& scene)
	{
		constexpr glm::vec3 Default(0.0f, -9.81f, 0.0f);
		if (!s_GravityProvider)
			return Default;
		const glm::vec3 gravity = s_GravityProvider(scene);
		const bool finite = std::isfinite(gravity.x) && std::isfinite(gravity.y) && std::isfinite(gravity.z);
		return finite ? gravity : Default;
	}

	uint32_t ParticleSceneSystem::GetEffectiveSeed(UUID entity, uint32_t seed)
	{
		if (seed != 0)
			return seed;
		// SplitMix64's finalizer folded to 32 bits: neighbouring IDs give unrelated streams.
		uint64_t h = static_cast<uint64_t>(entity) + 0x9E3779B97F4A7C15ull;
		h = (h ^ (h >> 30u)) * 0xBF58476D1CE4E5B9ull;
		h = (h ^ (h >> 27u)) * 0x94D049BB133111EBull;
		h ^= h >> 31u;
		return static_cast<uint32_t>(h ^ (h >> 32u));
	}

	ParticleSimulation* ParticleSceneSystem::FindSimulation(Entity entity)
	{
		if (!entity)
			return nullptr;
		ParticleSystemState* state = entity.TryGetComponent<ParticleSystemState>();
		return state ? state->Simulation.get() : nullptr;
	}

	ParticleSimulation& ParticleSceneSystem::EnsureSimulation(Entity entity)
	{
		MP_CORE_ASSERT(entity.HasComponent<ParticleSystemComponent>(), "Entity '{}' has no ParticleSystem", entity.GetName());
		if (ParticleSimulation* simulation = FindSimulation(entity))
			return *simulation;
		const uint32_t seed = entity.GetComponent<ParticleSystemComponent>().Seed;
		// Straight into the registry: the state is not a reflected component, so nobody is notified.
		ParticleSystemState& state = entity.GetScene()->GetRegistry().emplace_or_replace<ParticleSystemState>(entity.GetHandle());
		state.Simulation = CreateScope<ParticleSimulation>(GetEffectiveSeed(entity.GetUUID(), seed));
		state.ConfiguredSeed = seed;
		state.Active = entity.IsActiveInHierarchy();
		return *state.Simulation;
	}

	void ParticleSceneSystem::SyncSeed(Entity entity)
	{
		ParticleSystemState* state = entity.TryGetComponent<ParticleSystemState>();
		const ParticleSystemComponent* component = entity.TryGetComponent<ParticleSystemComponent>();
		if (!state || !state->Simulation || !component || state->ConfiguredSeed == component->Seed)
			return;
		state->ConfiguredSeed = component->Seed;
		state->Simulation->Reseed(GetEffectiveSeed(entity.GetUUID(), component->Seed));
	}

	void ParticleSceneSystem::SyncCount(Entity entity)
	{
		ParticleSystemComponent* component = entity.TryGetComponent<ParticleSystemComponent>();
		const ParticleSimulation* simulation = FindSimulation(entity);
		if (component)
			component->ParticleCount = simulation ? simulation->GetCount() : 0;
	}

	ParticleSceneSystem::ParticleSceneSystem(Scene& scene)
		: m_Scene(scene)
	{
	}

	ParticleSceneSystem::~ParticleSceneSystem() = default;

	void ParticleSceneSystem::OnRuntimeStart()
	{
		std::vector<entt::entity> entities;
		for (const entt::entity handle : m_Scene.GetRegistry().view<ParticleSystemComponent>())
			entities.push_back(handle);
		for (const entt::entity handle : entities)
			Start(Entity(handle, &m_Scene));
	}

	void ParticleSceneSystem::OnRuntimeStop()
	{
		entt::registry& registry = m_Scene.GetRegistry();
		registry.clear<ParticleSystemState>();
		for (const entt::entity handle : registry.view<ParticleSystemComponent>())
			registry.get<ParticleSystemComponent>(handle).ParticleCount = 0;
	}

	void ParticleSceneSystem::Start(Entity entity)
	{
		if (FindSimulation(entity))
			return;
		ParticleSimulation& simulation = EnsureSimulation(entity);
		if (entity.GetComponent<ParticleSystemComponent>().PlayOnAwake && IsActive(entity))
			simulation.Play();
	}

	void ParticleSceneSystem::OnPostUpdate(Timestep timestep)
	{
		MP_PROFILE_FUNCTION();

		entt::registry& registry = m_Scene.GetRegistry();
		const glm::vec3 gravity = GetGravity(m_Scene);
		const float scaled = std::max(timestep.GetSeconds(), 0.0f);
		const float unscaled = std::max(m_Scene.GetLastUnscaledDeltaTime(), 0.0f);
		std::vector<std::pair<entt::entity, ParticleStopAction>> finished;
		for (const auto [handle, component, state] : registry.view<ParticleSystemComponent, ParticleSystemState>().each())
		{
			Entity entity(handle, &m_Scene);
			if (!state.Simulation || !IsActive(entity))
				continue;
			const WorldTransformComponent* transform = registry.try_get<WorldTransformComponent>(handle);
			const glm::mat4 world = transform ? transform->Matrix : m_Scene.GetWorldTransform(entity);
			if (!Math::IsFinite(world))
			{
				if (m_WarnedMatrices.insert(entity.GetUUID()).second)
					MP_CORE_WARN("Particle system '{}' ({}) has a non-finite world transform and is not simulated", entity.GetName(), entity.GetUUID());
				continue;
			}
			if (state.ConfiguredSeed != component.Seed)
			{
				state.ConfiguredSeed = component.Seed;
				state.Simulation->Reseed(GetEffectiveSeed(entity.GetUUID(), component.Seed));
			}
			const float speed = std::isfinite(component.SimulationSpeed) ? std::clamp(component.SimulationSpeed, 0.0f, 100.0f) : 1.0f;
			const float step = (component.UpdateMode == ParticleUpdateMode::UnscaledTime ? unscaled : scaled) * speed;
			if (state.Simulation->Update(component, world, gravity, step) && component.StopAction != ParticleStopAction::None)
				finished.emplace_back(handle, component.StopAction);
			component.ParticleCount = state.Simulation->GetCount();
		}
		// After the loop: deactivating notifies systems, which may touch the view's storage.
		for (const auto& [handle, action] : finished)
		{
			Entity entity(handle, &m_Scene);
			if (!m_Scene.IsValid(entity) || m_Scene.IsPendingDestroy(entity))
				continue;
			if (action == ParticleStopAction::Destroy)
				m_Scene.DestroyEntity(entity);
			else
				m_Scene.SetEntityActive(entity, false);
		}
	}

	void ParticleSceneSystem::OnComponentAdded(Entity entity, const ComponentInfo& component)
	{
		if (IsParticleSystem(component))
			Start(entity);
	}

	void ParticleSceneSystem::OnComponentRemoved(Entity entity, const ComponentInfo& component)
	{
		if (IsParticleSystem(component))
			m_Scene.GetRegistry().remove<ParticleSystemState>(entity.GetHandle());
	}

	void ParticleSceneSystem::OnComponentChanged(Entity entity, const ComponentInfo& component)
	{
		if (IsParticleSystem(component))
			SyncSeed(entity);
	}

	void ParticleSceneSystem::OnEntityActiveChanged(Entity entity)
	{
		ParticleSystemState* state = entity.TryGetComponent<ParticleSystemState>();
		if (!state || !state->Simulation)
			return;
		const bool active = entity.IsActiveInHierarchy();
		if (active == state->Active)
			return;
		state->Active = active;
		// Unity: deactivating stops and clears (no stop action); reactivating replays on awake.
		state->Simulation->Reset();
		if (active && entity.GetComponent<ParticleSystemComponent>().PlayOnAwake)
			state->Simulation->Play();
		SyncCount(entity);
	}

	Result<ParticleSimulation*> ParticleSceneSystem::Require(Entity entity, std::string_view method)
	{
		if (!m_Scene.IsValid(entity))
			return Error("ParticleSystem.{}: the entity does not exist", method);
		if (!entity.HasComponent<ParticleSystemComponent>())
			return Error("ParticleSystem.{}: '{}' has no ParticleSystem component", method, entity.GetName());
		return &EnsureSimulation(entity);
	}

	Result<void> ParticleSceneSystem::Play(Entity entity)
	{
		Result<ParticleSimulation*> simulation = Require(entity, "Play");
		if (simulation.IsError())
			return Error(simulation.GetError());
		(*simulation)->Play();
		return {};
	}

	Result<void> ParticleSceneSystem::Pause(Entity entity)
	{
		Result<ParticleSimulation*> simulation = Require(entity, "Pause");
		if (simulation.IsError())
			return Error(simulation.GetError());
		(*simulation)->Pause();
		return {};
	}

	Result<void> ParticleSceneSystem::Stop(Entity entity, bool clear)
	{
		Result<ParticleSimulation*> simulation = Require(entity, "Stop");
		if (simulation.IsError())
			return Error(simulation.GetError());
		(*simulation)->Stop(clear);
		SyncCount(entity);
		return {};
	}

	Result<void> ParticleSceneSystem::Restart(Entity entity)
	{
		Result<ParticleSimulation*> simulation = Require(entity, "Restart");
		if (simulation.IsError())
			return Error(simulation.GetError());
		ParticleSystemState& state = entity.GetComponent<ParticleSystemState>();
		const uint32_t seed = entity.GetComponent<ParticleSystemComponent>().Seed;
		state.ConfiguredSeed = seed;
		(*simulation)->Restart(GetEffectiveSeed(entity.GetUUID(), seed));
		SyncCount(entity);
		return {};
	}

	Result<void> ParticleSceneSystem::Clear(Entity entity)
	{
		Result<ParticleSimulation*> simulation = Require(entity, "Clear");
		if (simulation.IsError())
			return Error(simulation.GetError());
		(*simulation)->Clear();
		SyncCount(entity);
		return {};
	}

	Result<uint32_t> ParticleSceneSystem::Emit(Entity entity, uint32_t count)
	{
		Result<ParticleSimulation*> simulation = Require(entity, "Emit");
		if (simulation.IsError())
			return Error(simulation.GetError());
		const uint32_t emitted = (*simulation)->Emit(entity.GetComponent<ParticleSystemComponent>(), m_Scene.GetWorldTransform(entity), count);
		SyncCount(entity);
		return emitted;
	}

	Result<void> ParticleSceneSystem::Simulate(Entity entity, float seconds)
	{
		Result<ParticleSimulation*> simulation = Require(entity, "Simulate");
		if (simulation.IsError())
			return Error(simulation.GetError());
		SyncSeed(entity);
		(*simulation)->Simulate(entity.GetComponent<ParticleSystemComponent>(), m_Scene.GetWorldTransform(entity), GetGravity(m_Scene), seconds);
		SyncCount(entity);
		return {};
	}

}
