#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Commands/ControllerFromModel.h"
#include "Editor/NotificationCenter.h"
#include "Panels/InspectorPanel.h"
#include "Panels/Models/AnimatorModel.h"
#include "Panels/ProjectBrowserPanel.h"
#include "UI/EditorUI.h"

#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

// The Inspector's animation sections (Docs/Design/Animation.md §11) in the headless UI harness: the
// edit-mode preview, the controller asset editor, the live Animator in play mode and Create Controller
// (with its model, AnimatorModel).

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	constexpr std::string_view ControllerPath = "Assets/Animation/Rig.controller";

	InspectorPanel& PanelOf(EditorUiHarness& harness)
	{
		InspectorPanel* inspector = dynamic_cast<InspectorPanel*>(harness.GetUI().FindPanel("Inspector"));
		REQUIRE(inspector);
		return *inspector;
	}

	std::pair<ImVec2, ImVec2> Row(EditorUiHarness& harness, std::string_view path)
	{
		const std::optional<std::pair<ImVec2, ImVec2>> rect = PanelOf(harness).GetRowRect(path);
		INFO(path);
		REQUIRE(rect);
		return *rect;
	}

	Json Values(Tests::EditorFixture& fixture)
	{
		return fixture.Call("animation.getController", Json{ { "controller", ControllerPath } })["values"];
	}

	std::vector<std::string> StateNames(const Json& values)
	{
		std::vector<std::string> names;
		for (const Json& state : values["States"])
			names.push_back(state["Name"].get<std::string>());
		return names;
	}

	std::vector<std::string> StateNames(const AnimatorControllerData& data)
	{
		std::vector<std::string> names;
		for (const AnimatorState& state : data.States)
			names.push_back(state.Name);
		return names;
	}

	// A model with clips whose file is gone: registered (its clips listed), never loaded, and now unloadable.
	void AddUnloadableModel(Tests::EditorFixture& fixture, std::string_view path)
	{
		const Result<std::string> text = FileSystem::ReadText(Tests::GetSyntheticGltf("skinned.gltf"));
		REQUIRE(text.IsOk());
		fixture.WriteAsset(path, *text);
		const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindByExactPath(path);
		REQUIRE(record);
		REQUIRE(ControllerFromModel::GetClipCount(AssetManager::GetActive(), record->Handle) == 3);
		std::error_code error;
		REQUIRE(std::filesystem::remove(fixture.GetProjectDirectory() / path, error));
	}

	// The handles of a model file's clips, sorted.
	std::vector<std::string> ModelClips(Tests::EditorFixture& fixture, const std::string& model)
	{
		std::vector<std::string> clips;
		const Json info = fixture.Call("asset.info", Json{ { "asset", model } });
		for (const Json& sub : info["subAssets"])
		{
			if (sub["type"] == "AnimationClip")
				clips.push_back(sub["handle"].get<std::string>());
		}
		std::sort(clips.begin(), clips.end());
		return clips;
	}

	// The handles of a controller's state clips, sorted.
	std::vector<std::string> StateClips(const Json& values)
	{
		std::vector<std::string> clips;
		for (const Json& state : values["States"])
			clips.push_back(state["Clip"].is_object() ? state["Clip"]["handle"].get<std::string>() : std::string());
		std::sort(clips.begin(), clips.end());
		return clips;
	}

	// The controller an entity's Animator plays ("" without one).
	std::string ControllerOf(Tests::EditorFixture& fixture, const std::string& entity)
	{
		const Json controller = fixture.Component(entity, "Animator")["Controller"];
		return controller.is_string() ? controller.get<std::string>() : std::string();
	}

	// Selects `entity`, clicks the Animator card's Create Controller and returns the assigned controller.
	std::string CreateControllerFromInspector(Tests::EditorFixture& fixture, EditorUiHarness& harness, const std::string& entity)
	{
		fixture.Call("editor.select", Json{ { "entities", Json::array({ entity }) } });
		harness.Frame(30); // no double-click with an earlier press
		harness.Click(Center(Row(harness, "Animator/CreateController")));
		harness.Frame(2);
		return ControllerOf(fixture, entity);
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor UI harness: the Animator inspector previews states and edits controllers through commands")
	{
		Tests::EditorFixture fixture;
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("skinned.gltf").generic_string() }, { "folder", "Assets/Models" } });
		const std::string character = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" } })["id"].get<std::string>();
		fixture.Call("animation.createController", Json::parse(R"({"path":"Assets/Animation/Rig","values":{
			"Parameters":[{"Name":"Speed","Type":"Float"},{"Name":"Jump","Type":"Trigger"}],
			"States":[{"Name":"Idle","Clip":"Assets/Models/skinned.gltf#Animation:Late"},{"Name":"Bend","Clip":"Assets/Models/skinned.gltf#Animation:Bend","Loop":false}],
			"Transitions":[{"From":"Idle","To":"Bend","Conditions":[{"Parameter":"Speed","Mode":"Greater","Threshold":0.5}]}]}})"));
		fixture.Call("component.set", Json{ { "entities", Json::array({ character }) }, { "component", "Animator" }, { "values", Json{ { "Controller", ControllerPath } } } });
		const Json initial = Values(fixture);

		EditorUiHarness harness(fixture);
		fixture.Call("editor.select", Json{ { "entities", Json::array({ character }) } });
		harness.Frame(3);
		const std::string scene = fixture.SerializeScene();

		// Play previews the default state; the same button pauses it, Stop ends it. The scene stays as it was.
		harness.Click(Center(Row(harness, "Animator/PreviewPlay")));
		harness.Frame(2);
		REQUIRE(fixture.GetEditor().GetAnimationPreview());
		CHECK(fixture.GetEditor().GetAnimationPreview()->Playing);
		CHECK(fixture.GetEditor().GetAnimationPreview()->State == "Idle");
		harness.Click(Center(Row(harness, "Animator/PreviewPlay")));
		harness.Frame(2);
		REQUIRE(fixture.GetEditor().GetAnimationPreview());
		CHECK_FALSE(fixture.GetEditor().GetAnimationPreview()->Playing);
		Row(harness, "Animator/PreviewTime");
		harness.SweepMouse();
		harness.Click(Center(Row(harness, "Animator/PreviewStop")));
		harness.Frame(2);
		CHECK_FALSE(fixture.GetEditor().GetAnimationPreview());
		CHECK(fixture.SerializeScene() == scene);

		// The controller asset: a state typed and added, a loop toggled, a transition removed; each is one
		// undo entry.
		fixture.Call("editor.select", Json{ { "assets", Json::array({ ControllerPath }) } });
		harness.Frame(2);
		harness.Click(Center(Row(harness, "Controller/NewState")));
		harness.TypeText("Wave");
		harness.Frame(2);
		harness.Click(Center(Row(harness, "Controller/AddState")));
		harness.Frame(2);
		CHECK(StateNames(Values(fixture)) == std::vector<std::string>{ "Idle", "Bend", "Wave" });
		harness.Click(Center(Row(harness, "Controller/States/Bend/Loop")));
		harness.Frame(2);
		CHECK(Values(fixture)["States"][1]["Loop"] == true);
		harness.Click(Center(Row(harness, "Controller/Transitions/0/Remove")));
		harness.Frame(2);
		CHECK(Values(fixture)["Transitions"].empty());
		harness.SweepMouse();
		fixture.Call("editor.undo", Json{ { "steps", 3 } });
		harness.Frame(2);
		CHECK(Values(fixture) == initial);

		// A drag writes the file once, when it ends (one undo entry): the asset version moves by one.
		const AssetRecord* controllerRecord = AssetManager::GetActive().GetRegistry().FindByExactPath(std::string(ControllerPath));
		REQUIRE(controllerRecord);
		const AssetHandle controller = controllerRecord->Handle;
		const uint64_t version = AssetManager::GetActive().GetAssetVersion(controller);
		const std::pair<ImVec2, ImVec2> speed = Row(harness, "Controller/States/Idle/Speed");
		harness.Drag(Center(speed), ImVec2(Center(speed).x + 60.0f, Center(speed).y));
		harness.Frame(2);
		CHECK(AssetManager::GetActive().GetAssetVersion(controller) == version + 1);
		const double dragged = Values(fixture)["States"][0]["Speed"].get<double>();
		CHECK(dragged > 1.2);
		fixture.Call("editor.undo");
		harness.Frame(2);
		CHECK(Values(fixture) == initial);

		// A click without moving types a number (Unity): Enter writes the file once, so does Tab.
		harness.Frame(30); // no double-click with the drag's press
		uint64_t typed = AssetManager::GetActive().GetAssetVersion(controller);
		harness.Click(Center(Row(harness, "Controller/States/Idle/Speed")));
		harness.TypeText("2.5");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(Values(fixture)["States"][0]["Speed"].get<double>() == doctest::Approx(2.5));
		CHECK(AssetManager::GetActive().GetAssetVersion(controller) == typed + 1);
		harness.Frame(30);
		typed = AssetManager::GetActive().GetAssetVersion(controller);
		harness.Click(Center(Row(harness, "Controller/States/Idle/Speed")));
		harness.TypeText("0.5");
		harness.PressKey(ImGuiKey_Tab);
		harness.Frame(2);
		CHECK(Values(fixture)["States"][0]["Speed"].get<double>() == doctest::Approx(0.5));
		CHECK(AssetManager::GetActive().GetAssetVersion(controller) == typed + 1);
		fixture.Call("editor.undo", Json{ { "steps", 2 } });
		harness.Frame(2);
		CHECK(Values(fixture) == initial);
		Row(harness, "Controller/Transitions/0/Remove"); // drawn again from the restored file

		// Play mode: the live state machine; a trigger's button sets it.
		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Call("play.step");
		fixture.Call("editor.select", Json{ { "entities", Json::array({ character }) } });
		harness.Frame(2);
		harness.Click(Center(Row(harness, "Animator/Parameters/Jump")));
		harness.Frame(2);
		CHECK(fixture.Call("animation.getState", Json{ { "entity", character } })["parameters"]["Jump"] == true);
		Row(harness, "Animator/Parameters/Speed");
		harness.SweepMouse();
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor UI harness: a double click on a state's or a parameter's name renames it, with Enter or by leaving the field")
	{
		Tests::EditorFixture fixture;
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("skinned.gltf").generic_string() }, { "folder", "Assets/Models" } });
		fixture.Call("animation.createController", Json::parse(R"({"path":"Assets/Animation/Rig","values":{
			"Parameters":[{"Name":"Speed","Type":"Float"},{"Name":"Jump","Type":"Trigger"}],
			"States":[{"Name":"Idle","Clip":"Assets/Models/skinned.gltf#Animation:Late"},{"Name":"Bend","Clip":"Assets/Models/skinned.gltf#Animation:Bend","Loop":false}],
			"Transitions":[{"From":"Idle","To":"Bend","Conditions":[{"Parameter":"Speed","Mode":"Greater","Threshold":0.5}]}]}})"));
		const Json initial = Values(fixture);
		EditorUiHarness harness(fixture);
		fixture.Call("editor.select", Json{ { "assets", Json::array({ ControllerPath }) } });
		harness.Frame(3);
		auto undoPosition = [&fixture]() { return fixture.GetEditor().GetUndo().GetPosition(); };
		auto parameterNames = [&fixture]() {
			const Json values = Values(fixture);
			std::vector<std::string> names;
			for (const Json& parameter : values["Parameters"])
				names.push_back(parameter["Name"].get<std::string>());
			return names;
		};
		const size_t entries = undoPosition();

		// One click does nothing; the second one of a double click opens the field with the name selected, so
		// typing replaces it. Enter renames: the transition to the state follows, in one undo entry. (The name
		// was plain text: there was no way to rename a state at all.)
		harness.Click(Center(Row(harness, "Controller/States/Bend/Name")));
		CHECK_FALSE(ImGui::GetIO().WantTextInput);
		harness.Frame(30);
		harness.DoubleClick(Center(Row(harness, "Controller/States/Bend/Name")));
		harness.Frame(2);
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("Run");
		CHECK(StateNames(Values(fixture)) == std::vector<std::string>{ "Idle", "Bend" }); // not before it is confirmed
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK_FALSE(ImGui::GetIO().WantTextInput);
		CHECK(StateNames(Values(fixture)) == std::vector<std::string>{ "Idle", "Run" });
		CHECK(Values(fixture)["Transitions"][0]["To"] == "Run");
		CHECK(Values(fixture)["States"][1]["Loop"] == false);
		CHECK(undoPosition() == entries + 1);
		Row(harness, "Controller/States/Run/Loop"); // the row is the renamed state's now

		// Leaving the field renames too: a click on another row's checkbox (which also acts). The spaces typed
		// around the name are not part of it.
		harness.Frame(30);
		harness.DoubleClick(Center(Row(harness, "Controller/States/Idle/Name")));
		harness.Frame(2);
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("  Stand ");
		harness.Click(Center(Row(harness, "Controller/States/Run/Loop")));
		harness.Frame(2);
		CHECK(StateNames(Values(fixture)) == std::vector<std::string>{ "Stand", "Run" });
		CHECK(Values(fixture)["DefaultState"] == "Stand");
		CHECK(Values(fixture)["Transitions"][0]["From"] == "Stand");
		CHECK(Values(fixture)["States"][1]["Loop"] == true);
		CHECK(undoPosition() == entries + 3);

		// Escape keeps the name; so do an unchanged and an empty text, without an undo entry.
		harness.Frame(30);
		harness.DoubleClick(Center(Row(harness, "Controller/States/Run/Name")));
		harness.Frame(2);
		harness.TypeText("Sprint");
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(2);
		CHECK_FALSE(ImGui::GetIO().WantTextInput);
		harness.Frame(30);
		harness.DoubleClick(Center(Row(harness, "Controller/States/Run/Name")));
		harness.Frame(2);
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(30);
		harness.DoubleClick(Center(Row(harness, "Controller/States/Run/Name")));
		harness.Frame(2);
		harness.TypeText(" ");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(StateNames(Values(fixture)) == std::vector<std::string>{ "Stand", "Run" });
		CHECK(undoPosition() == entries + 3);
		CHECK(fixture.GetEditor().GetNotifications().GetActive().empty());

		// A name another state has is refused with a notice, and nothing changes.
		harness.Frame(30);
		harness.DoubleClick(Center(Row(harness, "Controller/States/Run/Name")));
		harness.Frame(2);
		harness.TypeText("Stand");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(StateNames(Values(fixture)) == std::vector<std::string>{ "Stand", "Run" });
		CHECK(undoPosition() == entries + 3);
		REQUIRE(fixture.GetEditor().GetNotifications().GetActive().size() == 1);
		CHECK(fixture.GetEditor().GetNotifications().GetActive().front().Specification.Message.find("already has a state 'Stand'") != std::string::npos);

		// Parameters are renamed the same way: the condition that tests it follows.
		harness.Frame(30);
		harness.DoubleClick(Center(Row(harness, "Controller/Parameters/Speed/Name")));
		harness.Frame(2);
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("Move");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(parameterNames() == std::vector<std::string>{ "Move", "Jump" });
		CHECK(Values(fixture)["Transitions"][0]["Conditions"][0]["Parameter"] == "Move");
		CHECK(undoPosition() == entries + 4);

		// Another asset selected by a command while a name is typed: the Inspector stays on the controller
		// until the typing ends (as for every text field), then Enter renames and it shows the other asset.
		fixture.Call("material.create", Json{ { "path", "Assets/Other.mat" } });
		harness.Frame(30);
		harness.DoubleClick(Center(Row(harness, "Controller/Parameters/Jump/Name")));
		harness.Frame(2);
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("Leap");
		fixture.Call("editor.select", Json{ { "assets", Json::array({ "Assets/Other.mat" }) } });
		harness.Frame(3);
		CHECK(ImGui::GetIO().WantTextInput);
		CHECK(parameterNames() == std::vector<std::string>{ "Move", "Jump" });
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(3);
		CHECK(parameterNames() == std::vector<std::string>{ "Move", "Leap" });
		CHECK_FALSE(PanelOf(harness).GetRowRect("Controller/Parameters/Leap/Name").has_value());

		// The Inspector closed while a name is typed: what was typed is the new name.
		fixture.Call("editor.select", Json{ { "assets", Json::array({ ControllerPath }) } });
		harness.Frame(30);
		harness.DoubleClick(Center(Row(harness, "Controller/States/Run/Name")));
		harness.Frame(2);
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("Dash");
		PanelOf(harness).SetOpen(false);
		harness.Frame(3);
		CHECK(StateNames(Values(fixture)) == std::vector<std::string>{ "Stand", "Dash" });
		PanelOf(harness).SetOpen(true);
		harness.Frame(3);

		// A state removed by a command while its name is typed: the field goes with it and nothing is renamed
		// (no notice about a state that is not there).
		const size_t notices = fixture.GetEditor().GetNotifications().GetActive().size();
		harness.Frame(30);
		harness.DoubleClick(Center(Row(harness, "Controller/States/Dash/Name")));
		harness.Frame(2);
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("Gone");
		fixture.Call("animation.removeState", Json{ { "controller", ControllerPath }, { "name", "Dash" } });
		harness.Frame(3);
		CHECK_FALSE(ImGui::GetIO().WantTextInput);
		CHECK(StateNames(Values(fixture)) == std::vector<std::string>{ "Stand" });
		CHECK(fixture.GetEditor().GetNotifications().GetActive().size() == notices);

		// Every rename is its own undo entry; the rows show the restored names.
		const size_t position = undoPosition();
		fixture.Call("editor.undo", Json{ { "steps", static_cast<int>(position - entries) } });
		harness.Frame(3);
		CHECK(Values(fixture) == initial);
		Row(harness, "Controller/States/Bend/Name");
		Row(harness, "Controller/Parameters/Speed/Name");
		harness.SweepMouse();

		// In play mode controllers are not edited: a double click opens no field.
		fixture.Call("play.start", Json{ { "paused", true } });
		harness.Frame(30);
		harness.DoubleClick(Center(Row(harness, "Controller/States/Bend/Name")));
		harness.Frame(2);
		CHECK_FALSE(ImGui::GetIO().WantTextInput);
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor UI harness: the Animator's Create Controller fills a controller with its model's clips and assigns it in one undo entry")
	{
		Tests::EditorFixture fixture;
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("skinned.gltf").generic_string() }, { "folder", "Assets/Models" } });
		// The same rig with a clip named Idle (the state an Animator should start in).
		Result<std::string> gltf = FileSystem::ReadText(Tests::GetSyntheticGltf("skinned.gltf"));
		REQUIRE(gltf.IsOk());
		std::string walker = *gltf;
		const size_t late = walker.find("\"Late\"");
		REQUIRE(late != std::string::npos);
		walker.replace(late, 6, "\"Idle\"");
		fixture.WriteAsset("Assets/Characters/Walker.gltf", walker);
		// Instantiated animated models get an Animator without a controller.
		const std::string character = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" } })["id"].get<std::string>();
		const std::string hero = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Characters/Walker.gltf" }, { "name", "Hero" } })["id"].get<std::string>();
		REQUIRE(ControllerOf(fixture, character).empty());
		EditorUiHarness harness(fixture);
		harness.Frame(3);

		// One click: <model>.controller next to the model, a state per clip (the first is the default without an
		// Idle clip), assigned to the Animator; one undo entry.
		size_t entries = fixture.GetEditor().GetUndo().GetPosition();
		CHECK(CreateControllerFromInspector(fixture, harness, character) == "Assets/Models/skinned.controller");
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 1);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().back().Name == "Create Animator Controller");
		Json values = fixture.Call("animation.getController", Json{ { "controller", "Assets/Models/skinned.controller" } })["values"];
		CHECK(StateNames(values) == std::vector<std::string>{ "Bend", "Cubic", "Late" });
		CHECK(StateClips(values) == ModelClips(fixture, "Assets/Models/skinned.gltf"));
		CHECK(values["DefaultState"] == "Bend");
		// The card shows the controller's preview now, so the states play at once.
		harness.Frame(2);
		Row(harness, "Animator/PreviewPlay");
		CHECK_FALSE(PanelOf(harness).GetRowRect("Animator/CreateController"));

		// Undo takes both back: the Animator has no controller and the file is gone. Redo restores both.
		fixture.Call("editor.undo");
		harness.Frame(2);
		CHECK(ControllerOf(fixture, character).empty());
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Models" / "skinned.controller"));
		Row(harness, "Animator/CreateController");
		fixture.Call("editor.redo");
		CHECK(ControllerOf(fixture, character) == "Assets/Models/skinned.controller");
		CHECK(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Models" / "skinned.controller"));

		// A clip named Idle is the default state; the name is the model's, next to it.
		entries = fixture.GetEditor().GetUndo().GetPosition();
		CHECK(CreateControllerFromInspector(fixture, harness, hero) == "Assets/Characters/Walker.controller");
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 1);
		values = fixture.Call("animation.getController", Json{ { "controller", "Assets/Characters/Walker.controller" } })["values"];
		CHECK(StateNames(values) == std::vector<std::string>{ "Bend", "Cubic", "Idle" });
		CHECK(values["DefaultState"] == "Idle");

		// A second instance of the same model gets a controller of its own under a free name.
		const std::string twin = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Twin" } })["id"].get<std::string>();
		CHECK(CreateControllerFromInspector(fixture, harness, twin) == "Assets/Models/skinned 1.controller");
		harness.SweepMouse();
	}

	TEST_CASE("Editor: the Animator model finds where an instance came from and starts its controller in Idle")
	{
		// The default state: a clip named Idle in any case, else one whose name holds it, else the first.
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{}).empty());
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{ "Walk", "Run" }) == "Walk");
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{ "Walk", "Idle_Long", "IDLE" }) == "IDLE");
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{ "Walk", "Sword_Idle", "Run" }) == "Sword_Idle");

		Tests::EditorFixture fixture;
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("skinned.gltf").generic_string() }, { "folder", "Assets/Models" } });
		const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindByExactPath("Assets/Models/skinned.gltf");
		REQUIRE(record);
		const AssetHandle model = record->Handle;
		Scene& scene = fixture.GetEditor().GetEditScene();
		auto entityOf = [&scene](const std::string& id) { return scene.GetEntityByUUID(UUID(std::stoull(id))); };
		const std::string character = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" } })["id"].get<std::string>();
		CHECK(AnimatorModel::FindSourceModel(AssetManager::GetActive(), entityOf(character)) == model);

		// A model instance under another Animator (a prop on a bone) belongs to that one: not this entity's source.
		const std::string robot = fixture.CreateEntity(Json{ { "name", "Robot" }, { "components", Json{ { "Animator", Json::object() } } } });
		fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "parent", robot } });
		CHECK(static_cast<uint64_t>(AnimatorModel::FindSourceModel(AssetManager::GetActive(), entityOf(robot))) == 0);
		// A mesh of the model on the entity itself (or below it, without an Animator in between) is.
		fixture.Call("component.add", Json{ { "entities", Json::array({ robot }) }, { "component", "MeshRenderer" }, { "values", Json{ { "Mesh", "Assets/Models/skinned.gltf#Mesh:Bar" } } } });
		CHECK(AnimatorModel::FindSourceModel(AssetManager::GetActive(), entityOf(robot)) == model);

		// The controller's states: one per clip, in the model's order.
		const Expected<AnimatorControllerData> made = ControllerFromModel::Make(AssetManager::GetActive(), model);
		REQUIRE(made.IsOk());
		CHECK(StateNames(*made) == std::vector<std::string>{ "Bend", "Cubic", "Late" });
		CHECK(made->DefaultState == "Bend");
		CHECK(ControllerFromModel::GetClipCount(AssetManager::GetActive(), model) == 3);
		CHECK(ControllerFromModel::Make(AssetManager::GetActive(), AssetHandle(0)).IsError());
		CHECK(ControllerFromModel::Make(AssetManager::GetActive(), BuiltinAssets::Cube).IsError());
		// Another kind of asset, or a sub-asset, is not a model: another kind used to be loaded as one, which
		// logged an error.
		fixture.Call("animation.createController", Json{ { "path", "Assets/Other.controller" } });
		const AssetRecord* other = AssetManager::GetActive().GetRegistry().FindByExactPath("Assets/Other.controller");
		REQUIRE(other);
		const SubAssetEntry* bar = record->FindSubAsset(std::string_view("Mesh0"));
		REQUIRE(bar);
		{
			Tests::LogCapture log;
			CHECK(ControllerFromModel::Make(AssetManager::GetActive(), other->Handle).IsError());
			CHECK(ControllerFromModel::Make(AssetManager::GetActive(), bar->Handle).IsError());
			INFO(log.Describe(LogLevel::Error));
			CHECK(log.Count(LogLevel::Error) == 0);
		}

		// Twelve clips: the model's order, not the sub-assets' (sorted by key, Animation10 before Animation2) or
		// the names'. The last is the Idle clip.
		const Result<std::string> text = FileSystem::ReadText(Tests::GetSyntheticGltf("skinned.gltf"));
		REQUIRE(text.IsOk());
		Json gltf = Json::parse(*text);
		const Json bend = gltf["animations"][0];
		std::vector<std::string> expected = { "Bend", "Cubic", "Late" };
		for (int i = 3; i < 12; i++)
		{
			const std::string name = i == 11 ? std::string("Idle") : fmt::format("Move {}", 12 - i);
			Json copy = bend;
			copy["name"] = name;
			gltf["animations"].push_back(std::move(copy));
			expected.push_back(name);
		}
		fixture.WriteAsset("Assets/Models/Dancer.gltf", JsonUtils::Dump(gltf));
		const AssetRecord* dancer = AssetManager::GetActive().GetRegistry().FindByExactPath("Assets/Models/Dancer.gltf");
		REQUIRE(dancer);
		const Expected<AnimatorControllerData> dances = ControllerFromModel::Make(AssetManager::GetActive(), dancer->Handle);
		REQUIRE(dances.IsOk());
		CHECK(StateNames(*dances) == expected);
		CHECK(dances->DefaultState == "Idle");

		// Where the controller goes: next to the model; without one, in the fallback folder when it exists
		// under Assets, else in Assets. A static model's mesh names the model, which has no clips.
		fixture.Call("asset.create", Json{ { "type", "Folder" }, { "path", "Assets/Animation" } });
		const std::string plain = fixture.CreateEntity(Json{ { "name", "Plain" }, { "components", Json{ { "Animator", Json::object() } } } });
		auto target = [&](const std::string& entity, std::string_view folder) { return AnimatorModel::GetControllerTarget(AssetManager::GetActive(), fixture.GetProjectDirectory(), entityOf(entity), folder); };
		CHECK(target(character, "Assets/Animation").Path == "Assets/Models/skinned.controller");
		CHECK(target(character, "Assets/Animation").ClipCount == 3);
		CHECK(target(plain, "Assets/Animation").Path == "Assets/Animation/Plain.controller");
		CHECK(static_cast<uint64_t>(target(plain, "Assets/Animation").Model) == 0);
		CHECK(target(plain, "Assets/Gone").Path == "Assets/Plain.controller");
		CHECK(target(plain, "Assets/../Outside").Path == "Assets/Plain.controller");
		CHECK(target(plain, "").Path == "Assets/Plain.controller");
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("hierarchy.gltf").generic_string() }, { "folder", "Assets/Props" } });
		fixture.Call("component.add", Json{ { "entities", Json::array({ plain }) }, { "component", "MeshRenderer" }, { "values", Json{ { "Mesh", "Assets/Props/hierarchy.gltf#Mesh:Quad" } } } });
		const AnimatorControllerTarget prop = target(plain, "Assets/Animation");
		CHECK(prop.Path == "Assets/Props/hierarchy.controller");
		CHECK(prop.ClipCount == 0);
		const Expected<AnimatorControllerData> none = ControllerFromModel::Make(AssetManager::GetActive(), prop.Model);
		REQUIRE(none.IsOk());
		CHECK(none->States.empty());

		// A model with clips that cannot be loaded is an error, never an empty controller.
		AddUnloadableModel(fixture, "Assets/Gone/Walker.gltf");
		const AssetRecord* gone = AssetManager::GetActive().GetRegistry().FindByExactPath("Assets/Gone/Walker.gltf");
		REQUIRE(gone);
		const Expected<AnimatorControllerData> unloadable = ControllerFromModel::Make(AssetManager::GetActive(), gone->Handle);
		REQUIRE(unloadable.IsError());
		CHECK(unloadable.GetError().Code == ErrorCode::ImportFailed);
		CHECK(unloadable.GetError().Message.find("has 3 animation clips but could not be loaded") != std::string::npos);
		CHECK(ControllerFromModel::Make(AssetManager::GetActive(), BuiltinAssets::Cube).GetError().Code == ErrorCode::TypeMismatch);

		// A model whose file no longer has the clips its asset database entry lists (changed without a
		// reimport) loads none of them: an error too, not an empty controller.
		const Result<std::string> text2 = FileSystem::ReadText(Tests::GetSyntheticGltf("skinned.gltf"));
		REQUIRE(text2.IsOk());
		fixture.WriteAsset("Assets/Stale/Walker.gltf", *text2);
		const Result<std::string> still = FileSystem::ReadText(Tests::GetSyntheticGltf("hierarchy.gltf"));
		REQUIRE(still.IsOk());
		REQUIRE(FileSystem::WriteText(fixture.GetProjectDirectory() / "Assets" / "Stale" / "Walker.gltf", *still).IsOk());
		const AssetRecord* stale = AssetManager::GetActive().GetRegistry().FindByExactPath("Assets/Stale/Walker.gltf");
		REQUIRE(stale);
		REQUIRE(ControllerFromModel::GetClipCount(AssetManager::GetActive(), stale->Handle) == 3);
		const Expected<AnimatorControllerData> loadedNone = ControllerFromModel::Make(AssetManager::GetActive(), stale->Handle);
		REQUIRE(loadedNone.IsError());
		CHECK(loadedNone.GetError().Code == ErrorCode::ImportFailed);
		CHECK(loadedNone.GetError().Message.find("lists 3 animation clips in the asset database but loaded none") != std::string::npos);
	}

	TEST_CASE("Editor: the Animator model prefers the skinned model to a nearer prop, takes idle only as a word and describes the controller it makes")
	{
		// "idle" inside another word is not an idle clip.
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{ "Walk", "Sidle_Left", "Bridle", "Idler" }) == "Walk");
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{ "Walk", "SwordIdle" }) == "SwordIdle");
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{ "Run", "IDLE_02" }) == "IDLE_02");
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{ "Run", "IdleLong" }) == "IdleLong");
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{ "Run", "NPCIdle" }) == "NPCIdle");
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{ "Run", "FPSIdle" }) == "FPSIdle");
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{ "Run", "IDLEWalk" }) == "IDLEWalk");
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{ "Run", "walk_idle" }) == "walk_idle");
		CHECK(ControllerFromModel::ChooseDefaultState(std::vector<std::string>{ "Run", "SIDLE", "IDLES", "Idler" }) == "Run");

		// Robot (Animator) > Hat (a static model's mesh) and Robot > Body > the skinned model (no Animator of its
		// own): the skinned model is the source, though the hat is nearer.
		Tests::EditorFixture fixture;
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("skinned.gltf").generic_string() }, { "folder", "Assets/Models" } });
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("hierarchy.gltf").generic_string() }, { "folder", "Assets/Props" } });
		const AssetRecord* skinned = AssetManager::GetActive().GetRegistry().FindByExactPath("Assets/Models/skinned.gltf");
		REQUIRE(skinned);
		const AssetHandle model = skinned->Handle;
		Scene& scene = fixture.GetEditor().GetEditScene();
		auto entityOf = [&scene](const std::string& id) { return scene.GetEntityByUUID(UUID(std::stoull(id))); };
		const std::string robot = fixture.CreateEntity(Json{ { "name", "Robot" }, { "components", Json{ { "Animator", Json::object() } } } });
		fixture.CreateEntity(Json{ { "name", "Hat" }, { "parent", robot }, { "components", Json{ { "MeshRenderer", Json{ { "Mesh", "Assets/Props/hierarchy.gltf#Mesh:Quad" } } } } } });
		const std::string body = fixture.CreateEntity(Json{ { "name", "Body" }, { "parent", robot } });
		const std::string rig = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "parent", body } })["id"].get<std::string>();
		fixture.Call("component.remove", Json{ { "entities", Json::array({ rig }) }, { "component", "Animator" } });
		CHECK(AnimatorModel::FindSourceModel(AssetManager::GetActive(), entityOf(robot)) == model);
		const AnimatorControllerTarget target = AnimatorModel::GetControllerTarget(AssetManager::GetActive(), fixture.GetProjectDirectory(), entityOf(robot), "Assets");
		CHECK(target.Path == "Assets/Models/skinned.controller");

		// Each rule on its own. A skinned renderer wins over a nearer mesh of a model that has clips too...
		const Result<std::string> text = FileSystem::ReadText(Tests::GetSyntheticGltf("skinned.gltf"));
		REQUIRE(text.IsOk());
		fixture.WriteAsset("Assets/Characters/Walker.gltf", *text);
		const std::string mech = fixture.CreateEntity(Json{ { "name", "Mech" }, { "components", Json{ { "Animator", Json::object() } } } });
		fixture.CreateEntity(Json{ { "name", "Shield" }, { "parent", mech }, { "components", Json{ { "MeshRenderer", Json{ { "Mesh", "Assets/Characters/Walker.gltf#Mesh:Bar" } } } } } });
		const std::string frame = fixture.CreateEntity(Json{ { "name", "Frame" }, { "parent", mech } });
		const std::string legs = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "parent", frame } })["id"].get<std::string>();
		fixture.Call("component.remove", Json{ { "entities", Json::array({ legs }) }, { "component", "Animator" } });
		CHECK(AnimatorModel::FindSourceModel(AssetManager::GetActive(), entityOf(mech)) == model);
		// ...and without skinned renderers a model with clips wins over a nearer one without.
		const std::string statue = fixture.CreateEntity(Json{ { "name", "Statue" }, { "components", Json{ { "Animator", Json::object() } } } });
		fixture.CreateEntity(Json{ { "name", "Base" }, { "parent", statue }, { "components", Json{ { "MeshRenderer", Json{ { "Mesh", "Assets/Props/hierarchy.gltf#Mesh:Quad" } } } } } });
		const std::string pose = fixture.CreateEntity(Json{ { "name", "Pose" }, { "parent", statue } });
		fixture.CreateEntity(Json{ { "name", "Figure" }, { "parent", pose }, { "components", Json{ { "MeshRenderer", Json{ { "Mesh", "Assets/Models/skinned.gltf#Mesh:Bar" } } } } } });
		CHECK(AnimatorModel::FindSourceModel(AssetManager::GetActive(), entityOf(statue)) == model);

		// Create Controller's tooltip.
		AnimatorControllerTarget described;
		described.Path = "Assets/Hero.controller";
		CHECK(AnimatorModel::DescribeTarget(described) == "Creates an empty Assets/Hero.controller and assigns it (the entity comes from no model).");
		described.Model = model;
		described.ModelName = "Hero.glb";
		CHECK(AnimatorModel::DescribeTarget(described) == "Creates an empty Assets/Hero.controller and assigns it (Hero.glb has no animation clips).");
		described.ClipCount = 1;
		CHECK(AnimatorModel::DescribeTarget(described) == "Creates Assets/Hero.controller with a state for the clip of Hero.glb, and assigns it.");
		described.ClipCount = 3;
		CHECK(AnimatorModel::DescribeTarget(described) == "Creates Assets/Hero.controller with a state for each of the 3 clips of Hero.glb, and assigns it.");
		CHECK(target.ModelName == "skinned.gltf");
	}

	TEST_CASE("Editor UI harness: Create Controller's tooltip follows the folder, the entity's subtree and new files while it is shown")
	{
		Tests::EditorFixture fixture;
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("skinned.gltf").generic_string() }, { "folder", "Assets/Models" } });
		fixture.Call("asset.create", Json{ { "type", "Folder" }, { "path", "Assets/Animation" } });
		const std::string robot = fixture.CreateEntity(Json{ { "name", "Robot" }, { "components", Json{ { "Animator", Json::object() } } } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ robot }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		harness.GetUI().GetState().BrowserFolder = "Assets/Animation";
		harness.Frame(2);
		// The mouse rests on the button until the tooltip shows (it waits for a still mouse).
		harness.MoveMouse(Center(Row(harness, "Animator/CreateController")));
		harness.Frame(30);
		auto shown = [&harness]() { return PanelOf(harness).GetShownCreateControllerTooltip().value_or(std::string("(none)")); };
		CHECK(shown() == "Creates an empty Assets/Animation/Robot.controller and assigns it (the entity comes from no model).");

		// The browser shows another folder.
		harness.GetUI().GetState().BrowserFolder = "Assets";
		harness.Frame(2);
		CHECK(shown() == "Creates an empty Assets/Robot.controller and assigns it (the entity comes from no model).");
		// A mesh of the model below the entity (an undoable edit).
		fixture.CreateEntity(Json{ { "name", "Body" }, { "parent", robot }, { "components", Json{ { "MeshRenderer", Json{ { "Mesh", "Assets/Models/skinned.gltf#Mesh:Bar" } } } } } });
		harness.Frame(2);
		CHECK(shown() == "Creates Assets/Models/skinned.controller with a state for each of the 3 clips of skinned.gltf, and assigns it.");
		// A file takes the name without an undoable command (an import of another project's file).
		const std::filesystem::path elsewhere = fixture.GetTemporaryDirectory().GetPath() / "skinned.controller";
		REQUIRE(FileSystem::WriteText(elsewhere, AnimatorControllerSerializer::Serialize(AnimatorControllerData())).IsOk());
		fixture.Call("asset.import", Json{ { "source", elsewhere.generic_string() }, { "folder", "Assets/Models" } });
		harness.Frame(31); // nothing reports a new file: the text is worked out again every half second
		CHECK(shown() == "Creates Assets/Models/skinned 1.controller with a state for each of the 3 clips of skinned.gltf, and assigns it.");
	}

	TEST_CASE("Editor UI harness: Create Controller for a model whose clips cannot be loaded makes nothing and says why")
	{
		Tests::EditorFixture fixture;
		AddUnloadableModel(fixture, "Assets/Gone/Walker.gltf");
		const std::string ghost = fixture.CreateEntity(Json{ { "name", "Ghost" }, { "components", Json{ { "Animator", Json::object() } } } });
		fixture.CreateEntity(Json{ { "name", "Body" }, { "parent", ghost }, { "components", Json{ { "MeshRenderer", Json{ { "Mesh", "Assets/Gone/Walker.gltf#Mesh:Bar" } } } } } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		const size_t entries = fixture.GetEditor().GetUndo().GetPosition();
		const size_t notices = fixture.GetEditor().GetNotifications().GetActive().size();
		// It used to create and assign an empty controller, with only a load error in the log.
		CHECK(CreateControllerFromInspector(fixture, harness, ghost).empty());
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Gone" / "Walker.controller"));
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries);
		const std::deque<Notification>& active = fixture.GetEditor().GetNotifications().GetActive();
		REQUIRE(active.size() == notices + 1);
		CHECK(active.back().Specification.Message.find("could not be loaded") != std::string::npos);
		Row(harness, "Animator/CreateController");
	}

	TEST_CASE("Editor UI harness: Create Controller leaves no file when the assignment fails")
	{
		// The Animator goes away between the click and the queued batch (a remote command): the batch rolls
		// the new controller back, and the only undo entry is the removal.
		Tests::EditorFixture fixture;
		const std::string robot = fixture.CreateEntity(Json{ { "name", "Robot" }, { "components", Json{ { "Animator", Json::object() } } } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		const size_t entries = fixture.GetEditor().GetUndo().GetPosition();
		fixture.Call("editor.select", Json{ { "entities", Json::array({ robot }) } });
		harness.Frame(30);
		// Armed just before the click: the next queued command is the button's batch.
		bool removed = false;
		harness.SetExtraDraw([&]() {
			if (!removed && harness.GetUI().GetQueue().GetPendingCount() > 0)
			{
				removed = true;
				fixture.Call("component.remove", Json{ { "entities", Json::array({ robot }) }, { "component", "Animator" } });
			}
		});
		harness.Click(Center(Row(harness, "Animator/CreateController")));
		harness.Frame(2);
		harness.SetExtraDraw({});
		CHECK(removed);
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Robot.controller"));
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 1);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().back().Name != "Create Animator Controller");
		CHECK_FALSE(fixture.Call("entity.get", Json{ { "entity", robot } })["components"].contains("Animator"));
	}

	TEST_CASE("Editor UI harness: Create Controller is disabled in play mode and says why")
	{
		Tests::EditorFixture fixture;
		const std::string robot = fixture.CreateEntity(Json{ { "name", "Robot" }, { "components", Json{ { "Animator", Json::object() } } } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ robot }) } });
		harness.Frame(3);
		harness.MoveMouse(Center(Row(harness, "Animator/CreateController")));
		harness.Frame(30);
		CHECK(PanelOf(harness).GetShownCreateControllerTooltip().value_or(std::string("(none)")) == "Stop play mode to create a controller.");
		// Disabled: a click queues nothing (the command would fail in play mode, with a notification).
		const uint64_t executed = harness.GetUI().GetQueue().GetExecutedCount();
		const size_t notices = fixture.GetEditor().GetNotifications().GetActive().size();
		harness.Click(Center(Row(harness, "Animator/CreateController")));
		harness.Frame(2);
		CHECK(harness.GetUI().GetQueue().GetExecutedCount() == executed);
		CHECK(fixture.GetEditor().GetNotifications().GetActive().size() == notices);
		CHECK(ControllerOf(fixture, robot).empty());
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Robot.controller"));
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor UI harness: Create Controller without a model uses the Create menus' folder, Assets while the browser searches")
	{
		Tests::EditorFixture fixture;
		fixture.Call("asset.create", Json{ { "type", "Folder" }, { "path", "Assets/Animation" } });
		const std::string robot = fixture.CreateEntity(Json{ { "name", "Robot" }, { "components", Json{ { "Animator", Json::object() } } } });
		EditorUiHarness harness(fixture);
		ProjectBrowserPanel* browser = dynamic_cast<ProjectBrowserPanel*>(harness.GetUI().FindPanel("Project"));
		REQUIRE(browser);
		harness.Frame(3);
		browser->Focus();
		browser->SetFolder("Assets/Animation");
		harness.Frame(3);
		const std::optional<std::pair<ImVec2, ImVec2>> search = browser->GetItemRect("search");
		REQUIRE(search);
		harness.Click(Center(*search));
		harness.TypeText("Robot");
		harness.Frame(3);
		// A new asset from a Create menu would go to Assets now; so does the controller.
		CHECK(CreateControllerFromInspector(fixture, harness, robot) == "Assets/Robot.controller");
	}

	TEST_CASE("Editor UI harness: the Animator's Create Controller on an entity without a model makes an empty controller in the browser's folder")
	{
		Tests::EditorFixture fixture;
		fixture.Call("asset.create", Json{ { "type", "Folder" }, { "path", "Assets/Animation" } });
		const std::string robot = fixture.CreateEntity(Json{ { "name", "Robot" }, { "components", Json{ { "Animator", Json::object() } } } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		harness.GetUI().GetState().BrowserFolder = "Assets/Animation";
		harness.Frame(2);

		// <entity name>.controller in the Project browser's folder, empty (no clips to take), assigned.
		const size_t entries = fixture.GetEditor().GetUndo().GetPosition();
		CHECK(CreateControllerFromInspector(fixture, harness, robot) == "Assets/Animation/Robot.controller");
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 1);
		const Json values = fixture.Call("animation.getController", Json{ { "controller", "Assets/Animation/Robot.controller" } })["values"];
		CHECK(values["States"].empty());
		harness.Frame(2);
		CHECK_FALSE(PanelOf(harness).GetRowRect("Animator/CreateController"));
		fixture.Call("editor.undo");
		CHECK(ControllerOf(fixture, robot).empty());
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Animation" / "Robot.controller"));

		// Without a usable browser folder it goes to Assets.
		harness.GetUI().GetState().BrowserFolder = "Assets/Gone";
		harness.Frame(2);
		CHECK(CreateControllerFromInspector(fixture, harness, robot) == "Assets/Robot.controller");

		// Names are taken as they are, also when they look like editor.batch references.
		const std::string odd = fixture.CreateEntity(Json{ { "name", "Robot ${id} $${x}" }, { "components", Json{ { "Animator", Json::object() } } } });
		CHECK(CreateControllerFromInspector(fixture, harness, odd) == "Assets/Robot ${id} $${x}.controller");

		// Several selected entities: the Animator card (and its action) is for one entity only.
		const std::string other = fixture.CreateEntity(Json{ { "name", "Other" }, { "components", Json{ { "Animator", Json::object() } } } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ robot, other }) } });
		harness.Frame(2);
		CHECK_FALSE(PanelOf(harness).GetRowRect("Animator/CreateController"));
		harness.SweepMouse();
	}
}
