#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Timestep.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/gtc/epsilon.hpp>

#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

// animation.*: animator controllers edited through commands (undoable .controller writes), play-mode
// control of Animators, and the edit-mode pose preview.

using namespace Melaphyre;

namespace {

	constexpr std::string_view ControllerPath = "Assets/Animation/Rig.controller";

	// Imports the synthetic rig (Rig > Root > Tip, the skinned Bar; clips Bend, Cubic and Late) and
	// instantiates it as "Character" (the model root has the Animator).
	std::string AddCharacter(Tests::EditorFixture& fixture)
	{
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("skinned.gltf").generic_string() }, { "folder", "Assets/Models" } });
		return fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" } })["id"].get<std::string>();
	}

	// Idle (Late) and Bend, a Speed parameter and Idle -> Bend while Speed > 0.5.
	Json CreateController(Tests::EditorFixture& fixture)
	{
		return fixture.Call("animation.createController", Json::parse(R"({"path":"Assets/Animation/Rig","values":{
			"Parameters":[{"Name":"Speed","Type":"Float"}],
			"States":[{"Name":"Idle","Clip":"Assets/Models/skinned.gltf#Animation:Late"},{"Name":"Bend","Clip":"Assets/Models/skinned.gltf#Animation:Bend","Loop":false}],
			"Transitions":[{"From":"Idle","To":"Bend","Duration":0,"Conditions":[{"Parameter":"Speed","Mode":"Greater","Threshold":0.5}]}]}})"));
	}

	Json Values(Tests::EditorFixture& fixture)
	{
		return fixture.Call("animation.getController", Json{ { "controller", ControllerPath } })["values"];
	}

	std::vector<std::string> Names(const Json& entries)
	{
		std::vector<std::string> names;
		for (const Json& entry : entries)
			names.push_back(entry["Name"].get<std::string>());
		return names;
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: animator controllers are created, edited and validated through commands, and undo")
	{
		Tests::EditorFixture fixture;
		AddCharacter(fixture);
		const Json created = CreateController(fixture);
		CHECK(created["controller"]["path"] == ControllerPath);
		CHECK(created["controller"]["type"] == "AnimatorController");
		const Json initial = Values(fixture);
		CHECK(initial == created["values"]);
		CHECK(initial["DefaultState"] == "Idle"); // the first state
		CHECK(Names(initial["States"]) == std::vector<std::string>{ "Idle", "Bend" });
		CHECK(initial["States"][0]["Clip"]["path"] == "Assets/Models/skinned.gltf#Animation2"); // Late, by key
		CHECK(initial["States"][1]["Loop"] == false);
		CHECK(initial["Transitions"][0]["From"] == "Idle");
		CHECK(initial["Transitions"][0]["Conditions"][0]["Mode"] == "Greater");

		// Creation checks what it writes.
		fixture.Fail("animation.createController", Json{ { "path", ControllerPath } }, ErrorCode::AlreadyExists);
		fixture.Fail("animation.createController", Json::parse(R"({"path":"Assets/Animation/Broken","values":{"States":[{"Name":"A"}],"Transitions":[{"From":"A","To":"Nowhere"}]}})"), ErrorCode::InvalidValue);
		fixture.Fail("animation.createController", Json::parse(R"({"path":"Assets/Animation/Mesh","values":{"States":[{"Name":"A","Clip":"Builtin/Cube"}]}})"), ErrorCode::TypeMismatch);
		fixture.Fail("animation.createController", Json::parse(R"({"path":"Assets/Animation/Twice","values":{"Parameters":[{"Name":"P","Type":"Float"},{"Name":"P","Type":"Bool"}]}})"), ErrorCode::InvalidValue);
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Animation" / "Broken.controller"));

		// Parts one at a time.
		fixture.Call("animation.addParameter", Json{ { "controller", ControllerPath }, { "name", "Jump" }, { "type", "Trigger" } });
		fixture.Call("animation.addParameter", Json{ { "controller", ControllerPath }, { "name", "Lives" }, { "type", "Int" }, { "default", 3 } });
		fixture.Fail("animation.addParameter", Json{ { "controller", ControllerPath }, { "name", "Jump" }, { "type", "Bool" } }, ErrorCode::AlreadyExists);
		fixture.Fail("animation.addParameter", Json{ { "controller", ControllerPath }, { "name", "Half" }, { "type", "Int" }, { "default", 0.5 } }, ErrorCode::InvalidValue);
		Json values = fixture.Call("animation.addState", Json{ { "controller", ControllerPath }, { "name", "Slide" }, { "clip", "Assets/Models/skinned.gltf#Animation:Cubic" }, { "speed", 2 }, { "default", true } })["values"];
		CHECK(values["DefaultState"] == "Slide");
		CHECK(values["States"][2]["Speed"] == 2);
		fixture.Fail("animation.addState", Json{ { "controller", ControllerPath }, { "name", "Idle" } }, ErrorCode::AlreadyExists);
		const Json added = fixture.Call("animation.addTransition", Json::parse(R"({"controller":"Assets/Animation/Rig.controller","anyState":true,"to":"Idle","duration":0.1,"conditions":[{"Parameter":"Jump","Mode":"If"}]})"));
		CHECK(added["index"] == 1);
		CHECK(added["values"]["Transitions"][1]["AnyState"] == true);
		CHECK_FALSE(added["values"]["Transitions"][1].contains("From"));
		fixture.Fail("animation.addTransition", Json::parse(R"({"controller":"Assets/Animation/Rig.controller","from":"Idle","to":"Slide","conditions":[{"Parameter":"Jump","Mode":"Greater"}]})"), ErrorCode::InvalidValue);
		fixture.Fail("animation.addTransition", Json{ { "controller", ControllerPath }, { "from", "Idle" }, { "to", "Nowhere" }, { "hasExitTime", true } }, ErrorCode::InvalidValue);

		// Sections replaced whole; getController's own output goes back unchanged.
		values = Values(fixture);
		values["States"][1]["Speed"] = 1.5;
		values = fixture.Call("animation.setController", Json{ { "controller", ControllerPath }, { "values", Json{ { "States", values["States"] } } } })["values"];
		CHECK(values["States"][1]["Speed"] == 1.5);
		CHECK(values["States"][0]["Clip"]["path"] == "Assets/Models/skinned.gltf#Animation2");
		fixture.Fail("animation.setController", Json::parse(R"({"controller":"Assets/Animation/Rig.controller","values":{"DefaultState":"Nowhere"}})"), ErrorCode::InvalidValue);
		fixture.Fail("animation.setController", Json::parse(R"({"controller":"Assets/Animation/Rig.controller","values":{"Parameters":[{"Name":"Speed","Type":"Colour"}]}})"), ErrorCode::InvalidValue);
		fixture.Fail("animation.getController", Json{ { "controller", "Assets/Models/skinned.gltf" } }, ErrorCode::TypeMismatch);

		// The loaded asset follows every write (the Inspector reads it again by asset version).
		const AssetHandle handle = AssetManager::GetActive().GetRegistry().FindByExactPath(std::string(ControllerPath))->Handle;
		const uint64_t version = AssetManager::GetActive().GetAssetVersion(handle);
		REQUIRE(AssetManager::GetAsset<AnimatorController>(handle));
		CHECK(AssetManager::GetAsset<AnimatorController>(handle)->GetData().FindState("Bend")->Speed == doctest::Approx(1.5));

		// Removing a parameter takes its conditions and the transitions left without a way to fire.
		CHECK(fixture.Call("animation.removeParameter", Json{ { "controller", ControllerPath }, { "name", "Speed" } })["removedTransitions"] == 1);
		CHECK(AssetManager::GetActive().GetAssetVersion(handle) != version);
		const Json removed = fixture.Call("animation.removeState", Json{ { "controller", ControllerPath }, { "name", "Idle" } });
		CHECK(removed["removedTransitions"] == 1);
		CHECK(removed["values"]["DefaultState"] == "Slide");
		CHECK(removed["values"]["Transitions"].empty());
		fixture.Fail("animation.removeState", Json{ { "controller", ControllerPath }, { "name", "Idle" } }, ErrorCode::NotFound);
		fixture.Fail("animation.removeTransition", Json{ { "controller", ControllerPath }, { "index", 0 } }, ErrorCode::NotFound);
		fixture.Fail("animation.removeParameter", Json{ { "controller", ControllerPath }, { "name", "Speed" } }, ErrorCode::NotFound);

		// Undo restores the file (and the loaded asset) step by step; redo writes it again.
		fixture.Call("editor.undo", Json{ { "steps", 2 } });
		values = Values(fixture);
		CHECK(Names(values["States"]) == std::vector<std::string>{ "Idle", "Bend", "Slide" });
		CHECK(values["Transitions"].size() == 2);
		CHECK(AssetManager::GetAsset<AnimatorController>(handle)->GetData().FindParameter("Speed"));
		fixture.Call("animation.removeTransition", Json{ { "controller", ControllerPath }, { "index", 0 } });
		CHECK(Values(fixture)["Transitions"][0]["AnyState"] == true);
		fixture.Call("editor.undo", Json{ { "steps", 6 } });
		CHECK(Values(fixture) == initial);
		fixture.Call("editor.redo");
		CHECK(Names(Values(fixture)["Parameters"]) == std::vector<std::string>{ "Speed", "Jump" });
		fixture.Call("editor.undo", Json{ { "steps", 2 } });
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Animation" / "Rig.controller"));
	}

	TEST_CASE("Editor: animation.renameState and renameParameter take every reference along, refuse names in use, and undo")
	{
		Tests::EditorFixture fixture;
		AddCharacter(fixture);
		fixture.Call("animation.createController", Json::parse(R"({"path":"Assets/Animation/Rig","values":{
			"Parameters":[{"Name":"Speed","Type":"Float"},{"Name":"Jump","Type":"Trigger"}],
			"States":[{"Name":"Idle","Clip":"Assets/Models/skinned.gltf#Animation:Late"},{"Name":"Bend","Clip":"Assets/Models/skinned.gltf#Animation:Bend","SpeedParameter":"Speed"}],
			"DefaultState":"Bend",
			"Transitions":[
				{"From":"Idle","To":"Bend","Duration":0,"Conditions":[{"Parameter":"Speed","Mode":"Greater","Threshold":0.5}]},
				{"From":"Bend","To":"Idle","Duration":0,"Conditions":[{"Parameter":"Speed","Mode":"Less","Threshold":0.5},{"Parameter":"Jump","Mode":"If"}]},
				{"AnyState":true,"To":"Idle","Conditions":[{"Parameter":"Jump","Mode":"If"}]}]}})"));
		const Json initial = Values(fixture);
		const size_t entries = fixture.GetEditor().GetUndo().GetPosition();

		// A state: its own name, the default state and both ends of its transitions; the other names stay.
		Json renamed = fixture.Call("animation.renameState", Json{ { "controller", ControllerPath }, { "name", "Bend" }, { "newName", "Run" } });
		CHECK(renamed["renamedTransitions"] == 2);
		Json values = renamed["values"];
		CHECK(values == Values(fixture));
		CHECK(Names(values["States"]) == std::vector<std::string>{ "Idle", "Run" });
		CHECK(values["States"][1]["Clip"] == initial["States"][1]["Clip"]);
		CHECK(values["States"][1]["SpeedParameter"] == "Speed");
		CHECK(values["DefaultState"] == "Run");
		CHECK(values["Transitions"][0]["From"] == "Idle");
		CHECK(values["Transitions"][0]["To"] == "Run");
		CHECK(values["Transitions"][1]["From"] == "Run");
		CHECK(values["Transitions"][1]["To"] == "Idle");
		CHECK(values["Transitions"][2]["To"] == "Idle");
		CHECK(values["Transitions"][0]["Conditions"] == initial["Transitions"][0]["Conditions"]);
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 1);
		// The loaded asset follows.
		const AssetHandle handle = AssetManager::GetActive().GetRegistry().FindByExactPath(std::string(ControllerPath))->Handle;
		REQUIRE(AssetManager::GetAsset<AnimatorController>(handle));
		CHECK(AssetManager::GetAsset<AnimatorController>(handle)->GetData().FindState("Run") != nullptr);
		CHECK(AssetManager::GetAsset<AnimatorController>(handle)->GetData().FindState("Bend") == nullptr);

		// Names in use, names that are not there and empty names are refused and change nothing.
		fixture.Fail("animation.renameState", Json{ { "controller", ControllerPath }, { "name", "Run" }, { "newName", "Idle" } }, ErrorCode::AlreadyExists);
		fixture.Fail("animation.renameState", Json{ { "controller", ControllerPath }, { "name", "Bend" }, { "newName", "Walk" } }, ErrorCode::NotFound);
		fixture.Fail("animation.renameState", Json{ { "controller", ControllerPath }, { "name", "Run" }, { "newName", "" } }, ErrorCode::InvalidParams);
		fixture.Fail("animation.renameState", Json{ { "controller", "Assets/Models/skinned.gltf" }, { "name", "Run" }, { "newName", "Walk" } }, ErrorCode::TypeMismatch);
		CHECK(Values(fixture) == values);
		// The name it has: answered as it is, without a write or an undo entry.
		const uint64_t version = AssetManager::GetActive().GetAssetVersion(handle);
		renamed = fixture.Call("animation.renameState", Json{ { "controller", ControllerPath }, { "name", "Run" }, { "newName", "Run" } });
		CHECK(renamed["renamedTransitions"] == 0);
		CHECK(renamed["values"] == values);
		CHECK(AssetManager::GetActive().GetAssetVersion(handle) == version);
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 1);
		fixture.Fail("animation.renameState", Json{ { "controller", ControllerPath }, { "name", "Bend" }, { "newName", "Bend" } }, ErrorCode::NotFound);

		// A parameter: its own name, the conditions that test it and the state whose speed it scales.
		renamed = fixture.Call("animation.renameParameter", Json{ { "controller", ControllerPath }, { "name", "Speed" }, { "newName", "Move" } });
		CHECK(renamed["renamedConditions"] == 2);
		values = renamed["values"];
		CHECK(Names(values["Parameters"]) == std::vector<std::string>{ "Move", "Jump" });
		CHECK(values["Parameters"][0]["Type"] == "Float");
		CHECK(values["States"][1]["SpeedParameter"] == "Move");
		CHECK(values["Transitions"][0]["Conditions"][0]["Parameter"] == "Move");
		CHECK(values["Transitions"][0]["Conditions"][0]["Threshold"] == 0.5);
		CHECK(values["Transitions"][1]["Conditions"][0]["Parameter"] == "Move");
		CHECK(values["Transitions"][1]["Conditions"][1]["Parameter"] == "Jump");
		CHECK(values["Transitions"][2]["Conditions"][0]["Parameter"] == "Jump");
		fixture.Fail("animation.renameParameter", Json{ { "controller", ControllerPath }, { "name", "Move" }, { "newName", "Jump" } }, ErrorCode::AlreadyExists);
		fixture.Fail("animation.renameParameter", Json{ { "controller", ControllerPath }, { "name", "Speed" }, { "newName", "Pace" } }, ErrorCode::NotFound);
		CHECK(fixture.Call("animation.renameParameter", Json{ { "controller", ControllerPath }, { "name", "Jump" }, { "newName", "Jump" } })["renamedConditions"] == 0);
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 2);

		// Each rename is one undo entry.
		fixture.Call("editor.undo");
		CHECK(Names(Values(fixture)["Parameters"]) == std::vector<std::string>{ "Speed", "Jump" });
		CHECK(Names(Values(fixture)["States"]) == std::vector<std::string>{ "Idle", "Run" });
		fixture.Call("editor.undo");
		CHECK(Values(fixture) == initial);
		fixture.Call("editor.redo", Json{ { "steps", 2 } });
		CHECK(Values(fixture) == values);

		// Not while the game plays, like every controller edit.
		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Fail("animation.renameState", Json{ { "controller", ControllerPath }, { "name", "Run" }, { "newName", "Walk" } }, ErrorCode::WrongPlayMode);
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor: animation.addState with unique numbers a name that is taken, like Unity's clip drops")
	{
		Tests::EditorFixture fixture;
		AddCharacter(fixture);
		CreateController(fixture); // Idle, Bend
		const Json bend = Json{ { "controller", ControllerPath }, { "name", "Bend" }, { "clip", "Assets/Models/skinned.gltf#Animation:Bend" }, { "unique", true } };
		CHECK(fixture.Call("animation.addState", bend)["state"] == "Bend 1");
		CHECK(fixture.Call("animation.addState", bend)["state"] == "Bend 2");
		Json slide = bend;
		slide["name"] = "Slide";
		CHECK(fixture.Call("animation.addState", slide)["state"] == "Slide");
		CHECK(Names(Values(fixture)["States"]) == std::vector<std::string>{ "Idle", "Bend", "Bend 1", "Bend 2", "Slide" });
		CHECK(Values(fixture)["DefaultState"] == "Idle");
		// Without it a taken name is refused, as before.
		Json taken = bend;
		taken.erase("unique");
		fixture.Fail("animation.addState", taken, ErrorCode::AlreadyExists);
		fixture.Call("editor.undo");
		CHECK(Names(Values(fixture)["States"]) == std::vector<std::string>{ "Idle", "Bend", "Bend 1", "Bend 2" });
	}

	TEST_CASE("Editor: asset.create makes animator controllers through animation.createController, as one undo entry")
	{
		Tests::EditorFixture fixture;
		AddCharacter(fixture);
		const size_t entries = fixture.GetEditor().GetUndo().GetPosition();
		// The extension is added; the result is asset.create's (an AssetInfo with no shader).
		const Json empty = fixture.Call("asset.create", Json{ { "type", "AnimatorController" }, { "path", "Assets/Animation/Empty" } });
		REQUIRE(empty.value("type", std::string()) == "AnimatorController");
		CHECK(empty["path"] == "Assets/Animation/Empty.controller");
		CHECK(empty["shader"].is_null());
		CHECK(fixture.Call("animation.getController", Json{ { "controller", "Assets/Animation/Empty.controller" } })["values"]["States"].empty());
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 1);

		// Values are animation.createController's sections, checked the same way.
		fixture.Call("asset.create", Json::parse(R"({"type":"AnimatorController","path":"Assets/Animation/Rig.controller","values":{
			"Parameters":[{"Name":"Speed","Type":"Float"}],"States":[{"Name":"Idle","Clip":"Assets/Models/skinned.gltf#Animation:Late"}]}})"));
		CHECK(Names(Values(fixture)["States"]) == std::vector<std::string>{ "Idle" });
		CHECK(Names(Values(fixture)["Parameters"]) == std::vector<std::string>{ "Speed" });
		fixture.Fail("asset.create", Json{ { "type", "AnimatorController" }, { "path", ControllerPath } }, ErrorCode::AlreadyExists);
		fixture.Fail("asset.create", Json::parse(R"({"type":"AnimatorController","path":"Assets/Animation/Broken","values":{"States":[{"Name":"A"}],"DefaultState":"B"}})"), ErrorCode::InvalidValue);
		fixture.Fail("asset.create", Json::parse(R"({"type":"AnimatorController","path":"Assets/Animation/Lost","values":{"States":[{"Name":"A","Clip":"Assets/Models/gone.gltf#Animation:Walk"}]}})"), ErrorCode::AssetNotFound);
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Animation" / "Broken.controller"));
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 2);

		// Each creation is one step.
		fixture.Call("editor.undo");
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Animation" / "Rig.controller"));
		CHECK(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Animation" / "Empty.controller"));
		fixture.Call("editor.undo");
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Animation" / "Empty.controller"));
	}

	TEST_CASE("Editor: animation.createController fromModel makes a state per clip and fails for a model it cannot load")
	{
		Tests::EditorFixture fixture;
		AddCharacter(fixture);
		// A state per clip, in the model's order; the first is the default without an Idle clip.
		Json values = fixture.Call("animation.createController", Json{ { "path", "Assets/Animation/Rig" }, { "fromModel", "Assets/Models/skinned.gltf" } })["values"];
		CHECK(Names(values["States"]) == std::vector<std::string>{ "Bend", "Cubic", "Late" });
		CHECK(values["DefaultState"] == "Bend");
		CHECK(values["States"][2]["Clip"]["path"] == "Assets/Models/skinned.gltf#Animation2");
		// One undo entry; redo writes the same controller again.
		fixture.Call("editor.undo");
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Animation" / "Rig.controller"));
		fixture.Call("editor.redo");
		CHECK(Values(fixture) == values);
		// Sections in values are added or replace the model's (replaced states start at their first).
		values = fixture.Call("animation.createController", Json::parse(R"({"path":"Assets/Animation/Speedy","fromModel":"Assets/Models/skinned.gltf","values":{"Parameters":[{"Name":"Speed","Type":"Float"}]}})"))["values"];
		CHECK(Names(values["States"]).size() == 3);
		CHECK(Names(values["Parameters"]) == std::vector<std::string>{ "Speed" });
		values = fixture.Call("animation.createController", Json::parse(R"({"path":"Assets/Animation/Own","fromModel":"Assets/Models/skinned.gltf","values":{"States":[{"Name":"Wave"},{"Name":"Rest"}]}})"))["values"];
		CHECK(Names(values["States"]) == std::vector<std::string>{ "Wave", "Rest" });
		CHECK(values["DefaultState"] == "Wave");
		// asset.create takes it too.
		fixture.Call("asset.create", Json{ { "type", "AnimatorController" }, { "path", "Assets/Animation/Created" }, { "fromModel", "Assets/Models/skinned.gltf" } });
		CHECK(Names(fixture.Call("animation.getController", Json{ { "controller", "Assets/Animation/Created.controller" } })["values"]["States"]).size() == 3);

		// Not a model, or no such asset.
		fixture.Fail("animation.createController", Json{ { "path", "Assets/Animation/Cube" }, { "fromModel", "Builtin/Cube" } }, ErrorCode::TypeMismatch);
		fixture.Fail("animation.createController", Json{ { "path", "Assets/Animation/None" }, { "fromModel", "Assets/Models/none.gltf" } }, ErrorCode::AssetNotFound);

		// A model with clips that cannot be loaded (its file is gone) fails, naming it, and writes nothing.
		const Result<std::string> text = FileSystem::ReadText(Tests::GetSyntheticGltf("skinned.gltf"));
		REQUIRE(text.IsOk());
		fixture.WriteAsset("Assets/Gone/Walker.gltf", *text);
		std::error_code error;
		REQUIRE(std::filesystem::remove(fixture.GetProjectDirectory() / "Assets" / "Gone" / "Walker.gltf", error));
		const size_t entries = fixture.GetEditor().GetUndo().GetPosition();
		const CommandError failed = fixture.Fail("animation.createController", Json{ { "path", "Assets/Animation/Walker" }, { "fromModel", "Assets/Gone/Walker.gltf" } }, ErrorCode::ImportFailed);
		CHECK(failed.Message.find("Assets/Gone/Walker.gltf") != std::string::npos);
		CHECK(failed.Message.find("3 animation clips") != std::string::npos);
		fixture.Fail("asset.create", Json{ { "type", "AnimatorController" }, { "path", "Assets/Animation/Walker" }, { "fromModel", "Assets/Gone/Walker.gltf" } }, ErrorCode::ImportFailed);
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Animation" / "Walker.controller"));
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries);
	}

	TEST_CASE("Editor: controller edits refuse flags that are not booleans and numbers beyond a float")
	{
		Tests::EditorFixture fixture;
		AddCharacter(fixture);
		CreateController(fixture);
		// Errors naming the value, not internal errors (non-booleans used to throw inside the command).
		fixture.Fail("animation.setController", Json::parse(R"({"controller":"Assets/Animation/Rig.controller","values":{"Transitions":[{"AnyState":"yes","To":"Idle","HasExitTime":true}]}})"), ErrorCode::InvalidValue);
		fixture.Fail("animation.setController", Json::parse(R"({"controller":"Assets/Animation/Rig.controller","values":{"Transitions":[{"From":"Idle","To":"Bend","HasExitTime":1}]}})"), ErrorCode::InvalidValue);
		// Numbers beyond the float range are clamped (never cast as they are), which Normalize reports.
		fixture.Fail("animation.setController", Json::parse(R"({"controller":"Assets/Animation/Rig.controller","values":{"States":[{"Name":"Idle","Speed":1e300}]}})"), ErrorCode::InvalidValue);
		fixture.Fail("animation.setController", Json::parse(R"({"controller":"Assets/Animation/Rig.controller","values":{"Transitions":[{"From":"Idle","To":"Bend","HasExitTime":true,"ExitTime":-1e300}]}})"), ErrorCode::InvalidValue);
		CHECK(Values(fixture)["Transitions"].size() == 1); // nothing was written
	}

	TEST_CASE("Editor: animation.play, setParameter and getState drive a playing Animator")
	{
		Tests::EditorFixture fixture;
		const std::string character = AddCharacter(fixture);
		CreateController(fixture);
		fixture.Call("animation.addParameter", Json{ { "controller", ControllerPath }, { "name", "Jump" }, { "type", "Trigger" } });
		fixture.Call("animation.addParameter", Json{ { "controller", ControllerPath }, { "name", "Lives" }, { "type", "Int" } });
		fixture.Call("component.set", Json{ { "entities", Json::array({ character }) }, { "component", "Animator" }, { "values", Json{ { "Controller", ControllerPath } } } });
		fixture.Fail("animation.getState", Json{ { "entity", character } }, ErrorCode::WrongPlayMode);
		fixture.Fail("animation.setParameter", Json{ { "entity", character }, { "name", "Speed" }, { "value", 1 } }, ErrorCode::WrongPlayMode);

		fixture.Call("play.start", Json{ { "paused", true } });
		// Before the first frame a call prepares the controller.
		CHECK(fixture.Call("animation.setParameter", Json{ { "entity", character }, { "name", "Lives" }, { "value", 2 } })["type"] == "Int");
		fixture.Call("play.step");
		Json state = fixture.Call("animation.getState", Json{ { "entity", character } });
		CHECK(state["state"] == "Idle");
		CHECK(state["inTransition"] == false);
		CHECK(state["parameters"] == Json{ { "Speed", 0.0 }, { "Jump", false }, { "Lives", 2 } });

		// Speed > 0.5 switches to Bend at once (duration 0).
		CHECK(fixture.Call("animation.setParameter", Json{ { "entity", character }, { "name", "Speed" }, { "value", 1 } })["type"] == "Float");
		fixture.Call("play.step", Json{ { "frames", 2 } });
		CHECK(fixture.Call("animation.getState", Json{ { "entity", character } })["state"] == "Bend");
		fixture.Fail("animation.setParameter", Json{ { "entity", character }, { "name", "Speed" }, { "value", true } }, ErrorCode::InvalidValue);
		fixture.Fail("animation.setParameter", Json{ { "entity", character }, { "name", "Lives" }, { "value", 1.5 } }, ErrorCode::InvalidValue);
		fixture.Fail("animation.setParameter", Json{ { "entity", character }, { "name", "Nope" }, { "value", 1 } }, ErrorCode::InvalidValue);
		fixture.Fail("animation.setParameter", Json{ { "entity", character }, { "name", "Speed" }, { "value", "fast" } }, ErrorCode::InvalidParams);
		CHECK(fixture.Call("animation.setParameter", Json{ { "entity", character }, { "name", "Jump" }, { "value", true } })["type"] == "Trigger");
		CHECK(fixture.Call("animation.getState", Json{ { "entity", character } })["parameters"]["Jump"] == true);
		fixture.Call("animation.setParameter", Json{ { "entity", character }, { "name", "Jump" }, { "value", false } });
		CHECK(fixture.Call("animation.getState", Json{ { "entity", character } })["parameters"]["Jump"] == false);

		// Play switches at once or crossfades.
		fixture.Call("animation.setParameter", Json{ { "entity", character }, { "name", "Speed" }, { "value", 0 } });
		Json played = fixture.Call("animation.play", Json{ { "entity", character }, { "state", "Idle" }, { "crossFade", 0.5 } });
		CHECK(played["inTransition"] == true);
		state = fixture.Call("animation.getState", Json{ { "entity", character } });
		CHECK(state["nextState"] == "Idle");
		played = fixture.Call("animation.play", Json{ { "entity", character }, { "state", "Bend" }, { "normalizedTime", 0.5 } });
		CHECK(played == Json{ { "state", "Bend" }, { "inTransition", false } });
		CHECK(fixture.Call("animation.getState", Json{ { "entity", character } })["normalizedTime"].get<double>() == doctest::Approx(0.5));
		fixture.Fail("animation.play", Json{ { "entity", character }, { "state", "Nowhere" } }, ErrorCode::InvalidValue);

		const std::string plain = fixture.CreateEntity(Json{ { "name", "Plain" } });
		fixture.Fail("animation.getState", Json{ { "entity", plain } }, ErrorCode::ComponentMissing);
		fixture.Fail("animation.createController", Json{ { "path", "Assets/Animation/Other" } }, ErrorCode::WrongPlayMode);
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor: animation.preview poses the bones in edit mode without changing the scene")
	{
		Tests::EditorFixture fixture;
		const std::string character = AddCharacter(fixture);
		CreateController(fixture);
		fixture.Call("component.set", Json{ { "entities", Json::array({ character }) }, { "component", "Animator" }, { "values", Json{ { "Controller", ControllerPath } } } });
		const std::string before = fixture.SerializeScene();

		EditorContext& editor = fixture.GetEditor();
		Scene& scene = editor.GetEditScene();
		const Entity tip = scene.FindEntityByName("Tip");
		REQUIRE(tip);
		auto tipWorld = [&]() {
			scene.UpdateWorldTransforms();
			editor.ApplyAnimationPreview(scene);
			return tip.GetComponent<WorldTransformComponent>().Matrix;
		};
		CHECK(glm::all(glm::epsilonEqual(glm::vec3(tipWorld()[1]), glm::vec3(0.0f, 1.0f, 0.0f), 1e-4f)));

		// Bend at its end: Root moved to (0, 0, 2), Tip turned 90 degrees about Z (its +Y points along -X)
		// and scaled by 2 (a STEP key at 0.5 s).
		Json preview = fixture.Call("animation.preview", Json{ { "entity", character }, { "state", "Bend" }, { "time", 1.0 } });
		CHECK(preview["active"] == true);
		CHECK(preview["length"].get<double>() == doctest::Approx(1.0));
		CHECK(preview["playing"] == false);
		glm::mat4 world = tipWorld();
		CHECK(glm::all(glm::epsilonEqual(glm::vec3(world[3]), glm::vec3(0.0f, 1.0f, 2.0f), 1e-4f)));
		CHECK(glm::all(glm::epsilonEqual(glm::vec3(world[1]), glm::vec3(-2.0f, 0.0f, 0.0f), 1e-4f)));
		CHECK(fixture.SerializeScene() == before);

		// Playing advances with the editor's frames; the time clamps at the end of a state that does not loop.
		preview = fixture.Call("animation.preview", Json{ { "entity", character }, { "time", 0.0 }, { "playing", true } });
		CHECK(preview["state"] == "Bend");
		editor.Update(Timestep(0.25f));
		REQUIRE(editor.GetAnimationPreview());
		CHECK(editor.GetAnimationPreview()->Time == doctest::Approx(0.25f));
		CHECK(glm::all(glm::epsilonEqual(glm::vec3(tipWorld()[3]), glm::vec3(0.0f, 1.0f, 0.5f), 1e-4f)));
		fixture.Fail("animation.preview", Json{ { "entity", character }, { "state", "Nowhere" } }, ErrorCode::InvalidValue);
		fixture.Fail("animation.preview", Json::object(), ErrorCode::InvalidValue);

		// Stop ends it: the next frame shows the stored pose.
		CHECK(fixture.Call("animation.preview", Json{ { "stop", true } })["active"] == false);
		CHECK_FALSE(editor.GetAnimationPreview());
		CHECK(glm::all(glm::epsilonEqual(glm::vec3(tipWorld()[1]), glm::vec3(0.0f, 1.0f, 0.0f), 1e-4f)));

		// Play mode and deleting the entity end a preview.
		fixture.Call("animation.preview", Json{ { "entity", character }, { "state", "Bend" }, { "time", 0.5 } });
		fixture.Call("play.start", Json{ { "paused", true } });
		CHECK_FALSE(editor.GetAnimationPreview());
		fixture.Fail("animation.preview", Json{ { "entity", character } }, ErrorCode::WrongPlayMode);
		fixture.Call("play.stop");
		fixture.Call("animation.preview", Json{ { "entity", character }, { "state", "Bend" }, { "time", 0.5 } });
		fixture.Call("entity.destroy", Json{ { "entities", Json::array({ character }) } });
		scene.UpdateWorldTransforms();
		editor.ApplyAnimationPreview(scene);
		CHECK_FALSE(editor.GetAnimationPreview());
		CHECK(fixture.SerializeScene() != before);
		fixture.Call("editor.undo");
		CHECK(fixture.SerializeScene() == before);
	}
}
