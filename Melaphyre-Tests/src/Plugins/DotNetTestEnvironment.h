#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace Melaphyre::Tests {

	// The doctest suite of every test that needs the .NET runtime: TEST_SUITE("DotNet"). Scripts/test.py
	// runs it as its own suite ("C# plugin tests"); the other plugin tests are in the "Plugins" suite.
	inline constexpr std::string_view DotNetSuiteName = "DotNet";

	enum class DotNetAvailability
	{
		Available = 0,
		Skipped, // the engine was built without .NET support: the suite is excluded and reported as skipped
		Failed   // .NET support is built but the host did not start: the suite's tests fail
	};

	// The process's .NET runtime for the DotNet suite (it cannot be restarted, so all its tests share it).
	class DotNetTestEnvironment
	{
	public:
		// Starts the plugin host (called by main after Engine::Initialize, before the tests run).
		static DotNetAvailability Initialize();
		// The runtime in use, or why there is none.
		static const std::string& GetStatus();

		// <bin>/<Config>/TestPlugins/TestPlugin/TestPlugin.dll (Melaphyre-Tests/DotNet/TestPlugin).
		static std::filesystem::path GetTestPluginPath();
	};

	// Loads its own copy of the test plugin and unloads it at the end of the scope, checking that the
	// load context was collected.
	class ScopedTestPlugin
	{
	public:
		ScopedTestPlugin();
		~ScopedTestPlugin();

		ScopedTestPlugin(const ScopedTestPlugin&) = delete;
		ScopedTestPlugin& operator=(const ScopedTestPlugin&) = delete;

		int32_t GetID() const { return m_ID; }
		// Unloads now; true when the load context was collected.
		bool Unload();
	private:
		int32_t m_ID = 0;
	};

}
