#include "mppch.h"
#include "ParticlePreview.h"

#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Particles/ParticleSceneSystem.h"
#include "Melaphyre/Particles/ParticleSimulation.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	namespace {

		// The entity and its descendants that have a ParticleSystem (the selection previews whole effects).
		void CollectSystems(Entity entity, std::vector<Entity>& stack, std::unordered_set<UUID>& systems)
		{
			stack.clear();
			stack.push_back(entity);
			const size_t limit = entity.GetScene()->GetEntityCount();
			for (size_t visits = 0; !stack.empty() && visits <= limit; visits++)
			{
				const Entity current = stack.back();
				stack.pop_back();
				if (current.HasComponent<ParticleSystemComponent>())
					systems.insert(current.GetUUID());
				for (UUID child : current.GetComponent<RelationshipComponent>().Children)
				{
					if (const Entity found = current.GetScene()->GetEntityByUUID(child))
						stack.push_back(found);
				}
			}
		}

		void RemoveState(Scene& scene, UUID id)
		{
			if (Entity entity = scene.GetEntityByUUID(id))
			{
				scene.GetRegistry().remove<ParticleSystemState>(entity.GetHandle());
				if (ParticleSystemComponent* component = entity.TryGetComponent<ParticleSystemComponent>())
					component->ParticleCount = 0;
			}
		}

	}

	void ParticlePreview::Start(Entity entity, bool pinned)
	{
		const UUID id = entity.GetUUID();
		if (pinned)
			m_Pinned.insert(id);
		if (m_Previewed.insert(id).second)
		{
			ParticleSimulation& simulation = ParticleSceneSystem::EnsureSimulation(entity);
			simulation.Restart(ParticleSceneSystem::GetEffectiveSeed(id, entity.GetComponent<ParticleSystemComponent>().Seed));
		}
	}

	void ParticlePreview::Update(Scene& scene, std::span<const UUID> selection, float deltaTime)
	{
		MP_PROFILE_FUNCTION();

		m_Wanted.clear();
		for (UUID id : selection)
		{
			if (const Entity entity = scene.GetEntityByUUID(id))
				CollectSystems(entity, m_Scratch, m_Wanted);
		}
		for (UUID id : m_Pinned)
			m_Wanted.insert(id);

		// Drop what is no longer wanted (deselected, destroyed, or without its ParticleSystem now).
		for (auto it = m_Previewed.begin(); it != m_Previewed.end();)
		{
			const Entity entity = scene.GetEntityByUUID(*it);
			const bool valid = entity && entity.HasComponent<ParticleSystemComponent>();
			if (valid && m_Wanted.contains(*it))
			{
				++it;
				continue;
			}
			RemoveState(scene, *it);
			m_Pinned.erase(*it);
			it = m_Previewed.erase(it);
		}
		std::erase_if(m_Pinned, [&](UUID id) {
			const Entity entity = scene.GetEntityByUUID(id);
			return !entity || !entity.HasComponent<ParticleSystemComponent>();
		});
		for (UUID id : m_Wanted)
		{
			const Entity entity = scene.GetEntityByUUID(id);
			if (entity && entity.HasComponent<ParticleSystemComponent>() && !m_Previewed.contains(id))
				Start(entity, false);
		}

		const glm::vec3 gravity = ParticleSceneSystem::GetGravity(scene);
		const float step = std::max(deltaTime, 0.0f);
		for (UUID id : m_Previewed)
		{
			Entity entity = scene.GetEntityByUUID(id);
			ParticleSimulation* simulation = ParticleSceneSystem::FindSimulation(entity);
			if (!simulation)
			{
				// Something removed the state (an undo recreated the entity): start over.
				simulation = &ParticleSceneSystem::EnsureSimulation(entity);
				simulation->Restart(ParticleSceneSystem::GetEffectiveSeed(id, entity.GetComponent<ParticleSystemComponent>().Seed));
			}
			ParticleSceneSystem::SyncSeed(entity);
			ParticleSystemComponent& component = entity.GetComponent<ParticleSystemComponent>();
			const float speed = std::isfinite(component.SimulationSpeed) ? std::clamp(component.SimulationSpeed, 0.0f, 100.0f) : 1.0f;
			if (entity.IsActiveInHierarchy())
				simulation->Update(component, scene.GetWorldTransform(entity), gravity, step * speed);
			component.ParticleCount = simulation->GetCount();
		}
	}

	void ParticlePreview::Play(Entity entity)
	{
		const bool started = !m_Previewed.contains(entity.GetUUID());
		Start(entity, true);
		if (!started)
			ParticleSceneSystem::EnsureSimulation(entity).Play();
	}

	void ParticlePreview::Pause(Entity entity)
	{
		Start(entity, true);
		ParticleSceneSystem::EnsureSimulation(entity).Pause();
	}

	void ParticlePreview::Stop(Entity entity, bool clear)
	{
		if (!m_Previewed.contains(entity.GetUUID()))
			return;
		ParticleSceneSystem::EnsureSimulation(entity).Stop(clear);
		ParticleSceneSystem::SyncCount(entity);
		// A cleared preview no longer needs keeping: unselected, it ends at the next update.
		if (clear)
			m_Pinned.erase(entity.GetUUID());
	}

	void ParticlePreview::Restart(Entity entity, float time, bool paused)
	{
		Start(entity, true);
		ParticleSimulation& simulation = ParticleSceneSystem::EnsureSimulation(entity);
		const ParticleSystemComponent& component = entity.GetComponent<ParticleSystemComponent>();
		entity.GetComponent<ParticleSystemState>().ConfiguredSeed = component.Seed;
		simulation.Restart(ParticleSceneSystem::GetEffectiveSeed(entity.GetUUID(), component.Seed));
		Scene& scene = *entity.GetScene();
		if (time > 0.0f)
			simulation.Simulate(component, scene.GetWorldTransform(entity), ParticleSceneSystem::GetGravity(scene), time);
		if (paused)
			simulation.Pause();
		ParticleSceneSystem::SyncCount(entity);
	}

	void ParticlePreview::Clear(Scene& scene)
	{
		for (UUID id : m_Previewed)
			RemoveState(scene, id);
		Reset();
	}

	void ParticlePreview::Reset()
	{
		m_Previewed.clear();
		m_Pinned.clear();
	}

}
