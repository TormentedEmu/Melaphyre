#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Panels/InspectorPanel.h"
#include "UI/EditorUI.h"

#include "Melaphyre/Asset/AssetManager.h"

#include <string>
#include <utility>
#include <vector>

// The Inspector's animation sections (Docs/Design/Animation.md §11) in the headless UI harness: the
// edit-mode preview, the controller asset editor and the live Animator in play mode.

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	constexpr std::string_view ControllerPath = "Assets/Animation/Rig.controller";

	std::pair<ImVec2, ImVec2> Row(EditorUiHarness& harness, std::string_view path)
	{
		InspectorPanel* inspector = dynamic_cast<InspectorPanel*>(harness.GetUI().FindPanel("Inspector"));
		REQUIRE(inspector);
		const std::optional<std::pair<ImVec2, ImVec2>> rect = inspector->GetRowRect(path);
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
		const AssetHandle controller = AssetManager::GetActive().GetRegistry().FindByExactPath(std::string(ControllerPath))->Handle;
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
}
