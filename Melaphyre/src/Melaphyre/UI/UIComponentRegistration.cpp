#include "mppch.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/UI/UIComponents.h"

// The UI components (Docs/Design/UI.md §5-§7), registered by the UI module like the audio components are
// by theirs. The layout and the renderer give them their meaning.

namespace Melaphyre {

	namespace {

		const std::vector<std::string> AlignmentNames = { "UpperLeft", "UpperCenter", "UpperRight", "MiddleLeft", "MiddleCenter", "MiddleRight", "LowerLeft", "LowerCenter", "LowerRight" };

		template<typename T>
		void AddLayoutGroupFields(ComponentBuilder<T>& builder)
		{
			builder.template Field<glm::vec4>("Padding", &T::Padding).Tooltip("Space kept free inside the rect: left, top, right, bottom");
			builder.template Field<float>("Spacing", &T::Spacing).Tooltip("Space between children");
			builder.template Field<UIAlignment>("ChildAlignment", &T::ChildAlignment).Enum(AlignmentNames).Tooltip("Where the children sit when they do not fill the rect");
			builder.template Field<bool>("ControlChildWidth", &T::ControlChildWidth).Tooltip("The group sets the children's widths (from their Layout Element sizes)");
			builder.template Field<bool>("ControlChildHeight", &T::ControlChildHeight).Tooltip("The group sets the children's heights (from their Layout Element sizes)");
			builder.template Field<bool>("ChildForceExpandWidth", &T::ChildForceExpandWidth).Tooltip("Free width is shared out among the children");
			builder.template Field<bool>("ChildForceExpandHeight", &T::ChildForceExpandHeight).Tooltip("Free height is shared out among the children");
			builder.template Field<bool>("ReverseArrangement", &T::ReverseArrangement).Tooltip("The last child comes first");
		}

	}

	void RegisterUIComponents()
	{
		{
			ComponentBuilder<CanvasComponent> builder("Canvas", "UI", "The root of a screen-space UI, laid out at the screen's size and scaled from a reference resolution.");
			builder.Field("SortOrder", &CanvasComponent::SortOrder).Range(-32768.0, 32767.0).Tooltip("Higher canvases draw on top and get the pointer first");
			builder.Field("ScaleMode", &CanvasComponent::ScaleMode).Enum({ "ConstantPixelSize", "ScaleWithScreenSize" }).Tooltip("ScaleWithScreenSize keeps the layout's proportions at every resolution");
			builder.Field("ReferenceResolution", &CanvasComponent::ReferenceResolution).Tooltip("The screen size the layout was designed for, in pixels");
			builder.Field("ScreenMatchMode", &CanvasComponent::ScreenMatchMode)
				.Enum({ "MatchWidthOrHeight", "Expand", "Shrink" })
				.Tooltip("Expand keeps the whole reference resolution visible; Shrink fills the screen with it");
			builder.Field("MatchWidthOrHeight", &CanvasComponent::MatchWidthOrHeight).Range(0.0, 1.0).Tooltip("0 follows the screen's width, 1 its height");
			builder.Field("ScaleFactor", &CanvasComponent::ScaleFactor).Range(0.001, 1000.0).Tooltip("ConstantPixelSize: screen pixels per canvas unit");
			builder.Register();
		}
		{
			ComponentBuilder<RectTransformComponent> builder("RectTransform", "UI", "Places a UI element in its parent's rect with anchors, a pivot, a position and a size.");
			builder.DisplayName("Rect Transform");
			builder.Field("AnchorMin", &RectTransformComponent::AnchorMin).Tooltip("Fraction of the parent's rect for the top-left anchor: (0, 0) top-left, (1, 1) bottom-right");
			builder.Field("AnchorMax", &RectTransformComponent::AnchorMax).Tooltip("Fraction of the parent's rect for the bottom-right anchor; different from Anchor Min, the element stretches");
			builder.Field("Pivot", &RectTransformComponent::Pivot).Tooltip("The point of the element that is placed, rotated and scaled: (0, 0) top-left, (1, 1) bottom-right");
			builder.Field("AnchoredPosition", &RectTransformComponent::AnchoredPosition).Tooltip("The pivot's offset from the anchors in canvas units, +x right, +y down");
			builder.Field("SizeDelta", &RectTransformComponent::SizeDelta).Tooltip("The size minus the anchors' size: the size itself when the anchors meet");
			builder.Field("Rotation", &RectTransformComponent::Rotation).Tooltip("Degrees, clockwise, about the pivot");
			builder.Field("Scale", &RectTransformComponent::Scale).Tooltip("About the pivot; the layout ignores it");
			builder.Register();
		}
		{
			ComponentBuilder<ImageComponent> builder("Image", "UI", "Draws a sprite, a texture or a solid colour in the element's rect.");
			builder.Field("Sprite", &ImageComponent::Sprite).Asset(AssetType::Sprite).Tooltip("Empty: the texture, else a solid rectangle");
			builder.Field("Texture", &ImageComponent::Texture).Asset(AssetType::Texture2D).Tooltip("A whole texture, when there is no sprite");
			builder.Field("Color", &ImageComponent::Color).Color();
			builder.Field("Type", &ImageComponent::Type).Enum({ "Simple", "Sliced", "Filled" }).Tooltip("Sliced keeps the sprite's border at its size; Filled shows a part of the image");
			builder.Field("PreserveAspect", &ImageComponent::PreserveAspect).Tooltip("Simple and Filled: keep the image's proportions inside the rect");
			builder.Field("FillCenter", &ImageComponent::FillCenter).Tooltip("Sliced: draw the middle part");
			builder.Field("FillMethod", &ImageComponent::FillMethod).Enum({ "Horizontal", "Vertical", "Radial360" });
			builder.Field("FillOrigin", &ImageComponent::FillOrigin).Enum({ "Left", "Right", "Top", "Bottom" }).Tooltip("Horizontal: Left or Right. Vertical: Top or Bottom. Radial: the edge the fill starts from");
			builder.Field("FillAmount", &ImageComponent::FillAmount).Range(0.0, 1.0);
			builder.Field("FillClockwise", &ImageComponent::FillClockwise).Tooltip("Radial: the fill turns clockwise");
			builder.Field("RaycastTarget", &ImageComponent::RaycastTarget).Tooltip("Receives the pointer and blocks it from what is below");
			builder.Register();
		}
		{
			ComponentBuilder<RectMaskComponent> builder("RectMask", "UI", "Clips the element's children to its rect.");
			builder.DisplayName("Rect Mask");
			builder.Field("Padding", &RectMaskComponent::Padding).Tooltip("Inset of the clip rect: left, top, right, bottom");
			builder.Register();
		}
		{
			ComponentBuilder<HorizontalLayoutGroupComponent> builder("HorizontalLayoutGroup", "UI", "Places its children in a row.");
			builder.DisplayName("Horizontal Layout Group");
			AddLayoutGroupFields(builder);
			builder.Register();
		}
		{
			ComponentBuilder<VerticalLayoutGroupComponent> builder("VerticalLayoutGroup", "UI", "Places its children in a column.");
			builder.DisplayName("Vertical Layout Group");
			AddLayoutGroupFields(builder);
			builder.Register();
		}
		{
			ComponentBuilder<GridLayoutGroupComponent> builder("GridLayoutGroup", "UI", "Places its children in a grid of equal cells.");
			builder.DisplayName("Grid Layout Group");
			builder.Field("Padding", &GridLayoutGroupComponent::Padding).Tooltip("Space kept free inside the rect: left, top, right, bottom");
			builder.Field("CellSize", &GridLayoutGroupComponent::CellSize);
			builder.Field("Spacing", &GridLayoutGroupComponent::Spacing);
			builder.Field("StartCorner", &GridLayoutGroupComponent::StartCorner).Enum({ "UpperLeft", "UpperRight", "LowerLeft", "LowerRight" });
			builder.Field("StartAxis", &GridLayoutGroupComponent::StartAxis).Enum({ "Horizontal", "Vertical" }).Tooltip("Fill rows (Horizontal) or columns (Vertical) first");
			builder.Field("ChildAlignment", &GridLayoutGroupComponent::ChildAlignment).Enum(AlignmentNames);
			builder.Field("Constraint", &GridLayoutGroupComponent::Constraint).Enum({ "Flexible", "FixedColumnCount", "FixedRowCount" }).Tooltip("Flexible: as many columns as fit");
			builder.Field("ConstraintCount", &GridLayoutGroupComponent::ConstraintCount).Range(1.0, 10000.0);
			builder.Register();
		}
		{
			ComponentBuilder<LayoutElementComponent> builder("LayoutElement", "UI", "Overrides the sizes a layout group gives this element.");
			builder.DisplayName("Layout Element");
			builder.Field("IgnoreLayout", &LayoutElementComponent::IgnoreLayout).Tooltip("The layout group leaves this element where its Rect Transform puts it");
			builder.Field("MinSize", &LayoutElementComponent::MinSize).Tooltip("Negative: unset (0)");
			builder.Field("PreferredSize", &LayoutElementComponent::PreferredSize).Tooltip("Negative: unset (the element's own size)");
			builder.Field("FlexibleSize", &LayoutElementComponent::FlexibleSize).Tooltip("Share of the free space; negative: unset (0)");
			builder.Register();
		}
		{
			ComponentBuilder<TextRendererComponent> builder("TextRenderer", "UI", "Draws text on screen, in the world or, with a Rect Transform, inside a UI element.");
			builder.DisplayName("Text Renderer");
			builder.Field("Text", &TextRendererComponent::Text);
			builder.Field("Font", &TextRendererComponent::Font).Asset(AssetType::Font).Tooltip("Empty: the built-in Inter font");
			builder.Field("FontSize", &TextRendererComponent::FontSize).Range(1.0, 1000.0).Tooltip("Pixels (screen text), canvas units (UI text) or 100 per world unit (world text)");
			builder.Field("Color", &TextRendererComponent::Color).Color();
			builder.Field("Space", &TextRendererComponent::Space).Enum({ "Screen", "World" }).Tooltip("Ignored by UI text (an entity with a Rect Transform)");
			builder.Field("Anchor", &TextRendererComponent::Anchor)
				.Enum({ "TopLeft", "TopCenter", "TopRight", "MiddleLeft", "Center", "MiddleRight", "BottomLeft", "BottomCenter", "BottomRight" })
				.Tooltip("Screen space: the point of the screen and of the text block that meet (BottomRight puts the block's bottom-right corner on the screen's, before Offset). World space: the block's pivot at the entity. Ignored by UI text");
			builder.Field("Offset", &TextRendererComponent::Offset).Tooltip("Screen pixels added after anchoring, whatever the anchor: +x right, +y down (from BottomRight, (-20, -20) moves the text 20 px inward). Screen space only");
			builder.Field("Alignment", &TextRendererComponent::Alignment)
				.Enum({ "Left", "Center", "Right" })
				.Tooltip("Aligns each line inside the text block (UI text: inside the rect); it never moves a screen text's block (Anchor does)");
			builder.Field("VerticalAlignment", &TextRendererComponent::VerticalAlignment).Enum({ "Top", "Middle", "Bottom" }).Tooltip("UI text: where the lines sit in the rect");
			builder.Field("Wrap", &TextRendererComponent::Wrap).Tooltip("UI text: break lines at the rect's width");
			builder.Register();
		}
	}

}
