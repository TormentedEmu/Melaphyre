#include "mppch.h"
#include "RectLayout.h"

namespace Melaphyre {

	namespace {

		// Canvas sizes outside this range are almost certainly mistakes; they would overflow layouts.
		constexpr float MinScaleFactor = 1e-3f;
		constexpr float MaxScaleFactor = 1e3f;
		constexpr float MaxCoordinate = RectLayout::MaxCoordinate;

		float FiniteOr(float value, float fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		glm::vec2 FiniteOr(const glm::vec2& value, const glm::vec2& fallback)
		{
			return glm::vec2(FiniteOr(value.x, fallback.x), FiniteOr(value.y, fallback.y));
		}

		glm::vec2 ClampCoordinates(const glm::vec2& value)
		{
			return glm::clamp(value, glm::vec2(-MaxCoordinate), glm::vec2(MaxCoordinate));
		}

		float ClampCoordinate(float value)
		{
			return std::clamp(FiniteOr(value, 0.0f), -MaxCoordinate, MaxCoordinate);
		}

		glm::vec2 ClampAnchor(const glm::vec2& value, const glm::vec2& fallback)
		{
			return glm::clamp(FiniteOr(value, fallback), glm::vec2(-RectLayout::MaxAnchor), glm::vec2(RectLayout::MaxAnchor));
		}

		glm::vec4 FinitePadding(const glm::vec4& padding)
		{
			glm::vec4 result;
			for (int i = 0; i < 4; i++)
				result[i] = std::clamp(FiniteOr(padding[i], 0.0f), -MaxCoordinate, MaxCoordinate);
			return result;
		}

		float PaddingStart(const glm::vec4& padding, int axis)
		{
			return axis == 0 ? padding.x : padding.y;
		}

		float PaddingTotal(const glm::vec4& padding, int axis)
		{
			return axis == 0 ? padding.x + padding.z : padding.y + padding.w;
		}

		// Unity's LayoutGroup.GetStartOffset: where content of `requiredSpace` (without padding) starts.
		float StartOffset(const glm::vec4& padding, UIAlignment alignment, const UIRect& rect, int axis, float requiredSpace)
		{
			const float required = requiredSpace + PaddingTotal(padding, axis);
			const float available = rect.GetSize()[axis];
			const float surplus = available - required;
			return PaddingStart(padding, axis) + surplus * RectLayout::GetAlignmentFraction(alignment)[axis];
		}

	}

	UIAffine UIAffine::Translate(const glm::vec2& offset)
	{
		UIAffine affine;
		affine.Translation = offset;
		return affine;
	}

	UIAffine UIAffine::Scale(const glm::vec2& scale)
	{
		UIAffine affine;
		affine.Column0 = glm::vec2(scale.x, 0.0f);
		affine.Column1 = glm::vec2(0.0f, scale.y);
		return affine;
	}

	UIAffine UIAffine::Rotate(float degrees)
	{
		// y points down, so the usual rotation matrix turns clockwise on screen.
		const float radians = glm::radians(degrees);
		const float cosine = std::cos(radians);
		const float sine = std::sin(radians);
		UIAffine affine;
		affine.Column0 = glm::vec2(cosine, sine);
		affine.Column1 = glm::vec2(-sine, cosine);
		return affine;
	}

	UIAffine UIAffine::operator*(const UIAffine& other) const
	{
		UIAffine result;
		result.Column0 = Column0 * other.Column0.x + Column1 * other.Column0.y;
		result.Column1 = Column0 * other.Column1.x + Column1 * other.Column1.y;
		result.Translation = Apply(other.Translation);
		return result;
	}

	std::optional<UIAffine> UIAffine::Inverse() const
	{
		const float determinant = Column0.x * Column1.y - Column1.x * Column0.y;
		if (!std::isfinite(determinant) || std::abs(determinant) < 1e-12f)
			return std::nullopt;
		const float inverse = 1.0f / determinant;
		UIAffine result;
		result.Column0 = glm::vec2(Column1.y, -Column0.y) * inverse;
		result.Column1 = glm::vec2(-Column1.x, Column0.x) * inverse;
		result.Translation = -(result.Column0 * Translation.x + result.Column1 * Translation.y);
		return result;
	}

	float UIAffine::GetUniformScale() const
	{
		return std::sqrt(std::abs(Column0.x * Column1.y - Column1.x * Column0.y));
	}

	UIRect UIAffine::TransformBounds(const UIRect& rect) const
	{
		const glm::vec2 corners[4] = { Apply(rect.Min), Apply(glm::vec2(rect.Max.x, rect.Min.y)), Apply(glm::vec2(rect.Min.x, rect.Max.y)), Apply(rect.Max) };
		UIRect bounds{ corners[0], corners[0] };
		for (const glm::vec2& corner : corners)
		{
			bounds.Min = glm::min(bounds.Min, corner);
			bounds.Max = glm::max(bounds.Max, corner);
		}
		return bounds;
	}

	RectTransformComponent RectLayout::Sanitize(const RectTransformComponent& rect)
	{
		RectTransformComponent result;
		result.AnchorMin = ClampAnchor(rect.AnchorMin, glm::vec2(0.5f));
		result.AnchorMax = ClampAnchor(rect.AnchorMax, glm::vec2(0.5f));
		result.Pivot = ClampAnchor(rect.Pivot, glm::vec2(0.5f));
		result.AnchoredPosition = ClampCoordinates(FiniteOr(rect.AnchoredPosition, glm::vec2(0.0f)));
		result.SizeDelta = ClampCoordinates(FiniteOr(rect.SizeDelta, glm::vec2(0.0f)));
		result.Rotation = FiniteOr(rect.Rotation, 0.0f);
		result.Scale = ClampCoordinates(FiniteOr(rect.Scale, glm::vec2(1.0f)));
		return result;
	}

	UIRect RectLayout::ResolveRect(const RectTransformComponent& rect, const UIRect& parent)
	{
		const glm::vec2 parentSize = parent.GetSize();
		const glm::vec2 anchorMin = parent.Min + rect.AnchorMin * parentSize;
		const glm::vec2 anchorMax = parent.Min + rect.AnchorMax * parentSize;
		const glm::vec2 size = (anchorMax - anchorMin) + rect.SizeDelta;
		const glm::vec2 reference = anchorMin + (anchorMax - anchorMin) * rect.Pivot;
		const glm::vec2 pivotPoint = reference + rect.AnchoredPosition;
		UIRect resolved;
		resolved.Min = pivotPoint - size * rect.Pivot;
		resolved.Max = resolved.Min + size;
		return resolved;
	}

	UIAffine RectLayout::GetLocalTransform(const RectTransformComponent& rect, const UIRect& resolved)
	{
		if (rect.Rotation == 0.0f && rect.Scale == glm::vec2(1.0f))
			return UIAffine();
		const glm::vec2 pivot = resolved.Min + resolved.GetSize() * rect.Pivot;
		return UIAffine::Translate(pivot) * UIAffine::Rotate(rect.Rotation) * UIAffine::Scale(rect.Scale) * UIAffine::Translate(-pivot);
	}

	float RectLayout::ComputeScaleFactor(const CanvasComponent& canvas, const glm::vec2& screenSize)
	{
		float scale = 1.0f;
		if (canvas.ScaleMode == CanvasScaleMode::ConstantPixelSize)
		{
			scale = FiniteOr(canvas.ScaleFactor, 1.0f);
		}
		else
		{
			const glm::vec2 reference = glm::max(FiniteOr(canvas.ReferenceResolution, glm::vec2(1920.0f, 1080.0f)), glm::vec2(1.0f));
			const glm::vec2 screen = glm::max(screenSize, glm::vec2(1.0f));
			const glm::vec2 ratio = screen / reference;
			switch (canvas.ScreenMatchMode)
			{
				case CanvasScreenMatchMode::MatchWidthOrHeight:
				{
					const float match = std::clamp(FiniteOr(canvas.MatchWidthOrHeight, 0.5f), 0.0f, 1.0f);
					scale = std::exp2(glm::mix(std::log2(ratio.x), std::log2(ratio.y), match));
					break;
				}
				case CanvasScreenMatchMode::Expand: scale = std::min(ratio.x, ratio.y); break;
				case CanvasScreenMatchMode::Shrink: scale = std::max(ratio.x, ratio.y); break;
			}
		}
		return std::isfinite(scale) ? std::clamp(scale, MinScaleFactor, MaxScaleFactor) : 1.0f;
	}

	glm::vec2 RectLayout::GetOffsetMin(const RectTransformComponent& rect)
	{
		return rect.AnchoredPosition - rect.SizeDelta * rect.Pivot;
	}

	glm::vec2 RectLayout::GetOffsetMax(const RectTransformComponent& rect)
	{
		return rect.AnchoredPosition + rect.SizeDelta * (glm::vec2(1.0f) - rect.Pivot);
	}

	void RectLayout::SetOffsets(RectTransformComponent& rect, const glm::vec2& offsetMin, const glm::vec2& offsetMax)
	{
		rect.SizeDelta = offsetMax - offsetMin;
		rect.AnchoredPosition = offsetMin + rect.SizeDelta * rect.Pivot;
	}

	void RectLayout::SetAnchorsKeepingRect(RectTransformComponent& rect, const UIRect& parent, const glm::vec2& anchorMin, const glm::vec2& anchorMax)
	{
		const UIRect current = ResolveRect(rect, parent);
		rect.AnchorMin = anchorMin;
		rect.AnchorMax = anchorMax;
		const glm::vec2 parentSize = parent.GetSize();
		SetOffsets(rect, current.Min - (parent.Min + anchorMin * parentSize), current.Max - (parent.Min + anchorMax * parentSize));
	}

	void RectLayout::SetPivotKeepingRect(RectTransformComponent& rect, const UIRect& parent, const glm::vec2& pivot)
	{
		// The offsets locate the edges whatever the pivot.
		const UIRect current = ResolveRect(rect, parent);
		rect.Pivot = pivot;
		const glm::vec2 parentSize = parent.GetSize();
		SetOffsets(rect, current.Min - (parent.Min + rect.AnchorMin * parentSize), current.Max - (parent.Min + rect.AnchorMax * parentSize));
	}

	glm::vec2 RectLayout::GetAlignmentFraction(UIAlignment alignment)
	{
		const uint32_t index = std::min(static_cast<uint32_t>(alignment), 8u);
		return glm::vec2(static_cast<float>(index % 3) * 0.5f, static_cast<float>(index / 3) * 0.5f);
	}

	void RectLayout::ArrangeLinear(bool vertical, const LayoutGroupSettings& settings, const UIRect& rect, std::span<const ChildSizes> children, std::span<UIRect> placed)
	{
		const size_t count = std::min(children.size(), placed.size());
		if (count == 0)
			return;
		const glm::vec4 padding = FinitePadding(settings.Padding);
		const float spacing = ClampCoordinate(settings.Spacing);
		const glm::vec2 alignment = GetAlignmentFraction(settings.ChildAlignment);
		const int mainAxis = vertical ? 1 : 0;

		for (int axis = 0; axis < 2; axis++)
		{
			const bool controlSize = axis == 0 ? settings.ControlChildWidth : settings.ControlChildHeight;
			const bool forceExpand = axis == 0 ? settings.ChildForceExpandWidth : settings.ChildForceExpandHeight;
			const float size = rect.GetSize()[axis];
			const float innerSize = size - PaddingTotal(padding, axis);

			// Unity's GetChildSizes: an uncontrolled child keeps its own size.
			const auto sizesOf = [&](const ChildSizes& child, float& min, float& preferred, float& flexible) {
				if (!controlSize)
				{
					min = child.OwnSize[axis];
					preferred = min;
					flexible = 0.0f;
				}
				else
				{
					min = child.Min[axis];
					preferred = std::max(child.Preferred[axis], min);
					flexible = child.Flexible[axis];
				}
				if (forceExpand)
					flexible = std::max(flexible, 1.0f);
			};

			if (axis != mainAxis)
			{
				for (size_t index = 0; index < count; index++)
				{
					float min = 0.0f;
					float preferred = 0.0f;
					float flexible = 0.0f;
					sizesOf(children[index], min, preferred, flexible);
					const float required = std::max(std::max(min, std::min(innerSize, flexible > 0.0f ? size : preferred)), 0.0f);
					const float start = StartOffset(padding, settings.ChildAlignment, rect, axis, required);
					const float childSize = controlSize ? required : children[index].OwnSize[axis];
					const float offset = controlSize ? 0.0f : (required - childSize) * alignment[axis];
					placed[index].Min[axis] = rect.Min[axis] + start + offset;
					placed[index].Max[axis] = placed[index].Min[axis] + childSize;
				}
				continue;
			}

			float totalMin = PaddingTotal(padding, axis);
			float totalPreferred = totalMin;
			float totalFlexible = 0.0f;
			for (size_t index = 0; index < count; index++)
			{
				float min = 0.0f;
				float preferred = 0.0f;
				float flexible = 0.0f;
				sizesOf(children[index], min, preferred, flexible);
				totalMin += min + (index > 0 ? spacing : 0.0f);
				totalPreferred += preferred + (index > 0 ? spacing : 0.0f);
				totalFlexible += flexible;
			}
			totalPreferred = std::max(totalPreferred, totalMin);

			float position = PaddingStart(padding, axis);
			float flexibleMultiplier = 0.0f;
			const float surplus = size - totalPreferred;
			if (surplus > 0.0f)
			{
				if (totalFlexible == 0.0f)
					position = StartOffset(padding, settings.ChildAlignment, rect, axis, totalPreferred - PaddingTotal(padding, axis));
				else
					flexibleMultiplier = surplus / totalFlexible;
			}
			float minMaxLerp = 0.0f;
			if (totalMin != totalPreferred)
				minMaxLerp = std::clamp((size - totalMin) / (totalPreferred - totalMin), 0.0f, 1.0f);

			for (size_t step = 0; step < count; step++)
			{
				const size_t index = settings.ReverseArrangement ? count - 1 - step : step;
				float min = 0.0f;
				float preferred = 0.0f;
				float flexible = 0.0f;
				sizesOf(children[index], min, preferred, flexible);
				const float cell = glm::mix(min, preferred, minMaxLerp) + flexible * flexibleMultiplier;
				const float childSize = controlSize ? cell : children[index].OwnSize[axis];
				const float offset = controlSize ? 0.0f : (cell - childSize) * alignment[axis];
				placed[index].Min[axis] = rect.Min[axis] + position + offset;
				placed[index].Max[axis] = placed[index].Min[axis] + childSize;
				position += cell + spacing;
			}
		}
	}

	void RectLayout::ArrangeGrid(const GridLayoutGroupComponent& grid, const UIRect& rect, std::span<UIRect> placed)
	{
		const size_t count = placed.size();
		if (count == 0)
			return;
		const glm::vec4 padding = FinitePadding(grid.Padding);
		const glm::vec2 cellSize = glm::clamp(FiniteOr(grid.CellSize, glm::vec2(100.0f)), glm::vec2(0.0f), glm::vec2(MaxCoordinate));
		const glm::vec2 spacing = ClampCoordinates(FiniteOr(grid.Spacing, glm::vec2(0.0f)));
		const glm::vec2 size = rect.GetSize();
		const int64_t childCount = static_cast<int64_t>(count);
		const int64_t constraint = std::max<int64_t>(grid.ConstraintCount, 1);

		const auto fitting = [&](int axis) {
			const float stride = cellSize[axis] + spacing[axis];
			if (stride <= 0.0f)
				return childCount;
			const float cells = std::floor((size[axis] - PaddingTotal(padding, axis) + spacing[axis] + 0.001f) / stride);
			// Clamped as a float first: converting a float beyond int64_t's range is undefined.
			if (!std::isfinite(cells))
				return int64_t(1);
			return static_cast<int64_t>(std::clamp(cells, 1.0f, static_cast<float>(childCount)));
		};
		int64_t cellsX = 1;
		int64_t cellsY = 1;
		if (grid.Constraint == GridConstraint::FixedColumnCount)
		{
			cellsX = constraint;
			cellsY = (childCount + cellsX - 1) / cellsX;
		}
		else if (grid.Constraint == GridConstraint::FixedRowCount)
		{
			cellsY = constraint;
			cellsX = (childCount + cellsY - 1) / cellsY;
		}
		else
		{
			cellsX = fitting(0);
			cellsY = fitting(1);
		}

		const bool horizontal = grid.StartAxis == GridStartAxis::Horizontal;
		const int64_t perMainAxis = std::max<int64_t>(horizontal ? cellsX : cellsY, 1);
		const int64_t lines = (childCount + perMainAxis - 1) / perMainAxis;
		const int64_t actualX = horizontal ? std::clamp<int64_t>(cellsX, 1, childCount) : std::clamp<int64_t>(cellsX, 1, lines);
		const int64_t actualY = horizontal ? std::clamp<int64_t>(cellsY, 1, lines) : std::clamp<int64_t>(cellsY, 1, childCount);
		const glm::vec2 required(static_cast<float>(actualX) * cellSize.x + static_cast<float>(actualX - 1) * spacing.x, static_cast<float>(actualY) * cellSize.y + static_cast<float>(actualY - 1) * spacing.y);
		const glm::vec2 start(StartOffset(padding, grid.ChildAlignment, rect, 0, required.x), StartOffset(padding, grid.ChildAlignment, rect, 1, required.y));
		const int corner = static_cast<int>(grid.StartCorner);

		for (int64_t index = 0; index < childCount; index++)
		{
			int64_t x = horizontal ? index % perMainAxis : index / perMainAxis;
			int64_t y = horizontal ? index / perMainAxis : index % perMainAxis;
			if (corner % 2 == 1)
				x = actualX - 1 - x;
			if (corner / 2 == 1)
				y = actualY - 1 - y;
			UIRect& cell = placed[static_cast<size_t>(index)];
			cell.Min = rect.Min + start + (cellSize + spacing) * glm::vec2(static_cast<float>(x), static_cast<float>(y));
			cell.Max = cell.Min + cellSize;
		}
	}

}
