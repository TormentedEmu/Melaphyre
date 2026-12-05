#include "Plugins/DotNetTestEnvironment.h"

#include "TestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Plugins/DotNetHost.h"
#include "Melaphyre/Plugins/PluginManager.h"

#include <doctest/doctest.h>
#include <spdlog/fmt/fmt.h>

namespace Melaphyre::Tests {

	namespace {

		std::string s_Status = "the C# plugin tests were not selected";

	}

	DotNetAvailability DotNetTestEnvironment::Initialize()
	{
		if (!DotNetHost::IsSupported())
		{
			s_Status = "this build has no C# plugin support (no .NET SDK 10 or newer at build time, or MP_ENABLE_DOTNET=OFF)";
			return DotNetAvailability::Skipped;
		}
		if (Result<void> started = PluginManager::StartHost(); started.IsError())
		{
			s_Status = started.GetError();
			return DotNetAvailability::Failed;
		}
		s_Status = fmt::format("{} with {}", FileSystem::ToUTF8(DotNetHost::GetHostFxrPath()), FileSystem::ToUTF8(DotNetHost::GetScriptCoreAssembly()));
		return DotNetAvailability::Available;
	}

	const std::string& DotNetTestEnvironment::GetStatus()
	{
		return s_Status;
	}

	std::filesystem::path DotNetTestEnvironment::GetTestPluginPath()
	{
		return GetExecutablePath().parent_path() / "TestPlugins" / "TestPlugin" / "TestPlugin.dll";
	}

	ScopedTestPlugin::ScopedTestPlugin()
	{
		REQUIRE_MESSAGE(DotNetHost::IsRunning(), DotNetTestEnvironment::GetStatus());
		Result<int32_t> loaded = PluginManager::LoadAssembly(DotNetTestEnvironment::GetTestPluginPath(), "TestPlugin");
		REQUIRE_MESSAGE(loaded.IsOk(), (loaded.IsOk() ? std::string() : loaded.GetError()));
		m_ID = *loaded;
	}

	ScopedTestPlugin::~ScopedTestPlugin()
	{
		if (m_ID != 0)
			CHECK_MESSAGE(Unload(), "the test plugin's load context was not collected");
	}

	bool ScopedTestPlugin::Unload()
	{
		Result<bool> unloaded = PluginManager::UnloadAssembly(m_ID);
		m_ID = 0;
		return unloaded.IsOk() && *unloaded;
	}

}
