#include "mppch.h"
#include "PluginPhysicsBridge.h"

#include "Melaphyre/Plugins/DotNetHost.h"
#include "Melaphyre/Plugins/PluginInterop.h"
#include "Melaphyre/Plugins/PluginManager.h"

#include <nlohmann/json.hpp>

#include <string>

namespace Melaphyre {

	PluginPhysicsBridge::PluginPhysicsBridge(Scene& scene)
		: m_Scene(scene)
	{
	}

	void PluginPhysicsBridge::OnCollision(const CollisionEvent&)
	{
	}

	void PluginPhysicsBridge::OnTrigger(const TriggerEvent&)
	{
	}

	void PluginPhysicsBridge::OnJointBreak(const JointBreakEvent& event)
	{
		if (!DotNetHost::IsRunning() || !PluginManager::HasLoadedPlugins())
			return;
		const nlohmann::json data = { { "Entity", std::to_string(static_cast<uint64_t>(event.JointEntity.GetUUID())) },
			{ "Joint", std::string(JointTypeToComponentName(event.Type)) },
			{ "ConnectedBody", std::to_string(event.ConnectedEntity ? static_cast<uint64_t>(event.ConnectedEntity.GetUUID()) : 0) },
			{ "Force", event.Force },
			{ "Torque", event.Torque } };
		const std::string text = data.dump();
		PluginManager::ContextSceneScope scope(&m_Scene);
		DotNetHost::GetManagedApi().OnEngineEvent(Interop::ToInteropString("JointBreak"), Interop::ToInteropString(text));
	}

}
