#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Panels/InspectorPanel.h"
#include "Panels/Models/RectTransformModel.h"
#include "UI/EditorUI.h"
#include "Viewport/EditorViewportService.h"

#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/RectLayout.h"
#include "Melaphyre/UI/UIComponents.h"
#include "Melaphyre/UI/UISystem.h"

#include <string>
#include <utility>

// ui.* commands, the RectTransform model behind them, the Inspector's RectTransform card, the UI create
// menus' parameters and the Scene view's UI and 2D options (Docs/Design/UI.md §12).

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	void Undo(Tests::EditorFixture& fixture)
	{
		CHECK(fixture.Call("editor.undo")["undone"].size() == 1);
	}

	void Redo(Tests::EditorFixture& fixture)
	{
		CHECK(fixture.Call("editor.redo")["redone"].size() == 1);
	}

	RectTransformComponent CenteredRect(const glm::vec2& size)
	{
		RectTransformComponent rect;
		rect.AnchorMin = glm::vec2(0.5f);
		rect.AnchorMax = glm::vec2(0.5f);
		rect.Pivot = glm::vec2(0.5f);
		rect.SizeDelta = size;
		return rect;
	}

	bool SameRect(const UIRect& a, const UIRect& b)
	{
		return glm::all(glm::lessThan(glm::abs(a.Min - b.Min), glm::vec2(1e-3f))) && glm::all(glm::lessThan(glm::abs(a.Max - b.Max), glm::vec2(1e-3f)));
	}

	// A 1000 x 500 Game view with a constant-pixel canvas: canvas units are screen pixels.
	std::string MakeCanvas(Tests::EditorFixture& fixture)
	{
		fixture.GetEditor().SetGameViewSize(1000, 500);
		const std::string canvas = fixture.Call("ui.create", Json{ { "kind", "Canvas" } })["id"].get<std::string>();
		fixture.Call("component.set", Json{ { "entities", Json::array({ canvas }) }, { "component", "Canvas" }, { "values", Json{ { "ScaleMode", "ConstantPixelSize" } } } });
		return canvas;
	}

	// The element's screen rectangle from ui.layout.
	Json LayoutRect(Tests::EditorFixture& fixture, const std::string& entity)
	{
		const Json layout = fixture.Call("ui.layout", Json{ { "entities", Json::array({ entity }) } });
		REQUIRE(layout["elements"].size() == 1);
		return layout["elements"][0]["rect"];
	}

	template<typename T>
	T& GetPanel(EditorUiHarness& harness, std::string_view id)
	{
		T* panel = dynamic_cast<T*>(harness.GetUI().FindPanel(id));
		REQUIRE(panel);
		return *panel;
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: the RectTransform model applies Unity's anchor presets and the Inspector's values")
	{
		CHECK(RectTransformModel::GetPresetNames().size() == 16);
		REQUIRE(RectTransformModel::ParsePreset("TopLeft"));
		CHECK(*RectTransformModel::ParsePreset("TopLeft") == AnchorPreset{ AnchorPresetAxis::Start, AnchorPresetAxis::Start });
		CHECK(RectTransformModel::GetPresetName(AnchorPreset{ AnchorPresetAxis::End, AnchorPresetAxis::Stretch }) == "StretchRight");
		CHECK(RectTransformModel::GetPresetName(AnchorPreset{ AnchorPresetAxis::Stretch, AnchorPresetAxis::Center }) == "MiddleStretch");
		CHECK_FALSE(RectTransformModel::ParsePreset("Centre"));
		CHECK(RectTransformModel::FindPreset(glm::vec2(0.0f), glm::vec2(1.0f)) == AnchorPreset{ AnchorPresetAxis::Stretch, AnchorPresetAxis::Stretch });
		CHECK_FALSE(RectTransformModel::FindPreset(glm::vec2(0.2f, 0.0f), glm::vec2(0.2f, 0.0f)));
		CHECK(RectTransformModel::GetPresetPivot(AnchorPreset{ AnchorPresetAxis::End, AnchorPresetAxis::Stretch }) == glm::vec2(1.0f, 0.5f));

		// A 200 x 100 rect in the middle of a 1000 x 500 parent: x 400..600, y 200..300.
		const UIRect parent{ glm::vec2(0.0f), glm::vec2(1000.0f, 500.0f) };
		const RectTransformComponent start = CenteredRect(glm::vec2(200.0f, 100.0f));
		const UIRect middle = RectLayout::ResolveRect(start, parent);
		CHECK(SameRect(middle, UIRect{ glm::vec2(400.0f, 200.0f), glm::vec2(600.0f, 300.0f) }));

		// Plain: the anchors move, the rect stays. Shift: the pivot too. Alt: onto the anchors.
		RectTransformComponent rect = start;
		RectTransformModel::ApplyPreset(rect, parent, *RectTransformModel::ParsePreset("TopLeft"), false, false);
		CHECK(rect.AnchorMin == glm::vec2(0.0f));
		CHECK(rect.AnchorMax == glm::vec2(0.0f));
		CHECK(rect.Pivot == glm::vec2(0.5f));
		CHECK(SameRect(RectLayout::ResolveRect(rect, parent), middle));
		rect = start;
		RectTransformModel::ApplyPreset(rect, parent, *RectTransformModel::ParsePreset("BottomRight"), true, false);
		CHECK(rect.Pivot == glm::vec2(1.0f));
		CHECK(SameRect(RectLayout::ResolveRect(rect, parent), middle));
		rect = start;
		RectTransformModel::ApplyPreset(rect, parent, *RectTransformModel::ParsePreset("TopLeft"), true, true);
		CHECK(SameRect(RectLayout::ResolveRect(rect, parent), UIRect{ glm::vec2(0.0f), glm::vec2(200.0f, 100.0f) }));
		rect = start;
		RectTransformModel::ApplyPreset(rect, parent, *RectTransformModel::ParsePreset("StretchAll"), false, true);
		CHECK(SameRect(RectLayout::ResolveRect(rect, parent), parent));
		rect = start;
		RectTransformModel::ApplyPreset(rect, parent, *RectTransformModel::ParsePreset("TopStretch"), false, true);
		CHECK(SameRect(RectLayout::ResolveRect(rect, parent), UIRect{ glm::vec2(0.0f, -50.0f), glm::vec2(1000.0f, 50.0f) }));

		// Position and size of meeting anchors; edges of stretched ones.
		rect = start;
		RectEdit edit;
		edit.X = 10.0f;
		edit.Width = 300.0f;
		RectTransformModel::ApplyEdit(rect, parent, edit);
		CHECK(rect.AnchoredPosition.x == 10.0f);
		CHECK(rect.SizeDelta.x == 300.0f);
		CHECK(RectTransformModel::GetSize(rect, parent) == glm::vec2(300.0f, 100.0f));
		CHECK_FALSE(RectTransformModel::IsStretched(rect, 0));

		rect.AnchorMin.x = 0.0f;
		rect.AnchorMax.x = 1.0f;
		CHECK(RectTransformModel::IsStretched(rect, 0));
		edit = {};
		edit.Width = 300.0f;
		RectTransformModel::ApplyEdit(rect, parent, edit);
		CHECK(rect.SizeDelta.x == -700.0f);
		CHECK(RectTransformModel::GetSize(rect, parent).x == 300.0f);
		edit = {};
		edit.Left = 20.0f;
		edit.Right = 30.0f;
		RectTransformModel::ApplyEdit(rect, parent, edit);
		const UIRect inset = RectLayout::ResolveRect(rect, parent);
		CHECK(inset.Min.x == doctest::Approx(20.0f));
		CHECK(inset.Max.x == doctest::Approx(970.0f));
		CHECK(RectTransformModel::GetEdges(rect).x == doctest::Approx(20.0f));
		CHECK(RectTransformModel::GetEdges(rect).z == doctest::Approx(30.0f));
	}

	TEST_CASE("Editor: ui.create makes standard elements, a canvas when the scene has none, and undo removes both")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string before = fixture.SerializeScene();
		const Json button = fixture.Call("ui.create", Json{ { "kind", "Button" }, { "text", "Play" }, { "select", true } });
		CHECK(button["path"] == "/Canvas/Button");
		REQUIRE(button.contains("canvas"));
		CHECK(button["canvas"]["path"] == "/Canvas");
		CHECK(fixture.Component("/Canvas/Button/Label", "TextRenderer")["Text"] == "Play");
		CHECK(fixture.Component("/Canvas", "Canvas")["SortOrder"] == 0);
		CHECK(fixture.GetEditor().GetSelection().Get().Entities.size() == 1);

		// Later elements join the first canvas.
		const Json toggle = fixture.Call("ui.create", Json{ { "kind", "Toggle" }, { "name", "Sound" }, { "isOn", false } });
		CHECK(toggle["path"] == "/Canvas/Sound");
		CHECK_FALSE(toggle.contains("canvas"));
		CHECK(fixture.Component("/Canvas/Sound", "Toggle")["IsOn"] == false);
		fixture.Call("ui.create", Json{ { "kind", "Slider" }, { "parent", "/Canvas" }, { "name", "Volume" }, { "minValue", 10 }, { "maxValue", 20 }, { "value", 50 } });
		CHECK(fixture.Component("/Canvas/Volume", "Slider")["Value"] == 20);
		fixture.Call("ui.create", Json{ { "kind", "Image" }, { "name", "Dot" }, { "sprite", "Builtin/Circle" } });
		CHECK(fixture.Component("/Canvas/Dot", "Image")["Sprite"] == "Builtin/Circle");
		fixture.Call("ui.create", Json{ { "kind", "Canvas" }, { "name", "Overlay" }, { "sortOrder", 5 } });
		CHECK(fixture.Component("/Overlay", "Canvas")["SortOrder"] == 5);

		fixture.CreateEntity(Json{ { "name", "Plain" } });
		fixture.Fail("ui.create", Json{ { "kind", "Panel" }, { "parent", "Plain" } }, ErrorCode::InvalidValue);
		fixture.Fail("ui.create", Json{ { "kind", "Image" }, { "sprite", "Builtin/Cube" } }, ErrorCode::TypeMismatch);
		fixture.Fail("ui.create", Json{ { "kind", "Image" }, { "name", "A/B" } }, ErrorCode::InvalidValue);
		fixture.Fail("ui.create", Json{ { "kind", "Dropdown" } }, ErrorCode::InvalidParams);

		// One undo entry per element; the first one also made the canvas.
		for (int i = 0; i < 6; i++)
			Undo(fixture);
		CHECK(fixture.SerializeScene() == before);
		Redo(fixture);
		CHECK(fixture.Component("/Canvas/Button/Label", "TextRenderer")["Text"] == "Play");
	}

	TEST_CASE("Editor: ui.create makes buttons without a label, and images, buttons and panels with a picture")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.Call("ui.create", Json{ { "kind", "Button" }, { "text", "" }, { "name", "Bare" } });
		CHECK(fixture.Call("entity.get", Json{ { "entity", "/Canvas/Bare" } })["children"].empty());
		fixture.Call("ui.create", Json{ { "kind", "Toggle" }, { "text", "" }, { "name", "Switch" } });
		CHECK(fixture.Call("entity.get", Json{ { "entity", "/Canvas/Switch" } })["children"].size() == 1); // the box
		fixture.Call("ui.create", Json{ { "kind", "Text" }, { "text", "" }, { "name", "Empty" } });
		CHECK(fixture.Component("/Canvas/Empty", "TextRenderer")["Text"] == "");
		// Without the parameter: the defaults.
		fixture.Call("ui.create", Json{ { "kind", "Button" }, { "name", "Default" } });
		CHECK(fixture.Component("/Canvas/Default/Label", "TextRenderer")["Text"] == "Button");
		CHECK(fixture.Component("/Canvas/Default", "Image")["Sprite"] == "Builtin/RoundedRect");

		fixture.Call("ui.create", Json{ { "kind", "Button" }, { "name", "Icon" }, { "text", "" }, { "texture", "Builtin/White" } });
		Json image = fixture.Component("/Canvas/Icon", "Image");
		CHECK(image["Texture"] == "Builtin/White");
		CHECK(image["Sprite"].is_null());
		CHECK(image["Color"] == Json::array({ 1, 1, 1, 1 }));
		fixture.Call("ui.create", Json{ { "kind", "Panel" }, { "name", "Round" }, { "sprite", "Builtin/Circle" } });
		image = fixture.Component("/Canvas/Round", "Image");
		CHECK(image["Sprite"] == "Builtin/Circle");
		CHECK(image["Type"] == "Sliced");
		fixture.Call("ui.create", Json{ { "kind", "Image" }, { "name", "Picture" }, { "texture", "Builtin/White" } });
		image = fixture.Component("/Canvas/Picture", "Image");
		CHECK(image["Texture"] == "Builtin/White");
		CHECK(image["PreserveAspect"] == true);

		fixture.Fail("ui.create", Json{ { "kind", "Image" }, { "texture", "Builtin/White" }, { "sprite", "Builtin/Circle" } }, ErrorCode::InvalidValue);
		fixture.Fail("ui.create", Json{ { "kind", "Image" }, { "texture", "Builtin/Circle" } }, ErrorCode::TypeMismatch);
		fixture.Fail("ui.create", Json{ { "kind", "Slider" }, { "texture", "Builtin/White" } }, ErrorCode::InvalidValue);
	}

	TEST_CASE("Editor: ui.setAnchors and ui.setRect edit rects like the Inspector, at the Game view's resolution")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string canvas = MakeCanvas(fixture);
		const std::string button = fixture.Call("ui.create", Json{ { "kind", "Button" }, { "parent", canvas } })["id"].get<std::string>();
		// 320 x 72 in the middle of the 1000 x 500 canvas.
		CHECK(LayoutRect(fixture, button) == Json::array({ 340, 214, 320, 72 }));
		const Json layout = fixture.Call("ui.layout");
		REQUIRE(layout["canvases"].size() == 1);
		CHECK(layout["canvases"][0]["size"] == Json::array({ 1000, 500 }));
		CHECK(layout["canvases"][0]["scaleFactor"] == 1);
		CHECK(layout["screen"] == Json::array({ 1000, 500 }));
		CHECK(fixture.Call("ui.layout", Json{ { "width", 2000 }, { "height", 1000 } })["canvases"][0]["size"] == Json::array({ 2000, 1000 }));

		// A preset keeps the rect; Shift and Alt move the pivot and the element.
		Json result = fixture.Call("ui.setAnchors", Json{ { "entities", Json::array({ button }) }, { "preset", "TopLeft" } });
		CHECK(result["rects"][0]["anchorMin"] == Json::array({ 0, 0 }));
		CHECK(result["rects"][0]["anchoredPosition"] == Json::array({ 500, 250 }));
		CHECK(LayoutRect(fixture, button) == Json::array({ 340, 214, 320, 72 }));
		fixture.Call("ui.setAnchors", Json{ { "entities", Json::array({ button }) }, { "preset", "TopLeft" }, { "setPivot", true }, { "setPosition", true } });
		CHECK(LayoutRect(fixture, button) == Json::array({ 0, 0, 320, 72 }));
		fixture.Call("ui.setAnchors", Json{ { "entities", Json::array({ button }) }, { "preset", "StretchAll" }, { "setPosition", true } });
		CHECK(LayoutRect(fixture, button) == Json::array({ 0, 0, 1000, 500 }));

		// Edges on stretched axes, then anchors that meet again (the rect stays), then position and size.
		fixture.Call("ui.setRect", Json{ { "entities", Json::array({ button }) }, { "left", 10 }, { "top", 20 }, { "right", 30 }, { "bottom", 40 } });
		CHECK(LayoutRect(fixture, button) == Json::array({ 10, 20, 960, 440 }));
		fixture.Call("ui.setAnchors", Json{ { "entities", Json::array({ button }) }, { "anchorMin", Json::array({ 0.5, 0.5 }) }, { "anchorMax", Json::array({ 0.5, 0.5 }) }, { "pivot", Json::array({ 0.5, 0.5 }) } });
		CHECK(LayoutRect(fixture, button) == Json::array({ 10, 20, 960, 440 }));
		result = fixture.Call("ui.setRect", Json{ { "entities", Json::array({ button }) }, { "x", 0 }, { "y", 0 }, { "width", 100 }, { "height", 50 } });
		CHECK(result["rects"][0]["sizeDelta"] == Json::array({ 100, 50 }));
		CHECK(LayoutRect(fixture, button) == Json::array({ 450, 225, 100, 50 }));

		// One axis only; keepRect false sets the values as they are.
		fixture.Call("ui.setAnchors", Json{ { "entities", Json::array({ button }) }, { "anchorMax", Json::array({ 1, 0 }) }, { "axis", 0 } });
		CHECK(fixture.Component(button, "RectTransform")["AnchorMax"] == Json::array({ 1, 0.5 }));
		CHECK(LayoutRect(fixture, button) == Json::array({ 450, 225, 100, 50 }));
		fixture.Call("ui.setAnchors", Json{ { "entities", Json::array({ button }) }, { "pivot", Json::array({ 0, 0 }) }, { "keepRect", false } });
		CHECK(fixture.Component(button, "RectTransform")["Pivot"] == Json::array({ 0, 0 }));

		// Undo restores the rect; nothing changes when a value is refused.
		Undo(fixture);
		CHECK(fixture.Component(button, "RectTransform")["Pivot"] == Json::array({ 0.5, 0.5 }));
		fixture.CreateEntity(Json{ { "name", "Plain" } });
		const std::string state = fixture.SerializeScene();
		fixture.Fail("ui.setAnchors", Json{ { "entities", Json::array({ button }) }, { "preset", "TopLeft" }, { "pivot", Json::array({ 0, 0 }) } }, ErrorCode::InvalidValue);
		fixture.Fail("ui.setAnchors", Json{ { "entities", Json::array({ button }) } }, ErrorCode::InvalidValue);
		// Anchor Max is (1, 0.5) here: a minimum of 0.9 on y would pass it.
		fixture.Fail("ui.setAnchors", Json{ { "entities", Json::array({ button }) }, { "anchorMin", Json::array({ 0.2, 0.9 }) } }, ErrorCode::InvalidValue);
		fixture.Fail("ui.setAnchors", Json{ { "entities", Json::array({ button }) }, { "preset", "Centre" } }, ErrorCode::InvalidParams);
		fixture.Fail("ui.setRect", Json{ { "entities", Json::array({ button }) } }, ErrorCode::InvalidValue);
		fixture.Fail("ui.setRect", Json{ { "entities", Json::array({ button }) }, { "width", -5 } }, ErrorCode::InvalidValue);
		fixture.Fail("ui.setRect", Json{ { "entities", Json::array({ button, "Plain" }) }, { "x", 1 } }, ErrorCode::ComponentMissing);
		CHECK(fixture.SerializeScene() == state);

		// Elements outside every canvas are reported, not laid out.
		const Json missing = fixture.Call("ui.layout", Json{ { "entities", Json::array({ "Plain" }) } });
		CHECK(missing["elements"].empty());
		CHECK(missing["missing"][0]["name"] == "Plain");
	}

	TEST_CASE("Editor: component methods lay canvases out at the Game view's size in edit mode, like ui.layout")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string canvas = MakeCanvas(fixture);
		const std::string button = fixture.Call("ui.create", Json{ { "kind", "Button" }, { "parent", canvas } })["id"].get<std::string>();
		// Not playing: the scripting host has no screen size, the UI host still uses the Game view's.
		CHECK_FALSE(fixture.GetEditor().IsPlaying());
		CHECK(UISystem::GetScreenSize() == glm::uvec2(1000, 500));
		const Json rect = fixture.Call("component.call", Json{ { "entity", button }, { "component", "RectTransform" }, { "method", "GetScreenRect" } })["result"];
		CHECK(rect == LayoutRect(fixture, button));
		CHECK(rect == Json::array({ 340, 214, 320, 72 }));
		fixture.GetEditor().SetGameViewSize(640, 480);
		CHECK(fixture.Call("component.call", Json{ { "entity", canvas }, { "component", "Canvas" }, { "method", "GetSize" } })["result"] == Json::array({ 640, 480 }));
	}

	TEST_CASE("Editor: entity.create makes sprites and the UI menus pick their parent")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.Call("entity.create", Json{ { "name", "Hero" }, { "preset", "Sprite" } });
		CHECK(fixture.Component("Hero", "SpriteRenderer")["Sprite"] == "Builtin/Square");

		const std::string canvas = MakeCanvas(fixture);
		const std::string plain = fixture.CreateEntity(Json{ { "name", "Plain" } });
		EditorUiHarness harness(fixture);
		const auto id = [](const std::string& text) { return UUID(std::stoull(text)); };
		CHECK(harness.GetUI().MakeCreateUIParams("Button", id(canvas)) == Json{ { "kind", "Button" }, { "select", true }, { "parent", canvas } });
		CHECK(harness.GetUI().MakeCreateUIParams("Slider", id(plain)) == Json{ { "kind", "Slider" }, { "select", true } });
		CHECK(harness.GetUI().MakeCreateUIParams("Text", UUID(0)) == Json{ { "kind", "Text" }, { "select", true } });
	}

	TEST_CASE("Editor UI harness: the Inspector's RectTransform card applies presets with Shift and Alt and drags sizes")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string canvas = MakeCanvas(fixture);
		const std::string button = fixture.Call("ui.create", Json{ { "kind", "Button" }, { "parent", canvas }, { "select", true } })["id"].get<std::string>();
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		const RectTransformDrawer& drawer = inspector.GetRectTransformDrawer();
		// UI elements show the RectTransform card instead of the Transform card.
		REQUIRE(drawer.GetRowRect("Pos X"));
		CHECK(drawer.GetRowRect("Width"));
		CHECK(drawer.GetRowRect("Anchor Min"));
		CHECK(drawer.GetRowRect("Rotation"));
		CHECK_FALSE(drawer.GetRowRect("Left"));
		CHECK_FALSE(inspector.GetRowRect("Transform/Translation"));
		harness.SweepMouse();

		// The preset grid: Shift+Alt on Top Left pins the element to the corner.
		REQUIRE(drawer.GetPresetButtonRect());
		harness.Click(Center(*drawer.GetPresetButtonRect()));
		harness.Frame(2);
		REQUIRE(drawer.GetPresetCellRect("TopLeft"));
		harness.Click(Center(*drawer.GetPresetCellRect("TopLeft")), ImGuiMod_Shift | ImGuiMod_Alt);
		harness.Frame(2);
		const Json rect = fixture.Component(button, "RectTransform");
		CHECK(rect["AnchorMin"] == Json::array({ 0, 0 }));
		CHECK(rect["Pivot"] == Json::array({ 0, 0 }));
		CHECK(rect["AnchoredPosition"] == Json::array({ 0, 0 }));
		CHECK(LayoutRect(fixture, button) == Json::array({ 0, 0, 320, 72 }));

		// Dragging Width is one undo entry.
		harness.Frame(30);
		REQUIRE(drawer.GetRowRect("Width"));
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();
		const std::pair<ImVec2, ImVec2> width = *drawer.GetRowRect("Width");
		harness.Drag(Center(width), ImVec2(Center(width).x + 60.0f, Center(width).y));
		CHECK(fixture.Component(button, "RectTransform")["SizeDelta"][0].get<double>() > 320.0);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);

		// Stretched axes show the distances of the edges.
		fixture.Call("ui.setAnchors", Json{ { "entities", Json::array({ button }) }, { "preset", "StretchAll" } });
		harness.Frame(3);
		CHECK(drawer.GetRowRect("Left"));
		CHECK(drawer.GetRowRect("Bottom"));
		CHECK_FALSE(drawer.GetRowRect("Pos X"));
	}

	TEST_CASE("Editor: the Scene view's 2D mode looks down -Z orthographically and gives the 3D view back")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorViewportService viewport(fixture.GetEditor());
		fixture.GetEditor().SetViewportService(&viewport);
		fixture.Call("view.setCamera", Json{ { "rotation", Json::array({ -30, 45, 0 }) }, { "orthographic", false } });

		Json options = fixture.Call("view.setOptions", Json{ { "mode2D", true } })["options"];
		CHECK(options["mode2D"] == true);
		CHECK(options["ui"] == true);
		Json camera = fixture.Call("view.getCamera");
		CHECK(camera["orthographic"] == true);
		CHECK(camera["rotation"][0].get<double>() == doctest::Approx(0.0));
		CHECK(camera["rotation"][1].get<double>() == doctest::Approx(0.0));

		options = fixture.Call("view.setOptions", Json{ { "mode2D", false }, { "ui", false } })["options"];
		CHECK(options["mode2D"] == false);
		CHECK(options["ui"] == false);
		camera = fixture.Call("view.getCamera");
		CHECK(camera["orthographic"] == false);
		CHECK(camera["rotation"][0].get<double>() == doctest::Approx(-30.0));
		CHECK(camera["rotation"][1].get<double>() == doctest::Approx(45.0));
		fixture.GetEditor().SetViewportService(nullptr);
	}
}
