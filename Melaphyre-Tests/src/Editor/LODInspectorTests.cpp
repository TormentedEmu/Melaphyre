#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Panels/InspectorPanel.h"
#include "UI/EditorUI.h"

#include <imgui.h>

#include <optional>
#include <string_view>
#include <utility>

// The Inspector's LOD Group controls (Docs/Design/Instancing.md §5.5) in the headless UI harness: the level
// bar and the Recalculate Bounds button, which goes through lod.recalculateBounds (one undo step).

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	std::optional<std::pair<ImVec2, ImVec2>> LODRow(EditorUiHarness& harness, std::string_view path)
	{
		InspectorPanel* inspector = dynamic_cast<InspectorPanel*>(harness.GetUI().FindPanel("Inspector"));
		REQUIRE(inspector);
		return inspector->GetRowRect(path);
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor UI harness: the Inspector shows a LOD group's levels and recalculates its bounds")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.CreateEntity(Json::parse(R"({"name":"Main Camera","preset":"Camera","position":[0,0,10]})"));
		fixture.CreateEntity(Json{ { "name", "Tree" } });
		fixture.CreateEntity(Json{ { "name", "Tree_LOD0" }, { "preset", "Sphere" }, { "parent", "Tree" } });
		fixture.CreateEntity(Json{ { "name", "Tree_LOD1" }, { "preset", "Cube" }, { "parent", "Tree" } });
		fixture.Call("lod.setup", Json{ { "entity", "Tree" } });
		fixture.Call("component.set", Json::parse(R"({"entities":["Tree_LOD1"],"component":"Transform","values":{"Scale":[4,4,4]}})"));
		CHECK(fixture.Component("Tree", "LODGroup")["Size"] == 1);
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "Tree" }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);

		const std::optional<std::pair<ImVec2, ImVec2>> bar = LODRow(harness, "LODGroup/Bar");
		REQUIRE(bar);
		CHECK(bar->second.x - bar->first.x > 100.0f);
		const std::optional<std::pair<ImVec2, ImVec2>> button = LODRow(harness, "LODGroup/RecalculateBounds");
		REQUIRE(button);
		REQUIRE(button->second.y < ImGui::GetIO().DisplaySize.y);

		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();
		harness.Click(Center(*button));
		harness.Frame(2);
		CHECK(fixture.Component("Tree", "LODGroup")["Size"] == 4);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);
		fixture.Call("editor.undo");
		CHECK(fixture.Component("Tree", "LODGroup")["Size"] == 1);
	}
}
