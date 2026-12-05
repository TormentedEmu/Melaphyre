#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Plugins/PluginRegistry.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <string>

// The registry of plugin commands and functions, and Lua's Plugins.Call, with native handlers: no .NET
// runtime is needed (the DotNet suite covers managed handlers).

namespace Melaphyre::Tests {

	namespace {

		// A plugin ID no managed plugin uses in these tests.
		constexpr int32_t NativePluginID = 900001;

		PluginCallResult Echo(std::string_view argumentsJson)
		{
			return PluginCallResult::Success(nlohmann::json::parse(argumentsJson));
		}

		PluginCallResult Throwing(std::string_view)
		{
			return PluginCallResult::Failure("boom", "InvalidOperationException");
		}

		PluginCallResult InContextScene(std::string_view)
		{
			return PluginCallResult::Success(PluginManager::GetContextScene() != nullptr);
		}

		// Registers native handlers in the engine's registry for one test.
		class ScopedNativeFunctions
		{
		public:
			ScopedNativeFunctions()
			{
				PluginRegistry& registry = PluginManager::GetRegistry();
				REQUIRE(registry.RegisterScriptFunction("Native.Echo", "Returns its arguments.", NativePluginID, "Native", &Echo).IsOk());
				REQUIRE(registry.RegisterScriptFunction("Native.Fail", "Fails.", NativePluginID, "Native", &Throwing).IsOk());
				REQUIRE(registry.RegisterScriptFunction("Native.HasScene", "Whether a context scene exists.", NativePluginID, "Native", &InContextScene).IsOk());
			}

			~ScopedNativeFunctions() { PluginManager::GetRegistry().UnregisterPlugin(NativePluginID); }

			ScopedNativeFunctions(const ScopedNativeFunctions&) = delete;
			ScopedNativeFunctions& operator=(const ScopedNativeFunctions&) = delete;
		};

	}

	TEST_SUITE("Plugins")
	{
		TEST_CASE("Plugins: registry names and parameter schemas are validated")
		{
			CHECK(PluginRegistry::ValidateCommandAction("bake").IsOk());
			CHECK(PluginRegistry::ValidateCommandAction("spawnWave2").IsOk());
			CHECK(PluginRegistry::ValidateCommandAction("").IsError());
			CHECK(PluginRegistry::ValidateCommandAction("Bake").IsError());
			CHECK(PluginRegistry::ValidateCommandAction("bake-it").IsError());
			CHECK(PluginRegistry::ValidateCommandAction("bake.it").IsError());
			CHECK(PluginRegistry::ValidateCommandAction(std::string(65, 'a')).IsError());

			CHECK(PluginRegistry::ValidateFunctionName("MyPlugin.Score").IsOk());
			CHECK(PluginRegistry::ValidateFunctionName("_private.v2").IsOk());
			CHECK(PluginRegistry::ValidateFunctionName("Score").IsOk());
			CHECK(PluginRegistry::ValidateFunctionName("").IsError());
			CHECK(PluginRegistry::ValidateFunctionName(".Score").IsError());
			CHECK(PluginRegistry::ValidateFunctionName("Score.").IsError());
			CHECK(PluginRegistry::ValidateFunctionName("My..Score").IsError());
			CHECK(PluginRegistry::ValidateFunctionName("2Fast").IsError());
			CHECK(PluginRegistry::ValidateFunctionName("My.2Fast").IsError());
			CHECK(PluginRegistry::ValidateFunctionName("My Score").IsError());
			CHECK(PluginRegistry::ValidateFunctionName(std::string(129, 'a')).IsError());

			CHECK(PluginRegistry::ToCommandSegment("MyPlugin") == "myPlugin");
			CHECK(PluginRegistry::ToCommandSegment("my-tools_2") == "mytools2");
			CHECK(PluginRegistry::ToCommandSegment("9Lives") == "lives");
			CHECK(PluginRegistry::ToCommandSegment("---") == "plugin");

			Result<nlohmann::json> empty = PluginRegistry::ParseParameterSchema("  ");
			REQUIRE(empty.IsOk());
			CHECK(*empty == nlohmann::json{ { "type", "object" } });
			CHECK(PluginRegistry::ParseParameterSchema("{}").IsOk());
			CHECK(PluginRegistry::ParseParameterSchema(R"({"type": "object", "properties": {"n": {"type": "number"}}})").IsOk());
			CHECK(PluginRegistry::ParseParameterSchema("{").IsError());
			CHECK(PluginRegistry::ParseParameterSchema("[1, 2]").IsError());
			CHECK(PluginRegistry::ParseParameterSchema(R"({"type": "string"})").IsError());
			CHECK(PluginRegistry::ParseParameterSchema(R"({"type": 7})").IsError());
		}

		TEST_CASE("Plugins: the registry registers, lists, invokes and drops entries per plugin")
		{
			PluginRegistry registry;
			CHECK(registry.GetRevision() == 0);
			REQUIRE(registry.RegisterEditorCommand("bake", "Bakes.", "", 1, "MyPlugin", &Echo).IsOk());
			REQUIRE(registry.RegisterEditorCommand("clear", "Clears.", R"({"type": "object", "required": ["what"]})", 1, "MyPlugin", &Echo).IsOk());
			REQUIRE(registry.RegisterScriptFunction("MyPlugin.Score", "Scores.", 1, "MyPlugin", &Echo).IsOk());
			REQUIRE(registry.RegisterScriptFunction("Other.Score", "", 2, "Other", &Throwing).IsOk());
			CHECK(registry.GetRevision() == 4);

			Result<void> duplicate = registry.RegisterEditorCommand("bake", "Again.", "", 2, "MyPlugin", &Echo);
			REQUIRE(duplicate.IsError());
			CHECK(duplicate.GetError().find("'plugin.myPlugin.bake' is already registered by plugin 'MyPlugin'") != std::string::npos);
			CHECK(registry.RegisterScriptFunction("MyPlugin.Score", "", 2, "Other", &Echo).IsError());
			CHECK(registry.RegisterEditorCommand("Bake", "", "", 1, "MyPlugin", &Echo).IsError());
			CHECK(registry.RegisterEditorCommand("schema", "", "[]", 1, "MyPlugin", &Echo).IsError());
			CHECK(registry.RegisterScriptFunction("bad name", "", 1, "MyPlugin", &Echo).IsError());
			CHECK(registry.GetRevision() == 4);

			const std::vector<const PluginRegistryEntry*> commands = registry.GetEditorCommands();
			REQUIRE(commands.size() == 2);
			CHECK(commands[0]->Name == "plugin.myPlugin.bake");
			CHECK(commands[0]->LocalName == "bake");
			CHECK(commands[0]->ParameterSchema == nlohmann::json{ { "type", "object" } });
			CHECK(commands[1]->Name == "plugin.myPlugin.clear");
			CHECK(commands[1]->ParameterSchema["required"][0] == "what");
			CHECK(registry.GetScriptFunctions().size() == 2);
			CHECK(registry.FindScriptFunction("MyPlugin.Score")->Description == "Scores.");
			CHECK_FALSE(registry.FindEditorCommand("MyPlugin.Score"));

			// Commands take an object (null is {}), functions an array.
			const nlohmann::json parameters = { { "what", "all" } };
			PluginCallResult result = registry.InvokeEditorCommand("plugin.myPlugin.clear", parameters);
			REQUIRE(result.Succeeded);
			CHECK(result.Value == parameters);
			CHECK(registry.InvokeEditorCommand("plugin.myPlugin.bake", nullptr).Value == nlohmann::json::object());
			CHECK(registry.InvokeEditorCommand("plugin.myPlugin.bake", nlohmann::json::array()).Error.find("must be a JSON object") != std::string::npos);
			CHECK(registry.InvokeScriptFunction("MyPlugin.Score", nlohmann::json::object()).Error.find("must be a JSON array") != std::string::npos);
			CHECK(registry.InvokeScriptFunction("MyPlugin.Score", nlohmann::json::array({ 1, "two" })).Value == nlohmann::json::array({ 1, "two" }));
			result = registry.InvokeScriptFunction("Missing.Function", nlohmann::json::array());
			CHECK_FALSE(result.Succeeded);
			CHECK(result.Error == "no plugin has registered the script function 'Missing.Function'");
			result = registry.InvokeScriptFunction("Other.Score", nlohmann::json::array());
			CHECK_FALSE(result.Succeeded);
			CHECK(result.ExceptionType == "InvalidOperationException");
			CHECK(result.Error == "boom");
			// Invalid UTF-8 in the arguments is replaced, never thrown.
			CHECK(registry.InvokeScriptFunction("MyPlugin.Score", nlohmann::json::array({ std::string("\xff") })).Succeeded);

			CHECK(registry.UnregisterPlugin(1) == 3);
			CHECK(registry.GetEditorCommands().empty());
			CHECK(registry.GetScriptFunctions().size() == 1);
			CHECK(registry.UnregisterPlugin(1) == 0);
			CHECK(registry.GetRevision() == 5);
			registry.Clear();
			CHECK(registry.GetScriptFunctions().empty());
		}

		TEST_CASE("Plugins: a handler may register entries while it runs")
		{
			PluginRegistry registry;
			const auto registerMany = [&registry](std::string_view) {
				for (int i = 0; i < 64; i++)
					static_cast<void>(registry.RegisterScriptFunction(fmt::format("Grown.F{}", i), "", 7, "Grower", &Echo));
				return PluginCallResult::Success("grown");
			};
			REQUIRE(registry.RegisterScriptFunction("Grower.Grow", "", 7, "Grower", registerMany).IsOk());
			const PluginCallResult result = registry.InvokeScriptFunction("Grower.Grow", nlohmann::json::array());
			REQUIRE(result.Succeeded);
			CHECK(result.Value == "grown");
			CHECK(registry.GetScriptFunctions().size() == 65);
		}

		TEST_CASE("Plugins: Plugins.Call marshals Lua values through JSON")
		{
			ScopedNativeFunctions functions;
			ScriptingFixture fixture;
			fixture.Start();

			CHECK(fixture.Run("return Plugins.Has('Native.Echo')") == "true");
			CHECK(fixture.Run("return Plugins.Has('Native.Missing')") == "false");
			CHECK(fixture.Run("local r = Plugins.Call('Native.Echo', 1, 2.5, 'x', true) return r[1] + r[2]") == "3.5");
			CHECK(fixture.Run("local r = Plugins.Call('Native.Echo', 1, 2.5, 'x', true) return r[3] .. tostring(r[4])") == "xtrue");
			CHECK(fixture.Run("local r = Plugins.Call('Native.Echo', {a = 1, b = {2, 3}}) return r[1].b[2]") == "3");
			CHECK(fixture.Run("local r = Plugins.Call('Native.Echo', Vec3(1, 2, 3)) return r[1][3]") == "3.0");
			CHECK(fixture.Run("local e = Scene.CreateEntity('Argument') return Plugins.Call('Native.Echo', e)[1] == e.id") == "true");
			CHECK(fixture.Run("return #Plugins.Call('Native.Echo')") == "0");
			CHECK(fixture.Run("return Plugins.Call('Native.HasScene')") == "true");

			CHECK(fixture.RunExpectingError("Plugins.Call('Native.Ecko')").find("no plugin function is named 'Native.Ecko' (did you mean 'Native.Echo'?)") != std::string::npos);
			CHECK(fixture.RunExpectingError("Plugins.Call(42)").find("expects the function's name") != std::string::npos);
			CHECK(fixture.RunExpectingError("Plugins.Call('Native.Fail')").find("Plugins.Call('Native.Fail'): InvalidOperationException: boom") != std::string::npos);
			CHECK(fixture.RunExpectingError("Plugins.Call('Native.Echo', print)").find("Plugins.Call('Native.Echo') argument 1:") != std::string::npos);
			CHECK(fixture.RunExpectingError("local t = {} t[1] = t Plugins.Call('Native.Echo', t)").find("nested deeper") != std::string::npos);
			// Deep (but allowed) nesting needs more Lua stack than a C function starts with.
			const char* deep = "local t = {} local c = t for i = 1, 60 do c[1] = {} c = c[1] end "
							   "local r = Plugins.Call('Native.Echo', t)[1] local depth = 0 "
							   "while r[1] do r = r[1] depth = depth + 1 end return depth";
			CHECK(fixture.Run(deep) == "60");
		}
	}

}
