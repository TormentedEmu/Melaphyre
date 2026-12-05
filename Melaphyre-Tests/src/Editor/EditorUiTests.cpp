#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Inspector/FieldDrawer.h"
#include "Panels/EditorPanel.h"
#include "Panels/HierarchyPanel.h"
#include "UI/EditorUI.h"
#include "UI/LayoutManager.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <imgui_internal.h>

// Harness cases (Docs/Design/Editor.md §25.3): the editor UI in a headless ImGui context, see
// Editor/EditorUiHarness.h.

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	UUID IdOf(const std::string& id)
	{
		return UUID(std::stoull(id));
	}

	// The dock node a panel's window sits in (every tab of a node shares its rectangle).
	ImGuiDockNode* DockNodeOf(EditorUiHarness& harness, const char* panelId)
	{
		EditorPanel* panel = harness.GetUI().FindPanel(panelId);
		REQUIRE(panel);
		ImGuiWindow* window = ImGui::FindWindowByName(panel->GetWindowName().c_str());
		REQUIRE(window);
		REQUIRE(window->DockNode);
		return window->DockNode;
	}

	float Right(const ImGuiDockNode* node)
	{
		return node->Pos.x + node->Size.x;
	}

	float Bottom(const ImGuiDockNode* node)
	{
		return node->Pos.y + node->Size.y;
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor UI harness: the default layout docks every panel and draws without ID conflicts")
	{
		Tests::EditorFixture fixture(true, "3DStarter");
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		ImGuiDockNode* dockspace = ImGui::DockBuilderGetNode(LayoutManager::GetDockSpaceId());
		REQUIRE(dockspace);
		CHECK_FALSE(dockspace->IsLeafNode());
		for (const char* id : { "Scene", "Game", "Hierarchy", "Inspector", "Project", "Console" })
		{
			INFO(id);
			EditorPanel* panel = harness.GetUI().FindPanel(id);
			REQUIRE(panel);
			ImGuiWindow* window = ImGui::FindWindowByName(panel->GetWindowName().c_str());
			REQUIRE(window);
			CHECK(window->DockNode != nullptr);
		}
		// The Inspector sits right of the Scene view, the Project browser below it.
		ImGuiWindow* scene = ImGui::FindWindowByName(harness.GetUI().FindPanel("Scene")->GetWindowName().c_str());
		ImGuiWindow* inspector = ImGui::FindWindowByName(harness.GetUI().FindPanel("Inspector")->GetWindowName().c_str());
		ImGuiWindow* project = ImGui::FindWindowByName(harness.GetUI().FindPanel("Project")->GetWindowName().c_str());
		CHECK(inspector->Pos.x > scene->Pos.x + scene->Size.x - 1.0f);
		CHECK(project->Pos.y > scene->Pos.y + scene->Size.y - 1.0f);
		// The editor's own shortcuts share no chord in overlapping scopes.
		CHECK(harness.GetUI().GetShortcuts().FindConflicts().empty());

		// ImGui reports ID conflicts only for the item under the mouse: sweep it over every panel, with
		// an entity selected whose Inspector shows many components.
		fixture.CreateEntity(Json{ { "name", "Crate" }, { "preset", "Cube" } });
		for (const char* component : { "Rigidbody", "BoxCollider", "Light", "AudioSource", "TextRenderer" })
			fixture.Call("component.add", Json{ { "entities", Json::array({ "Crate" }) }, { "component", component }, { "ifMissing", true } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "Crate" }) } });
		harness.Frame(2);
		harness.SweepMouse();

		// Every other window opens and draws too (through editor.openWindow), still without ID conflicts.
		for (const std::string& id : GetEditorWindowIds())
			fixture.Call("editor.openWindow", Json{ { "window", id }, { "focus", true } });
		harness.Frame(4);
		for (const std::string& id : GetEditorWindowIds())
		{
			INFO(id);
			EditorPanel* panel = harness.GetUI().FindPanel(id);
			REQUIRE(panel);
			CHECK(panel->IsOpen());
			CHECK(ImGui::FindWindowByName(panel->GetWindowName().c_str()) != nullptr);
		}

		// Each preset places the panels its own way.
		fixture.Fail("editor.setLayout", Json{ { "name", "Nope" } }, ErrorCode::NotFound);
		for (const std::string& layout : LayoutManager::GetPresetNames())
		{
			INFO(layout);
			fixture.Call("editor.setLayout", Json{ { "name", layout } });
			harness.Frame(3);
			const ImGuiDockNode* sceneNode = DockNodeOf(harness, "Scene");
			const ImGuiDockNode* gameNode = DockNodeOf(harness, "Game");
			const ImGuiDockNode* hierarchyNode = DockNodeOf(harness, "Hierarchy");
			const ImGuiDockNode* inspectorNode = DockNodeOf(harness, "Inspector");
			const ImGuiDockNode* projectNode = DockNodeOf(harness, "Project");
			if (layout == "Default")
			{
				CHECK(hierarchyNode->Pos.x < sceneNode->Pos.x);
				CHECK(projectNode->Pos.y >= Bottom(sceneNode) - 1.0f);
				CHECK(Right(projectNode) <= inspectorNode->Pos.x + 1.0f); // Project stops at the Inspector
			}
			else if (layout == "Tall")
			{
				CHECK(Right(projectNode) <= sceneNode->Pos.x + 1.0f); // Project left of the Scene view
				CHECK(Right(hierarchyNode) <= sceneNode->Pos.x + 1.0f);
				CHECK(inspectorNode->Pos.x >= Right(sceneNode) - 1.0f);
			}
			else if (layout == "Wide")
			{
				CHECK(projectNode->Pos.y >= Bottom(sceneNode) - 1.0f);
				CHECK(Right(projectNode) > inspectorNode->Pos.x + 1.0f); // Project spans the whole width
				CHECK(hierarchyNode == inspectorNode);                    // tabbed together on the right
			}
			else
			{
				REQUIRE(layout == "2 by 3");
				CHECK(gameNode->Pos.y >= Bottom(sceneNode) - 1.0f); // Game below the Scene view
				CHECK(hierarchyNode->Pos.x >= Right(sceneNode) - 1.0f);
				CHECK(inspectorNode->Pos.x >= Right(hierarchyNode) - 1.0f);
			}
		}
		const CommandError screenshot = fixture.Fail("editor.screenshot", Json::object(), ErrorCode::GpuUnavailable);
		CHECK(screenshot.Message.find("no GPU") != std::string::npos);
	}

	TEST_CASE("Editor UI harness: idle frames change nothing and edits arrive as commands")
	{
		Tests::EditorFixture fixture(true, "3DStarter");
		EditorUiHarness harness(fixture);
		fixture.CreateEntity(Json{ { "name", "Crate" }, { "preset", "Cube" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "Crate" }) } });
		harness.Frame(3);
		const uint64_t undoVersion = fixture.GetEditor().GetUndo().GetVersion();
		const std::string scene = fixture.SerializeScene();
		harness.Frame(10);
		CHECK(fixture.GetEditor().GetUndo().GetVersion() == undoVersion);
		CHECK(fixture.SerializeScene() == scene);
		CHECK(harness.GetUI().GetQueue().GetExecutedCount() == 0);

		// Queued edits run at the end of the frame, through the registry (one undo entry).
		harness.GetUI().Enqueue("entity.rename", Json{ { "entity", "Crate" }, { "name", "Box" } });
		CHECK(fixture.Call("entity.find", Json{ { "name", "Crate" } })["total"] == 1);
		harness.Frame();
		CHECK(fixture.Call("entity.find", Json{ { "name", "Box" } })["total"] == 1);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().back().Name == "Rename entity");
		// A failing UI command becomes a notification, not a crash.
		const auto& notifications = fixture.GetEditor().GetNotifications().GetActive();
		REQUIRE(notifications.empty());
		harness.GetUI().Enqueue("entity.rename", Json{ { "entity", "Missing" }, { "name", "X" } });
		harness.Frame();
		REQUIRE(notifications.size() == 1);
		CHECK(notifications.back().Specification.Title == "entity.rename failed");
		CHECK(notifications.back().Specification.Severity == NotificationSeverity::Warning);
	}

	TEST_CASE("Editor UI harness: Hierarchy clicks select, Ctrl+click toggles, dragging reparents")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const UUID a = IdOf(fixture.CreateEntity(Json{ { "name", "Alpha" } }));
		const UUID b = IdOf(fixture.CreateEntity(Json{ { "name", "Beta" } }));
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		auto* hierarchy = dynamic_cast<HierarchyPanel*>(harness.GetUI().FindPanel("Hierarchy"));
		REQUIRE(hierarchy);
		REQUIRE(hierarchy->GetRowRect(a));
		REQUIRE(hierarchy->GetRowRect(b));

		harness.Click(Center(*hierarchy->GetRowRect(a)));
		CHECK(fixture.GetEditor().GetSelection().Get().Entities == std::vector<UUID>{ a });
		harness.Click(Center(*hierarchy->GetRowRect(b)), ImGuiMod_Ctrl);
		CHECK(fixture.GetEditor().GetSelection().Get().Entities.size() == 2);
		harness.Click(Center(*hierarchy->GetRowRect(b)), ImGuiMod_Ctrl);
		CHECK(fixture.GetEditor().GetSelection().Get().Entities == std::vector<UUID>{ a });

		// Drag Alpha onto the middle of Beta: Alpha becomes Beta's child, in one undo entry.
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();
		harness.Drag(Center(*hierarchy->GetRowRect(a)), Center(*hierarchy->GetRowRect(b)));
		const Entity alpha = fixture.GetEditor().GetEditScene().GetEntityByUUID(a);
		REQUIRE(alpha);
		CHECK(alpha.GetComponent<RelationshipComponent>().Parent == b);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);
		fixture.Call("editor.undo");
		const Entity restored = fixture.GetEditor().GetEditScene().GetEntityByUUID(a);
		REQUIRE(restored);
		CHECK(restored.GetComponent<RelationshipComponent>().Parent == 0);
	}

	TEST_CASE("Editor UI harness: tool shortcuts route to the focused panel and not to text fields")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		harness.GetUI().GetState().Tool = GizmoTool::Hand;
		// W in the Hierarchy (focused) switches to Move.
		EditorPanel* hierarchy = harness.GetUI().FindPanel("Hierarchy");
		hierarchy->Focus();
		harness.Frame(2);
		harness.PressKey(ImGuiKey_W);
		CHECK(harness.GetUI().GetState().Tool == GizmoTool::Move);

		// Typing W into the Hierarchy's search field does not.
		harness.GetUI().GetState().Tool = GizmoTool::Hand;
		ImGuiWindow* window = ImGui::FindWindowByName(hierarchy->GetWindowName().c_str());
		REQUIRE(window);
		const float toolbar = Theme::PanelToolbarHeight * ImGui::GetStyle().FontScaleDpi;
		harness.Click(ImVec2(window->Pos.x + window->Size.x * 0.6f, window->Pos.y + window->TitleBarHeight + toolbar * 0.5f));
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.PressKey(ImGuiKey_W);
		CHECK(harness.GetUI().GetState().Tool == GizmoTool::Hand);

		// Ctrl+Z inside the active text field is the field's own undo, not the editor's.
		fixture.CreateEntity(Json{ { "name", "Made" } });
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();
		harness.PressKey(ImGuiKey_Z, ImGuiMod_Ctrl);
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries);
	}

	TEST_CASE("Editor UI harness: a float drag is one undo entry and a cancelled drag leaves none")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.CreateEntity(Json{ { "name", "Lamp" }, { "preset", "PointLight" } });
		EditorUiHarness harness(fixture);
		FieldDrawer drawer(harness.GetUI());
		const ComponentInfo* light = ComponentRegistry::Find("Light");
		REQUIRE(light);
		const FieldInfo* intensity = light->FindField("Intensity");
		REQUIRE(intensity);
		Scene& scene = fixture.GetEditor().GetEditScene();
		harness.SetExtraDraw([&]() {
			ImGui::SetNextWindowPos(ImVec2(400.0f, 300.0f));
			ImGui::SetNextWindowSize(ImVec2(400.0f, 100.0f));
			ImGui::SetNextWindowFocus();
			ImGui::Begin("FieldTest", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking);
			const Entity lamp = scene.FindEntityByName("Lamp");
			const Value value = intensity->Get(light->GetConst(scene.GetRegistry(), lamp.GetHandle()));
			ImGui::SetCursorScreenPos(ImVec2(410.0f, 310.0f));
			ImGui::SetNextItemWidth(200.0f);
			if (std::optional<FieldEdit> edit = drawer.DrawValue("intensity", *intensity, std::span<const Value>(&value, 1), false))
				harness.GetUI().Enqueue("component.setField", Json{ { "entities", Json::array({ "Lamp" }) }, { "component", "Light" }, { "field", "Intensity" }, { "value", edit->Value } }, edit->MergeKey);
			ImGui::End();
		});
		harness.Frame(3);
		const double before = fixture.Component("Lamp", "Light")["Intensity"].get<double>();
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();

		harness.Drag(ImVec2(500.0f, 320.0f), ImVec2(600.0f, 320.0f), 10);
		const double after = fixture.Component("Lamp", "Light")["Intensity"].get<double>();
		CHECK(after > before);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);

		// Escape during a drag restores the start value; the merged entry cancels out and is dropped.
		// Half a second first: a second press where the first one was, sooner, is a double-click, which
		// turns the field into text input instead of dragging it.
		harness.Frame(30);
		harness.MoveMouse(ImVec2(500.0f, 320.0f));
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame();
		for (int i = 1; i <= 5; i++)
			harness.MoveMouse(ImVec2(500.0f + 20.0f * static_cast<float>(i), 320.0f));
		// The drag edits live (one merged entry), so there is something for Escape to restore.
		CHECK(fixture.Component("Lamp", "Light")["Intensity"].get<double>() > after);
		ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
		harness.Frame();
		ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame(3);
		CHECK(fixture.Component("Lamp", "Light")["Intensity"].get<double>() == doctest::Approx(after));
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);
		harness.SetExtraDraw({});
	}

	TEST_CASE("Editor UI harness: icons come from Font Awesome in every font role")
	{
		Tests::EditorFixture fixture(false);
		EditorUiHarness harness(fixture);
		harness.Frame();
		for (ImFont* font : { harness.GetFonts().Regular, harness.GetFonts().SemiBold, harness.GetFonts().Bold, harness.GetFonts().Mono })
		{
			ImFontBaked* baked = font->GetFontBaked(14.0f);
			REQUIRE(baked);
			ImFontGlyph* glyph = baked->FindGlyph(static_cast<ImWchar>(0xE005)); // in Inter's Private Use Area too
			REQUIRE(glyph);
			CHECK(glyph->SourceIdx == 1);
		}
		// Without a project the launcher draws (and the editor still answers commands).
		harness.Frame(2);
		CHECK(ImGui::FindWindowByName("##ProjectLauncher") != nullptr);
		const Json info = fixture.Call("editor.info");
		CHECK(info["project"].is_null());
		CHECK(info["mode"] == "headless"); // the fixture's editor; the UI is drawn by the harness
		CHECK(Widgets::Ellipsize("A very long name that will not fit", 60.0f).ends_with("..."));
	}
}
