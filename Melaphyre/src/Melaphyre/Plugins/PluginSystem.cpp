#include "mppch.h"
#include "PluginSystem.h"

#include "Melaphyre/Plugins/DotNetHost.h"
#include "Melaphyre/Plugins/PluginManager.h"

namespace Melaphyre {

	namespace {

		// Managed calls are made only while plugins are loaded (no transition per frame otherwise).
		bool HasPlugins()
		{
			return DotNetHost::IsRunning() && PluginManager::HasLoadedPlugins();
		}

	}

	PluginSystem::PluginSystem(Scene& scene)
		: m_Scene(scene)
	{
	}

	PluginSystem::~PluginSystem()
	{
		if (m_Started)
			PluginManager::OnSceneStopped(m_Scene);
	}

	void PluginSystem::OnRuntimeStart()
	{
		MP_PROFILE_FUNCTION();
		PluginManager::OnSceneStarted(m_Scene);
		m_Started = true;
		// Also without loaded plugins: the managed side counts playing scenes, and a plugin that loads
		// while this one plays joins it with OnSceneStart.
		if (!DotNetHost::IsRunning())
			return;
		PluginManager::ContextSceneScope scope(&m_Scene);
		DotNetHost::GetManagedApi().OnSceneStart();
	}

	void PluginSystem::OnRuntimeStop()
	{
		MP_PROFILE_FUNCTION();
		if (!m_Started)
			return;
		// Plugins see the scene for the last time; they only get OnSceneStop if they got OnSceneStart.
		if (DotNetHost::IsRunning())
		{
			PluginManager::ContextSceneScope scope(&m_Scene);
			DotNetHost::GetManagedApi().OnSceneStop();
		}
		PluginManager::OnSceneStopped(m_Scene);
		m_Started = false;
	}

	void PluginSystem::OnFixedUpdate(Timestep fixedTimestep)
	{
		if (!HasPlugins())
			return;
		MP_PROFILE_FUNCTION();
		PluginManager::ContextSceneScope scope(&m_Scene);
		DotNetHost::GetManagedApi().OnFixedUpdate(fixedTimestep.GetSeconds());
	}

	void PluginSystem::OnUpdate(Timestep timestep)
	{
		if (!HasPlugins())
			return;
		MP_PROFILE_FUNCTION();
		PluginManager::ContextSceneScope scope(&m_Scene);
		DotNetHost::GetManagedApi().OnUpdate(timestep.GetSeconds());
	}

}
