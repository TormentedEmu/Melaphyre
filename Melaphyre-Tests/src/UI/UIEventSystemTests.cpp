#include <doctest/doctest.h>

#include "Melaphyre/Scene/ComponentRegistration.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIEventSystem.h"
#include "Melaphyre/UI/UIFactory.h"
#include "Melaphyre/UI/UILayout.h"
#include "Melaphyre/UI/UINavigation.h"

#include <vector>

using namespace Melaphyre;

// The event system with synthetic input (Docs/Design/UI.md §10): hit testing, pointer routing, drags,
// navigation, submit and cancel, value tracking and colour transitions.

namespace {

	constexpr glm::uvec2 Screen(800, 600);

	// A scene with one canvas at one canvas unit per pixel, and helpers to drive frames.
	struct UIFixture
	{
		Scene World{ "UI Events" };
		Entity Canvas;
		UILayout Layout;
		UIEventSystem Events;
		std::vector<UIEvent> Frame;
		glm::vec2 Pointer = glm::vec2(-100.0f);
		bool Held = false;

		UIFixture()
		{
			RegisterAllComponents();
			Canvas = World.CreateEntity("Canvas");
			Canvas.AddComponent<CanvasComponent>().ScaleMode = CanvasScaleMode::ConstantPixelSize;
			Canvas.AddComponent<RectTransformComponent>();
		}

		Entity AddElement(Entity parent, const std::string& name, glm::vec2 position, glm::vec2 size)
		{
			Entity entity = World.CreateEntity(name, parent);
			RectTransformComponent& rect = entity.AddComponent<RectTransformComponent>();
			rect.AnchorMin = glm::vec2(0.0f);
			rect.AnchorMax = glm::vec2(0.0f);
			rect.Pivot = glm::vec2(0.0f);
			rect.AnchoredPosition = position;
			rect.SizeDelta = size;
			return entity;
		}

		Entity AddButton(const std::string& name, glm::vec2 position, glm::vec2 size = glm::vec2(100.0f, 40.0f), Entity parent = {})
		{
			Entity button = AddElement(parent ? parent : Canvas, name, position, size);
			button.AddComponent<ImageComponent>();
			button.AddComponent<ButtonComponent>();
			return button;
		}

		// One frame: the layout, then the events of `input` (the pointer state of the fixture is added).
		std::vector<UIEvent>& Step(UIInputFrame input = {})
		{
			World.UpdateWorldTransforms();
			Layout.Resolve(World, Screen);
			input.PointerPosition = Pointer;
			input.PointerHeld = Held || input.PointerPressed;
			if (input.PointerReleased)
				input.PointerHeld = false;
			input.DeltaTime = input.DeltaTime > 0.0f ? input.DeltaTime : 1.0f / 60.0f;
			Frame.clear();
			Events.Process(World, Layout, input, Frame);
			return Frame;
		}

		std::vector<UIEvent>& MoveTo(glm::vec2 position)
		{
			const bool moved = position != Pointer;
			Pointer = position;
			UIInputFrame input;
			input.PointerMoved = moved;
			return Step(input);
		}

		std::vector<UIEvent>& Press()
		{
			UIInputFrame input;
			input.PointerPressed = true;
			Held = true;
			return Step(input);
		}

		std::vector<UIEvent>& Release()
		{
			UIInputFrame input;
			input.PointerReleased = true;
			Held = false;
			return Step(input);
		}

		std::vector<UIEvent>& Navigate(glm::ivec2 move, float deltaTime = 1.0f / 60.0f)
		{
			UIInputFrame input;
			input.Move = move;
			input.DeltaTime = deltaTime;
			return Step(input);
		}
	};

	bool Has(const std::vector<UIEvent>& events, UIEventType type, Entity entity)
	{
		return std::any_of(events.begin(), events.end(), [&](const UIEvent& event) { return event.Type == type && event.Entity == entity.GetHandle(); });
	}

	size_t Count(const std::vector<UIEvent>& events, UIEventType type)
	{
		return static_cast<size_t>(std::count_if(events.begin(), events.end(), [&](const UIEvent& event) { return event.Type == type; }));
	}

}

TEST_SUITE("UI")
{
	TEST_CASE("UIEventSystem: pressing and releasing over a button clicks it")
	{
		UIFixture ui;
		Entity play = ui.AddButton("Play", { 100.0f, 100.0f });
		CHECK(ui.Step().empty()); // the pointer has not moved yet: nothing is hovered

		CHECK(Has(ui.MoveTo({ 150.0f, 120.0f }), UIEventType::PointerEnter, play));
		CHECK(ui.Events.GetHovered() == play.GetHandle());
		CHECK(ui.Events.IsPointerOverUI());
		std::vector<UIEvent>& pressed = ui.Press();
		CHECK(Has(pressed, UIEventType::PointerDown, play));
		CHECK(Has(pressed, UIEventType::Select, play));
		CHECK(ui.Events.GetFocused() == play.GetHandle());
		std::vector<UIEvent>& released = ui.Release();
		CHECK(Has(released, UIEventType::PointerUp, play));
		CHECK(Has(released, UIEventType::Click, play));
		CHECK(released.back().EntityID == play.GetUUID());

		// Released elsewhere: no click. Leaving sends PointerExit.
		ui.Press();
		CHECK(Has(ui.MoveTo({ 400.0f, 400.0f }), UIEventType::PointerExit, play));
		CHECK_FALSE(Has(ui.Release(), UIEventType::Click, play));
		CHECK_FALSE(ui.Events.IsPointerOverUI());

		// A press on nothing deselects; a button that is not interactable never clicks or takes the focus.
		ui.Press();
		CHECK((ui.Events.GetFocused() == entt::null));
		ui.Release();
		play.GetComponent<ButtonComponent>().Interactable = false;
		ui.MoveTo({ 150.0f, 120.0f });
		CHECK_FALSE(Has(ui.Press(), UIEventType::Select, play));
		CHECK_FALSE(Has(ui.Release(), UIEventType::Click, play));
	}

	TEST_CASE("UIEventSystem: hit testing takes the topmost target inside masks, rotations and canvases")
	{
		UIFixture ui;
		Entity back = ui.AddElement(ui.Canvas, "Back", { 0.0f, 0.0f }, { 400.0f, 400.0f });
		back.AddComponent<ImageComponent>();
		Entity front = ui.AddElement(ui.Canvas, "Front", { 100.0f, 100.0f }, { 100.0f, 100.0f });
		ImageComponent& frontImage = front.AddComponent<ImageComponent>();
		Entity label = ui.AddElement(front, "Label", { 0.0f, 0.0f }, { 50.0f, 50.0f });
		label.AddComponent<TextRendererComponent>().Text = "Text never takes the pointer";
		ui.Step();
		CHECK(UIEventSystem::HitTest(ui.World, ui.Layout, { 120.0f, 120.0f })->Entity == front.GetHandle());
		CHECK(UIEventSystem::HitTest(ui.World, ui.Layout, { 300.0f, 300.0f })->Entity == back.GetHandle());
		CHECK(UIEventSystem::HitTest(ui.World, ui.Layout, { 500.0f, 500.0f }) == nullptr);
		frontImage.RaycastTarget = false;
		ui.Step();
		CHECK(UIEventSystem::HitTest(ui.World, ui.Layout, { 120.0f, 120.0f })->Entity == back.GetHandle());

		// A mask hides the part of a child outside it; a rotated element is hit in its own rect.
		Entity window = ui.AddElement(ui.Canvas, "Window", { 500.0f, 0.0f }, { 100.0f, 100.0f });
		window.AddComponent<RectMaskComponent>();
		Entity wide = ui.AddElement(window, "Wide", { 0.0f, 0.0f }, { 300.0f, 50.0f });
		wide.AddComponent<ImageComponent>();
		Entity diamond = ui.AddElement(ui.Canvas, "Diamond", { 600.0f, 400.0f }, { 100.0f, 100.0f });
		diamond.AddComponent<ImageComponent>();
		RectTransformComponent& diamondRect = diamond.GetComponent<RectTransformComponent>();
		diamondRect.Pivot = glm::vec2(0.5f);
		diamondRect.AnchoredPosition = glm::vec2(650.0f, 450.0f);
		diamondRect.Rotation = 45.0f;
		ui.Step();
		CHECK(UIEventSystem::HitTest(ui.World, ui.Layout, { 550.0f, 20.0f })->Entity == wide.GetHandle());
		CHECK(UIEventSystem::HitTest(ui.World, ui.Layout, { 650.0f, 20.0f }) == nullptr);
		CHECK(UIEventSystem::HitTest(ui.World, ui.Layout, { 650.0f, 395.0f })->Entity == diamond.GetHandle()); // the top tip
		CHECK(UIEventSystem::HitTest(ui.World, ui.Layout, { 605.0f, 405.0f }) == nullptr);                 // outside the rotated square

		// A canvas with a higher sort order is tested first.
		Entity overlay = ui.World.CreateEntity("Overlay");
		CanvasComponent& overlayCanvas = overlay.AddComponent<CanvasComponent>();
		overlayCanvas.ScaleMode = CanvasScaleMode::ConstantPixelSize;
		overlayCanvas.SortOrder = 10;
		overlay.AddComponent<RectTransformComponent>();
		Entity blocker = ui.AddElement(overlay, "Blocker", { 0.0f, 0.0f }, { 800.0f, 600.0f });
		blocker.AddComponent<ImageComponent>();
		ui.Step();
		CHECK(UIEventSystem::HitTest(ui.World, ui.Layout, { 120.0f, 120.0f })->Entity == blocker.GetHandle());
	}

	TEST_CASE("UIEventSystem: dragging a scroll view from a button scrolls instead of clicking")
	{
		UIFixture ui;
		Entity view = UIFactory::Create(ui.World, UIElementKind::ScrollView, ui.Canvas);
		RectTransformComponent& viewRect = view.GetComponent<RectTransformComponent>();
		viewRect.AnchorMin = glm::vec2(0.0f);
		viewRect.AnchorMax = glm::vec2(0.0f);
		viewRect.Pivot = glm::vec2(0.0f);
		viewRect.AnchoredPosition = glm::vec2(0.0f);
		viewRect.SizeDelta = glm::vec2(300.0f, 220.0f); // viewport (10, 10) - (290, 210)
		Entity content = ui.World.GetEntityByUUID(view.GetComponent<ScrollRectComponent>().Content);
		REQUIRE(content);
		content.GetComponent<RectTransformComponent>().SizeDelta = glm::vec2(0.0f, 1000.0f);
		Entity item = ui.AddButton("Item", { 0.0f, 0.0f }, { 100.0f, 60.0f }, content);
		ui.Step();
		const UIElement* itemElement = ui.Layout.Find(item.GetHandle());
		REQUIRE(itemElement);
		CHECK(ui.Layout.GetScreenBounds(*itemElement).Min.y == doctest::Approx(18.0f)); // padding 8 inside the viewport

		ui.MoveTo({ 100.0f, 40.0f });
		ui.Press();
		ui.MoveTo({ 100.0f, 35.0f }); // under the drag threshold: still a press
		ui.MoveTo({ 100.0f, 0.0f });  // past it: the scroll rect takes the drag
		std::vector<UIEvent>& released = ui.Release();
		CHECK_FALSE(Has(released, UIEventType::Click, item));
		CHECK(Has(released, UIEventType::PointerUp, item));
		CHECK(content.GetComponent<RectTransformComponent>().AnchoredPosition.y < -30.0f);

		// Dragging past the end clamps: the content keeps covering the viewport.
		ui.Press();
		ui.MoveTo({ 100.0f, 400.0f });
		ui.Release();
		ui.Step();
		CHECK(content.GetComponent<RectTransformComponent>().AnchoredPosition.y == doctest::Approx(0.0f));
		CHECK(UIEventSystem::GetScrollPosition(ui.World, ui.Layout, view.GetHandle()).y == doctest::Approx(0.0f));

		// The wheel scrolls the view under the pointer; normalized positions go both ways.
		ui.MoveTo({ 100.0f, 100.0f });
		UIInputFrame wheel;
		wheel.Scroll = glm::vec2(0.0f, -3.0f);
		ui.Step(wheel);
		ui.Step();
		CHECK(content.GetComponent<RectTransformComponent>().AnchoredPosition.y == doctest::Approx(-120.0f));
		UIEventSystem::SetScrollPosition(ui.World, ui.Layout, view.GetHandle(), { 0.0f, 1.0f });
		std::vector<UIEvent>& moved = ui.Step();
		CHECK(Has(moved, UIEventType::ValueChanged, view));
		CHECK(UIEventSystem::GetScrollPosition(ui.World, ui.Layout, view.GetHandle()).y == doctest::Approx(1.0f));
	}

	TEST_CASE("UIEventSystem: inertia carries a released drag and slows down")
	{
		UIFixture ui;
		Entity view = UIFactory::Create(ui.World, UIElementKind::ScrollView, ui.Canvas);
		RectTransformComponent& viewRect = view.GetComponent<RectTransformComponent>();
		viewRect.AnchorMin = glm::vec2(0.0f);
		viewRect.AnchorMax = glm::vec2(0.0f);
		viewRect.Pivot = glm::vec2(0.0f);
		viewRect.SizeDelta = glm::vec2(300.0f, 220.0f);
		Entity content = ui.World.GetEntityByUUID(view.GetComponent<ScrollRectComponent>().Content);
		content.GetComponent<RectTransformComponent>().SizeDelta = glm::vec2(0.0f, 5000.0f);
		ui.MoveTo({ 100.0f, 200.0f });
		ui.Press();
		for (int frame = 1; frame <= 6; frame++)
			ui.MoveTo({ 100.0f, 200.0f - 20.0f * static_cast<float>(frame) });
		ui.Release();
		const float released = content.GetComponent<RectTransformComponent>().AnchoredPosition.y;
		ui.Step();
		const float after = content.GetComponent<RectTransformComponent>().AnchoredPosition.y;
		CHECK(after < released);
		for (int frame = 0; frame < 600; frame++)
			ui.Step();
		const float settled = content.GetComponent<RectTransformComponent>().AnchoredPosition.y;
		ui.Step();
		CHECK(content.GetComponent<RectTransformComponent>().AnchoredPosition.y == doctest::Approx(settled));
	}

	TEST_CASE("UIEventSystem: sliders follow the pointer and the arrow keys")
	{
		UIFixture ui;
		Entity slider = UIFactory::Create(ui.World, UIElementKind::Slider, ui.Canvas);
		RectTransformComponent& rect = slider.GetComponent<RectTransformComponent>();
		rect.AnchorMin = glm::vec2(0.0f);
		rect.AnchorMax = glm::vec2(0.0f);
		rect.Pivot = glm::vec2(0.0f);
		rect.AnchoredPosition = glm::vec2(100.0f, 100.0f);
		rect.SizeDelta = glm::vec2(440.0f, 40.0f); // the handle travels over x = 120 .. 520
		SliderComponent& component = slider.GetComponent<SliderComponent>();
		ui.Step();

		ui.MoveTo({ 220.0f, 120.0f });
		std::vector<UIEvent>& pressed = ui.Press();
		CHECK(component.Value == doctest::Approx(0.25f));
		CHECK(Has(pressed, UIEventType::ValueChanged, slider));
		CHECK(pressed.back().ValueKind == UIEventValue::Number);
		CHECK(pressed.back().Number == doctest::Approx(0.25f));
		ui.MoveTo({ 420.0f, 125.0f });
		CHECK(component.Value == doctest::Approx(0.75f));
		ui.MoveTo({ 900.0f, 125.0f });
		CHECK(component.Value == doctest::Approx(1.0f));
		CHECK_FALSE(Has(ui.Release(), UIEventType::Click, slider));

		// Focused, the arrow keys along its axis change the value by a tenth; across it they navigate.
		CHECK(ui.Events.GetFocused() == slider.GetHandle());
		ui.Navigate({ -1, 0 });
		CHECK(component.Value == doctest::Approx(0.9f));
		ui.Navigate({ 0, 0 });
		component.WholeNumbers = true;
		component.MaxValue = 10.0f;
		component.Value = 4.0f;
		ui.Step();
		ui.Navigate({ 1, 0 });
		CHECK(component.Value == doctest::Approx(5.0f));
		ui.Navigate({ 0, 0 });
		// Reversed, right lowers the value.
		component.Direction = SliderDirection::RightToLeft;
		ui.Navigate({ 1, 0 });
		CHECK(component.Value == doctest::Approx(4.0f));
	}

	TEST_CASE("UIEventSystem: navigation moves the focus automatically, explicitly and with repeats")
	{
		UIFixture ui;
		// A 2 x 2 grid of buttons.
		Entity topLeft = ui.AddButton("Top Left", { 100.0f, 100.0f });
		Entity topRight = ui.AddButton("Top Right", { 300.0f, 100.0f });
		Entity bottomLeft = ui.AddButton("Bottom Left", { 100.0f, 200.0f });
		Entity bottomRight = ui.AddButton("Bottom Right", { 300.0f, 200.0f });
		ui.Canvas.GetComponent<CanvasComponent>().FirstSelected = bottomRight.GetUUID();

		// With nothing focused the first move focuses the canvas's first selected.
		CHECK(Has(ui.Navigate({ 0, 1 }), UIEventType::Select, bottomRight));
		ui.Navigate({ 0, 0 });
		std::vector<UIEvent>& left = ui.Navigate({ -1, 0 });
		CHECK(Has(left, UIEventType::Deselect, bottomRight));
		CHECK(Has(left, UIEventType::Select, bottomLeft));
		ui.Navigate({ 0, 0 });
		ui.Navigate({ 0, -1 });
		CHECK(ui.Events.GetFocused() == topLeft.GetHandle());
		ui.Navigate({ 0, 0 });
		// Nothing above: the focus stays.
		CHECK(ui.Navigate({ 0, -1 }).empty());
		ui.Navigate({ 0, 0 });
		// Right reaches the button beside it, left comes back.
		CHECK(Has(ui.Navigate({ 1, 0 }), UIEventType::Select, topRight));
		ui.Navigate({ 0, 0 });
		CHECK(Has(ui.Navigate({ -1, 0 }), UIEventType::Select, topLeft));
		ui.Navigate({ 0, 0 });

		// Explicit neighbours replace the search; Horizontal mode ignores up and down.
		ButtonComponent& button = topLeft.GetComponent<ButtonComponent>();
		button.Navigation = NavigationMode::Explicit;
		button.SelectOnRight = bottomRight.GetUUID();
		ui.Navigate({ 1, 0 });
		CHECK(ui.Events.GetFocused() == bottomRight.GetHandle());
		ui.Navigate({ 0, 0 });
		bottomRight.GetComponent<ButtonComponent>().Navigation = NavigationMode::Horizontal;
		CHECK(ui.Navigate({ 0, -1 }).empty());
		ui.Navigate({ 0, 0 });

		// Holding a direction repeats after half a second, then every tenth.
		bottomRight.GetComponent<ButtonComponent>().Navigation = NavigationMode::Automatic;
		ui.Events.SetFocused(ui.World, bottomLeft.GetHandle());
		ui.Step();
		Entity farRight = ui.AddButton("Far Right", { 500.0f, 200.0f });
		CHECK(Has(ui.Navigate({ 1, 0 }, 0.016f), UIEventType::Select, bottomRight));
		CHECK(ui.Navigate({ 1, 0 }, 0.4f).empty());
		CHECK(Has(ui.Navigate({ 1, 0 }, 0.11f), UIEventType::Select, farRight));

		// Elements without navigation or interaction are skipped; another canvas is out of reach.
		ui.Navigate({ 0, 0 });
		farRight.GetComponent<ButtonComponent>().Navigation = NavigationMode::None;
		ui.Events.SetFocused(ui.World, bottomRight.GetHandle());
		ui.Step();
		CHECK(ui.Navigate({ 1, 0 }).empty());
	}

	TEST_CASE("UIEventSystem: a locked cursor hovers and presses nothing while keys still navigate")
	{
		UIFixture ui;
		Entity play = ui.AddButton("Play", { 100.0f, 100.0f });
		Entity quit = ui.AddButton("Quit", { 100.0f, 200.0f });
		ui.MoveTo({ 150.0f, 120.0f });
		ui.Press();
		CHECK(ui.Events.GetHovered() == play.GetHandle());

		// Mouse look starts during a press: hover and the press end, without a click.
		UIInputFrame locked;
		locked.PointerAvailable = false;
		locked.PointerHeld = true;
		std::vector<UIEvent>& lockedEvents = ui.Step(locked);
		CHECK(Has(lockedEvents, UIEventType::PointerExit, play));
		CHECK(Has(lockedEvents, UIEventType::PointerUp, play));
		CHECK_FALSE(ui.Events.IsPointerOverUI());
		locked.PointerHeld = false;
		locked.PointerReleased = true;
		CHECK_FALSE(Has(ui.Step(locked), UIEventType::Click, play));

		// The virtual position of a locked cursor moves over buttons and clicks: nothing happens.
		locked = {};
		locked.PointerAvailable = false;
		locked.PointerMoved = true;
		locked.PointerPressed = true;
		ui.Pointer = glm::vec2(150.0f, 220.0f);
		CHECK(ui.Step(locked).empty());
		CHECK((ui.Events.GetHovered() == entt::null));
		CHECK_FALSE(ui.Events.IsPointerOverUI());
		CHECK(ui.Events.GetFocused() == play.GetHandle());

		// Keys and gamepads still move the focus.
		locked = {};
		locked.PointerAvailable = false;
		locked.Move = { 0, 1 };
		CHECK(Has(ui.Step(locked), UIEventType::Select, quit));

		// Unlocked, the pointer counts again once it moves.
		CHECK(ui.Step().empty());
		CHECK(Has(ui.MoveTo({ 150.0f, 230.0f }), UIEventType::PointerEnter, quit));
	}

	TEST_CASE("UIEventSystem: submit clicks and flips, cancel reaches the focused element")
	{
		UIFixture ui;
		Entity ok = ui.AddButton("OK", { 100.0f, 100.0f });
		Entity sound = UIFactory::Create(ui.World, UIElementKind::Toggle, ui.Canvas);
		UIInputFrame submit;
		submit.Submit = true;
		// The first submit only focuses the default element.
		CHECK(Has(ui.Step(submit), UIEventType::Select, ok));
		std::vector<UIEvent>& clicked = ui.Step(submit);
		CHECK(Has(clicked, UIEventType::Submit, ok));
		CHECK(Has(clicked, UIEventType::Click, ok));

		ui.Events.SetFocused(ui.World, sound.GetHandle());
		CHECK(sound.GetComponent<ToggleComponent>().IsOn);
		std::vector<UIEvent>& flipped = ui.Step(submit);
		CHECK(Has(flipped, UIEventType::Select, sound)); // SetFocused reports at the next frame
		CHECK(Has(flipped, UIEventType::ValueChanged, sound));
		CHECK_FALSE(sound.GetComponent<ToggleComponent>().IsOn);
		CHECK(flipped.back().ValueKind == UIEventValue::Bool);
		CHECK_FALSE(flipped.back().Flag);

		UIInputFrame cancel;
		cancel.Cancel = true;
		CHECK(Has(ui.Step(cancel), UIEventType::Cancel, sound));
		ui.Events.SetFocused(ui.World, entt::null);
		CHECK(Has(ui.Step(), UIEventType::Deselect, sound));
		CHECK(ui.Step(cancel).empty());
		CHECK(UIEventTypeFromName("ValueChanged") == UIEventType::ValueChanged);
		CHECK(UIEventTypeName(UIEventType::PointerExit) == "PointerExit");
		CHECK_FALSE(UIEventTypeFromName("Clicked"));
	}

	TEST_CASE("UIEventSystem: values report each change once, clamped; WithoutNotify reports nothing")
	{
		UIFixture ui;
		Entity slider = UIFactory::Create(ui.World, UIElementKind::Slider, ui.Canvas);
		Entity toggle = UIFactory::Create(ui.World, UIElementKind::Toggle, ui.Canvas);
		CHECK(ui.Step().empty()); // the first sight records the values
		slider.GetComponent<SliderComponent>().Value = 0.5f;
		std::vector<UIEvent>& changed = ui.Step();
		REQUIRE(Count(changed, UIEventType::ValueChanged) == 1);
		CHECK(changed[0].Number == doctest::Approx(0.5f));
		CHECK(ui.Step().empty());
		slider.GetComponent<SliderComponent>().Value = 7.0f;
		CHECK(Has(ui.Step(), UIEventType::ValueChanged, slider));
		CHECK(slider.GetComponent<SliderComponent>().Value == doctest::Approx(1.0f));

		ui.Events.SetSliderValueWithoutNotify(ui.World, slider.GetHandle(), 0.2f);
		ui.Events.SetToggleIsOnWithoutNotify(ui.World, toggle.GetHandle(), false);
		CHECK(ui.Step().empty());
		CHECK(slider.GetComponent<SliderComponent>().Value == doctest::Approx(0.2f));
		CHECK_FALSE(toggle.GetComponent<ToggleComponent>().IsOn);
	}

	TEST_CASE("UIEventSystem: the focus leaves elements that become inactive, disabled or destroyed")
	{
		UIFixture ui;
		Entity first = ui.AddButton("First", { 100.0f, 100.0f });
		Entity second = ui.AddButton("Second", { 100.0f, 200.0f });
		ui.Events.SetFocused(ui.World, first.GetHandle());
		ui.Step();
		first.SetActive(false);
		CHECK(Has(ui.Step(), UIEventType::Deselect, first));
		CHECK((ui.Events.GetFocused() == entt::null));

		ui.Events.SetFocused(ui.World, second.GetHandle());
		ui.Step();
		second.GetComponent<ButtonComponent>().Interactable = false;
		CHECK(Has(ui.Step(), UIEventType::Deselect, second));

		second.GetComponent<ButtonComponent>().Interactable = true;
		ui.Events.SetFocused(ui.World, second.GetHandle());
		ui.Step();
		ui.Events.Forget(second.GetHandle());
		ui.World.DestroyEntity(second);
		CHECK(ui.Step().empty());
		CHECK((ui.Events.GetFocused() == entt::null));

		// Focus only goes to selectables.
		ui.Events.SetFocused(ui.World, ui.Canvas.GetHandle());
		CHECK((ui.Events.GetFocused() == entt::null));
	}

	TEST_CASE("UIEventSystem: transitions fade between the state colours")
	{
		UIFixture ui;
		Entity button = ui.AddButton("Button", { 100.0f, 100.0f });
		ButtonComponent& component = button.GetComponent<ButtonComponent>();
		component.NormalColor = glm::vec4(0.5f, 0.5f, 0.5f, 1.0f);
		component.HighlightedColor = glm::vec4(1.0f);
		component.FadeDuration = 0.2f;
		ui.Step();
		ui.Events.UpdateVisuals(ui.World, 0.016f);
		CHECK(ui.Events.GetTints().at(button.GetHandle()) == glm::vec4(0.5f, 0.5f, 0.5f, 1.0f));

		ui.MoveTo({ 150.0f, 120.0f });
		ui.Events.UpdateVisuals(ui.World, 0.1f);
		CHECK(ui.Events.GetTints().at(button.GetHandle()).r == doctest::Approx(0.75f));
		ui.Events.UpdateVisuals(ui.World, 0.1f);
		CHECK(ui.Events.GetTints().at(button.GetHandle()).r == doctest::Approx(1.0f));

		component.Interactable = false;
		component.FadeDuration = 0.0f;
		ui.Events.UpdateVisuals(ui.World, 0.016f);
		CHECK(ui.Events.GetTints().at(button.GetHandle()) == component.DisabledColor);

		// A toggle's checkmark fades with IsOn; its box takes the state colours.
		Entity toggle = UIFactory::Create(ui.World, UIElementKind::Toggle, ui.Canvas);
		ToggleComponent& toggleComponent = toggle.GetComponent<ToggleComponent>();
		toggleComponent.FadeDuration = 0.0f;
		const Entity checkmark = ui.World.GetEntityByUUID(toggleComponent.Graphic);
		const Entity box = ui.World.GetEntityByUUID(toggleComponent.TargetGraphic);
		ui.Events.UpdateVisuals(ui.World, 0.016f);
		CHECK(ui.Events.GetTints().at(checkmark.GetHandle()).a == doctest::Approx(1.0f));
		CHECK(ui.Events.GetTints().contains(box.GetHandle()));
		toggleComponent.IsOn = false;
		ui.Events.UpdateVisuals(ui.World, 0.016f);
		CHECK(ui.Events.GetTints().at(checkmark.GetHandle()).a == doctest::Approx(0.0f));
	}

	TEST_CASE("UINavigation: the best candidate lies ahead and near the line of the move")
	{
		const UIRect from{ glm::vec2(100.0f), glm::vec2(200.0f, 140.0f) };
		const entt::entity a = static_cast<entt::entity>(1);
		const entt::entity b = static_cast<entt::entity>(2);
		const entt::entity c = static_cast<entt::entity>(3);
		const std::vector<UINavigationCandidate> candidates = {
			{ a, UIRect{ glm::vec2(100.0f, 200.0f), glm::vec2(200.0f, 240.0f) } }, // straight below
			{ b, UIRect{ glm::vec2(300.0f, 180.0f), glm::vec2(400.0f, 220.0f) } }, // below, far right
			{ c, UIRect{ glm::vec2(100.0f, 0.0f), glm::vec2(200.0f, 40.0f) } },    // above
		};
		CHECK(UINavigation::FindNeighbour(from, UIMoveDirection::Down, candidates, entt::null) == a);
		CHECK(UINavigation::FindNeighbour(from, UIMoveDirection::Up, candidates, entt::null) == c);
		CHECK(UINavigation::FindNeighbour(from, UIMoveDirection::Right, candidates, entt::null) == b);
		CHECK((UINavigation::FindNeighbour(from, UIMoveDirection::Left, candidates, entt::null) == entt::null));
		CHECK(UINavigation::FindNeighbour(from, UIMoveDirection::Down, candidates, a) == b);
		CHECK(UINavigation::AllowsAutomatic(NavigationMode::Vertical, UIMoveDirection::Up));
		CHECK_FALSE(UINavigation::AllowsAutomatic(NavigationMode::Vertical, UIMoveDirection::Left));
		CHECK_FALSE(UINavigation::AllowsAutomatic(NavigationMode::Explicit, UIMoveDirection::Left));
	}
}
