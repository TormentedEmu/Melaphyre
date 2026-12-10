#include "mppch.h"
#include "UIFactory.h"

#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIComponents.h"

namespace Melaphyre {

	namespace {

		constexpr std::string_view KindNames[] = { "Canvas", "Panel", "Image", "Text", "Button", "Toggle", "Slider", "ScrollView" };

		// The look of the standard elements (sRGB): a dark surface, one accent colour, light text.
		constexpr glm::vec4 AccentColor(0.27f, 0.48f, 0.96f, 1.0f);
		constexpr glm::vec4 SurfaceColor(0.09f, 0.10f, 0.13f, 0.92f);
		constexpr glm::vec4 TrackColor(0.18f, 0.20f, 0.25f, 1.0f);
		constexpr glm::vec4 TextColor(0.95f, 0.96f, 0.98f, 1.0f);

		RectTransformComponent& AddRect(Entity entity, glm::vec2 anchorMin, glm::vec2 anchorMax, glm::vec2 pivot, glm::vec2 position, glm::vec2 sizeDelta)
		{
			RectTransformComponent& rect = entity.AddComponent<RectTransformComponent>();
			rect.AnchorMin = anchorMin;
			rect.AnchorMax = anchorMax;
			rect.Pivot = pivot;
			rect.AnchoredPosition = position;
			rect.SizeDelta = sizeDelta;
			return rect;
		}

		// Fills the parent, inset by `inset` on every side.
		RectTransformComponent& AddStretchedRect(Entity entity, float inset = 0.0f)
		{
			return AddRect(entity, glm::vec2(0.0f), glm::vec2(1.0f), glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(-2.0f * inset));
		}

		ImageComponent& AddImage(Entity entity, AssetHandle sprite, const glm::vec4& color, ImageType type = ImageType::Simple)
		{
			ImageComponent& image = entity.AddComponent<ImageComponent>();
			image.Sprite = sprite;
			image.Color = color;
			image.Type = type;
			return image;
		}

		bool HasPicture(const UIElementOptions& options)
		{
			return options.Sprite != 0 || options.Texture != 0;
		}

		// The element's own picture in its own colours, else a built-in sprite in `color`. Sliced: a sprite
		// with borders keeps them, others are drawn whole.
		ImageComponent& AddPicture(Entity entity, const UIElementOptions& options, AssetHandle sprite, const glm::vec4& color)
		{
			const bool own = HasPicture(options);
			ImageComponent& image = AddImage(entity, own ? options.Sprite : sprite, own ? glm::vec4(1.0f) : color, ImageType::Sliced);
			image.Texture = options.Texture;
			return image;
		}

		TextRendererComponent& AddText(Entity entity, const std::string& text, float size, TextAlignment alignment)
		{
			TextRendererComponent& component = entity.AddComponent<TextRendererComponent>();
			component.Text = text;
			component.FontSize = size;
			component.Color = TextColor;
			component.Alignment = alignment;
			component.VerticalAlignment = TextVerticalAlignment::Middle;
			return component;
		}

		// Transitions that brighten on hover and fully on focus (keyboard and gamepad players must see which
		// element has it at a glance) and darken when pressed.
		void StyleSelectable(SelectableSettings& selectable)
		{
			selectable.NormalColor = glm::vec4(0.72f, 0.72f, 0.72f, 1.0f);
			selectable.HighlightedColor = glm::vec4(0.88f, 0.88f, 0.88f, 1.0f);
			selectable.PressedColor = glm::vec4(0.58f, 0.58f, 0.58f, 1.0f);
			selectable.SelectedColor = glm::vec4(1.0f);
			selectable.DisabledColor = glm::vec4(0.5f, 0.5f, 0.5f, 0.5f);
		}

		std::string NameOr(const UIElementOptions& options, std::string_view fallback)
		{
			return options.Name.empty() ? std::string(fallback) : options.Name;
		}

		Entity CreateCanvas(Scene& scene, Entity parent, const UIElementOptions& options)
		{
			Entity canvas = scene.CreateEntity(NameOr(options, "Canvas"), parent);
			canvas.AddComponent<CanvasComponent>().SortOrder = options.SortOrder;
			AddStretchedRect(canvas);
			return canvas;
		}

		Entity CreateButton(Scene& scene, Entity parent, const UIElementOptions& options)
		{
			Entity button = scene.CreateEntity(NameOr(options, "Button"), parent);
			AddRect(button, glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(320.0f, 72.0f));
			AddPicture(button, options, BuiltinAssets::RoundedRect, AccentColor);
			StyleSelectable(button.AddComponent<ButtonComponent>());
			if (const std::string text = options.Text.value_or("Button"); !text.empty())
			{
				Entity label = scene.CreateEntity("Label", button);
				AddStretchedRect(label, 8.0f);
				AddText(label, text, 32.0f, TextAlignment::Center);
			}
			return button;
		}

		Entity CreateToggle(Scene& scene, Entity parent, const UIElementOptions& options)
		{
			Entity toggle = scene.CreateEntity(NameOr(options, "Toggle"), parent);
			AddRect(toggle, glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(360.0f, 56.0f));
			Entity box = scene.CreateEntity("Box", toggle);
			AddRect(box, glm::vec2(0.0f, 0.5f), glm::vec2(0.0f, 0.5f), glm::vec2(0.0f, 0.5f), glm::vec2(0.0f), glm::vec2(48.0f));
			AddImage(box, BuiltinAssets::RoundedRect, TrackColor, ImageType::Sliced);
			Entity checkmark = scene.CreateEntity("Checkmark", box);
			AddStretchedRect(checkmark, 6.0f);
			AddImage(checkmark, BuiltinAssets::Checkmark, AccentColor).RaycastTarget = false;
			if (const std::string text = options.Text.value_or("Toggle"); !text.empty())
			{
				Entity label = scene.CreateEntity("Label", toggle);
				AddRect(label, glm::vec2(0.0f), glm::vec2(1.0f), glm::vec2(0.0f, 0.5f), glm::vec2(64.0f, 0.0f), glm::vec2(-64.0f, 0.0f));
				AddText(label, text, 30.0f, TextAlignment::Left);
			}

			ToggleComponent& component = toggle.AddComponent<ToggleComponent>();
			StyleSelectable(component);
			component.IsOn = options.IsOn;
			component.TargetGraphic = box.GetUUID();
			component.Graphic = checkmark.GetUUID();
			return toggle;
		}

		Entity CreateSlider(Scene& scene, Entity parent, const UIElementOptions& options)
		{
			Entity slider = scene.CreateEntity(NameOr(options, "Slider"), parent);
			AddRect(slider, glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(480.0f, 48.0f));
			Entity background = scene.CreateEntity("Background", slider);
			AddRect(background, glm::vec2(0.0f, 0.5f), glm::vec2(1.0f, 0.5f), glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(0.0f, 14.0f));
			AddImage(background, BuiltinAssets::RoundedRect, TrackColor, ImageType::Sliced);
			// The fill and the handle travel inside areas the slider drives their anchors in.
			Entity fillArea = scene.CreateEntity("Fill Area", slider);
			AddRect(fillArea, glm::vec2(0.0f, 0.5f), glm::vec2(1.0f, 0.5f), glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(0.0f, 14.0f));
			Entity fill = scene.CreateEntity("Fill", fillArea);
			AddRect(fill, glm::vec2(0.0f), glm::vec2(0.0f, 1.0f), glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(0.0f));
			AddImage(fill, BuiltinAssets::RoundedRect, AccentColor, ImageType::Sliced).RaycastTarget = false;
			Entity handleArea = scene.CreateEntity("Handle Slide Area", slider);
			AddRect(handleArea, glm::vec2(0.0f), glm::vec2(1.0f), glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(-40.0f, 0.0f));
			Entity handle = scene.CreateEntity("Handle", handleArea);
			AddRect(handle, glm::vec2(0.0f), glm::vec2(0.0f, 1.0f), glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(40.0f, 0.0f));
			AddImage(handle, BuiltinAssets::Circle, glm::vec4(1.0f));

			SliderComponent& component = slider.AddComponent<SliderComponent>();
			StyleSelectable(component);
			component.MinValue = options.MinValue;
			component.MaxValue = options.MaxValue;
			component.Value = options.Value;
			component.TargetGraphic = handle.GetUUID();
			component.FillRect = fill.GetUUID();
			component.HandleRect = handle.GetUUID();
			return slider;
		}

		Entity CreateScrollView(Scene& scene, Entity parent, const UIElementOptions& options)
		{
			Entity view = scene.CreateEntity(NameOr(options, "Scroll View"), parent);
			AddRect(view, glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(560.0f, 420.0f));
			AddImage(view, BuiltinAssets::RoundedRect, SurfaceColor, ImageType::Sliced);
			Entity viewport = scene.CreateEntity("Viewport", view);
			AddStretchedRect(viewport, 10.0f);
			viewport.AddComponent<RectMaskComponent>();
			Entity content = scene.CreateEntity("Content", viewport);
			AddRect(content, glm::vec2(0.0f), glm::vec2(1.0f, 0.0f), glm::vec2(0.5f, 0.0f), glm::vec2(0.0f), glm::vec2(0.0f, 800.0f));
			VerticalLayoutGroupComponent& layout = content.AddComponent<VerticalLayoutGroupComponent>();
			layout.Padding = glm::vec4(8.0f);
			layout.Spacing = 8.0f;
			layout.ControlChildWidth = true;
			layout.ChildForceExpandWidth = true;

			ScrollRectComponent& scroll = view.AddComponent<ScrollRectComponent>();
			scroll.Content = content.GetUUID();
			scroll.Viewport = viewport.GetUUID();
			scroll.Horizontal = false;
			return view;
		}

	}

	std::span<const std::string_view> UIFactory::GetKindNames()
	{
		return KindNames;
	}

	std::optional<UIElementKind> UIFactory::ParseKind(std::string_view name)
	{
		for (size_t index = 0; index < std::size(KindNames); index++)
		{
			if (KindNames[index] == name)
				return static_cast<UIElementKind>(index);
		}
		return std::nullopt;
	}

	std::string_view UIFactory::GetKindName(UIElementKind kind)
	{
		const size_t index = static_cast<size_t>(kind);
		return index < std::size(KindNames) ? KindNames[index] : std::string_view("Image");
	}

	Result<void> UIFactory::CheckParent(UIElementKind kind, Entity parent)
	{
		if (kind == UIElementKind::Canvas)
			return {};
		if (!parent)
			return Error("a {} needs a parent: a canvas or a UI element", GetKindName(kind));
		if (!parent.HasComponent<CanvasComponent>() && !parent.HasComponent<RectTransformComponent>())
			return Error("'{}' is neither a canvas nor a UI element (an entity with a RectTransform)", parent.GetName());
		return {};
	}

	Entity UIFactory::Create(Scene& scene, UIElementKind kind, Entity parent, const UIElementOptions& options)
	{
		switch (kind)
		{
			case UIElementKind::Canvas: return CreateCanvas(scene, parent, options);
			case UIElementKind::Panel:
			{
				Entity panel = scene.CreateEntity(NameOr(options, "Panel"), parent);
				AddStretchedRect(panel);
				AddPicture(panel, options, BuiltinAssets::RoundedRect, SurfaceColor);
				return panel;
			}
			case UIElementKind::Image:
			{
				Entity image = scene.CreateEntity(NameOr(options, "Image"), parent);
				AddRect(image, glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(100.0f));
				ImageComponent& picture = AddPicture(image, options, AssetHandle(0), glm::vec4(1.0f));
				picture.Type = ImageType::Simple;
				picture.PreserveAspect = HasPicture(options);
				return image;
			}
			case UIElementKind::Text:
			{
				Entity text = scene.CreateEntity(NameOr(options, "Text"), parent);
				AddRect(text, glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(0.5f), glm::vec2(0.0f), glm::vec2(400.0f, 80.0f));
				AddText(text, options.Text.value_or("New Text"), 36.0f, TextAlignment::Center);
				return text;
			}
			case UIElementKind::Button: return CreateButton(scene, parent, options);
			case UIElementKind::Toggle: return CreateToggle(scene, parent, options);
			case UIElementKind::Slider: return CreateSlider(scene, parent, options);
			case UIElementKind::ScrollView: return CreateScrollView(scene, parent, options);
		}
		return {};
	}

}
