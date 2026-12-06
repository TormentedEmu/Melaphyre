#include <doctest/doctest.h>

#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Scene/ComponentRegistration.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIControls.h"
#include "Melaphyre/UI/UIDrawList.h"
#include "Melaphyre/UI/UIFactory.h"
#include "Melaphyre/UI/UILayout.h"

using namespace Melaphyre;

// The standard elements (Docs/Design/UI.md §11) and the slider's driven parts.

TEST_SUITE("UI")
{
	TEST_CASE("UIFactory: every kind builds its standard hierarchy")
	{
		RegisterAllComponents();
		Scene scene("Factory");
		UIElementOptions options;
		options.SortOrder = 4;
		Entity canvas = UIFactory::Create(scene, UIElementKind::Canvas, Entity(), options);
		REQUIRE(canvas);
		CHECK(canvas.GetComponent<CanvasComponent>().SortOrder == 4);
		CHECK(canvas.GetComponent<RectTransformComponent>().AnchorMax == glm::vec2(1.0f));

		options = {};
		options.Text = "Play";
		Entity button = UIFactory::Create(scene, UIElementKind::Button, canvas, options);
		CHECK(button.GetName() == "Button");
		CHECK(button.HasComponent<ButtonComponent>());
		CHECK(button.GetComponent<ImageComponent>().Sprite == BuiltinAssets::RoundedRect);
		REQUIRE(button.GetChildren().size() == 1);
		CHECK(button.GetChildren()[0].GetComponent<TextRendererComponent>().Text == "Play");

		options = {};
		options.Name = "Sound";
		options.IsOn = false;
		Entity toggle = UIFactory::Create(scene, UIElementKind::Toggle, canvas, options);
		CHECK(toggle.GetName() == "Sound");
		const ToggleComponent& toggleComponent = toggle.GetComponent<ToggleComponent>();
		CHECK_FALSE(toggleComponent.IsOn);
		CHECK(scene.GetEntityByUUID(toggleComponent.Graphic).GetName() == "Checkmark");
		CHECK(scene.GetEntityByUUID(toggleComponent.TargetGraphic).GetName() == "Box");

		options = {};
		options.MinValue = 0.0f;
		options.MaxValue = 100.0f;
		options.Value = 25.0f;
		Entity slider = UIFactory::Create(scene, UIElementKind::Slider, canvas, options);
		const SliderComponent& sliderComponent = slider.GetComponent<SliderComponent>();
		CHECK(sliderComponent.Value == 25.0f);
		CHECK(scene.GetEntityByUUID(sliderComponent.FillRect).GetName() == "Fill");
		CHECK(scene.GetEntityByUUID(sliderComponent.HandleRect).GetName() == "Handle");

		Entity view = UIFactory::Create(scene, UIElementKind::ScrollView, canvas);
		const ScrollRectComponent& scroll = view.GetComponent<ScrollRectComponent>();
		const Entity content = scene.GetEntityByUUID(scroll.Content);
		CHECK(content.HasComponent<VerticalLayoutGroupComponent>());
		CHECK(scene.GetEntityByUUID(scroll.Viewport).HasComponent<RectMaskComponent>());

		options = {};
		options.Sprite = BuiltinAssets::Circle;
		Entity image = UIFactory::Create(scene, UIElementKind::Image, canvas, options);
		CHECK(image.GetComponent<ImageComponent>().Sprite == BuiltinAssets::Circle);
		CHECK(image.GetComponent<ImageComponent>().PreserveAspect);
		CHECK(UIFactory::Create(scene, UIElementKind::Text, canvas).GetComponent<TextRendererComponent>().Text == "New Text");
		CHECK(UIFactory::Create(scene, UIElementKind::Panel, canvas).HasComponent<ImageComponent>());

		CHECK(UIFactory::ParseKind("ScrollView") == UIElementKind::ScrollView);
		CHECK_FALSE(UIFactory::ParseKind("Dropdown"));
		CHECK(UIFactory::GetKindName(UIElementKind::Toggle) == "Toggle");
		CHECK(UIFactory::GetKindNames().size() == 8);

		// Everything lays out and draws.
		UILayout layout;
		layout.Resolve(scene, { 1920, 1080 });
		UIDrawList list;
		list.Build(scene, layout);
		CHECK(layout.GetElements().size() > 15);
		CHECK(list.GetCommands().size() > 10);
	}

	TEST_CASE("UILayout: a slider drives the anchors of its fill and handle")
	{
		RegisterAllComponents();
		Scene scene("Slider");
		Entity canvas = UIFactory::Create(scene, UIElementKind::Canvas, Entity());
		canvas.GetComponent<CanvasComponent>().ScaleMode = CanvasScaleMode::ConstantPixelSize;
		UIElementOptions options;
		options.Value = 0.25f;
		Entity slider = UIFactory::Create(scene, UIElementKind::Slider, canvas, options);
		SliderComponent& component = slider.GetComponent<SliderComponent>();
		const Entity fill = scene.GetEntityByUUID(component.FillRect);
		const Entity handle = scene.GetEntityByUUID(component.HandleRect);

		UILayout layout;
		layout.Resolve(scene, { 800, 600 });
		// The 480-wide slider is centred: x = 160 .. 640; the handle area is inset by 20 on each side.
		const UIRect fillBounds = layout.GetScreenBounds(*layout.Find(fill.GetHandle()));
		CHECK(fillBounds.Min.x == doctest::Approx(160.0f));
		CHECK(fillBounds.Max.x == doctest::Approx(160.0f + 480.0f * 0.25f));
		const UIRect handleBounds = layout.GetScreenBounds(*layout.Find(handle.GetHandle()));
		CHECK(handleBounds.GetCenter().x == doctest::Approx(180.0f + 440.0f * 0.25f));

		// The stored anchors are not touched; reversed sliders fill from the far end.
		CHECK(fill.GetComponent<RectTransformComponent>().AnchorMax.x == 0.0f);
		component.Direction = SliderDirection::RightToLeft;
		layout.Resolve(scene, { 800, 600 });
		const UIRect reversed = layout.GetScreenBounds(*layout.Find(fill.GetHandle()));
		CHECK(reversed.Min.x == doctest::Approx(640.0f - 480.0f * 0.25f));
		CHECK(reversed.Max.x == doctest::Approx(640.0f));

		// The resting look: the toggle checkmark hides while off, disabled selectables dim.
		Entity toggle = UIFactory::Create(scene, UIElementKind::Toggle, canvas);
		ToggleComponent& toggleComponent = toggle.GetComponent<ToggleComponent>();
		toggleComponent.IsOn = false;
		component.Interactable = false;
		UIGraphicTints tints;
		UIDrawList::ComputeRestingTints(scene, tints);
		CHECK(tints.at(scene.GetEntityByUUID(toggleComponent.Graphic).GetHandle()).a == 0.0f);
		CHECK(tints.at(handle.GetHandle()) == component.DisabledColor);
		CHECK(UIControls::ClampSliderValue(component, std::numeric_limits<float>::quiet_NaN()) == 0.0f);
		CHECK(UIControls::GetValueAt(component, 2.0f) == 1.0f);
		component.MinValue = 1.0f;
		component.MaxValue = 1.0f;
		CHECK(UIControls::GetNormalizedValue(component) == 0.0f);
	}
}
