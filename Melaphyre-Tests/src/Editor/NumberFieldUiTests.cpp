#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Panels/InspectorPanel.h"
#include "Panels/PreferencesPanel.h"
#include "Panels/ProjectSettingsPanel.h"
#include "UI/EditorUI.h"

#include "Melaphyre/Project/Project.h"

#include <imgui.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>

// Number fields outside the Inspector's components in the headless UI harness: like Unity's, a click
// without moving the mouse types into them (the value selected), Enter, Tab or a click elsewhere applies
// the typed number as one command, Escape cancels it (EditorUI::ConfigureImGui).

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	using Rect = std::pair<ImVec2, ImVec2>;

	// The centre of component `index` of a widget of `count` numbers side by side (DragFloat3, DragInt2).
	ImVec2 ComponentCentre(const Rect& rect, int index, int count)
	{
		const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
		const float width = (rect.second.x - rect.first.x - spacing * static_cast<float>(count - 1)) / static_cast<float>(count);
		return ImVec2(rect.first.x + static_cast<float>(index) * (width + spacing) + width * 0.5f, (rect.first.y + rect.second.y) * 0.5f);
	}

	// Opens Project Settings on a page, as a window big enough for its rows.
	ProjectSettingsPanel& OpenSettings(Tests::EditorFixture& fixture, EditorUiHarness& harness, std::string_view category)
	{
		fixture.Call("editor.openWindow", Json{ { "window", "ProjectSettings" } });
		auto* panel = dynamic_cast<ProjectSettingsPanel*>(harness.GetUI().FindPanel("ProjectSettings"));
		REQUIRE(panel);
		REQUIRE(panel->SetCategory(category));
		const std::string window = panel->GetWindowName();
		harness.SetExtraDraw([window]() {
			ImGui::SetWindowPos(window.c_str(), ImVec2(20.0f, 10.0f));
			ImGui::SetWindowSize(window.c_str(), ImVec2(900.0f, 880.0f));
		});
		harness.Frame(3);
		return *panel;
	}

	template<typename Panel>
	Rect ItemRect(const Panel& panel, std::string_view control)
	{
		const std::optional<Rect> rect = panel.GetItemRect(control);
		INFO(std::string(control));
		REQUIRE(rect);
		return *rect;
	}

	// The centre of a slider field's number, at the right end of its rectangle (Widgets::SliderField: as
	// wide as "0000" for short ranges).
	ImVec2 SliderNumberCentre(const Rect& rect)
	{
		const float number = ImGui::CalcTextSize("0000").x + ImGui::GetStyle().FramePadding.x * 2.0f;
		return ImVec2(rect.second.x - number * 0.5f, (rect.first.y + rect.second.y) * 0.5f);
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor UI harness: Project Settings numbers take typed values that Enter, Tab or a click elsewhere apply and Escape cancels")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		ProjectSettingsPanel& panel = OpenSettings(fixture, harness, "Physics");
		const ProjectSettings& settings = fixture.GetEditor().GetProject()->GetSettings();
		auto applied = [&fixture]() { return fixture.GetEditor().GetUndo().GetPosition(); };
		// A place in the window away from every control: a click there ends an edit.
		const ImVec2 elsewhere(800.0f, 850.0f);

		// Gravity (a drag that sends one patch when the edit ends): Enter.
		size_t entries = applied();
		harness.Click(ComponentCentre(ItemRect(panel, "gravity"), 1, 3));
		CHECK(ImGui::GetIO().WantTextInput);
		harness.TypeText("-20");
		harness.PressKey(ImGuiKey_Enter);
		CHECK(settings.Physics.Gravity.y == doctest::Approx(-20.0f));
		CHECK(applied() == entries + 1);

		// Tab to the next number, which is typed into too; a click elsewhere ends it. Both numbers arrive.
		harness.Frame(30); // no double-click with the last press
		harness.Click(ComponentCentre(ItemRect(panel, "gravity"), 0, 3));
		harness.TypeText("1.5");
		harness.PressKey(ImGuiKey_Tab);
		harness.TypeText("-3");
		harness.Click(elsewhere);
		harness.Frame(2);
		CHECK(settings.Physics.Gravity.x == doctest::Approx(1.5f));
		CHECK(settings.Physics.Gravity.y == doctest::Approx(-3.0f));
		CHECK_FALSE(ImGui::GetIO().WantTextInput);

		// Escape cancels: nothing is sent.
		harness.Frame(30);
		entries = applied();
		harness.Click(ComponentCentre(ItemRect(panel, "gravity"), 2, 3));
		harness.TypeText("7");
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(2);
		CHECK(settings.Physics.Gravity.z == doctest::Approx(0.0f));
		CHECK(applied() == entries);

		// The fixed timestep (a text field) applies on Tab as well as on Enter.
		harness.Frame(30);
		entries = applied();
		harness.Click(Center(ItemRect(panel, "timestep")));
		harness.TypeText("0.02");
		harness.PressKey(ImGuiKey_Tab);
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(2);
		CHECK(settings.Physics.FixedTimestep == doctest::Approx(0.02f));
		CHECK(applied() == entries + 1);

		// The Player resolution: Tab from the width to the height, Enter sends both.
		REQUIRE(panel.SetCategory("Player"));
		harness.Frame(30);
		harness.Click(ComponentCentre(ItemRect(panel, "resolution"), 0, 2));
		harness.TypeText("1920");
		harness.PressKey(ImGuiKey_Tab);
		harness.TypeText("1080");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(settings.Player.Width == 1920u);
		CHECK(settings.Player.Height == 1080u);

		// The Rendering page's LOD bias: a click elsewhere applies it.
		REQUIRE(panel.SetCategory("Rendering"));
		harness.Frame(30);
		harness.Click(Center(ItemRect(panel, "lodBias")));
		harness.TypeText("2.5");
		harness.Click(elsewhere);
		harness.Frame(2);
		CHECK(settings.Rendering.LODBias == doctest::Approx(2.5f));

		// The Audio page's bus volume (a drag that sends one patch when the edit ends): Tab applies it.
		REQUIRE(panel.SetCategory("Audio"));
		harness.Frame(30);
		entries = applied();
		harness.Click(Center(ItemRect(panel, "volume:Master")));
		harness.TypeText("-6");
		harness.PressKey(ImGuiKey_Tab);
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(2);
		CHECK(fixture.Call("project.getSettings")["settings"]["Audio"]["Buses"][0]["Volume"].get<double>() == doctest::Approx(-6.0));
		CHECK(applied() == entries + 1);
		harness.SetExtraDraw({});
	}

	TEST_CASE("Editor UI harness: sliders have a number field beside them that a click types into")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.WriteAsset("Assets/Scripts/Level.lua", "local Level = {}\nLevel.Properties = {\n\tlevel = { type = \"Int\", default = 3, min = 0, max = 10 },\n}\nreturn Level\n");
		const std::string id = fixture.CreateEntity(Json{ { "name", "Door" } });
		fixture.Call("lua.attach", Json{ { "entities", Json::array({ id }) }, { "script", "Assets/Scripts/Level.lua" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ id }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		auto* inspector = dynamic_cast<InspectorPanel*>(harness.GetUI().FindPanel("Inspector"));
		REQUIRE(inspector);
		auto level = [&fixture, &id]() { return JsonUtils::GetInteger(fixture.Component(id, "Script")["Scripts"][0]["Properties"], "level").value_or(-1); };
		auto applied = [&fixture]() { return fixture.GetEditor().GetUndo().GetPosition(); };
		auto row = [&inspector]() {
			const std::optional<Rect> rect = inspector->GetRowRect("Scripts/0/level");
			REQUIRE(rect);
			return *rect;
		};

		// A bounded Int is a slider with a number beside it (Unity's IntSlider): a click on the number types.
		size_t entries = applied();
		harness.Click(SliderNumberCentre(row()));
		CHECK(ImGui::GetIO().WantTextInput);
		harness.TypeText("7");
		harness.PressKey(ImGuiKey_Enter);
		CHECK(level() == 7);
		CHECK(applied() == entries + 1);

		// A typed number outside the range is clamped to it.
		harness.Frame(30); // no double-click with the last press
		harness.Click(SliderNumberCentre(row()));
		harness.TypeText("42");
		harness.PressKey(ImGuiKey_Enter);
		CHECK(level() == 10);

		// The slider still jumps to a click (its left end is the minimum).
		harness.Frame(30);
		harness.Click(ImVec2(row().first.x + 2.0f, (row().first.y + row().second.y) * 0.5f));
		CHECK(level() == 0);
		harness.SweepMouse();
	}

	TEST_CASE("Editor UI harness: the UI Scale preference takes a typed number when the edit ends")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		fixture.Call("editor.openWindow", Json{ { "window", "Preferences" } });
		auto* panel = dynamic_cast<PreferencesPanel*>(harness.GetUI().FindPanel("Preferences"));
		REQUIRE(panel);
		const std::string window = panel->GetWindowName();
		harness.SetExtraDraw([window]() {
			ImGui::SetWindowPos(window.c_str(), ImVec2(20.0f, 10.0f));
			ImGui::SetWindowSize(window.c_str(), ImVec2(900.0f, 600.0f));
		});
		harness.Frame(3);
		const int refreshes = harness.m_StyleRefreshes;

		// Restyling waits for the end of the edit (it would move the field under the mouse): Tab ends it.
		harness.Click(SliderNumberCentre(ItemRect(*panel, "uiScale")));
		CHECK(ImGui::GetIO().WantTextInput);
		harness.TypeText("1.5");
		harness.Frame(2);
		CHECK(harness.GetUI().GetPreferences().UiScale == doctest::Approx(1.0f));
		harness.PressKey(ImGuiKey_Tab);
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(2);
		CHECK(harness.GetUI().GetPreferences().UiScale == doctest::Approx(1.5f));
		CHECK(harness.m_StyleRefreshes > refreshes);

		// Escape cancels a typed scale.
		harness.Frame(30);
		harness.Click(SliderNumberCentre(ItemRect(*panel, "uiScale")));
		harness.TypeText("2");
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(2);
		CHECK(harness.GetUI().GetPreferences().UiScale == doctest::Approx(1.5f));
		harness.SetExtraDraw({});
	}
}
