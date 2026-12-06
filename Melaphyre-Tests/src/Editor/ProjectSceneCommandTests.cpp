#include <doctest/doctest.h>

#include "Editor/EditorContext.h"
#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/ScriptEngine.h"

// project.* and scene.*: creating, opening and saving, settings with undo, unsaved-change policies and
// recovery files.

using namespace Melaphyre;

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: project.create opens a template project; project.open reopens it")
	{
		Tests::EditorFixture fixture(false);
		const std::filesystem::path directory = fixture.GetTemporaryDirectory() / "Starter";
		const Json info = fixture.Call("project.create", Json{ { "path", directory.generic_string() } });
		CHECK(info["name"] == "Starter");
		CHECK(info["startScene"]["path"] == "Assets/Scenes/Main.scene");
		CHECK(info["openScene"]["path"] == "Assets/Scenes/Main.scene");
		CHECK(info["openScene"]["dirty"] == false);
		CHECK(fixture.Call("entity.find", Json{ { "name", "*" } })["total"] == 4); // camera, light, sky, post-processing
		CHECK(FileSystem::Exists(directory / ".gitignore"));

		const CommandError exists = fixture.Fail("project.create", Json{ { "path", directory.generic_string() } }, ErrorCode::AlreadyExists);
		CHECK(exists.Data["path"].is_string());
		// The same checks for every way of creating a project (the CLI's `melaphyre new`, --new-project).
		for (std::string_view name : { "a/b", "a\\b", "x:y", "q?", "\"quoted\"", "" })
		{
			INFO(name);
			const std::optional<CommandError> invalid = EditorContext::CheckNewProject(fixture.GetTemporaryDirectory() / "Named", name);
			REQUIRE(invalid.has_value());
			CHECK(invalid->Code == ErrorCode::InvalidValue);
		}
		CHECK(EditorContext::CheckNewProject(directory, "Starter")->Code == ErrorCode::AlreadyExists);
		CHECK_FALSE(EditorContext::CheckNewProject(fixture.GetTemporaryDirectory() / "Named", "Space Game").has_value());
		fixture.Fail("project.create", Json{ { "path", (fixture.GetTemporaryDirectory() / "Named").generic_string() }, { "name", "a|b" } }, ErrorCode::InvalidValue);
		fixture.Fail("project.open", Json{ { "path", (fixture.GetTemporaryDirectory() / "Nowhere").generic_string() } }, ErrorCode::NotFound);

		// Unsaved changes block opening another project unless saved or discarded.
		fixture.CreateEntity(Json{ { "name", "Unsaved" } });
		CHECK(fixture.Fail("project.open", Json{ { "path", directory.generic_string() } }, ErrorCode::UnsavedChanges).Data["scenes"][0] == "Assets/Scenes/Main.scene");
		fixture.Call("project.open", Json{ { "path", directory.generic_string() }, { "unsavedChanges", "discard" } });
		CHECK(fixture.Call("entity.find", Json{ { "name", "Unsaved" } })["total"] == 0);
		fixture.CreateEntity(Json{ { "name", "Kept" } });
		fixture.Call("project.open", Json{ { "path", (directory / "Starter.mproj").generic_string() }, { "unsavedChanges", "save" } });
		CHECK(fixture.Call("entity.find", Json{ { "name", "Kept" } })["total"] == 1);

		const Json projectInfo = fixture.Call("project.info");
		CHECK(projectInfo["assetCount"].get<int>() >= 1);
		CHECK(projectInfo["recovery"].empty());
		CHECK(fixture.Call("project.save")["scenes"][0] == "Assets/Scenes/Main.scene");
	}

	TEST_CASE("Editor: project settings change through merge patches, validated and undoable")
	{
		Tests::EditorFixture fixture;
		const Json settings = fixture.Call("project.getSettings")["settings"];
		CHECK(settings["Player"]["Width"] == 1280);
		CHECK(settings["Physics"]["Layers"][0] == "Default");
		CHECK(fixture.Call("project.getSettings", Json{ { "section", "Tags" } })["settings"].size() == 1);

		const Json changed = fixture.Call("project.setSettings", Json::parse(R"({"settings":{"Player":{"Width":800,"Height":600},"Physics":{"Gravity":[0,-20,0],"IgnoredCollisions":[[0,4]]},"Tags":["Untagged","Enemy"]}})"))["settings"];
		CHECK(changed["Player"]["Width"] == 800);
		CHECK(changed["Physics"]["Gravity"] == Json::array({ 0, -20, 0 }));
		CHECK(changed["Physics"]["IgnoredCollisions"] == Json::parse("[[0,4]]"));
		CHECK(fixture.GetEditor().GetProject()->GetSettings().Player.Height == 600);
		// The file on disk was saved.
		Result<Ref<Project>> reloaded = Project::Load(fixture.GetProjectDirectory());
		REQUIRE(reloaded.IsOk());
		CHECK((*reloaded)->GetSettings().Player.Width == 800);
		fixture.CreateEntity(Json{ { "name", "E" }, { "tag", "Enemy" } });

		CHECK(fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Player":{"Widht":1}}})"), ErrorCode::FieldNotFound).Data["suggestions"][0] == "Width");
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Player":{"Width":0}}})"), ErrorCode::InvalidValue);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Physics":{"FixedTimestep":5}}})"), ErrorCode::InvalidValue);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Project":{"AssetDirectory":"Other"}}})"), ErrorCode::ReadOnly);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Player":null}})"), ErrorCode::InvalidValue);
		// null restores a default.
		CHECK(fixture.Call("project.setSettings", Json::parse(R"({"settings":{"Player":{"Width":null}}})"))["settings"]["Player"]["Width"] == 1280);

		fixture.Call("editor.undo", Json{ { "steps", 3 } });
		CHECK(fixture.GetEditor().GetProject()->GetSettings().Player.Width == 1280);
		CHECK(fixture.GetEditor().GetProject()->GetSettings().Tags.size() == 7);
		fixture.Call("editor.redo");
		CHECK(fixture.GetEditor().GetProject()->GetSettings().Player.Width == 800);
	}

	TEST_CASE("Editor: the headless frame rate is a Player setting from 0 to 1000")
	{
		Tests::EditorFixture fixture;
		CHECK(fixture.Call("project.getSettings", Json{ { "section", "Player" } })["settings"]["Player"]["HeadlessFrameRate"] == 60);
		CHECK(fixture.Call("project.setSettings", Json::parse(R"({"settings":{"Player":{"HeadlessFrameRate":0}}})"))["settings"]["Player"]["HeadlessFrameRate"] == 0);
		CHECK(fixture.GetEditor().GetProject()->GetSettings().Player.HeadlessFrameRate == 0);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Player":{"HeadlessFrameRate":1001}}})"), ErrorCode::InvalidValue);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Player":{"HeadlessFrameRate":-5}}})"), ErrorCode::InvalidValue);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Player":{"HeadlessFrameRate":"fast"}}})"), ErrorCode::InvalidValue);
		// null restores the default; undo goes back to the stored value.
		CHECK(fixture.Call("project.setSettings", Json::parse(R"({"settings":{"Player":{"HeadlessFrameRate":null}}})"))["settings"]["Player"]["HeadlessFrameRate"] == 60);
		fixture.Call("editor.undo");
		CHECK(fixture.GetEditor().GetProject()->GetSettings().Player.HeadlessFrameRate == 0);
	}

	TEST_CASE("Editor: network settings are a section of the project settings, validated")
	{
		Tests::EditorFixture fixture;
		const Json network = fixture.Call("project.getSettings", Json{ { "section", "Network" } })["settings"]["Network"];
		CHECK(network["Port"] == 7777);
		// This machine only by default: no firewall prompt until a game is meant for other machines.
		CHECK(network["BindAddress"] == "127.0.0.1");
		CHECK(network["TickRate"] == 60);
		const Json changed = fixture.Call("project.setSettings", Json::parse(R"({"settings":{"Network":{"Port":0,"BindAddress":"0.0.0.0","SendRate":20,"InterpolationDelay":0.2}}})"))["settings"]["Network"];
		CHECK(changed["Port"] == 0);
		CHECK(changed["BindAddress"] == "0.0.0.0");
		CHECK(changed["InterpolationDelay"].get<double>() == doctest::Approx(0.2));
		CHECK(fixture.GetEditor().GetProject()->GetSettings().Network.SendRate == 20);
		for (const char* patch : { R"({"Network":{"BindAddress":"localhost"}})", R"({"Network":{"SendRate":61}})", R"({"Network":{"Port":-1}})", R"({"Network":{"Port":"7777"}})",
				 R"({"Network":{"MaxClients":0}})", R"({"Network":{"InterpolationDelay":"soon"}})", R"({"Network":{"MaxMessageSize":10}})" })
		{
			INFO(patch);
			fixture.Fail("project.setSettings", Json{ { "settings", Json::parse(patch) } }, ErrorCode::InvalidValue);
		}
		CHECK(fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Network":{"TickRat":30}}})"), ErrorCode::FieldNotFound).Data["suggestions"][0] == "TickRate");
		CHECK(fixture.GetEditor().GetProject()->GetSettings().Network.BindAddress == "0.0.0.0");
		fixture.Call("editor.undo");
		CHECK(fixture.GetEditor().GetProject()->GetSettings().Network.BindAddress == "127.0.0.1");
	}

	TEST_CASE("Editor: scenes are created, saved as, opened, listed and tracked as dirty")
	{
		Tests::EditorFixture fixture;
		CHECK(fixture.Call("scene.info")["dirty"] == false);
		Json info = fixture.Call("scene.new", Json{ { "template", "Basic" } });
		CHECK(info["path"] == "");
		CHECK(info["asset"].is_null());
		CHECK(info["entityCount"] == 4);
		CHECK(fixture.Call("project.save")["scenes"].empty()); // a clean untitled scene: only the settings are saved

		fixture.CreateEntity(Json{ { "name", "Hero" }, { "preset", "Capsule" } });
		fixture.Fail("project.save", Json::object(), ErrorCode::InvalidValue);
		fixture.Fail("scene.save", Json::object(), ErrorCode::InvalidValue);
		fixture.Fail("scene.save", Json{ { "path", "../Outside.scene" } }, ErrorCode::PathOutsideProject);
		fixture.Fail("scene.save", Json{ { "path", "Library/X.scene" } }, ErrorCode::ProtectedPath);
		fixture.Fail("scene.save", Json{ { "path", "Readme.scene" } }, ErrorCode::PathOutsideAssets);
		const Json saved = fixture.Call("scene.save", Json{ { "path", "Assets/Scenes/Level1" } });
		CHECK(saved["asset"]["path"] == "Assets/Scenes/Level1.scene");
		CHECK(saved["asset"]["type"] == "Scene");
		CHECK(fixture.Call("scene.info")["dirty"] == false);
		CHECK(fixture.Call("scene.info")["name"] == "Level1");
		CHECK(fixture.Fail("scene.save", Json{ { "path", "Assets/Scenes/Main.scene" }, { "overwrite", false } }, ErrorCode::AlreadyExists).Data["path"] == "Assets/Scenes/Main.scene");

		// Undo after saving makes the scene dirty; redo makes it clean again.
		fixture.Call("editor.undo");
		CHECK(fixture.Call("scene.info")["dirty"] == true);
		fixture.Call("editor.redo");
		CHECK(fixture.Call("scene.info")["dirty"] == false);

		const Json scenes = fixture.Call("scene.list")["scenes"];
		CHECK(scenes.size() == 2);
		CHECK(fixture.Call("scene.list")["open"] == "Assets/Scenes/Level1.scene");

		fixture.Call("scene.open", Json{ { "scene", "Assets/Scenes/Main.scene" } });
		CHECK(fixture.Call("entity.find", Json{ { "name", "Hero" } })["total"] == 0);
		CHECK_FALSE(fixture.GetEditor().GetUndo().CanUndo());
		fixture.Call("scene.open", Json{ { "scene", "Assets/Scenes/Level1.scene" } });
		CHECK(fixture.Call("entity.find", Json{ { "name", "Hero" } })["total"] == 1);
		fixture.Fail("scene.open", Json{ { "scene", "Assets/Scenes/Level2.scene" } }, ErrorCode::AssetNotFound);
		fixture.Fail("scene.open", Json{ { "scene", "Builtin/Cube" } }, ErrorCode::TypeMismatch);

		fixture.CreateEntity(Json{ { "name", "Dirty" } });
		fixture.Fail("scene.new", Json::object(), ErrorCode::UnsavedChanges);
		fixture.Call("scene.new", Json{ { "template", "Empty" }, { "unsavedChanges", "discard" } });
		CHECK(fixture.Call("scene.info")["entityCount"] == 0);
	}

	TEST_CASE("Editor: scene.get returns the hierarchy with names or values, by depth and limit")
	{
		Tests::EditorFixture fixture;
		const std::string root = fixture.CreateEntity(Json{ { "name", "Root" }, { "preset", "Cube" } });
		const std::string child = fixture.CreateEntity(Json{ { "name", "Child" }, { "parent", root } });
		fixture.CreateEntity(Json{ { "name", "Grandchild" }, { "parent", child } });

		Json tree = fixture.Call("scene.get");
		CHECK(tree["count"] == 3);
		CHECK(tree["entities"][0]["components"] == Json::array({ "Transform", "MeshRenderer", "BoxCollider" }));
		CHECK(tree["entities"][0]["children"][0]["children"][0]["name"] == "Grandchild");
		tree = fixture.Call("scene.get", Json{ { "depth", 0 }, { "components", "none" } });
		CHECK(tree["entities"][0]["children"].empty());
		CHECK(tree["entities"][0]["childCount"] == 1);
		CHECK_FALSE(tree["entities"][0].contains("components"));
		tree = fixture.Call("scene.get", Json{ { "root", child }, { "components", "values" } });
		CHECK(tree["entities"][0]["name"] == "Child");
		CHECK(tree["entities"][0]["components"]["Transform"]["Scale"] == Json::array({ 1, 1, 1 }));
		tree = fixture.Call("scene.get", Json{ { "limit", 2 } });
		CHECK(tree["count"] == 2);
		CHECK(tree["truncated"] == true);
	}

	TEST_CASE("Editor: a forced quit keeps unsaved work in a recovery file that project.recover restores")
	{
		Tests::EditorFixture fixture;
		fixture.CreateEntity(Json{ { "name", "Precious" } });
		fixture.Fail("editor.quit", Json::object(), ErrorCode::UnsavedChanges);
		CHECK(fixture.Call("editor.quit", Json{ { "force", true } })["recoveryWritten"] == true);
		REQUIRE(fixture.GetEditor().GetQuitRequest().has_value());
		fixture.GetEditor().WriteRecoveryFile();

		const Json recovery = fixture.Call("project.recover", Json{ { "action", "list" } })["recovery"];
		REQUIRE(recovery.size() == 1);
		CHECK(recovery[0]["scene"] == "Assets/Scenes/Main.scene");
		CHECK(fixture.Call("project.info")["recovery"].size() == 1);

		fixture.Call("scene.new", Json{ { "unsavedChanges", "discard" } });
		fixture.Fail("project.recover", Json{ { "action", "restore" }, { "scene", "Assets/Other.scene" } }, ErrorCode::NotFound);
		CHECK(fixture.Call("project.recover", Json{ { "action", "restore" } })["restored"] == "Assets/Scenes/Main.scene");
		CHECK(fixture.Call("entity.find", Json{ { "name", "Precious" } })["total"] == 1);
		CHECK(fixture.Call("scene.info")["dirty"] == true);
		CHECK(fixture.Call("project.recover", Json{ { "action", "list" } })["recovery"].empty());

		// Saving clears the dirty state; a clean scene writes no recovery file.
		fixture.Call("scene.save");
		fixture.GetEditor().WriteRecoveryFile();
		CHECK(fixture.Call("project.recover", Json{ { "action", "list" } })["recovery"].empty());
	}

	TEST_CASE("Editor: project settings carry the game version and the Lua limits, applied to new Lua states")
	{
		Tests::EditorFixture fixture;
		// Lua states made after this test use the settings they had before it.
		struct RestoreScriptSettings
		{
			ScriptSettings Settings = ScriptEngine::GetSettings();
			~RestoreScriptSettings() { ScriptEngine::SetSettings(Settings); }
		} restore;

		const Json settings = fixture.Call("project.getSettings")["settings"];
		CHECK(settings["Project"]["Version"] == "1.0");
		CHECK(settings["Scripting"]["MemoryLimitMB"] == 512);
		CHECK(settings["Scripting"]["InstructionBudget"] == 250000000);
		CHECK(fixture.Call("project.getSettings", Json{ { "section", "Scripting" } })["settings"]["Scripting"]["DefinitionBudget"] == 10000000);

		const Json changed = fixture.Call("project.setSettings", Json::parse(R"({"settings":{"Project":{"Version":"2.1.0-beta"},"Scripting":{"MemoryLimitMB":64,"InstructionBudget":5000000,"DefinitionBudget":0}}})"))["settings"];
		CHECK(changed["Project"]["Version"] == "2.1.0-beta");
		CHECK(changed["Scripting"]["MemoryLimitMB"] == 64);
		CHECK(ScriptEngine::GetSettings().MemoryLimit == 64ull * 1024 * 1024);
		CHECK(ScriptEngine::GetSettings().InstructionBudget == 5000000);
		CHECK(ScriptEngine::GetSettings().DefinitionBudget == 0);
		Result<Ref<Project>> reloaded = Project::Load(fixture.GetProjectDirectory());
		REQUIRE(reloaded.IsOk());
		CHECK((*reloaded)->GetSettings().Version == "2.1.0-beta");
		CHECK((*reloaded)->GetSettings().Scripting.MemoryLimitMB == 64);
		CHECK((*reloaded)->GetSettings().Scripting.InstructionBudget == 5000000);
		CHECK((*reloaded)->GetSettings().Scripting.DefinitionBudget == 0);

		// The loader's rules: 1 to 64 characters without control characters; at most 1 TiB of memory;
		// whole, non-negative numbers.
		for (const char* patch : { R"({"Project":{"Version":""}})", R"({"Project":{"Version":"1.0\n"}})", R"({"Project":{"Version":3}})", R"({"Scripting":{"MemoryLimitMB":-1}})",
				 R"({"Scripting":{"MemoryLimitMB":1048577}})", R"({"Scripting":{"InstructionBudget":1.5}})", R"({"Scripting":{"DefinitionBudget":-5}})" })
		{
			INFO(patch);
			CHECK(fixture.Fail("project.setSettings", Json{ { "settings", Json::parse(patch) } }, ErrorCode::InvalidValue).Data.contains("field"));
		}
		fixture.Fail("project.setSettings", Json{ { "settings", Json{ { "Project", Json{ { "Version", std::string(65, 'v') } } } } } }, ErrorCode::InvalidValue);
		CHECK(fixture.Call("project.setSettings", Json{ { "settings", Json{ { "Project", Json{ { "Version", std::string(64, 'v') } } } } } })["settings"]["Project"]["Version"] == std::string(64, 'v'));
		CHECK(fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Scripting":{"MemoryLimit":1}}})"), ErrorCode::FieldNotFound).Data["suggestions"][0] == "MemoryLimitMB");

		// null restores the default; undo restores the limits of new Lua states too.
		CHECK(fixture.Call("project.setSettings", Json::parse(R"({"settings":{"Project":{"Version":null}}})"))["settings"]["Project"]["Version"] == "1.0");
		fixture.Call("editor.undo", Json{ { "steps", 3 } });
		CHECK(fixture.GetEditor().GetProject()->GetSettings().Version == "1.0");
		CHECK(fixture.GetEditor().GetProject()->GetSettings().Scripting.InstructionBudget == 250000000);
		CHECK(ScriptEngine::GetSettings().InstructionBudget == 250000000);
		CHECK(ScriptEngine::GetSettings().MemoryLimit == 512ull * 1024 * 1024);
	}

	TEST_CASE("Editor: entity.setActive and inactive entity.create reach running systems at once")
	{
		Tests::EditorFixture fixture;
		fixture.CreateEntity(Json{ { "name", "Parent" } });
		fixture.CreateEntity(Json{ { "name", "Child" }, { "parent", "Parent" } });
		Scene& scene = fixture.GetEditor().GetEditScene();
		// The cached active-in-hierarchy state follows at once, without an UpdateWorldTransforms().
		fixture.Call("entity.setActive", Json{ { "entities", Json::array({ "Parent" }) }, { "active", false } });
		CHECK_FALSE(scene.FindEntityByName("Child").GetComponent<WorldTransformComponent>().ActiveInHierarchy);
		fixture.Call("editor.undo");
		CHECK(scene.FindEntityByName("Child").GetComponent<WorldTransformComponent>().ActiveInHierarchy);
		fixture.CreateEntity(Json{ { "name", "Off" }, { "active", false } });
		CHECK_FALSE(scene.FindEntityByName("Off").GetComponent<WorldTransformComponent>().ActiveInHierarchy);
	}
}
