#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Scene/SceneSystem.h"

#include <cstdint>
#include <string_view>

namespace Melaphyre {

	class PluginNetworkBridge;
	class PluginPhysicsBridge;

	// Forwards a playing scene's lifecycle to the loaded C# plugins (OnSceneStart, OnFixedUpdate,
	// OnUpdate, OnSceneStop), with the scene as the plugins' context scene during each callback. Created
	// by the SceneSystemRegistry in Play mode (not in Simulate mode); costs nothing while no plugin is
	// loaded.
	class PluginSystem final : public ISceneSystem
	{
	public:
		static constexpr std::string_view SystemName = "Plugins";
		// After the Lua scripts (-100), before the default systems and physics (500), so plugin forces
		// apply in the same fixed step.
		static constexpr int32_t SystemOrder = -50;

		explicit PluginSystem(Scene& scene);
		~PluginSystem() override;

		PluginSystem(const PluginSystem&) = delete;
		PluginSystem& operator=(const PluginSystem&) = delete;

		void OnRuntimeStart() override;
		void OnRuntimeStop() override;
		void OnFixedUpdate(Timestep fixedTimestep) override;
		void OnUpdate(Timestep timestep) override;
	private:
		Scene& m_Scene;
		Scope<PluginNetworkBridge> m_NetworkBridge; // network events -> plugins while running
		Scope<PluginPhysicsBridge> m_PhysicsBridge; // joint breaks -> plugins while running
		bool m_Started = false;
	};

}
