#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"
#include "Input/InputTestUtils.h"

#include "Panels/ProjectSettingsPanel.h"
#include "UI/EditorUI.h"

#include "Melaphyre/Project/Project.h"

#include <imgui.h>

#include <string>

// The Input page of Project Settings (Docs/Design/InputActions.md §7): every edit is a project.setSettings
// patch, so it saves the project and undoes like the commands.

using namespace Melaphyre;

TEST_SUITE("Editor")
{
	TEST_CASE("Editor UI harness: the Input page edits actions and bindings without ID conflicts")
	{
		Tests::ScopedInputOverrides overrides;
		Tests::EditorFixture fixture(true, "Empty");
		Tests::EditorUiHarness harness(fixture);
		harness.Frame(3);
		fixture.Call("editor.openWindow", Json{ { "window", "ProjectSettings" } });
		auto* panel = dynamic_cast<ProjectSettingsPanel*>(harness.GetUI().FindPanel("ProjectSettings"));
		REQUIRE(panel);
		CHECK_FALSE(panel->SetCategory("Nope"));
		REQUIRE(panel->SetCategory("Input"));
		// As tall as the harness display: an open action's rows fit without scrolling.
		const std::string window = panel->GetWindowName();
		harness.SetExtraDraw([&window]() {
			ImGui::SetWindowPos(window.c_str(), ImVec2(20.0f, 10.0f));
			ImGui::SetWindowSize(window.c_str(), ImVec2(900.0f, 880.0f));
		});
		harness.Frame(3);

		const InputActionSettings& settings = fixture.GetEditor().GetProject()->GetSettings().Input;
		REQUIRE(panel->GetItemRect("action:Jump"));
		harness.Click(Tests::Center(*panel->GetItemRect("action:Jump")));
		harness.Frame(2);
		REQUIRE(panel->GetItemRect("addBinding:Jump"));
		harness.Click(Tests::Center(*panel->GetItemRect("addBinding:Jump")));
		harness.Frame(2);
		REQUIRE(settings.FindAction("Jump")->Bindings.size() == 3);
		CHECK(settings.FindAction("Jump")->Bindings[2].Paths[0] == "Keyboard/Space");

		// Every row of the open action, swept for ID conflicts (ImGui reports them for hovered items).
		harness.SweepMouse();

		REQUIRE(panel->GetItemRect("removeBinding:Jump:2"));
		harness.Frame(20);
		harness.Click(Tests::Center(*panel->GetItemRect("removeBinding:Jump:2")));
		harness.Frame(2);
		CHECK(settings.FindAction("Jump")->Bindings.size() == 2);
		fixture.Call("editor.undo");
		CHECK(settings.FindAction("Jump")->Bindings.size() == 3);
		harness.SetExtraDraw({});
	}
}
