#include <doctest/doctest.h>

#include "Melaphyre/UI/RectLayout.h"

#include <limits>
#include <vector>

using namespace Melaphyre;

// The pure rect-layout maths (Docs/Design/UI.md §5, §6): Unity's RectTransform resolution, canvas
// scaling and layout groups, y down.

namespace {

	constexpr UIRect Parent{ glm::vec2(0.0f), glm::vec2(400.0f, 200.0f) };

	RectTransformComponent Rect(glm::vec2 anchorMin, glm::vec2 anchorMax, glm::vec2 pivot, glm::vec2 position, glm::vec2 sizeDelta)
	{
		RectTransformComponent rect;
		rect.AnchorMin = anchorMin;
		rect.AnchorMax = anchorMax;
		rect.Pivot = pivot;
		rect.AnchoredPosition = position;
		rect.SizeDelta = sizeDelta;
		return rect;
	}

	void CheckRect(const UIRect& rect, glm::vec2 min, glm::vec2 max)
	{
		CHECK(rect.Min.x == doctest::Approx(min.x));
		CHECK(rect.Min.y == doctest::Approx(min.y));
		CHECK(rect.Max.x == doctest::Approx(max.x));
		CHECK(rect.Max.y == doctest::Approx(max.y));
	}

	RectLayout::ChildSizes Child(glm::vec2 own, glm::vec2 min = glm::vec2(0.0f), glm::vec2 preferred = glm::vec2(-1.0f), glm::vec2 flexible = glm::vec2(0.0f))
	{
		RectLayout::ChildSizes sizes;
		sizes.OwnSize = own;
		sizes.Min = min;
		sizes.Preferred = preferred.x < 0.0f ? own : preferred;
		sizes.Flexible = flexible;
		return sizes;
	}

}

TEST_SUITE("UI")
{
	TEST_CASE("RectLayout: point anchors place the pivot at the anchor plus the position")
	{
		// Centre anchor and pivot, 100 x 50.
		CheckRect(RectLayout::ResolveRect(Rect({ 0.5f, 0.5f }, { 0.5f, 0.5f }, { 0.5f, 0.5f }, { 0.0f, 0.0f }, { 100.0f, 50.0f }), Parent), { 150.0f, 75.0f }, { 250.0f, 125.0f });
		// Top-left anchor and pivot, 20 right and 10 down.
		CheckRect(RectLayout::ResolveRect(Rect({ 0.0f, 0.0f }, { 0.0f, 0.0f }, { 0.0f, 0.0f }, { 20.0f, 10.0f }, { 100.0f, 50.0f }), Parent), { 20.0f, 10.0f }, { 120.0f, 60.0f });
		// Bottom-right anchor and pivot, 20 px inward: negative offsets move left and up.
		CheckRect(RectLayout::ResolveRect(Rect({ 1.0f, 1.0f }, { 1.0f, 1.0f }, { 1.0f, 1.0f }, { -20.0f, -20.0f }, { 100.0f, 50.0f }), Parent), { 280.0f, 130.0f }, { 380.0f, 180.0f });
		// The pivot moves the rect around the anchored point.
		CheckRect(RectLayout::ResolveRect(Rect({ 0.5f, 0.0f }, { 0.5f, 0.0f }, { 0.5f, 0.0f }, { 0.0f, 0.0f }, { 100.0f, 50.0f }), Parent), { 150.0f, 0.0f }, { 250.0f, 50.0f });
	}

	TEST_CASE("RectLayout: stretched anchors take the parent's size plus the size delta")
	{
		// Full stretch with 10 px insets: size delta (-20, -20).
		CheckRect(RectLayout::ResolveRect(Rect({ 0.0f, 0.0f }, { 1.0f, 1.0f }, { 0.5f, 0.5f }, { 0.0f, 0.0f }, { -20.0f, -20.0f }), Parent), { 10.0f, 10.0f }, { 390.0f, 190.0f });
		// A bar along the top: stretched horizontally, 30 tall, pivot at the top.
		CheckRect(RectLayout::ResolveRect(Rect({ 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.5f, 0.0f }, { 0.0f, 0.0f }, { 0.0f, 30.0f }), Parent), { 0.0f, 0.0f }, { 400.0f, 30.0f });
		// The right half.
		CheckRect(RectLayout::ResolveRect(Rect({ 0.5f, 0.0f }, { 1.0f, 1.0f }, { 0.5f, 0.5f }, { 0.0f, 0.0f }, { 0.0f, 0.0f }), Parent), { 200.0f, 0.0f }, { 400.0f, 200.0f });
		// Inside a parent that does not start at the origin.
		const UIRect offset{ glm::vec2(100.0f, 50.0f), glm::vec2(300.0f, 150.0f) };
		CheckRect(RectLayout::ResolveRect(Rect({ 0.0f, 0.0f }, { 1.0f, 1.0f }, { 0.5f, 0.5f }, { 0.0f, 0.0f }, { 0.0f, 0.0f }), offset), { 100.0f, 50.0f }, { 300.0f, 150.0f });
	}

	TEST_CASE("RectLayout: offsets are the edges relative to the anchors")
	{
		RectTransformComponent rect = Rect({ 0.0f, 0.0f }, { 1.0f, 1.0f }, { 0.25f, 0.75f }, { 3.0f, 4.0f }, { -20.0f, -40.0f });
		const glm::vec2 offsetMin = RectLayout::GetOffsetMin(rect);
		const glm::vec2 offsetMax = RectLayout::GetOffsetMax(rect);
		const UIRect resolved = RectLayout::ResolveRect(rect, Parent);
		CHECK(resolved.Min.x == doctest::Approx(Parent.Min.x + offsetMin.x));
		CHECK(resolved.Max.y == doctest::Approx(Parent.Max.y + offsetMax.y));

		// Left 10, top 20, right 30, bottom 40.
		RectLayout::SetOffsets(rect, { 10.0f, 20.0f }, { -30.0f, -40.0f });
		CheckRect(RectLayout::ResolveRect(rect, Parent), { 10.0f, 20.0f }, { 370.0f, 160.0f });
		CHECK(RectLayout::GetOffsetMin(rect) == glm::vec2(10.0f, 20.0f));
	}

	TEST_CASE("RectLayout: anchors and pivots change without moving the rect")
	{
		RectTransformComponent rect = Rect({ 0.5f, 0.5f }, { 0.5f, 0.5f }, { 0.5f, 0.5f }, { 30.0f, -10.0f }, { 80.0f, 40.0f });
		const UIRect before = RectLayout::ResolveRect(rect, Parent);
		RectLayout::SetAnchorsKeepingRect(rect, Parent, { 0.0f, 0.0f }, { 1.0f, 1.0f });
		CHECK(rect.AnchorMax == glm::vec2(1.0f));
		CheckRect(RectLayout::ResolveRect(rect, Parent), before.Min, before.Max);
		RectLayout::SetPivotKeepingRect(rect, Parent, { 0.0f, 1.0f });
		CHECK(rect.Pivot == glm::vec2(0.0f, 1.0f));
		CheckRect(RectLayout::ResolveRect(rect, Parent), before.Min, before.Max);
		// Back to a point anchor at the bottom-right: the rect stays, the size delta is the size again.
		RectLayout::SetAnchorsKeepingRect(rect, Parent, { 1.0f, 1.0f }, { 1.0f, 1.0f });
		CheckRect(RectLayout::ResolveRect(rect, Parent), before.Min, before.Max);
		CHECK(rect.SizeDelta.x == doctest::Approx(80.0f));
	}

	TEST_CASE("RectLayout: rotation and scale act about the pivot, clockwise on screen")
	{
		RectTransformComponent rect = Rect({ 0.0f, 0.0f }, { 0.0f, 0.0f }, { 0.0f, 0.0f }, { 100.0f, 100.0f }, { 50.0f, 20.0f });
		rect.Rotation = 90.0f;
		const UIRect resolved = RectLayout::ResolveRect(rect, Parent);
		const UIAffine local = RectLayout::GetLocalTransform(rect, resolved);
		// The pivot stays; the right edge's point (150, 100) turns to straight below it.
		const glm::vec2 pivot = local.Apply({ 100.0f, 100.0f });
		const glm::vec2 right = local.Apply({ 150.0f, 100.0f });
		CHECK(pivot.x == doctest::Approx(100.0f));
		CHECK(pivot.y == doctest::Approx(100.0f));
		CHECK(right.x == doctest::Approx(100.0f).epsilon(1e-4));
		CHECK(right.y == doctest::Approx(150.0f));
		CHECK_FALSE(local.IsAxisAligned());

		rect.Rotation = 0.0f;
		rect.Scale = { 2.0f, 0.5f };
		const UIAffine scaled = RectLayout::GetLocalTransform(rect, resolved);
		CHECK(scaled.IsAxisAligned());
		const glm::vec2 corner = scaled.Apply({ 150.0f, 120.0f });
		CHECK(corner.x == doctest::Approx(200.0f));
		CHECK(corner.y == doctest::Approx(110.0f));
		const UIRect bounds = scaled.TransformBounds(resolved);
		CheckRect(bounds, { 100.0f, 100.0f }, { 200.0f, 110.0f });

		const std::optional<UIAffine> inverse = scaled.Inverse();
		REQUIRE(inverse);
		const glm::vec2 back = inverse->Apply(corner);
		CHECK(back.x == doctest::Approx(150.0f));
		CHECK(back.y == doctest::Approx(120.0f));
		CHECK_FALSE(UIAffine::Scale({ 0.0f, 1.0f }).Inverse());
		CHECK(UIAffine::Scale({ 2.0f, 8.0f }).GetUniformScale() == doctest::Approx(4.0f));
		CHECK((UIAffine::Translate({ 1.0f, 2.0f }) * UIAffine::Scale({ 3.0f, 3.0f })).Apply({ 1.0f, 1.0f }) == glm::vec2(4.0f, 5.0f));
	}

	TEST_CASE("RectLayout: canvas scale modes")
	{
		CanvasComponent canvas;
		canvas.ReferenceResolution = { 1920.0f, 1080.0f };
		canvas.MatchWidthOrHeight = 0.0f;
		CHECK(RectLayout::ComputeScaleFactor(canvas, { 3840.0f, 2160.0f }) == doctest::Approx(2.0f));
		CHECK(RectLayout::ComputeScaleFactor(canvas, { 1280.0f, 720.0f }) == doctest::Approx(2.0f / 3.0f));
		// 4:3 at 1024 x 768: width match gives 1024 / 1920, height match 768 / 1080.
		CHECK(RectLayout::ComputeScaleFactor(canvas, { 1024.0f, 768.0f }) == doctest::Approx(1024.0f / 1920.0f));
		canvas.MatchWidthOrHeight = 1.0f;
		CHECK(RectLayout::ComputeScaleFactor(canvas, { 1024.0f, 768.0f }) == doctest::Approx(768.0f / 1080.0f));
		// Half way blends logarithmically: the geometric mean of the two ratios.
		canvas.MatchWidthOrHeight = 0.5f;
		CHECK(RectLayout::ComputeScaleFactor(canvas, { 1024.0f, 768.0f }) == doctest::Approx(std::sqrt((1024.0f / 1920.0f) * (768.0f / 1080.0f))));
		canvas.ScreenMatchMode = CanvasScreenMatchMode::Expand;
		CHECK(RectLayout::ComputeScaleFactor(canvas, { 1024.0f, 768.0f }) == doctest::Approx(1024.0f / 1920.0f));
		canvas.ScreenMatchMode = CanvasScreenMatchMode::Shrink;
		CHECK(RectLayout::ComputeScaleFactor(canvas, { 1024.0f, 768.0f }) == doctest::Approx(768.0f / 1080.0f));

		canvas.ScaleMode = CanvasScaleMode::ConstantPixelSize;
		canvas.ScaleFactor = 1.5f;
		CHECK(RectLayout::ComputeScaleFactor(canvas, { 1024.0f, 768.0f }) == doctest::Approx(1.5f));
		// Broken values never reach the layout.
		canvas.ScaleFactor = std::numeric_limits<float>::quiet_NaN();
		CHECK(RectLayout::ComputeScaleFactor(canvas, { 1024.0f, 768.0f }) == doctest::Approx(1.0f));
		canvas.ScaleFactor = 0.0f;
		CHECK(RectLayout::ComputeScaleFactor(canvas, { 1024.0f, 768.0f }) > 0.0f);
		canvas.ScaleMode = CanvasScaleMode::ScaleWithScreenSize;
		canvas.ReferenceResolution = { 0.0f, -5.0f };
		CHECK(std::isfinite(RectLayout::ComputeScaleFactor(canvas, { 1024.0f, 768.0f })));
	}

	TEST_CASE("RectLayout: sanitizing keeps untrusted values finite")
	{
		RectTransformComponent rect;
		const float nan = std::numeric_limits<float>::quiet_NaN();
		rect.AnchorMin = { nan, 0.0f };
		rect.SizeDelta = { std::numeric_limits<float>::infinity(), 5.0f };
		rect.Rotation = nan;
		rect.Scale = { nan, 1e30f };
		const RectTransformComponent sanitized = RectLayout::Sanitize(rect);
		CHECK(sanitized.AnchorMin == glm::vec2(0.5f, 0.0f));
		CHECK(sanitized.SizeDelta == glm::vec2(0.0f, 5.0f));
		CHECK(sanitized.Rotation == 0.0f);
		CHECK(sanitized.Scale.x == 1.0f);
		CHECK(std::isfinite(sanitized.Scale.y));
	}

	TEST_CASE("RectLayout: vertical layout groups stack children with padding, spacing and alignment")
	{
		VerticalLayoutGroupComponent group;
		group.Padding = { 10.0f, 20.0f, 10.0f, 20.0f };
		group.Spacing = 5.0f;
		const UIRect rect{ glm::vec2(0.0f), glm::vec2(200.0f, 300.0f) };
		const std::vector<RectLayout::ChildSizes> children = { Child({ 100.0f, 40.0f }), Child({ 50.0f, 60.0f }) };
		std::vector<UIRect> placed(2);

		// Uncontrolled: own sizes, top-left.
		RectLayout::ArrangeLinear(true, group, rect, children, placed);
		CheckRect(placed[0], { 10.0f, 20.0f }, { 110.0f, 60.0f });
		CheckRect(placed[1], { 10.0f, 65.0f }, { 60.0f, 125.0f });

		// Centred: the block (40 + 5 + 60) sits in the middle of the 260 inner pixels; each child centred.
		group.ChildAlignment = UIAlignment::MiddleCenter;
		RectLayout::ArrangeLinear(true, group, rect, children, placed);
		CheckRect(placed[0], { 50.0f, 97.5f }, { 150.0f, 137.5f });
		CheckRect(placed[1], { 75.0f, 142.5f }, { 125.0f, 202.5f });

		// Controlled width with force expand: every child as wide as the inner width.
		group.ChildAlignment = UIAlignment::UpperLeft;
		group.ControlChildWidth = true;
		group.ChildForceExpandWidth = true;
		RectLayout::ArrangeLinear(true, group, rect, children, placed);
		CheckRect(placed[0], { 10.0f, 20.0f }, { 190.0f, 60.0f });
		CheckRect(placed[1], { 10.0f, 65.0f }, { 190.0f, 125.0f });

		// Controlled and expanded height: the 260 - 5 inner pixels split by preferred size plus flexible share.
		group.ControlChildHeight = true;
		group.ChildForceExpandHeight = true;
		RectLayout::ArrangeLinear(true, group, rect, children, placed);
		// Surplus 300 - (40 + 60 + 5 + 40) = 155 shared equally (flexible 1 each).
		CHECK(placed[0].GetSize().y == doctest::Approx(40.0f + 77.5f));
		CHECK(placed[1].GetSize().y == doctest::Approx(60.0f + 77.5f));
		CHECK(placed[1].Max.y == doctest::Approx(280.0f));

		// Reversed: the last child first.
		group.ControlChildHeight = false;
		group.ChildForceExpandHeight = false;
		group.ReverseArrangement = true;
		RectLayout::ArrangeLinear(true, group, rect, children, placed);
		CHECK(placed[1].Min.y == doctest::Approx(20.0f));
		CHECK(placed[0].Min.y == doctest::Approx(85.0f));
	}

	TEST_CASE("RectLayout: horizontal layout groups share space by min, preferred and flexible sizes")
	{
		HorizontalLayoutGroupComponent group;
		group.ControlChildWidth = true;
		group.ControlChildHeight = true;
		const UIRect rect{ glm::vec2(0.0f), glm::vec2(300.0f, 50.0f) };
		// A label of preferred 100 and a flexible bar.
		std::vector<RectLayout::ChildSizes> children = { Child({ 100.0f, 30.0f }), Child({ 10.0f, 30.0f }, { 20.0f, 0.0f }, { 50.0f, 30.0f }, { 1.0f, 0.0f }) };
		std::vector<UIRect> placed(2);
		RectLayout::ArrangeLinear(false, group, rect, children, placed);
		CheckRect(placed[0], { 0.0f, 0.0f }, { 100.0f, 30.0f });
		CheckRect(placed[1], { 100.0f, 0.0f }, { 300.0f, 30.0f });

		// Too little room: sizes shrink from preferred towards min.
		const UIRect narrow{ glm::vec2(0.0f), glm::vec2(70.0f, 50.0f) };
		RectLayout::ArrangeLinear(false, group, narrow, children, placed);
		// min total 20, preferred total 150: (70 - 20) / 130 of the way from min to preferred.
		const float t = 50.0f / 130.0f;
		CHECK(placed[0].GetSize().x == doctest::Approx(100.0f * t));
		CHECK(placed[1].GetSize().x == doctest::Approx(20.0f + 30.0f * t));
		CHECK(placed[1].Max.x == doctest::Approx(70.0f));

		// Uncontrolled children keep their own size; force expand turns free space into gaps.
		group.ControlChildWidth = false;
		group.ChildForceExpandWidth = true;
		children = { Child({ 50.0f, 30.0f }), Child({ 50.0f, 30.0f }) };
		RectLayout::ArrangeLinear(false, group, rect, children, placed);
		CHECK(placed[0].GetSize().x == doctest::Approx(50.0f));
		CHECK(placed[1].Min.x == doctest::Approx(150.0f));
		CHECK(placed[1].GetSize().x == doctest::Approx(50.0f));
		std::vector<UIRect> none;
		RectLayout::ArrangeLinear(false, group, rect, {}, none);
	}

	TEST_CASE("RectLayout: grid layout groups fill cells by axis, corner and constraint")
	{
		GridLayoutGroupComponent grid;
		grid.CellSize = { 50.0f, 40.0f };
		grid.Spacing = { 10.0f, 5.0f };
		grid.Padding = { 5.0f, 5.0f, 5.0f, 5.0f };
		const UIRect rect{ glm::vec2(0.0f), glm::vec2(180.0f, 200.0f) };
		std::vector<UIRect> placed(5);
		// Flexible: (180 - 10 + 10) / 60 = 3 columns.
		RectLayout::ArrangeGrid(grid, rect, placed);
		CheckRect(placed[0], { 5.0f, 5.0f }, { 55.0f, 45.0f });
		CheckRect(placed[2], { 125.0f, 5.0f }, { 175.0f, 45.0f });
		CheckRect(placed[3], { 5.0f, 50.0f }, { 55.0f, 90.0f });

		// Vertical start axis: columns first.
		grid.StartAxis = GridStartAxis::Vertical;
		grid.Constraint = GridConstraint::FixedRowCount;
		grid.ConstraintCount = 2;
		RectLayout::ArrangeGrid(grid, rect, placed);
		CheckRect(placed[1], { 5.0f, 50.0f }, { 55.0f, 90.0f });
		CheckRect(placed[2], { 65.0f, 5.0f }, { 115.0f, 45.0f });

		// Two fixed columns from the upper right, centred.
		grid.StartAxis = GridStartAxis::Horizontal;
		grid.Constraint = GridConstraint::FixedColumnCount;
		grid.StartCorner = GridStartCorner::UpperRight;
		grid.ChildAlignment = UIAlignment::UpperCenter;
		RectLayout::ArrangeGrid(grid, rect, placed);
		// Two cells and a gap (110) centred in 170 inner pixels: from 35.
		CheckRect(placed[0], { 95.0f, 5.0f }, { 145.0f, 45.0f });
		CheckRect(placed[1], { 35.0f, 5.0f }, { 85.0f, 45.0f });
		CHECK(placed[4].Min.y == doctest::Approx(95.0f));

		// Degenerate cells do not divide by zero.
		grid.CellSize = { 0.0f, 0.0f };
		grid.Spacing = { 0.0f, 0.0f };
		grid.Constraint = GridConstraint::Flexible;
		RectLayout::ArrangeGrid(grid, rect, placed);
		CHECK(std::isfinite(placed[4].Min.x));
		CHECK(RectLayout::GetAlignmentFraction(UIAlignment::LowerRight) == glm::vec2(1.0f));
	}

	TEST_CASE("RectLayout: 1e30-class values in components stay finite")
	{
		// Anchors and pivots far beyond any parent are clamped; the rect stays finite.
		RectTransformComponent rect;
		rect.AnchorMin = glm::vec2(1e36f, 0.5f);
		rect.AnchorMax = glm::vec2(1e36f, 0.5f);
		rect.Pivot = glm::vec2(-1e30f, 0.5f);
		rect.SizeDelta = glm::vec2(1e30f, 10.0f);
		const RectTransformComponent sanitized = RectLayout::Sanitize(rect);
		CHECK(sanitized.AnchorMin.x == RectLayout::MaxAnchor);
		CHECK(sanitized.Pivot.x == -RectLayout::MaxAnchor);
		CHECK(sanitized.SizeDelta.x == RectLayout::MaxCoordinate);
		CHECK(RectLayout::ResolveRect(sanitized, UIRect{ glm::vec2(0.0f), glm::vec2(1920.0f, 1080.0f) }).IsFinite());

		// Spacings and cell sizes of 1e38 and more.
		const UIRect area{ glm::vec2(0.0f), glm::vec2(400.0f, 300.0f) };
		std::vector<RectLayout::ChildSizes> children(3);
		for (RectLayout::ChildSizes& child : children)
			child.OwnSize = child.Preferred = glm::vec2(50.0f);
		std::vector<UIRect> placed(3);
		LayoutGroupSettings group;
		group.Spacing = 3e38f;
		RectLayout::ArrangeLinear(false, group, area, children, placed);
		for (const UIRect& child : placed)
			CHECK(child.IsFinite());
		GridLayoutGroupComponent grid;
		grid.CellSize = glm::vec2(1e38f);
		grid.Spacing = glm::vec2(3e38f);
		RectLayout::ArrangeGrid(grid, area, placed);
		for (const UIRect& child : placed)
			CHECK(child.IsFinite());
		// Tiny cells make about 1e22 fit: the count is clamped before it becomes an integer.
		grid.CellSize = glm::vec2(1e-20f);
		grid.Spacing = glm::vec2(0.0f);
		RectLayout::ArrangeGrid(grid, area, placed);
		for (const UIRect& child : placed)
			CHECK(child.IsFinite());
		CHECK(placed[2].Min.x > placed[1].Min.x);

		// NaN rects are empty and finite checks see infinities.
		const float nan = std::numeric_limits<float>::quiet_NaN();
		CHECK(UIRect{ glm::vec2(0.0f), glm::vec2(nan, 1.0f) }.IsEmpty());
		CHECK_FALSE(UIRect{ glm::vec2(0.0f), glm::vec2(std::numeric_limits<float>::infinity(), 1.0f) }.IsFinite());
	}
}
