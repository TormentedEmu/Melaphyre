#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/SceneSystem.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <string_view>
#include <unordered_set>

namespace Melaphyre {

	class ParticleSimulation;
	struct ParticleSystemComponent;

	// The particle systems of a running scene (Docs/Design/Particles.md §5.2): one ParticleSimulation per
	// ParticleSystem, kept on its entity (ParticleSystemState), played on awake, simulated after the
	// frame's last transform update, stopped and cleared with their entities' activity, and finished with
	// their stop actions. Also runs in Simulate mode (effects are visual and need no scripts).
	class ParticleSceneSystem : public ISceneSystem
	{
	public:
		static constexpr std::string_view Name = "Particles";
		static constexpr int32_t Order = 300;

		static void Register();
		static void Unregister();

		// Where particles get gravity from (the engine installs one reading the physics scene, else the
		// project's settings); without a provider, or when it returns a non-finite vector, (0, -9.81, 0).
		using GravityProvider = std::function<glm::vec3(Scene& scene)>;
		static void SetGravityProvider(GravityProvider provider);
		static glm::vec3 GetGravity(Scene& scene);

		// The seed a system's random stream starts from: Seed, or a hash of the entity's ID when Seed is 0.
		static uint32_t GetEffectiveSeed(UUID entity, uint32_t seed);
		// The entity's simulation (play mode or the editor's preview), or null.
		static ParticleSimulation* FindSimulation(Entity entity);
		// The entity's simulation, created (seeded, stopped) when missing. The entity must have a
		// ParticleSystem.
		static ParticleSimulation& EnsureSimulation(Entity entity);
		// Restarts the stream when the component's Seed changed since the state last saw it.
		static void SyncSeed(Entity entity);
		// Writes the live particle count into the component (ParticleCount).
		static void SyncCount(Entity entity);

		explicit ParticleSceneSystem(Scene& scene);
		~ParticleSceneSystem() override;

		ParticleSceneSystem(const ParticleSceneSystem&) = delete;
		ParticleSceneSystem& operator=(const ParticleSceneSystem&) = delete;

		void OnRuntimeStart() override;
		void OnRuntimeStop() override;
		void OnPostUpdate(Timestep timestep) override;
		void OnComponentAdded(Entity entity, const ComponentInfo& component) override;
		void OnComponentRemoved(Entity entity, const ComponentInfo& component) override;
		void OnComponentChanged(Entity entity, const ComponentInfo& component) override;
		void OnEntityActiveChanged(Entity entity) override;

		// Playback on behalf of the component methods and the editor's commands (errors name the entity).
		Result<void> Play(Entity entity);
		Result<void> Pause(Entity entity);
		Result<void> Stop(Entity entity, bool clear);
		Result<void> Restart(Entity entity);
		Result<void> Clear(Entity entity);
		Result<uint32_t> Emit(Entity entity, uint32_t count);
		Result<void> Simulate(Entity entity, float seconds);
	private:
		// Creates the entity's simulation and plays it when it plays on awake and is active.
		void Start(Entity entity);
		Result<ParticleSimulation*> Require(Entity entity, std::string_view method);
	private:
		Scene& m_Scene;
		std::unordered_set<UUID> m_WarnedMatrices;
	};

}
