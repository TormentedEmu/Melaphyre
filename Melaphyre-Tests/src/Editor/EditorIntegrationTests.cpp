#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Plugins/DotNetTestEnvironment.h"

#include "Commands/PluginCommandMirror.h"

#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Plugins/PluginRegistry.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scene/SceneSystem.h"
#include "Melaphyre/Scripting/ScriptEngine.h"

#include <algorithm>

// The command layer's links to the rest of the engine: field writes notify running scene systems,
// play mode hosts the game scripts (screen size, cursor, Scene.Load), and C# plugin commands are
// mirrored into the command registry with undo.

using namespace Melaphyre;

namespace {

	std::vector<std::string>& GetChanges()
	{
		static std::vector<std::string> s_Changes;
		return s_Changes;
	}

	// Records ISceneSystem::OnComponentChanged calls of running scenes ("<entity>.<component>").
	class ChangeRecorder final : public ISceneSystem
	{
	public:
		void OnComponentChanged(Entity entity, const ComponentInfo& component) override { GetChanges().push_back(entity.GetName() + "." + component.Name); }
	};

	Scope<ISceneSystem> CreateChangeRecorder([[maybe_unused]] Scene& scene)
	{
		return CreateScope<ChangeRecorder>();
	}

	class ScopedChangeRecorder
	{
	public:
		ScopedChangeRecorder()
		{
			GetChanges().clear();
			SceneSystemDescriptor descriptor;
			descriptor.Name = "EditorChangeRecorder";
			descriptor.RunsInSimulation = true;
			descriptor.Create = &CreateChangeRecorder;
			SceneSystemRegistry::Register(std::move(descriptor));
		}

		~ScopedChangeRecorder() { SceneSystemRegistry::Unregister("EditorChangeRecorder"); }

		ScopedChangeRecorder(const ScopedChangeRecorder&) = delete;
		ScopedChangeRecorder& operator=(const ScopedChangeRecorder&) = delete;
	};

	size_t CountChanges(std::string_view change)
	{
		return static_cast<size_t>(std::count(GetChanges().begin(), GetChanges().end(), std::string(change)));
	}

	// Plugin registry entries made from C++ handlers: the command mirror cannot tell them from managed
	// ones, and the tests need no .NET runtime.
	constexpr int32_t FakePluginId = 424242;

	class ScopedFakePlugin
	{
	public:
		ScopedFakePlugin() = default;
		~ScopedFakePlugin() { PluginManager::GetRegistry().UnregisterPlugin(FakePluginId); }

		ScopedFakePlugin(const ScopedFakePlugin&) = delete;
		ScopedFakePlugin& operator=(const ScopedFakePlugin&) = delete;

		void Register(std::string_view action, std::string_view schema, PluginHandler handler)
		{
			Result<void> registered = PluginManager::GetRegistry().RegisterEditorCommand(action, "A fake plugin command.", schema, FakePluginId, "FakeTools", std::move(handler));
			const std::string error = registered.IsError() ? registered.GetError() : std::string();
			REQUIRE_MESSAGE(registered.IsOk(), error);
		}
	};

	PluginCallResult SpawnInContextScene(std::string_view argumentsJson)
	{
		const nlohmann::json arguments = nlohmann::json::parse(argumentsJson);
		Scene* scene = PluginManager::GetContextScene();
		if (!scene)
			return PluginCallResult::Failure("no context scene", "InvalidOperationException");
		Entity entity = scene->CreateEntity(arguments.value("name", std::string("Spawned")));
		return PluginCallResult::Success(nlohmann::json{ { "Id", std::to_string(static_cast<uint64_t>(entity.GetUUID())) }, { "Scene", scene->GetName() } });
	}

	PluginCallResult AlwaysThrows([[maybe_unused]] std::string_view argumentsJson)
	{
		return PluginCallResult::Failure("the plugin refused", "InvalidOperationException");
	}

	PluginCallResult ReturnsNumber([[maybe_unused]] std::string_view argumentsJson)
	{
		return PluginCallResult::Success(42);
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: component writes notify running scene systems, also on undo")
	{
		ScopedChangeRecorder recorder;
		Tests::EditorFixture fixture;
		fixture.CreateEntity(Json{ { "name", "Lamp" }, { "preset", "PointLight" } });
		fixture.CreateEntity(Json{ { "name", "Box" }, { "preset", "Cube" } });
		fixture.Call("play.start", Json{ { "paused", true } });
		GetChanges().clear();

		fixture.Call("component.set", Json::parse(R"({"entities":["Lamp"],"component":"Light","values":{"Intensity":4,"Range":7}})"));
		CHECK(CountChanges("Lamp.Light") == 2); // one notification per written field
		fixture.Call("component.setField", Json::parse(R"({"entities":["Lamp"],"component":"Light","field":"Intensity","value":5})"));
		CHECK(CountChanges("Lamp.Light") == 3);
		fixture.Call("component.reset", Json::parse(R"({"entities":["Lamp"],"component":"Light"})"));
		CHECK(CountChanges("Lamp.Light") == 4);
		fixture.Call("component.copy", Json::parse(R"({"source":"Lamp","targets":["Box"],"component":"Light"})"));
		CHECK(CountChanges("Box.Light") == 0); // added, not changed

		fixture.Call("entity.setTransform", Json::parse(R"({"entity":"Box","position":[1,2,3]})"));
		CHECK(CountChanges("Box.Transform") == 1);
		fixture.Call("entity.lookAt", Json::parse(R"({"entity":"Box","point":[0,0,0]})"));
		CHECK(CountChanges("Box.Transform") == 2);

		// Undo restores the values and tells the systems.
		GetChanges().clear();
		fixture.Call("editor.undo", Json{ { "steps", 2 } });
		CHECK(CountChanges("Box.Transform") >= 1);
		fixture.Call("editor.undo", Json{ { "steps", 2 } }); // the copy, then the reset
		CHECK(CountChanges("Lamp.Light") >= 1);
		CHECK(fixture.Component("Lamp", "Light")["Intensity"] == 5);
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor: a component added with values reports no change before it is added")
	{
		ScopedChangeRecorder recorder;
		Tests::EditorFixture fixture;
		fixture.CreateEntity(Json{ { "name", "Box" }, { "preset", "Cube" } });
		fixture.Call("play.start", Json{ { "paused", true } });
		GetChanges().clear();
		fixture.Call("component.add", Json::parse(R"({"entities":["Box"],"component":"Light","values":{"Intensity":3}})"));
		CHECK(CountChanges("Box.Light") == 0);
		CHECK(fixture.Component("Box", "Light")["Intensity"] == 3);
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor: play mode hosts the game: screen size, cursor requests, reset at stop")
	{
		Tests::EditorFixture fixture;
		EditorContext& editor = fixture.GetEditor();
		CHECK(editor.GetGameViewSize() == glm::uvec2(1280, 720)); // the project's player resolution
		editor.SetGameViewSize(640, 360);
		CHECK(editor.GetGameViewSize() == glm::uvec2(640, 360));

		std::vector<CursorState> applied;
		editor.SetCursorListener([&applied](const CursorState& state) { applied.push_back(state); });
		fixture.Call("play.start", Json{ { "paused", true } });
		CHECK(ScriptEngine::GetScreenSize() == ScriptScreenSize{ 640, 360 });
		editor.SetGameViewSize(800, 600);
		CHECK(ScriptEngine::GetScreenSize() == ScriptScreenSize{ 800, 600 });
		const Json size = fixture.Call("lua.exec", Json{ { "code", "return Screen.width, Screen.height" } });
		CHECK(size["returns"] == Json::array({ 800, 600 }));

		fixture.Call("lua.exec", Json{ { "code", "Screen.cursorVisible = false\nScreen.cursorLockMode = 'Locked'" } });
		REQUIRE_FALSE(applied.empty());
		CHECK(applied.back().LockMode == CursorLockMode::Locked);
		CHECK_FALSE(applied.back().Visible);
		CHECK(editor.GetGameCursor().LockMode == CursorLockMode::Locked);
		const size_t requests = applied.size();

		// Stop resets what the game asked for, through the listener, and removes the host.
		fixture.Call("play.stop");
		REQUIRE(applied.size() > requests);
		CHECK(applied.back() == CursorState());
		CHECK(ScriptEngine::GetCursorState() == CursorState());
		CHECK_FALSE(ScriptEngine::HasSceneLoadHandler());
		editor.SetCursorListener(nullptr);
	}

	TEST_CASE("Editor: Scene.Load in play mode switches the play scene and never the edit scene")
	{
		Tests::EditorFixture fixture;
		fixture.CreateEntity(Json{ { "name", "Level2Marker" } });
		fixture.Call("scene.save", Json{ { "path", "Assets/Scenes/Level2.scene" } });
		fixture.Call("scene.new", Json{ { "template", "Empty" }, { "unsavedChanges", "discard" } });
		fixture.CreateEntity(Json{ { "name", "Level1Marker" } });
		fixture.Call("scene.save", Json{ { "path", "Assets/Scenes/Level1.scene" } });
		const std::string before = fixture.SerializeScene();

		// No host in edit mode: the edit scene is never replaced by scripts.
		const CommandError editError = fixture.Fail("lua.exec", Json{ { "code", "Scene.Load('Assets/Scenes/Level2.scene')" } }, ErrorCode::LuaError);
		CHECK(editError.Message.find("no scene host") != std::string::npos);

		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Call("lua.exec", Json{ { "code", "Scene.Load('Assets/Scenes/Level2.scene')" } });
		// Applied after the command finished: the play scene is Level2 now.
		CHECK(fixture.Call("entity.find", Json{ { "name", "Level2Marker" } })["total"] == 1);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Level1Marker" } })["total"] == 0);
		CHECK(fixture.GetEditor().IsPaused()); // the switch keeps the paused state
		fixture.Call("play.step", Json{ { "frames", 2 } });
		CHECK(fixture.GetEditor().GetActiveScene().GetName() == "Level2");

		// A failed request (not a scene) raises in the script and changes nothing.
		fixture.Fail("lua.exec", Json{ { "code", "Scene.Load('Assets/Scenes/Missing.scene')" } }, ErrorCode::LuaError);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Level2Marker" } })["total"] == 1);

		fixture.Call("play.stop");
		CHECK(fixture.SerializeScene() == before);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Level1Marker" } })["total"] == 1);
	}

	TEST_CASE("Editor: C# plugin commands are mirrored into the registry with validation and undo")
	{
		Tests::EditorFixture fixture;
		CommandRegistry& registry = fixture.GetRegistry();
		ScopedFakePlugin plugin;
		plugin.Register("spawn", R"({"type":"object","properties":{"name":{"type":"string","minLength":1}},"required":["name"],"additionalProperties":false})", &SpawnInContextScene);
		plugin.Register("explode", "", &AlwaysThrows);
		plugin.Register("answer", R"({"properties":{}})", &ReturnsNumber); // no "type": still an object schema

		PluginCommandMirror mirror(registry, PluginManager::GetRegistry());
		CHECK(mirror.Sync());
		CHECK_FALSE(mirror.Sync()); // nothing changed
		CHECK(mirror.GetMirroredNames() == std::vector<std::string>{ "plugin.fakeTools.answer", "plugin.fakeTools.explode", "plugin.fakeTools.spawn" });
		const CommandSpec* spec = registry.Find("plugin.fakeTools.spawn");
		REQUIRE(spec);
		CHECK(spec->HasFlag(CommandFlags::Undoable));
		CHECK(spec->Summary == "A fake plugin command.");

		// Parameters are validated against the plugin's schema before the plugin runs.
		const CommandError invalid = fixture.Fail("plugin.fakeTools.spawn", Json::object(), ErrorCode::InvalidParams);
		CHECK(invalid.Message.find("missing required property 'name'") != std::string::npos);
		fixture.Fail("plugin.fakeTools.spawn", Json{ { "name", "A" }, { "extra", 1 } }, ErrorCode::InvalidParams);

		// One undo step covers what the plugin did to the active scene.
		const Json spawned = fixture.Call("plugin.fakeTools.spawn", Json{ { "name", "FromPlugin" } });
		CHECK(spawned["value"]["Scene"] == fixture.GetEditor().GetEditScene().GetName());
		CHECK(fixture.Call("entity.find", Json{ { "name", "FromPlugin" } })["total"] == 1);
		CHECK(fixture.GetEditor().IsSceneDirty());
		fixture.Call("editor.undo");
		CHECK(fixture.Call("entity.find", Json{ { "name", "FromPlugin" } })["total"] == 0);
		fixture.Call("editor.redo");
		CHECK(fixture.Call("entity.find", Json{ { "name", "FromPlugin" } })["total"] == 1);

		CHECK(fixture.Call("plugin.fakeTools.answer")["value"] == 42);
		const CommandError failed = fixture.Fail("plugin.fakeTools.explode", Json::object(), ErrorCode::PluginError);
		CHECK(failed.Data["exception"] == "InvalidOperationException");
		CHECK(failed.Data["plugin"] == "FakeTools");

		// In play mode the plugin acts on the play copy.
		fixture.Call("play.start", Json{ { "paused", true } });
		const Json transient = fixture.Call("plugin.fakeTools.spawn", Json{ { "name", "PlayOnly" } });
		CHECK(transient["transient"] == true);
		fixture.Call("play.stop");
		CHECK(fixture.Call("entity.find", Json{ { "name", "PlayOnly" } })["total"] == 0);

		// Unloading the plugin removes its commands at the next sync.
		PluginManager::GetRegistry().UnregisterPlugin(FakePluginId);
		CHECK(mirror.Sync());
		CHECK(mirror.GetMirroredNames().empty());
		CHECK_FALSE(registry.Find("plugin.fakeTools.spawn"));
		fixture.Fail("plugin.fakeTools.spawn", Json{ { "name", "X" } }, ErrorCode::MethodNotFound);
	}

	TEST_CASE("Editor: the plugin command mirror unregisters its commands when destroyed")
	{
		Tests::EditorFixture fixture;
		ScopedFakePlugin plugin;
		plugin.Register("answer", "", &ReturnsNumber);
		{
			PluginCommandMirror mirror(fixture.GetRegistry(), PluginManager::GetRegistry());
			mirror.Sync();
			CHECK(fixture.GetRegistry().Find("plugin.fakeTools.answer"));
		}
		CHECK_FALSE(fixture.GetRegistry().Find("plugin.fakeTools.answer"));
	}
}

TEST_SUITE("DotNet")
{
	TEST_CASE("DotNet: a managed plugin command runs through the command registry with undo")
	{
		Tests::EditorFixture fixture; // opens its project (and its plugin list) first
		Tests::ScopedTestPlugin plugin;
		PluginCommandMirror mirror(fixture.GetRegistry(), PluginManager::GetRegistry());
		mirror.Sync();
		REQUIRE(fixture.GetRegistry().Find("plugin.testPlugin.spawn"));

		fixture.Fail("plugin.testPlugin.spawn", Json{ { "position", Json::array({ 1, 2 }) } }, ErrorCode::InvalidParams);
		const Json spawned = fixture.Call("plugin.testPlugin.spawn", Json{ { "name", "Managed" }, { "position", Json::array({ 1, 2, 3 }) } });
		const Json found = fixture.Call("entity.find", Json{ { "name", "Managed" } });
		REQUIRE(found["total"] == 1);
		CHECK(spawned["value"]["Id"] == found["entities"][0]["id"]);
		CHECK(fixture.Call("entity.get", Json{ { "entity", "Managed" } })["world"]["position"] == Json::array({ 1, 2, 3 }));
		fixture.Call("editor.undo");
		CHECK(fixture.Call("entity.find", Json{ { "name", "Managed" } })["total"] == 0);
		CHECK(fixture.Call("plugin.testPlugin.describe")["value"]["Name"] == "TestPlugin");

		CHECK(plugin.Unload());
		mirror.Sync();
		CHECK_FALSE(fixture.GetRegistry().Find("plugin.testPlugin.spawn"));
	}
}
