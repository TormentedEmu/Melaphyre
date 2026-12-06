#pragma once

#include "Melaphyre/Asset/AssetTypes.h"

#include <glm/glm.hpp>

#include <cstdint>

// The components of the game UI (Docs/Design/UI.md §5-§7). Screen and canvas space have their origin at
// the top-left corner with +y down; anchors and pivots (0, 0) are the top-left, (1, 1) the bottom-right.
// Plain data with defaults; the UI module (UILayout, UIEventSystem, UISystem) gives them behaviour.

namespace Melaphyre {

	// --- Canvas and rect layout -----------------------------------------------------------------------

	enum class CanvasScaleMode
	{
		ConstantPixelSize = 0, // one canvas unit is ScaleFactor screen pixels
		ScaleWithScreenSize    // the layout scales from ReferenceResolution to the screen
	};

	// MatchWidthOrHeight follows the width (0), the height (1) or a logarithmic blend of both; Expand keeps
	// the whole reference resolution visible (the canvas may grow); Shrink fills the screen with it (the
	// canvas may be cropped).
	enum class CanvasScreenMatchMode
	{
		MatchWidthOrHeight = 0,
		Expand,
		Shrink
	};

	// The root of a UI: drawn over the scene in screen space, laid out at the screen's size.
	struct CanvasComponent
	{
		int32_t SortOrder = 0; // higher canvases draw on top and get the pointer first
		CanvasScaleMode ScaleMode = CanvasScaleMode::ScaleWithScreenSize;
		glm::vec2 ReferenceResolution = glm::vec2(1920.0f, 1080.0f);
		CanvasScreenMatchMode ScreenMatchMode = CanvasScreenMatchMode::MatchWidthOrHeight;
		float MatchWidthOrHeight = 0.5f;
		float ScaleFactor = 1.0f; // ConstantPixelSize
	};

	// Where a UI element sits in its parent's rect (Unity's RectTransform).
	struct RectTransformComponent
	{
		glm::vec2 AnchorMin = glm::vec2(0.5f);
		glm::vec2 AnchorMax = glm::vec2(0.5f);
		glm::vec2 Pivot = glm::vec2(0.5f);
		glm::vec2 AnchoredPosition = glm::vec2(0.0f); // the pivot's offset from the anchors' reference point
		glm::vec2 SizeDelta = glm::vec2(100.0f);      // the size minus the anchors' size
		float Rotation = 0.0f;                        // degrees, clockwise on screen, about the pivot
		glm::vec2 Scale = glm::vec2(1.0f);            // about the pivot; visual only
	};

	// --- Graphics --------------------------------------------------------------------------------------

	enum class ImageType
	{
		Simple = 0, // the image stretched to the rect
		Sliced,     // 9-sliced by the sprite's border
		Filled      // a part of the image, by FillMethod and FillAmount
	};

	enum class ImageFillMethod
	{
		Horizontal = 0,
		Vertical,
		Radial360
	};

	enum class ImageFillOrigin
	{
		Left = 0,
		Right,
		Top,
		Bottom
	};

	struct ImageComponent
	{
		AssetHandle Sprite = 0;  // the image; when empty, Texture
		AssetHandle Texture = 0; // a whole texture; both empty: a solid rectangle
		glm::vec4 Color = glm::vec4(1.0f);
		ImageType Type = ImageType::Simple;
		bool PreserveAspect = false; // Simple and Filled: letterboxed inside the rect
		bool FillCenter = true;      // Sliced
		ImageFillMethod FillMethod = ImageFillMethod::Horizontal;
		ImageFillOrigin FillOrigin = ImageFillOrigin::Left;
		float FillAmount = 1.0f;
		bool FillClockwise = true;
		bool RaycastTarget = true; // receives (and blocks) the pointer
	};

	// Clips its subtree, drawing and pointer, to its rect inset by Padding (left, top, right, bottom).
	struct RectMaskComponent
	{
		glm::vec4 Padding = glm::vec4(0.0f);
	};

	// --- Layout ----------------------------------------------------------------------------------------

	enum class UIAlignment
	{
		UpperLeft = 0,
		UpperCenter,
		UpperRight,
		MiddleLeft,
		MiddleCenter,
		MiddleRight,
		LowerLeft,
		LowerCenter,
		LowerRight
	};

	// The settings of HorizontalLayoutGroup and VerticalLayoutGroup.
	struct LayoutGroupSettings
	{
		glm::vec4 Padding = glm::vec4(0.0f); // left, top, right, bottom
		float Spacing = 0.0f;
		UIAlignment ChildAlignment = UIAlignment::UpperLeft;
		bool ControlChildWidth = false;
		bool ControlChildHeight = false;
		bool ChildForceExpandWidth = false;
		bool ChildForceExpandHeight = false;
		bool ReverseArrangement = false;
	};

	struct HorizontalLayoutGroupComponent : LayoutGroupSettings
	{
	};

	struct VerticalLayoutGroupComponent : LayoutGroupSettings
	{
	};

	enum class GridStartCorner
	{
		UpperLeft = 0,
		UpperRight,
		LowerLeft,
		LowerRight
	};

	enum class GridStartAxis
	{
		Horizontal = 0,
		Vertical
	};

	enum class GridConstraint
	{
		Flexible = 0,
		FixedColumnCount,
		FixedRowCount
	};

	struct GridLayoutGroupComponent
	{
		glm::vec4 Padding = glm::vec4(0.0f); // left, top, right, bottom
		glm::vec2 CellSize = glm::vec2(100.0f);
		glm::vec2 Spacing = glm::vec2(0.0f);
		GridStartCorner StartCorner = GridStartCorner::UpperLeft;
		GridStartAxis StartAxis = GridStartAxis::Horizontal;
		UIAlignment ChildAlignment = UIAlignment::UpperLeft;
		GridConstraint Constraint = GridConstraint::Flexible;
		int32_t ConstraintCount = 2;
	};

	// Overrides the sizes a layout group gives its child; negative values are unset.
	struct LayoutElementComponent
	{
		bool IgnoreLayout = false;
		glm::vec2 MinSize = glm::vec2(-1.0f);
		glm::vec2 PreferredSize = glm::vec2(-1.0f);
		glm::vec2 FlexibleSize = glm::vec2(-1.0f);
	};

}
