#pragma once

#include "Melaphyre/UI/UIComponents.h"

#include <glm/glm.hpp>

#include <cmath>
#include <cstdint>
#include <optional>
#include <span>

namespace Melaphyre {

	// An axis-aligned rectangle (y down). Empty when Max <= Min on an axis or a coordinate is NaN.
	struct UIRect
	{
		glm::vec2 Min = glm::vec2(0.0f);
		glm::vec2 Max = glm::vec2(0.0f);

		glm::vec2 GetSize() const { return Max - Min; }
		glm::vec2 GetCenter() const { return (Min + Max) * 0.5f; }
		bool Contains(const glm::vec2& point) const { return point.x >= Min.x && point.y >= Min.y && point.x < Max.x && point.y < Max.y; }
		bool IsEmpty() const { return !(Max.x > Min.x && Max.y > Min.y); }
		bool IsFinite() const { return std::isfinite(Min.x) && std::isfinite(Min.y) && std::isfinite(Max.x) && std::isfinite(Max.y); }
		bool Overlaps(const UIRect& other) const { return Min.x < other.Max.x && other.Min.x < Max.x && Min.y < other.Max.y && other.Min.y < Max.y; }
		UIRect Intersect(const UIRect& other) const { return { glm::max(Min, other.Min), glm::min(Max, other.Max) }; }
		bool operator==(const UIRect&) const = default;
	};

	// A 2D affine transform: p' = Column0 * p.x + Column1 * p.y + Translation (y down).
	struct UIAffine
	{
		glm::vec2 Column0 = glm::vec2(1.0f, 0.0f);
		glm::vec2 Column1 = glm::vec2(0.0f, 1.0f);
		glm::vec2 Translation = glm::vec2(0.0f);

		static UIAffine Translate(const glm::vec2& offset);
		static UIAffine Scale(const glm::vec2& scale);
		// Clockwise on screen (y down) by `degrees`.
		static UIAffine Rotate(float degrees);

		glm::vec2 Apply(const glm::vec2& point) const { return Column0 * point.x + Column1 * point.y + Translation; }
		UIAffine operator*(const UIAffine& other) const;
		// Null for a degenerate transform (a zero scale).
		std::optional<UIAffine> Inverse() const;
		// Neither rotated nor sheared (each axis maps onto itself).
		bool IsAxisAligned() const { return Column0.y == 0.0f && Column1.x == 0.0f; }
		// The square root of the area scale: how many pixels one unit of length becomes.
		float GetUniformScale() const;
		// The axis-aligned bounds of a transformed rectangle.
		UIRect TransformBounds(const UIRect& rect) const;
		bool operator==(const UIAffine&) const = default;
	};

	// The pure maths of the rect layout (Docs/Design/UI.md §5, §6), unit-tested without a scene.
	class RectLayout
	{
	public:
		// Limits for untrusted component data, so layouts stay finite: positions, sizes, spacings and
		// scales are clamped to +-MaxCoordinate canvas units, anchors and pivots to +-MaxAnchor.
		static constexpr float MaxCoordinate = 1e7f;
		static constexpr float MaxAnchor = 1e3f;

		// The rect of an element inside its parent's rect (Unity's RectTransform maths).
		static UIRect ResolveRect(const RectTransformComponent& rect, const UIRect& parent);
		// The element's rotation and scale about its pivot inside its resolved rect.
		static UIAffine GetLocalTransform(const RectTransformComponent& rect, const UIRect& resolved);
		// Screen pixels per canvas unit for a screen of `screenSize` pixels (> 0, finite).
		static float ComputeScaleFactor(const CanvasComponent& canvas, const glm::vec2& screenSize);

		// The edges of the rect relative to the anchors' corners (the Inspector's Left/Top/Right/Bottom
		// are OffsetMin.x, OffsetMin.y, -OffsetMax.x, -OffsetMax.y).
		static glm::vec2 GetOffsetMin(const RectTransformComponent& rect);
		static glm::vec2 GetOffsetMax(const RectTransformComponent& rect);
		// Sets AnchoredPosition and SizeDelta so that the edges have these offsets (anchors and pivot kept).
		static void SetOffsets(RectTransformComponent& rect, const glm::vec2& offsetMin, const glm::vec2& offsetMax);
		// Changes the anchors and/or the pivot so that the element keeps its rect inside `parent`.
		static void SetAnchorsKeepingRect(RectTransformComponent& rect, const UIRect& parent, const glm::vec2& anchorMin, const glm::vec2& anchorMax);
		static void SetPivotKeepingRect(RectTransformComponent& rect, const UIRect& parent, const glm::vec2& pivot);
		// Makes every value finite and the scale/size usable (for untrusted component data).
		static RectTransformComponent Sanitize(const RectTransformComponent& rect);

		// What a layout group knows of one child along both axes.
		struct ChildSizes
		{
			glm::vec2 Min = glm::vec2(0.0f);
			glm::vec2 Preferred = glm::vec2(0.0f);
			glm::vec2 Flexible = glm::vec2(0.0f);
			glm::vec2 OwnSize = glm::vec2(0.0f); // the child's size from its own RectTransform
		};

		// The fractions (0, 0.5, 1) of an alignment along x and y.
		static glm::vec2 GetAlignmentFraction(UIAlignment alignment);
		// Places the children of a horizontal (`vertical` false) or vertical layout group inside `rect`.
		static void ArrangeLinear(bool vertical, const LayoutGroupSettings& settings, const UIRect& rect, std::span<const ChildSizes> children, std::span<UIRect> placed);
		// Places `placed.size()` children of a grid layout group inside `rect`.
		static void ArrangeGrid(const GridLayoutGroupComponent& grid, const UIRect& rect, std::span<UIRect> placed);
	};

}
