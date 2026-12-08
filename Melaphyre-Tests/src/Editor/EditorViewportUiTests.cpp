#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"
#include "Renderer/GpuTestEnvironment.h"

#include "Editor/EditorState.h"
#include "Editor/HttpClient.h"
#include "Export/GameExporter.h"
#include "Panels/BuildPanel.h"
#include "Panels/EditorPanel.h"
#include "Panels/GameViewPanel.h"
#include "Panels/SceneViewPanel.h"
#include "Panels/UndoHistoryPanel.h"
#include "UI/DragDropPayloads.h"
#include "UI/EditorUI.h"
#include "Viewport/EditorCamera.h"
#include "Viewport/EditorViewportService.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/KeyCodes.h"
#include "Melaphyre/Events/KeyEvent.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <ImGuizmo.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The Scene and Game views, their cursor capture and the settings panels in the headless UI harness
// (Docs/Design/Editor.md §15, §16, §25.3), with a viewport service that needs no GPU for what is tested
// here: camera, options, resolution, marquee selection, gizmo drags and drops. Drops on the entity under
// the cursor need picking: they are in the GPU suite at the end.

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	// Installs a viewport service for the fixture's editor (view.* commands) for one test; the harness's
	// EditorUI gets the same service. Declare it before the harness, which saves into it when destroyed.
	class ScopedViewport
	{
	public:
		explicit ScopedViewport(Tests::EditorFixture& fixture)
			: m_Editor(fixture.GetEditor()), m_Service(fixture.GetEditor())
		{
			m_Editor.SetViewportService(&m_Service);
		}

		~ScopedViewport() { m_Editor.SetViewportService(nullptr); }

		ScopedViewport(const ScopedViewport&) = delete;
		ScopedViewport& operator=(const ScopedViewport&) = delete;

		EditorViewportService& Get() { return m_Service; }
	private:
		EditorContext& m_Editor;
		EditorViewportService m_Service;
	};

	UUID IdOf(const std::string& id)
	{
		return UUID(std::stoull(id));
	}

	bool Near(const glm::vec3& a, const glm::vec3& b, float epsilon = 1e-3f)
	{
		return glm::length(a - b) <= epsilon;
	}

	template<typename T>
	T& PanelOf(EditorUiHarness& harness, std::string_view id)
	{
		T* panel = dynamic_cast<T*>(harness.GetUI().FindPanel(id));
		REQUIRE(panel != nullptr);
		return *panel;
	}

	// Brings a panel's tab to the front with the focus and draws a few frames.
	void ShowPanel(EditorUiHarness& harness, std::string_view id)
	{
		EditorPanel* panel = harness.GetUI().FindPanel(id);
		REQUIRE(panel != nullptr);
		panel->Focus();
		harness.Frame(3);
	}

	// The screen position of a world point in the Scene view (the camera's viewport is the view).
	ImVec2 ScreenPointOf(const SceneViewPanel& scene, const EditorCamera& camera, const glm::vec3& point)
	{
		const std::optional<glm::vec2> pixel = camera.WorldToScreen(point);
		REQUIRE(pixel.has_value());
		const ImVec2 min = scene.GetViewRect().first;
		return ImVec2(min.x + pixel->x, min.y + pixel->y);
	}

	// The middle of the stretch of screen where ImGuizmo reports `handle` under the mouse, searched outwards
	// from `from` along `direction` (one frame per point, up to 300 pixels); nullopt when it never does.
	std::optional<ImVec2> FindGizmoHandle(EditorUiHarness& harness, ImVec2 from, ImVec2 direction, ImGuizmo::MOVETYPE handle)
	{
		std::optional<float> first;
		float last = 0.0f;
		for (float distance = 3.0f; distance <= 300.0f; distance += 3.0f)
		{
			harness.MoveMouse(ImVec2(from.x + direction.x * distance, from.y + direction.y * distance));
			if (ImGuizmo::GetHoveredHandleType() == handle)
			{
				if (!first)
					first = distance;
				last = distance;
			}
			else if (first)
			{
				break;
			}
		}
		if (!first)
			return std::nullopt;
		const float middle = (*first + last) * 0.5f;
		return ImVec2(from.x + direction.x * middle, from.y + direction.y * middle);
	}

	// The screen direction of a world axis through `point` in the Scene view, unit length.
	ImVec2 ScreenDirectionOf(const SceneViewPanel& scene, const EditorCamera& camera, const glm::vec3& point, const glm::vec3& axis)
	{
		const ImVec2 a = ScreenPointOf(scene, camera, point);
		const ImVec2 b = ScreenPointOf(scene, camera, point + axis * 0.1f);
		const glm::vec2 direction = glm::normalize(glm::vec2(b.x - a.x, b.y - a.y));
		return ImVec2(direction.x, direction.y);
	}

	// A key press as the window delivers it (EditorLayer::OnEvent); returns whether the game took it.
	bool RouteKey(EditorUiHarness& harness, KeyCode key)
	{
		KeyPressedEvent event(key);
		harness.GetUI().OnEvent(event);
		return event.Handled;
	}

	CursorState LockedCursor()
	{
		CursorState state;
		state.Visible = false;
		state.LockMode = CursorLockMode::Locked;
		return state;
	}

	bool ImGuiIgnoresMouse()
	{
		return (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NoMouse) != 0;
	}

	// A child window by its BeginChild name: ImGui names it "<parent>/<name>_<hash>".
	ImGuiWindow* FindChildWindow(const ImGuiWindow* parent, std::string_view name)
	{
		const std::string prefix = std::string(parent->Name) + "/" + std::string(name) + "_";
		for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
		{
			if (window->ParentWindow == parent && std::string_view(window->Name).starts_with(prefix))
				return window;
		}
		return nullptr;
	}

	// Poly Haven's API from canned answers.
	class FakeHttp final : public IHttpClient
	{
	public:
		Result<HttpResponse> Get(std::string_view url) override
		{
			Requests.emplace_back(url);
			const auto found = Responses.find(std::string(url));
			if (found == Responses.end())
				return HttpResponse{ 404, "not found" };
			return HttpResponse{ 200, found->second };
		}

		Result<int> Download(std::string_view url, const std::filesystem::path&) override
		{
			Requests.emplace_back(url);
			return 404;
		}

		std::map<std::string, std::string> Responses;
		std::vector<std::string> Requests;
	};

	constexpr std::string_view PolyHavenCatalogue = R"({
		"sunny_meadow": {"name": "Sunny Meadow", "categories": ["outdoor", "nature"], "tags": ["grass", "sun"], "authors": {"Ada": "All"}, "date_published": 1700000000, "download_count": 50, "max_resolution": [8192, 4096], "thumbnail_url": "https://cdn.polyhaven.com/asset_img/thumbs/sunny_meadow.png?width=256&height=256&format=webp&v=17"},
		"night_city": {"name": "Night City", "categories": ["urban", "night"], "tags": ["lights"], "authors": {"Bo": "All"}, "date_published": 1710000000, "download_count": 900, "max_resolution": [4096, 2048], "thumbnail_url": "https://cdn.polyhaven.com/asset_img/thumbs/night_city.png?width=256&height=256&format=webp"}
	})";

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: Scene view drops land on the ground within reach, else under the cursor at the pivot's depth")
	{
		EditorCamera camera;
		camera.SetViewportSize(800, 600);
		camera.SetPivot(glm::vec3(0.0f, 0.5f, 0.0f));
		camera.SetDistance(12.0f);
		camera.SetRotation(-20.0f, 30.0f);
		const glm::vec2 center(400.0f, 300.0f);
		const glm::vec3 perspective = SceneViewPanel::ComputePlacementPoint(camera, center);
		CHECK(std::abs(perspective.y) < 1e-3f);

		// Orthographic views pull the eye 1000 units back: the ground under the cursor is still in reach (it
		// used to fall back to a point in front of the pulled-back eye).
		camera.SetOrthographic(true);
		const glm::vec3 orthographic = SceneViewPanel::ComputePlacementPoint(camera, center);
		CHECK(std::abs(orthographic.y) < 1e-2f);
		CHECK(Near(orthographic, perspective, 1e-2f)); // the centre ray is the same line in both projections

		// Looking up from above the ground there is no ground in front: the drop lands at the pivot's depth
		// (the pivot itself at the centre).
		camera.SetOrthographic(false);
		camera.SetPivot(glm::vec3(0.0f, 10.0f, 0.0f));
		camera.SetRotation(20.0f, 30.0f);
		CHECK(camera.GetPosition().y > 0.0f);
		CHECK(Near(SceneViewPanel::ComputePlacementPoint(camera, center), camera.GetPivot()));

		// Ground far beyond the pivot (near the horizon) is out of reach.
		camera.SetPivot(glm::vec3(0.0f, 500.0f, 0.0f));
		camera.SetRotation(-10.0f, 30.0f);
		CHECK(Near(SceneViewPanel::ComputePlacementPoint(camera, center), camera.GetPivot(), 1e-2f));
	}

	TEST_CASE("Editor UI harness: Scene view tool keys switch tools, fly the camera while the right button is held")
	{
		Tests::EditorFixture fixture(true, "Empty");
		ScopedViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelOf<SceneViewPanel>(harness, "Scene");
		ShowPanel(harness, "Scene");
		REQUIRE(scene.IsVisible());
		harness.GetUI().GetState().Tool = GizmoTool::Move;

		harness.PressKey(ImGuiKey_E);
		CHECK(harness.GetUI().GetState().Tool == GizmoTool::Rotate);
		harness.PressKey(ImGuiKey_R);
		CHECK(harness.GetUI().GetState().Tool == GizmoTool::Scale);
		harness.PressKey(ImGuiKey_W);
		CHECK(harness.GetUI().GetState().Tool == GizmoTool::Move);

		// The right button held in the view looks around: the cursor is captured and E flies up instead
		// of picking the Rotate tool.
		harness.MoveMouse(Center(scene.GetViewRect()));
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
		harness.Frame(2);
		CHECK(harness.m_CursorCaptured);
		CHECK(harness.GetUI().IsCursorCapturedBy(EditorUI::CursorClient::SceneCamera));
		CHECK_FALSE(ImGuiIgnoresMouse()); // the camera reads its mouse deltas from ImGui
		const glm::vec3 pivot = viewport.Get().GetCamera().GetPivot();
		ImGui::GetIO().AddKeyEvent(ImGuiKey_E, true);
		harness.Frame(5);
		ImGui::GetIO().AddKeyEvent(ImGuiKey_E, false);
		harness.Frame();
		CHECK(harness.GetUI().GetState().Tool == GizmoTool::Move);
		CHECK(viewport.Get().GetCamera().GetPivot().y > pivot.y + 0.01f);

		// Another tab in front while the button is still held: the Scene view is not drawn and gives the
		// cursor back.
		ShowPanel(harness, "Game");
		CHECK_FALSE(scene.IsVisible());
		CHECK_FALSE(harness.m_CursorCaptured);
		CHECK_FALSE(harness.GetUI().IsCursorCaptured());
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
		harness.Frame(2);
		CHECK_FALSE(harness.m_CursorCaptured);
	}

	TEST_CASE("Editor UI harness: a marquee in the Scene view selects what it covers, not when the view was hidden at release")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const UUID a = IdOf(fixture.CreateEntity(Json{ { "name", "A" }, { "preset", "Cube" }, { "position", Json::array({ -1, 0.5, 0 }) } }));
		const UUID b = IdOf(fixture.CreateEntity(Json{ { "name", "B" }, { "preset", "Cube" }, { "position", Json::array({ 1, 0.5, 0 }) } }));
		fixture.CreateEntity(Json{ { "name", "Far" }, { "preset", "Cube" }, { "position", Json::array({ 30, 0.5, 0 }) } });
		ScopedViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelOf<SceneViewPanel>(harness, "Scene");
		ShowPanel(harness, "Scene");
		const EditorCamera& camera = viewport.Get().GetCamera();
		const ImVec2 pa = ScreenPointOf(scene, camera, glm::vec3(-1.0f, 0.5f, 0.0f));
		const ImVec2 pb = ScreenPointOf(scene, camera, glm::vec3(1.0f, 0.5f, 0.0f));
		const ImVec2 from(std::min(pa.x, pb.x) - 40.0f, std::min(pa.y, pb.y) - 40.0f);
		const ImVec2 to(std::max(pa.x, pb.x) + 40.0f, std::max(pa.y, pb.y) + 40.0f);

		// A press and drag whose release happens while another tab hides the view selects nothing.
		harness.MoveMouse(from);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame();
		for (int i = 1; i <= 4; i++)
		{
			const float t = static_cast<float>(i) / 4.0f;
			harness.MoveMouse(ImVec2(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t));
		}
		ShowPanel(harness, "Game");
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame(2);
		ShowPanel(harness, "Scene");
		CHECK(fixture.GetEditor().GetSelection().Get().Entities.empty());

		// A complete marquee selects the two cubes inside it (CPU bounds, no GPU readback).
		harness.Drag(from, to, 8);
		CHECK(fixture.GetEditor().GetSelection().Get().Entities == std::vector<UUID>{ a, b });
	}

	TEST_CASE("Editor UI harness: a gizmo drag is one undo entry for every root and ends when its targets change")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const UUID a = IdOf(fixture.CreateEntity(Json{ { "name", "A" }, { "preset", "Cube" }, { "position", Json::array({ 0, 0, 0 }) } }));
		const UUID b = IdOf(fixture.CreateEntity(Json{ { "name", "B" }, { "preset", "Cube" }, { "position", Json::array({ 2, 0, 0 }) } }));
		const UUID c = IdOf(fixture.CreateEntity(Json{ { "name", "C" }, { "preset", "Cube" }, { "position", Json::array({ -2, 0, 0 }) } }));
		ScopedViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelOf<SceneViewPanel>(harness, "Scene");
		ShowPanel(harness, "Scene");
		const EditorCamera& camera = viewport.Get().GetCamera();
		Scene& world = fixture.GetEditor().GetEditScene();
		auto positionOf = [&world](UUID id) { return world.GetEntityByUUID(id).GetTransform().Translation; };
		auto historySize = [&fixture]() { return fixture.GetEditor().GetUndo().GetHistory().size(); };

		// Both selected roots move together, in one undo entry (Move tool, Pivot: the handle at the active
		// entity; the screen-plane square in its centre).
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "A", "B" }) } });
		harness.Frame(2);
		const UUID active = UUID(fixture.GetEditor().GetSelection().Get().Active);
		const glm::vec3 startA = positionOf(a);
		const glm::vec3 startB = positionOf(b);
		const size_t entries = historySize();
		const ImVec2 handle = ScreenPointOf(scene, camera, positionOf(active));
		harness.Drag(handle, ImVec2(handle.x + 60.0f, handle.y), 6);
		CHECK(historySize() == entries + 1);
		CHECK(glm::length(positionOf(a) - startA) > 0.1f);
		CHECK(Near(positionOf(b) - positionOf(a), startB - startA));
		CHECK(fixture.GetEditor().GetSelection().Get().Entities.size() == 2); // a drag never picks
		fixture.Call("editor.undo");
		CHECK(Near(positionOf(a), startA));
		CHECK(Near(positionOf(b), startB));

		// Mid-drag the selection goes away and comes back as C: the drag ends there and C never jumps (it
		// used to restart against ImGuizmo's old origin).
		const ImVec2 from = ScreenPointOf(scene, camera, positionOf(active));
		harness.MoveMouse(from);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame();
		for (int i = 1; i <= 3; i++)
			harness.MoveMouse(ImVec2(from.x + 10.0f * static_cast<float>(i), from.y));
		fixture.Call("editor.select");
		harness.Frame();
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "C" }) } });
		const glm::vec3 movedA = positionOf(a);
		const glm::vec3 startC = positionOf(c);
		const size_t afterDrag = historySize();
		CHECK(glm::length(movedA - startA) > 0.01f);
		for (int i = 4; i <= 9; i++)
			harness.MoveMouse(ImVec2(from.x + 10.0f * static_cast<float>(i), from.y));
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame(3);
		CHECK(Near(positionOf(c), startC));
		CHECK(Near(positionOf(a), movedA));
		CHECK(historySize() == afterDrag);

		// After the release the gizmo drags again.
		const ImVec2 handleC = ScreenPointOf(scene, camera, startC);
		harness.Drag(handleC, ImVec2(handleC.x, handleC.y - 40.0f), 4);
		const glm::vec3 draggedC = positionOf(c);
		CHECK(glm::length(draggedC - startC) > 0.1f);

		// Alt + left button over the handle orbits the camera; the gizmo stays put.
		const float yaw = camera.GetYaw();
		const ImVec2 at = ScreenPointOf(scene, camera, draggedC);
		harness.SetModifiers(ImGuiMod_Alt);
		harness.Drag(at, ImVec2(at.x + 50.0f, at.y), 5);
		harness.SetModifiers(0);
		harness.Frame();
		CHECK(Near(positionOf(c), draggedC));
		CHECK(std::abs(camera.GetYaw() - yaw) > 0.5f);

		// A drag whose selection goes away before the release (Delete, undo, a remote client) leaves
		// ImGuizmo free: it used to stay "in use" and swallow every later press in the view.
		harness.Frame(30);
		const ImVec2 grab = ScreenPointOf(scene, camera, positionOf(c));
		harness.MoveMouse(grab);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame();
		harness.MoveMouse(ImVec2(grab.x + 20.0f, grab.y));
		fixture.Call("editor.select");
		harness.Frame();
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame(3);
		CHECK_FALSE(ImGuizmo::IsUsingAny());
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "C" }) } });
		harness.Frame(30);
		const glm::vec3 beforeC = positionOf(c);
		const ImVec2 again = ScreenPointOf(scene, camera, beforeC);
		harness.Drag(again, ImVec2(again.x + 40.0f, again.y), 4);
		CHECK(glm::length(positionOf(c) - beforeC) > 0.1f);
	}

	TEST_CASE("Editor UI harness: scale handles scale the selection in one undo entry and move handles never scale")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const UUID a = IdOf(fixture.CreateEntity(Json{ { "name", "A" }, { "preset", "Cube" }, { "position", Json::array({ 0, 0, 0 }) } }));
		const UUID b = IdOf(fixture.CreateEntity(Json{ { "name", "B" }, { "preset", "Cube" }, { "position", Json::array({ 2, 0, 0 }) } }));
		ScopedViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelOf<SceneViewPanel>(harness, "Scene");
		ShowPanel(harness, "Scene");
		const EditorCamera& camera = viewport.Get().GetCamera();
		Scene& world = fixture.GetEditor().GetEditScene();
		EditorState& state = harness.GetUI().GetState();
		auto positionOf = [&world](UUID id) { return world.GetEntityByUUID(id).GetTransform().Translation; };
		auto scaleOf = [&world](UUID id) { return world.GetEntityByUUID(id).GetTransform().Scale; };
		// Entries applied: undone ones stay in the history until a new command replaces them.
		auto historySize = [&fixture]() { return fixture.GetEditor().GetUndo().GetPosition(); };
		const glm::vec3 one(1.0f);

		// The Scale tool's centre square scales uniformly with the mouse's horizontal travel (ImGuizmo: 1%
		// per pixel), and leaves the position alone. It used to change nothing: the handle type was read
		// outside ImGuizmo's ID scope, so every drag counted as a move.
		state.Tool = GizmoTool::Scale;
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "A" }) } });
		harness.Frame(2);
		size_t entries = historySize();
		const ImVec2 centreA = ScreenPointOf(scene, camera, positionOf(a));
		harness.Drag(centreA, ImVec2(centreA.x + 50.0f, centreA.y), 5);
		CHECK(Near(scaleOf(a), glm::vec3(1.5f)));
		CHECK(Near(positionOf(a), glm::vec3(0.0f)));
		REQUIRE(historySize() == entries + 1);
		fixture.Call("editor.undo");
		CHECK(scaleOf(a) == one);

		// One axis: the X handle stretches X only.
		harness.Frame(30); // no double-click with the last press
		const ImVec2 alongX = ScreenDirectionOf(scene, camera, positionOf(a), glm::vec3(1.0f, 0.0f, 0.0f));
		std::optional<ImVec2> handleX = FindGizmoHandle(harness, centreA, alongX, ImGuizmo::MT_SCALE_X);
		ImVec2 outwards = alongX;
		if (!handleX)
		{
			// The gizmo draws an axis on the side that faces the camera.
			outwards = ImVec2(-alongX.x, -alongX.y);
			handleX = FindGizmoHandle(harness, centreA, outwards, ImGuizmo::MT_SCALE_X);
		}
		REQUIRE(handleX);
		entries = historySize();
		harness.Drag(*handleX, ImVec2(handleX->x + outwards.x * 40.0f, handleX->y + outwards.y * 40.0f), 5);
		CHECK(scaleOf(a).x > 1.2f);
		CHECK(Near(glm::vec3(1.0f, scaleOf(a).y, scaleOf(a).z), one));
		CHECK(Near(positionOf(a), glm::vec3(0.0f)));
		REQUIRE(historySize() == entries + 1);
		fixture.Call("editor.undo");
		CHECK(scaleOf(a) == one);

		// Two roots scale together in one entry; in Pivot mode each about its own origin.
		harness.Frame(30);
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "A", "B" }) } });
		harness.Frame(2);
		const UUID active = UUID(fixture.GetEditor().GetSelection().Get().Active);
		const glm::vec3 startB = positionOf(b);
		entries = historySize();
		const ImVec2 centreActive = ScreenPointOf(scene, camera, positionOf(active));
		harness.Drag(centreActive, ImVec2(centreActive.x + 30.0f, centreActive.y), 5);
		CHECK(Near(scaleOf(a), glm::vec3(1.3f)));
		CHECK(Near(scaleOf(b), glm::vec3(1.3f)));
		CHECK(Near(positionOf(a), glm::vec3(0.0f)));
		CHECK(Near(positionOf(b), startB));
		REQUIRE(historySize() == entries + 1);
		fixture.Call("editor.undo");
		CHECK(scaleOf(a) == one);
		CHECK(scaleOf(b) == one);

		// The universal Transform tool's scale handle (past the move arrow) scales too.
		harness.Frame(30);
		state.Tool = GizmoTool::Transform;
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "A" }) } });
		harness.Frame(2);
		std::optional<ImVec2> universalX = FindGizmoHandle(harness, centreA, alongX, ImGuizmo::MT_SCALE_X);
		outwards = alongX;
		if (!universalX)
		{
			outwards = ImVec2(-alongX.x, -alongX.y);
			universalX = FindGizmoHandle(harness, centreA, outwards, ImGuizmo::MT_SCALE_X);
		}
		REQUIRE(universalX);
		entries = historySize();
		harness.Drag(*universalX, ImVec2(universalX->x + outwards.x * 40.0f, universalX->y + outwards.y * 40.0f), 5);
		CHECK(scaleOf(a).x > 1.1f);
		CHECK(Near(glm::vec3(1.0f, scaleOf(a).y, scaleOf(a).z), one));
		CHECK(Near(positionOf(a), glm::vec3(0.0f)));
		REQUIRE(historySize() == entries + 1);
		fixture.Call("editor.undo");
		CHECK(scaleOf(a) == one);

		// A move drag carries the scale over exactly.
		harness.Frame(30);
		state.Tool = GizmoTool::Move;
		harness.Frame(2);
		entries = historySize();
		harness.Drag(centreA, ImVec2(centreA.x + 40.0f, centreA.y), 4);
		CHECK(glm::length(positionOf(a)) > 0.1f);
		CHECK(scaleOf(a) == one);
		CHECK(historySize() == entries + 1);
	}

	TEST_CASE("Editor UI harness: the Scene camera settings take typed numbers the camera allows beyond their sliders")
	{
		Tests::EditorFixture fixture(true, "Empty");
		ScopedViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelOf<SceneViewPanel>(harness, "Scene");
		ShowPanel(harness, "Scene");
		const EditorCamera& camera = viewport.Get().GetCamera();
		// The number of a labelled slider field: just left of its label.
		auto numberOf = [&scene](std::string_view control, const char* label) {
			const std::optional<std::pair<ImVec2, ImVec2>> rect = scene.GetControlRect(control);
			INFO(std::string(control));
			REQUIRE(rect);
			const float right = rect->second.x - ImGui::CalcTextSize(label).x - ImGui::GetStyle().ItemInnerSpacing.x;
			return ImVec2(right - 8.0f, (rect->first.y + rect->second.y) * 0.5f);
		};
		const std::optional<std::pair<ImVec2, ImVec2>> button = scene.GetControlRect("cameraSettings");
		REQUIRE(button);
		harness.Click(Center(*button));
		harness.Frame(2);

		// The wheel takes the fly speed up to EditorCamera::MaxFlySpeed; typing reaches it too (it stopped at
		// the slider's 20).
		harness.Click(numberOf("flySpeed", "Fly Speed"));
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("50");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(camera.GetFlySpeed() == doctest::Approx(50.0f));

		// The field of view takes what the camera accepts (1 to 179 degrees), beyond the slider's 4 to 120.
		harness.Click(numberOf("fieldOfView", "Field of View"));
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("150");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(camera.GetFieldOfView() == doctest::Approx(150.0f));
	}

	TEST_CASE("Editor UI harness: dropping a mesh on the Scene view places it on the ground, also in orthographic views")
	{
		Tests::EditorFixture fixture(true, "Empty");
		ScopedViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		const std::vector<UUID> cube = { UUID(BuiltinAssets::Cube) };
		const std::vector<uint8_t> payload = DragDropPayloads::EncodeAssets(cube);
		harness.SetExtraDraw([&payload]() {
			ImGui::SetNextWindowPos(ImVec2(20.0f, 800.0f));
			ImGui::SetNextWindowSize(ImVec2(160.0f, 60.0f));
			ImGui::Begin("DropSource", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings);
			ImGui::Button("Cube", ImVec2(120.0f, 30.0f));
			if (ImGui::BeginDragDropSource())
			{
				ImGui::SetDragDropPayload(DragDropPayloads::Assets, payload.data(), payload.size());
				ImGui::EndDragDropSource();
			}
			ImGui::End();
		});
		harness.Frame(3);
		SceneViewPanel& scene = PanelOf<SceneViewPanel>(harness, "Scene");
		ShowPanel(harness, "Scene");
		ImGuiWindow* source = ImGui::FindWindowByName("DropSource");
		REQUIRE(source != nullptr);
		const ImVec2 button(source->Pos.x + 70.0f, source->Pos.y + source->Size.y * 0.5f);
		const ImVec2 target = Center(scene.GetViewRect());
		const glm::vec2 pixel(target.x - scene.GetViewRect().first.x, target.y - scene.GetViewRect().first.y);
		auto dropped = [&fixture]() { return fixture.GetEditor().GetEditScene().GetEntityByUUID(UUID(fixture.GetEditor().GetSelection().Get().Active)); };

		harness.Drag(button, target, 10);
		Entity first = dropped();
		REQUIRE(first);
		REQUIRE(first.HasComponent<MeshRendererComponent>());
		CHECK(first.GetComponent<MeshRendererComponent>().Mesh == BuiltinAssets::Cube);
		CHECK(std::abs(first.GetTransform().Translation.y) < 1e-3f);
		CHECK(Near(first.GetTransform().Translation, SceneViewPanel::ComputePlacementPoint(viewport.Get().GetCamera(), pixel)));

		viewport.Get().GetCamera().SetOrthographic(true);
		harness.Frame(2);
		harness.Drag(button, target, 10);
		Entity second = dropped();
		REQUIRE(second);
		CHECK(second.GetUUID() != first.GetUUID());
		CHECK(std::abs(second.GetTransform().Translation.y) < 1e-2f);
		harness.SetExtraDraw({});
	}

	TEST_CASE("Editor UI harness: the game owns input only while playing with the Game view shown and focused")
	{
		Tests::EditorFixture fixture(true, "3DStarter");
		ScopedViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		GameViewPanel& game = PanelOf<GameViewPanel>(harness, "Game");
		InputState& input = fixture.GetEditor().GetPlayInput().GetState();

		// Edit mode: nothing reaches the game, even with the Game view focused.
		ShowPanel(harness, "Game");
		CHECK_FALSE(game.OwnsInput());
		CHECK_FALSE(RouteKey(harness, KeyCode::W));

		// Playing (the Game view takes the focus): keys reach the game and do not navigate the window.
		fixture.Call("play.start");
		harness.Frame(3);
		REQUIRE(game.OwnsInput());
		CHECK(RouteKey(harness, KeyCode::W));
		input.BeginFrame();
		CHECK(input.IsKeyDown(KeyCode::W));
		ImGuiWindow* window = ImGui::FindWindowByName(game.GetWindowName().c_str());
		REQUIRE(window != nullptr);
		CHECK((window->Flags & ImGuiWindowFlags_NoNavInputs) != 0);

		// The focus moves to a panel in another dock node: the view stays visible, but ownership ends and
		// the game's keys are released.
		ShowPanel(harness, "Inspector");
		CHECK(game.IsVisible());
		CHECK_FALSE(game.OwnsInput());
		input.BeginFrame();
		CHECK_FALSE(input.IsKeyDown(KeyCode::W));
		CHECK_FALSE(RouteKey(harness, KeyCode::W));
		CHECK((window->Flags & ImGuiWindowFlags_NoNavInputs) == 0);
		fixture.Call("play.stop");
		harness.Frame(2);
	}

	TEST_CASE("Editor UI harness: the game's cursor lock blinds ImGui, Escape frees it, a click locks it again, a hidden view ends it")
	{
		Tests::EditorFixture fixture(true, "3DStarter");
		ScopedViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		GameViewPanel& game = PanelOf<GameViewPanel>(harness, "Game");
		InputState& input = fixture.GetEditor().GetPlayInput().GetState();
		fixture.Call("play.start");
		harness.Frame(3);
		REQUIRE(game.OwnsInput());

		game.OnCursorRequest(LockedCursor());
		CHECK(harness.m_CursorCaptured);
		CHECK(harness.GetUI().IsCursorCapturedBy(EditorUI::CursorClient::Game));
		CHECK(ImGuiIgnoresMouse()); // the hidden cursor cannot click other panels

		// Escape frees the cursor and still reaches the game; a click into the view locks it again.
		CHECK(RouteKey(harness, KeyCode::Escape));
		CHECK_FALSE(harness.m_CursorCaptured);
		CHECK_FALSE(ImGuiIgnoresMouse());
		harness.Click(Center(game.GetImageRect()));
		CHECK(game.OwnsInput());
		CHECK(harness.m_CursorCaptured);
		CHECK(ImGuiIgnoresMouse());

		// Clicks while locked are the game's (shooting): they neither unfocus the Game view nor end the lock,
		// wherever the hidden cursor is.
		for (const ImVec2 position : { Center(game.GetImageRect()), ImVec2(5.0f, 5.0f), ImVec2(1590.0f, 890.0f) })
		{
			harness.Click(position);
			harness.Frame(2);
			CHECK(game.OwnsInput());
			CHECK(harness.m_CursorCaptured);
		}

		// The Scene tab in front hides the Game view: ownership, the game's keys and the lock end.
		CHECK(RouteKey(harness, KeyCode::W));
		ShowPanel(harness, "Scene");
		CHECK_FALSE(game.IsVisible());
		CHECK_FALSE(game.OwnsInput());
		CHECK_FALSE(harness.m_CursorCaptured);
		CHECK_FALSE(ImGuiIgnoresMouse());
		input.BeginFrame();
		CHECK_FALSE(input.IsKeyDown(KeyCode::W));

		// Back in front, the still-requested lock applies again; closing the view ends it.
		ShowPanel(harness, "Game");
		CHECK(game.OwnsInput());
		CHECK(harness.m_CursorCaptured);
		game.SetOpen(false);
		harness.Frame(2);
		CHECK_FALSE(game.OwnsInput());
		CHECK_FALSE(harness.m_CursorCaptured);
		CHECK_FALSE(ImGuiIgnoresMouse());

		// Stop leaves nothing captured.
		game.SetOpen(true);
		ShowPanel(harness, "Game");
		CHECK(harness.m_CursorCaptured);
		fixture.Call("play.stop");
		harness.Frame(2);
		CHECK_FALSE(harness.m_CursorCaptured);
		CHECK_FALSE(ImGuiIgnoresMouse());
	}

	TEST_CASE("Editor UI harness: a visible Scene view leaves the game's cursor lock alone")
	{
		Tests::EditorFixture fixture(true, "3DStarter");
		ScopedViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		fixture.Call("editor.setLayout", Json{ { "name", "2 by 3" } }); // Scene above Game
		harness.Frame(3);
		SceneViewPanel& scene = PanelOf<SceneViewPanel>(harness, "Scene");
		GameViewPanel& game = PanelOf<GameViewPanel>(harness, "Game");
		fixture.Call("play.start");
		harness.Frame(3);
		REQUIRE(scene.IsVisible());
		REQUIRE(game.OwnsInput());
		game.OnCursorRequest(LockedCursor());
		harness.Frame(5);
		CHECK(harness.m_CursorCaptured);
		CHECK(harness.GetUI().IsCursorCapturedBy(EditorUI::CursorClient::Game));
		CHECK_FALSE(harness.GetUI().IsCursorCapturedBy(EditorUI::CursorClient::SceneCamera));
		fixture.Call("play.stop");
		harness.Frame(2);
		CHECK_FALSE(harness.m_CursorCaptured);
	}

	TEST_CASE("Editor UI harness: Scene view options and the Game resolution live in the viewport service and are saved from it")
	{
		Tests::EditorFixture fixture(true, "3DStarter");
		const GameViewResolution fixed{ GameAspect::Fixed, 640, 480 };
		{
			ScopedViewport viewport(fixture);
			EditorUiHarness harness(fixture, &viewport.Get());
			harness.Frame(3);

			// Remote changes stay while the panels draw (they used to push the view state back every frame).
			ShowPanel(harness, "Scene");
			fixture.Call("view.setOptions", Json{ { "grid", false }, { "shading", "unlit" }, { "colliders", true } });
			harness.Frame(3);
			CHECK_FALSE(viewport.Get().GetSceneViewOptions().Grid);
			CHECK(viewport.Get().GetSceneViewOptions().Shading == SceneShading::Unlit);
			ShowPanel(harness, "Game");
			fixture.Call("view.setGameResolution", Json{ { "width", 640 }, { "height", 480 } });
			harness.Frame(3);
			CHECK(viewport.Get().GetGameResolution() == fixed);
			CHECK(fixture.GetEditor().GetGameViewSize() == glm::uvec2(640, 480));

			harness.GetUI().SaveAll();
			const EditorState saved = EditorState::Load(EditorState::GetFile(fixture.GetProjectDirectory()));
			CHECK_FALSE(saved.SceneOptions.Grid);
			CHECK(saved.SceneOptions.Colliders);
			CHECK(saved.SceneOptions.Shading == SceneShading::Unlit);
			CHECK(saved.GameResolution == fixed);
		}

		// The next editor UI pushes the saved values into its service.
		ScopedViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(2);
		CHECK(viewport.Get().GetSceneViewOptions().Shading == SceneShading::Unlit);
		CHECK_FALSE(viewport.Get().GetSceneViewOptions().Grid);
		CHECK(viewport.Get().GetGameResolution() == fixed);
	}

	TEST_CASE("Editor UI harness: the Console's level and collapse toggles come back from the saved view state")
	{
		Tests::EditorFixture fixture(true, "Empty");
		{
			EditorUiHarness harness(fixture);
			harness.Frame(2);
			harness.GetUI().GetState().ConsoleShowWarnings = false;
			harness.GetUI().GetState().ConsoleCollapse = true;
			harness.GetUI().SaveAll();
		}
		// The Console is made before the project's view state loads, and draws after it.
		EditorUiHarness harness(fixture);
		harness.Frame(2);
		ShowPanel(harness, "Console");
		REQUIRE(harness.GetUI().FindPanel("Console")->IsVisible());
		CHECK_FALSE(harness.GetUI().GetState().ConsoleShowWarnings);
		CHECK(harness.GetUI().GetState().ConsoleCollapse);
		CHECK(harness.GetUI().GetState().ConsoleShowInfo);
	}

	TEST_CASE("Editor UI harness: the Scene tab carries the scene's unsaved marker")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		ImGuiWindow* window = ImGui::FindWindowByName(harness.GetUI().FindPanel("Scene")->GetWindowName().c_str());
		REQUIRE(window != nullptr);
		CHECK((window->Flags & ImGuiWindowFlags_UnsavedDocument) == 0);
		fixture.CreateEntity(Json{ { "name", "Unsaved" } });
		harness.Frame(2);
		CHECK((window->Flags & ImGuiWindowFlags_UnsavedDocument) != 0);
		fixture.Call("scene.save");
		harness.Frame(2);
		CHECK((window->Flags & ImGuiWindowFlags_UnsavedDocument) == 0);
	}

	TEST_CASE("Editor UI harness: the Undo History jumps further than one command's 100 steps")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(2);
		for (int i = 0; i < 130; i++)
			fixture.CreateEntity(Json{ { "name", "Entity " + std::to_string(i) } });
		const UndoSystem& undo = fixture.GetEditor().GetUndo();
		const size_t top = undo.GetPosition();
		REQUIRE(top >= 130);
		UndoHistoryPanel& history = PanelOf<UndoHistoryPanel>(harness, "UndoHistory");

		history.JumpTo(0);
		CHECK(undo.GetPosition() == 0);
		CHECK_FALSE(fixture.GetEditor().GetEditScene().FindEntityByName("Entity 0"));
		history.JumpTo(top);
		CHECK(undo.GetPosition() == top);
		CHECK(fixture.GetEditor().GetEditScene().FindEntityByName("Entity 129"));
		history.JumpTo(top - 120);
		CHECK(undo.GetPosition() == top - 120);
		// Past the end it stops at the end instead of looping.
		history.JumpTo(top + 5);
		CHECK(undo.GetPosition() == top);
	}

	TEST_CASE("Editor UI harness: the Build window's output folder follows the open project")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(2);
		BuildPanel& build = PanelOf<BuildPanel>(harness, "Build");
		const std::filesystem::path first = fixture.GetEditor().GetProjectDirectory();
		CHECK(build.GetOutputDirectory() == BuildPanel::GetDefaultOutputDirectory(first));
		CHECK(FileSystem::ToUTF8(FileSystem::FromUTF8(build.GetOutputDirectory()).filename()) == "Game Build");
		const std::string chosen = FileSystem::ToUTF8(fixture.GetTemporaryDirectory() / "Exports" / "Game");
		build.SetOutputDirectory(chosen);

		// Another project gets its own default (Clean must never empty the first project's export).
		fixture.Call("project.create", Json{ { "path", FileSystem::ToUTF8(fixture.GetTemporaryDirectory() / "Other") }, { "name", "Other" } });
		harness.Frame(2);
		const std::filesystem::path second = fixture.GetEditor().GetProjectDirectory();
		REQUIRE(second != first);
		CHECK(build.GetOutputDirectory() == BuildPanel::GetDefaultOutputDirectory(second));
		CHECK(FileSystem::ToUTF8(FileSystem::FromUTF8(build.GetOutputDirectory()).filename()) == "Other Build");

		// Back in the first project, the folder chosen for it returns.
		fixture.Call("project.open", Json{ { "path", FileSystem::ToUTF8(first) } });
		harness.Frame(2);
		CHECK(build.GetOutputDirectory() == chosen);
	}

	TEST_CASE("Editor UI harness: the Build window's verification frames take every count the export accepts")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(2);
		fixture.Call("editor.openWindow", Json{ { "window", "Build" } });
		harness.Frame(3);
		BuildPanel& build = PanelOf<BuildPanel>(harness, "Build");
		REQUIRE(build.GetVerifyFramesRect());
		const std::pair<ImVec2, ImVec2> field = *build.GetVerifyFramesRect();

		// The slider used to stop at 1,000 frames, the export takes 10,000.
		harness.Click(ImVec2(field.second.x - 8.0f, (field.first.y + field.second.y) * 0.5f));
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("5000");
		harness.PressKey(ImGuiKey_Enter);
		CHECK(build.GetVerifyFrames() == 5000);
		harness.Frame(30); // no double-click with the last press
		harness.Click(ImVec2(field.second.x - 8.0f, (field.first.y + field.second.y) * 0.5f));
		harness.TypeText("50000");
		harness.PressKey(ImGuiKey_Enter);
		CHECK(build.GetVerifyFrames() == static_cast<int>(GameExporter::MaxVerifyFrames));
	}

	TEST_CASE("Editor UI harness: Poly Haven searches on Enter and shows a sky whose resolutions are partly in the project")
	{
		Tests::EditorFixture fixture(true, "Empty");
		auto http = CreateRef<FakeHttp>();
		http->Responses["https://api.polyhaven.com/assets?type=hdris"] = std::string(PolyHavenCatalogue);
		http->Responses["https://api.polyhaven.com/files/sunny_meadow"] = R"({"hdri":{"1k":{"hdr":{"url":"https://dl.polyhaven.org/sunny_1k.hdr","size":1048576,"md5":"x"}},"2k":{"hdr":{"url":"https://dl.polyhaven.org/sunny_2k.hdr","size":4194304,"md5":"y"}}}})";
		fixture.GetEditor().SetHttpClient(http);
		fixture.GetEditor().SetCacheDirectory(fixture.GetTemporaryDirectory() / "Cache");
		// The 2k file is already in the project: hdri.info lists it in "downloaded" (an array of paths).
		REQUIRE(FileSystem::CreateDirectories(fixture.GetProjectDirectory() / "Assets" / "HDRI").IsOk());
		REQUIRE(FileSystem::WriteTextAtomic(fixture.GetProjectDirectory() / "Assets" / "HDRI" / "sunny_meadow_2k.hdr", "#?RADIANCE").IsOk());

		EditorUiHarness harness(fixture);
		harness.Frame(2);
		const std::string name = harness.GetUI().FindPanel("PolyHaven")->GetWindowName();
		harness.SetExtraDraw([&name]() {
			ImGui::SetWindowPos(name.c_str(), ImVec2(300.0f, 100.0f));
			ImGui::SetWindowSize(name.c_str(), ImVec2(900.0f, 600.0f));
		});
		ShowPanel(harness, "PolyHaven");
		harness.SetExtraDraw({});
		harness.Frame();
		ImGuiWindow* window = ImGui::FindWindowByName(name.c_str());
		REQUIRE(window != nullptr);
		ImGuiWindow* toolbar = FindChildWindow(window, "toolbar");
		REQUIRE(toolbar != nullptr);

		// Typing and Enter in the search field search (Enter alone used to do nothing).
		harness.Click(ImVec2(toolbar->DC.CursorStartPos.x + 60.0f, toolbar->DC.CursorStartPos.y + 8.0f));
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("sunny");
		CHECK(http->Requests.empty());
		harness.PressKey(ImGuiKey_Enter);
		CHECK_FALSE(http->Requests.empty());

		// Selecting the result reads hdri.info; its details draw (the "downloaded" array used to throw).
		ImGuiWindow* results = FindChildWindow(window, "results");
		REQUIRE(results != nullptr);
		harness.Click(ImVec2(results->DC.CursorStartPos.x + 40.0f, results->DC.CursorStartPos.y + 6.0f));
		harness.Frame(3);
		CHECK(std::find(http->Requests.begin(), http->Requests.end(), "https://api.polyhaven.com/files/sunny_meadow") != http->Requests.end());
		CHECK(FindChildWindow(window, "details") != nullptr);
	}
}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU editor UI harness: an audio clip dropped on an entity in the Scene view becomes its Audio Source's clip, also when it has one")
	{
		// Picking the entity under the drop needs the scene renderer.
		Tests::GpuTestScope scope;
		Tests::EditorFixture fixture(true, "Empty");
		fixture.Call("asset.import", Json{ { "source", (Tests::GetTestAssetsDirectory() / "Audio" / "tone.ogg").generic_string() }, { "folder", "Assets/Audio" } });
		const AssetRecord* clipRecord = AssetManager::GetActive().GetRegistry().FindByExactPath("Assets/Audio/tone.ogg");
		REQUIRE(clipRecord);
		const AssetHandle clip = clipRecord->Handle;
		const std::string speaker = fixture.CreateEntity(Json{ { "name", "Speaker" }, { "preset", "Cube" }, { "components", Json{ { "AudioSource", Json::object() } } } });
		const std::string crate = fixture.CreateEntity(Json{ { "name", "Crate" }, { "preset", "Cube" }, { "position", Json::array({ 3, 0, 0 }) } });
		const std::string drum = fixture.CreateEntity(Json{ { "name", "Drum" }, { "preset", "Cube" }, { "position", Json::array({ -3, 0, 0 }) } });
		ScopedViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		std::vector<uint8_t> payload = DragDropPayloads::EncodeAssets(std::vector<UUID>{ UUID(clip) });
		harness.SetExtraDraw([&payload]() {
			ImGui::SetNextWindowPos(ImVec2(20.0f, 800.0f));
			ImGui::SetNextWindowSize(ImVec2(160.0f, 60.0f));
			ImGui::Begin("DropSource", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings);
			ImGui::Button("Clip", ImVec2(120.0f, 30.0f));
			if (ImGui::BeginDragDropSource())
			{
				ImGui::SetDragDropPayload(DragDropPayloads::Assets, payload.data(), payload.size());
				ImGui::EndDragDropSource();
			}
			ImGui::End();
		});
		harness.Frame(3);
		SceneViewPanel& scene = PanelOf<SceneViewPanel>(harness, "Scene");
		ShowPanel(harness, "Scene");
		fixture.Call("view.frame", Json{ { "entities", Json::array({ speaker, crate, drum }) } });
		harness.Frame(2);
		ImGuiWindow* source = ImGui::FindWindowByName("DropSource");
		REQUIRE(source != nullptr);
		const ImVec2 button(source->Pos.x + 70.0f, source->Pos.y + source->Size.y * 0.5f);
		const EditorCamera& camera = viewport.Get().GetCamera();
		auto clipOf = [&fixture](const std::string& entity) { return fixture.Component(entity, "AudioSource")["Clip"]; };

		// The speaker has an Audio Source already: the clip replaces its clip (the drop used to do nothing).
		size_t entries = fixture.GetEditor().GetUndo().GetPosition();
		harness.Drag(button, ScreenPointOf(scene, camera, glm::vec3(0.0f)), 10);
		harness.Frame(2);
		CHECK(clipOf(speaker) == "Assets/Audio/tone.ogg");
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 1);
		fixture.Call("editor.undo");
		CHECK(clipOf(speaker).is_null());

		// The crate has none: it gets one playing the clip.
		harness.Frame(30);
		entries = fixture.GetEditor().GetUndo().GetPosition();
		harness.Drag(button, ScreenPointOf(scene, camera, glm::vec3(3.0f, 0.0f, 0.0f)), 10);
		harness.Frame(2);
		CHECK(clipOf(crate) == "Assets/Audio/tone.ogg");
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 1);

		// Two clips at once on an entity without one: the first adds an Audio Source, the second becomes its
		// clip; one undo entry for the drop.
		fixture.Call("asset.duplicate", Json{ { "asset", "Assets/Audio/tone.ogg" } });
		const AssetRecord* copyRecord = AssetManager::GetActive().GetRegistry().FindByExactPath("Assets/Audio/tone 1.ogg");
		REQUIRE(copyRecord);
		payload = DragDropPayloads::EncodeAssets(std::vector<UUID>{ UUID(clip), UUID(copyRecord->Handle) });
		harness.Frame(30);
		entries = fixture.GetEditor().GetUndo().GetPosition();
		harness.Drag(button, ScreenPointOf(scene, camera, glm::vec3(-3.0f, 0.0f, 0.0f)), 10);
		harness.Frame(2);
		CHECK(clipOf(drum) == "Assets/Audio/tone 1.ogg");
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 1);
		harness.SetExtraDraw({});
	}
}
