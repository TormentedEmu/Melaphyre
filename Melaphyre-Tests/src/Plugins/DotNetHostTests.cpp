#include "Plugins/DotNetTestEnvironment.h"
#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Plugins/DotNetHost.h"
#include "Melaphyre/Plugins/NativeApi.h"
#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Plugins/PluginRegistry.h"

#include <doctest/doctest.h>

// The .NET host and the interop handshake (Docs/Design/CSharpPlugins.md §3, §4). The runtime is started
// once per process by main (DotNetTestEnvironment).

namespace Melaphyre::Tests {

	namespace {

		std::filesystem::path ScriptCorePath()
		{
			return PluginManager::GetDotNetDirectory() / "Melaphyre.ScriptCore.dll";
		}

		bool HasEntriesOf(int32_t pluginId)
		{
			const PluginRegistry& registry = PluginManager::GetRegistry();
			for (const PluginRegistryEntry* entry : registry.GetEditorCommands())
			{
				if (entry->PluginID == pluginId)
					return true;
			}
			for (const PluginRegistryEntry* entry : registry.GetScriptFunctions())
			{
				if (entry->PluginID == pluginId)
					return true;
			}
			return false;
		}

	}

	TEST_SUITE("DotNet")
	{
		TEST_CASE("DotNet: the host runs ScriptCore and the interop tables match")
		{
			REQUIRE_MESSAGE(DotNetHost::IsRunning(), DotNetTestEnvironment::GetStatus());
			const Interop::ManagedApi& managed = DotNetHost::GetManagedApi();
			CHECK(managed.Version == Interop::InteropVersion);
			CHECK(managed.Size == sizeof(Interop::ManagedApi));
			CHECK(FileSystem::Exists(DotNetHost::GetHostFxrPath()));
			CHECK(std::filesystem::equivalent(DotNetHost::GetScriptCoreAssembly(), ScriptCorePath()));

			// Starting again with the same assembly only repeats the handshake.
			const auto loadPlugin = managed.LoadPlugin;
			DotNetHostSpecification specification;
			specification.ScriptCoreAssembly = ScriptCorePath();
			Result<void> again = DotNetHost::Start(specification, Interop::GetNativeApi());
			REQUIRE_MESSAGE(again.IsOk(), (again.IsOk() ? std::string() : again.GetError()));
			CHECK(DotNetHost::GetManagedApi().LoadPlugin == loadPlugin);

			// The runtime cannot load a second ScriptCore.
			specification.ScriptCoreAssembly = DotNetTestEnvironment::GetTestPluginPath();
			Result<void> other = DotNetHost::Start(specification, Interop::GetNativeApi());
			REQUIRE(other.IsError());
			CHECK(other.GetError().find("cannot load another copy") != std::string::npos);
		}

		TEST_CASE("DotNet: the interop handshake rejects tables of another version")
		{
			REQUIRE_MESSAGE(DotNetHost::IsRunning(), DotNetTestEnvironment::GetStatus());
			Interop::ManagedApi managed;

			Interop::NativeApi wrongVersion = Interop::GetNativeApi();
			wrongVersion.Version = Interop::InteropVersion + 1;
			CHECK(DotNetHost::Handshake(wrongVersion, sizeof(Interop::NativeApi), managed, sizeof(Interop::ManagedApi)) == Interop::InitializeVersionMismatch);

			Interop::NativeApi wrongSize = Interop::GetNativeApi();
			wrongSize.Size = sizeof(Interop::NativeApi) - sizeof(void*);
			CHECK(DotNetHost::Handshake(wrongSize, wrongSize.Size, managed, sizeof(Interop::ManagedApi)) == Interop::InitializeVersionMismatch);
			CHECK(DotNetHost::Handshake(Interop::GetNativeApi(), sizeof(Interop::NativeApi), managed, sizeof(Interop::ManagedApi) + 8) == Interop::InitializeVersionMismatch);

			// The rejected handshakes changed nothing; the real one still works.
			REQUIRE(DotNetHost::Handshake(Interop::GetNativeApi(), sizeof(Interop::NativeApi), managed, sizeof(Interop::ManagedApi)) == Interop::InitializeOk);
			CHECK(managed.Version == Interop::InteropVersion);
			CHECK(managed.LoadPlugin == DotNetHost::GetManagedApi().LoadPlugin);
			ScopedTestPlugin plugin;
			const PluginCallResult sum = PluginManager::GetRegistry().InvokeScriptFunction("TestPlugin.Add", nlohmann::json::array({ 2, 3.5 }));
			REQUIRE_MESSAGE(sum.Succeeded, sum.Error);
			CHECK(sum.Value.get<double>() == doctest::Approx(5.5));
		}

		TEST_CASE("DotNet: missing runtime files and invalid plugin assemblies are errors")
		{
			REQUIRE_MESSAGE(DotNetHost::IsRunning(), DotNetTestEnvironment::GetStatus());
			TemporaryDirectory directory("MelaphyrePlugins");

			DotNetHostSpecification missingAssembly;
			missingAssembly.ScriptCoreAssembly = directory / "Missing" / "Melaphyre.ScriptCore.dll";
			Result<void> started = DotNetHost::Start(missingAssembly, Interop::GetNativeApi());
			REQUIRE(started.IsError());
			CHECK(started.GetError().find("was not found") != std::string::npos);

			DotNetHostSpecification missingConfig;
			missingConfig.ScriptCoreAssembly = ScriptCorePath();
			missingConfig.RuntimeConfig = directory / "Missing.runtimeconfig.json";
			started = DotNetHost::Start(missingConfig, Interop::GetNativeApi());
			REQUIRE(started.IsError());
			CHECK(started.GetError().find("runtime configuration") != std::string::npos);
			CHECK(DotNetHost::IsRunning());

			ScriptLogCapture log;
			Result<int32_t> missing = PluginManager::LoadAssembly(directory / "Nowhere.dll", "Nowhere");
			REQUIRE(missing.IsError());
			CHECK(missing.GetError().find("does not exist") != std::string::npos);
			CHECK(missing.GetError().find("Nowhere") != std::string::npos);

			const std::filesystem::path garbage = directory / "Garbage.dll";
			REQUIRE(FileSystem::WriteText(garbage, "this is not an assembly").IsOk());
			Result<int32_t> invalid = PluginManager::LoadAssembly(garbage, "Garbage");
			REQUIRE(invalid.IsError());
			CHECK(invalid.GetError().find("is not a .NET assembly") != std::string::npos);

			// An assembly without Plugin classes (ScriptCore's own Plugin is abstract).
			Result<int32_t> empty = PluginManager::LoadAssembly(ScriptCorePath(), "Empty");
			REQUIRE(empty.IsError());
			CHECK(empty.GetError().find("contains no class derived from Melaphyre.Plugin") != std::string::npos);

			CHECK_FALSE(PluginManager::HasLoadedPlugins());
			CHECK(log.Count("still referenced") == 0);
		}

		TEST_CASE("DotNet: unloading releases the plugin's load context")
		{
			ScopedTestPlugin plugin;
			const int32_t id = plugin.GetID();
			CHECK(HasEntriesOf(id));
			// Values of the plugin's own types pass through the serializer, which caches their metadata.
			const PluginCallResult anonymous = PluginManager::GetRegistry().InvokeScriptFunction("TestPlugin.Anonymous", nlohmann::json::array());
			REQUIRE_MESSAGE(anonymous.Succeeded, anonymous.Error);
			CHECK(anonymous.Value == nlohmann::json::parse(R"({"Plugin": "TestPlugin", "Answer": 42, "Position": [1.0, 2.0, 3.0]})"));
			const PluginCallResult serialized = PluginManager::GetRegistry().InvokeScriptFunction("TestPlugin.SerializeOwn", nlohmann::json::array());
			REQUIRE_MESSAGE(serialized.Succeeded, serialized.Error);
			CHECK(serialized.Value.get<std::string>().find("\"Plugin\":\"TestPlugin\"") != std::string::npos);

			CHECK(plugin.Unload());
			CHECK_FALSE(HasEntriesOf(id));
			CHECK_FALSE(PluginManager::GetRegistry().FindScriptFunction("TestPlugin.Add"));
			CHECK(PluginManager::UnloadAssembly(id).IsError());
		}
	}

}
