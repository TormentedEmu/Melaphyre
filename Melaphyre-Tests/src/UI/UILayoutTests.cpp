#include <doctest/doctest.h>

#include "Melaphyre/Scene/ComponentRegistration.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIDrawList.h"
#include "Melaphyre/UI/UILayout.h"

#include <string>
#include <vector>

using namespace Melaphyre;

// Resolving the canvases of a scene (Docs/Design/UI.md §5.3): scale, hierarchy, layout groups, masks.

namespace {

	Entity AddCanvas(Scene& scene, const std::string& name, int32_t sortOrder = 0)
	{
		Entity canvas = scene.CreateEntity(name);
		canvas.AddComponent<CanvasComponent>().SortOrder = sortOrder;
		canvas.AddComponent<RectTransformComponent>();
		return canvas;
	}

	Entity AddElement(Scene& scene, Entity parent, const std::string& name, glm::vec2 anchorMin, glm::vec2 anchorMax, glm::vec2 pivot, glm::vec2 position, glm::vec2 sizeDelta)
	{
		Entity entity = scene.CreateEntity(name, parent);
		RectTransformComponent& rect = entity.AddComponent<RectTransformComponent>();
		rect.AnchorMin = anchorMin;
		rect.AnchorMax = anchorMax;
		rect.Pivot = pivot;
		rect.AnchoredPosition = position;
		rect.SizeDelta = sizeDelta;
		return entity;
	}

	UIRect ScreenRect(const UILayout& layout, Entity entity)
	{
		const UIElement* element = layout.Find(entity.GetHandle());
		REQUIRE(element);
		return layout.GetScreenBounds(*element);
	}

	void CheckRect(const UIRect& rect, glm::vec2 min, glm::vec2 max)
	{
		CHECK(rect.Min.x == doctest::Approx(min.x).epsilon(1e-4));
		CHECK(rect.Min.y == doctest::Approx(min.y).epsilon(1e-4));
		CHECK(rect.Max.x == doctest::Approx(max.x).epsilon(1e-4));
		CHECK(rect.Max.y == doctest::Approx(max.y).epsilon(1e-4));
	}

}

TEST_SUITE("UI")
{
	TEST_CASE("UILayout: a canvas scales from its reference resolution to the screen")
	{
		RegisterAllComponents();
		Scene scene("Layout");
		Entity canvas = AddCanvas(scene, "Canvas");
		canvas.GetComponent<CanvasComponent>().MatchWidthOrHeight = 1.0f; // follow the height
		// 200 x 100 reference units, 40 in from the top-right corner.
		Entity panel = AddElement(scene, canvas, "Panel", { 1.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 0.0f }, { -40.0f, 40.0f }, { 200.0f, 100.0f });

		UILayout layout;
		layout.Resolve(scene, { 1920, 1080 });
		REQUIRE(layout.GetCanvases().size() == 1);
		CHECK(layout.GetCanvases()[0].ScaleFactor == doctest::Approx(1.0f));
		CheckRect(ScreenRect(layout, panel), { 1680.0f, 40.0f }, { 1880.0f, 140.0f });

		// 4K doubles everything; the corner stays the corner.
		layout.Resolve(scene, { 3840, 2160 });
		CHECK(layout.GetCanvases()[0].ScaleFactor == doctest::Approx(2.0f));
		CheckRect(ScreenRect(layout, panel), { 3360.0f, 80.0f }, { 3760.0f, 280.0f });

		// 4:3 at 1024 x 768 (match height): scale 768 / 1080, the panel keeps its distance from the corner.
		layout.Resolve(scene, { 1024, 768 });
		const float scale = 768.0f / 1080.0f;
		CHECK(layout.GetCanvases()[0].Size.x == doctest::Approx(1024.0f / scale));
		CheckRect(ScreenRect(layout, panel), { 1024.0f - 240.0f * scale, 40.0f * scale }, { 1024.0f - 40.0f * scale, 140.0f * scale });

		// The canvas root covers the screen; nothing resolves for an empty screen.
		CheckRect(ScreenRect(layout, canvas), { 0.0f, 0.0f }, { 1024.0f, 768.0f });
		layout.Resolve(scene, { 0, 768 });
		CHECK(layout.GetElements().empty());
		CHECK(layout.Find(panel.GetHandle()) == nullptr);
	}

	TEST_CASE("UILayout: canvases sort by order then hierarchy; nested canvases are plain elements")
	{
		RegisterAllComponents();
		Scene scene("Order");
		Entity hud = AddCanvas(scene, "HUD", 0);
		Entity menu = AddCanvas(scene, "Menu", 5);
		Entity second = AddCanvas(scene, "Second HUD", 0);
		Entity nested = scene.CreateEntity("Nested", hud);
		nested.AddComponent<CanvasComponent>().SortOrder = 100;
		nested.AddComponent<RectTransformComponent>();

		UILayout layout;
		layout.Resolve(scene, { 800, 600 });
		REQUIRE(layout.GetCanvases().size() == 3);
		CHECK(layout.GetCanvases()[0].Entity == hud.GetHandle());
		CHECK(layout.GetCanvases()[1].Entity == second.GetHandle());
		CHECK(layout.GetCanvases()[2].Entity == menu.GetHandle());
		const UIElement* element = layout.Find(nested.GetHandle());
		REQUIRE(element);
		CHECK(element->Canvas == 0);
		CHECK(element->Depth == 1);

		// Elements of a canvas follow it, parents before children.
		CHECK(layout.GetElements()[layout.GetCanvases()[0].FirstElement].Entity == hud.GetHandle());
		CHECK(layout.GetCanvases()[0].ElementCount == 2);
		CHECK(UILayout::FindRootCanvases(scene).size() == 3);
		hud.SetActive(false);
		CHECK(UILayout::FindRootCanvases(scene).size() == 2);
	}

	TEST_CASE("UILayout: inactive entities and children without a RectTransform end their subtree")
	{
		RegisterAllComponents();
		Scene scene("Subtrees");
		Entity canvas = AddCanvas(scene, "Canvas");
		Entity hidden = AddElement(scene, canvas, "Hidden", {}, { 1.0f, 1.0f }, { 0.5f, 0.5f }, {}, {});
		Entity below = AddElement(scene, hidden, "Below Hidden", {}, {}, {}, {}, { 10.0f, 10.0f });
		hidden.GetComponent<EntityInfoComponent>().Active = false;
		Entity plain = scene.CreateEntity("No Rect", canvas);
		Entity orphan = AddElement(scene, plain, "Below Plain", {}, {}, {}, {}, { 10.0f, 10.0f });
		Entity loose = AddElement(scene, Entity(), "No Canvas", {}, {}, {}, {}, { 10.0f, 10.0f });

		UILayout layout;
		layout.Resolve(scene, { 800, 600 });
		CHECK(layout.GetElements().size() == 1);
		CHECK(layout.Find(hidden.GetHandle()) == nullptr);
		CHECK(layout.Find(below.GetHandle()) == nullptr);
		CHECK(layout.Find(orphan.GetHandle()) == nullptr);
		CHECK(layout.Find(loose.GetHandle()) == nullptr);
	}

	TEST_CASE("UILayout: layout groups place the children that take part")
	{
		RegisterAllComponents();
		Scene scene("Groups");
		Entity canvas = AddCanvas(scene, "Canvas");
		canvas.GetComponent<CanvasComponent>().ScaleMode = CanvasScaleMode::ConstantPixelSize;
		Entity list = AddElement(scene, canvas, "List", {}, {}, {}, { 100.0f, 50.0f }, { 300.0f, 400.0f });
		VerticalLayoutGroupComponent& group = list.AddComponent<VerticalLayoutGroupComponent>();
		group.Padding = { 10.0f, 10.0f, 10.0f, 10.0f };
		group.Spacing = 20.0f;
		group.ControlChildWidth = true;
		group.ChildForceExpandWidth = true;
		Entity first = AddElement(scene, list, "First", { 0.5f, 0.5f }, { 0.5f, 0.5f }, { 0.5f, 0.5f }, { 999.0f, 999.0f }, { 50.0f, 60.0f });
		Entity ignored = AddElement(scene, list, "Ignored", {}, {}, {}, { 5.0f, 5.0f }, { 20.0f, 20.0f });
		ignored.AddComponent<LayoutElementComponent>().IgnoreLayout = true;
		Entity second = AddElement(scene, list, "Second", {}, {}, {}, {}, { 50.0f, 40.0f });
		second.AddComponent<LayoutElementComponent>().PreferredSize = { -1.0f, 80.0f };
		group.ControlChildHeight = true;

		UILayout layout;
		layout.Resolve(scene, { 800, 600 });
		// The group ignores the children's anchors and positions.
		CheckRect(ScreenRect(layout, first), { 110.0f, 60.0f }, { 390.0f, 120.0f });
		CHECK(layout.Find(first.GetHandle())->DrivenByLayoutGroup);
		CheckRect(ScreenRect(layout, second), { 110.0f, 140.0f }, { 390.0f, 220.0f });
		// The ignored child is placed by its own RectTransform.
		CheckRect(ScreenRect(layout, ignored), { 105.0f, 55.0f }, { 125.0f, 75.0f });
		CHECK_FALSE(layout.Find(ignored.GetHandle())->DrivenByLayoutGroup);
	}

	TEST_CASE("UILayout: masks clip their descendants and transforms reach the children")
	{
		RegisterAllComponents();
		Scene scene("Masks");
		Entity canvas = AddCanvas(scene, "Canvas");
		canvas.GetComponent<CanvasComponent>().ScaleMode = CanvasScaleMode::ConstantPixelSize;
		Entity viewport = AddElement(scene, canvas, "Viewport", {}, {}, {}, { 100.0f, 100.0f }, { 200.0f, 100.0f });
		viewport.AddComponent<RectMaskComponent>().Padding = { 10.0f, 0.0f, 0.0f, 0.0f };
		Entity content = AddElement(scene, viewport, "Content", {}, {}, {}, { -50.0f, 0.0f }, { 400.0f, 400.0f });

		UILayout layout;
		layout.Resolve(scene, { 800, 600 });
		CheckRect(layout.Find(viewport.GetHandle())->Clip, { 0.0f, 0.0f }, { 800.0f, 600.0f });
		CheckRect(layout.Find(content.GetHandle())->Clip, { 110.0f, 100.0f }, { 300.0f, 200.0f });

		// Rotating the viewport by 90 degrees about its top-left pivot turns the content with it.
		viewport.GetComponent<RectTransformComponent>().Rotation = 90.0f;
		layout.Resolve(scene, { 800, 600 });
		const UIElement* element = layout.Find(content.GetHandle());
		REQUIRE(element);
		const glm::vec2 corner = element->ToScreen.Apply(element->Rect.Min);
		CHECK(corner.x == doctest::Approx(100.0f).epsilon(1e-4));
		CHECK(corner.y == doctest::Approx(50.0f).epsilon(1e-4));
		// The clip is the rotated mask's bounding box.
		CheckRect(element->Clip, { 0.0f, 110.0f }, { 100.0f, 300.0f });

		// A scaled element scales its children.
		viewport.GetComponent<RectTransformComponent>().Rotation = 0.0f;
		viewport.GetComponent<RectTransformComponent>().Scale = { 2.0f, 2.0f };
		layout.Resolve(scene, { 800, 600 });
		CHECK(layout.Find(content.GetHandle())->ToScreen.GetUniformScale() == doctest::Approx(2.0f));
	}

	TEST_CASE("UILayout: values that would overflow leave their element out instead of drawing infinities")
	{
		RegisterAllComponents();
		Scene scene("Overflow");
		Entity canvas = AddCanvas(scene, "Canvas");
		canvas.GetComponent<CanvasComponent>().ScaleMode = CanvasScaleMode::ConstantPixelSize;
		Entity far = AddElement(scene, canvas, "Far", { 1e36f, 0.5f }, { 1e36f, 0.5f }, { 0.5f, 0.5f }, { 0.0f, 0.0f }, { 100.0f, 100.0f });
		far.AddComponent<ImageComponent>();

		// Six levels scaled by 1e7 overflow a float: the deep levels are left out with their children.
		Entity parent = canvas;
		std::vector<Entity> levels;
		for (int level = 0; level < 6; level++)
		{
			Entity entity = AddElement(scene, parent, "Level " + std::to_string(level), { 0.5f, 0.5f }, { 0.5f, 0.5f }, { 0.5f, 0.5f }, { 10.0f, 10.0f }, { 100.0f, 100.0f });
			entity.GetComponent<RectTransformComponent>().Scale = glm::vec2(1e7f);
			entity.AddComponent<ImageComponent>();
			levels.push_back(entity);
			parent = entity;
		}
		Entity leaf = AddElement(scene, parent, "Leaf", { 0.0f, 0.0f }, { 1.0f, 1.0f }, { 0.5f, 0.5f }, { 0.0f, 0.0f }, { 0.0f, 0.0f });
		leaf.AddComponent<ImageComponent>();

		// A layout group with a huge preferred size and spacing.
		Entity row = AddElement(scene, canvas, "Row", { 0.0f, 0.0f }, { 1.0f, 1.0f }, { 0.5f, 0.5f }, { 0.0f, 0.0f }, { 0.0f, 0.0f });
		HorizontalLayoutGroupComponent& group = row.AddComponent<HorizontalLayoutGroupComponent>();
		group.Spacing = 3e38f;
		group.ControlChildWidth = true;
		Entity wide = AddElement(scene, row, "Wide", { 0.0f, 0.0f }, { 0.0f, 0.0f }, { 0.5f, 0.5f }, { 0.0f, 0.0f }, { 10.0f, 10.0f });
		wide.AddComponent<LayoutElementComponent>().PreferredSize = glm::vec2(1e30f, 10.0f);
		wide.AddComponent<ImageComponent>();
		AddElement(scene, row, "Next", { 0.0f, 0.0f }, { 0.0f, 0.0f }, { 0.5f, 0.5f }, { 0.0f, 0.0f }, { 10.0f, 10.0f }).AddComponent<ImageComponent>();

		UILayout layout;
		layout.Resolve(scene, { 800, 600 });
		CHECK(layout.Find(far.GetHandle()) != nullptr);
		CHECK(layout.Find(levels[0].GetHandle()) != nullptr);
		CHECK(layout.Find(levels[5].GetHandle()) == nullptr);
		CHECK(layout.Find(leaf.GetHandle()) == nullptr);
		for (const UIElement& element : layout.GetElements())
		{
			CHECK(element.Rect.IsFinite());
			CHECK(layout.GetScreenBounds(element).IsFinite());
		}

		// Nothing infinite becomes a draw command.
		UIDrawList list;
		list.Build(scene, layout, nullptr);
		for (const UIDrawCommand& command : list.GetCommands())
			CHECK(command.Bounds.IsFinite());
	}
}
