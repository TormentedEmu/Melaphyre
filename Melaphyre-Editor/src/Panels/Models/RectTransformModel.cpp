#include "RectTransformModel.h"

#include <array>

namespace Melaphyre {

	namespace {

		constexpr std::array<std::string_view, 16> PresetNames = {
			"TopLeft", "TopCenter", "TopRight", "TopStretch",
			"MiddleLeft", "MiddleCenter", "MiddleRight", "MiddleStretch",
			"BottomLeft", "BottomCenter", "BottomRight", "BottomStretch",
			"StretchLeft", "StretchCenter", "StretchRight", "StretchAll"
		};

		// The anchors of one preset axis (y down: Start is the top).
		glm::vec2 AxisAnchors(AnchorPresetAxis axis)
		{
			switch (axis)
			{
				case AnchorPresetAxis::Start: return glm::vec2(0.0f, 0.0f);
				case AnchorPresetAxis::Center: return glm::vec2(0.5f, 0.5f);
				case AnchorPresetAxis::End: return glm::vec2(1.0f, 1.0f);
				case AnchorPresetAxis::Stretch: return glm::vec2(0.0f, 1.0f);
			}
			return glm::vec2(0.5f);
		}

		float AxisPivot(AnchorPresetAxis axis)
		{
			switch (axis)
			{
				case AnchorPresetAxis::Start: return 0.0f;
				case AnchorPresetAxis::End: return 1.0f;
				case AnchorPresetAxis::Center:
				case AnchorPresetAxis::Stretch: return 0.5f;
			}
			return 0.5f;
		}

		std::optional<AnchorPresetAxis> FindAxis(float anchorMin, float anchorMax)
		{
			for (AnchorPresetAxis axis : { AnchorPresetAxis::Start, AnchorPresetAxis::Center, AnchorPresetAxis::End, AnchorPresetAxis::Stretch })
			{
				const glm::vec2 anchors = AxisAnchors(axis);
				if (anchors.x == anchorMin && anchors.y == anchorMax)
					return axis;
			}
			return std::nullopt;
		}

	}

	std::span<const std::string_view> RectTransformModel::GetPresetNames()
	{
		return PresetNames;
	}

	std::optional<AnchorPreset> RectTransformModel::ParsePreset(std::string_view name)
	{
		for (size_t index = 0; index < PresetNames.size(); index++)
		{
			if (PresetNames[index] == name)
				return AnchorPreset{ static_cast<AnchorPresetAxis>(index % 4), static_cast<AnchorPresetAxis>(index / 4) };
		}
		return std::nullopt;
	}

	std::string_view RectTransformModel::GetPresetName(AnchorPreset preset)
	{
		const size_t index = static_cast<size_t>(preset.Vertical) * 4 + static_cast<size_t>(preset.Horizontal);
		return index < PresetNames.size() ? PresetNames[index] : std::string_view("MiddleCenter");
	}

	std::optional<AnchorPreset> RectTransformModel::FindPreset(const glm::vec2& anchorMin, const glm::vec2& anchorMax)
	{
		const std::optional<AnchorPresetAxis> horizontal = FindAxis(anchorMin.x, anchorMax.x);
		const std::optional<AnchorPresetAxis> vertical = FindAxis(anchorMin.y, anchorMax.y);
		if (!horizontal || !vertical)
			return std::nullopt;
		return AnchorPreset{ *horizontal, *vertical };
	}

	void RectTransformModel::GetPresetAnchors(AnchorPreset preset, glm::vec2& anchorMin, glm::vec2& anchorMax)
	{
		const glm::vec2 horizontal = AxisAnchors(preset.Horizontal);
		const glm::vec2 vertical = AxisAnchors(preset.Vertical);
		anchorMin = glm::vec2(horizontal.x, vertical.x);
		anchorMax = glm::vec2(horizontal.y, vertical.y);
	}

	glm::vec2 RectTransformModel::GetPresetPivot(AnchorPreset preset)
	{
		return glm::vec2(AxisPivot(preset.Horizontal), AxisPivot(preset.Vertical));
	}

	void RectTransformModel::ApplyPreset(RectTransformComponent& rect, const UIRect& parent, AnchorPreset preset, bool setPivot, bool setPosition)
	{
		glm::vec2 anchorMin(0.0f);
		glm::vec2 anchorMax(0.0f);
		GetPresetAnchors(preset, anchorMin, anchorMax);
		if (setPivot)
			RectLayout::SetPivotKeepingRect(rect, parent, GetPresetPivot(preset));
		RectLayout::SetAnchorsKeepingRect(rect, parent, anchorMin, anchorMax);
		if (!setPosition)
			return;
		const AnchorPresetAxis axes[] = { preset.Horizontal, preset.Vertical };
		for (int axis = 0; axis < 2; axis++)
		{
			// Onto the anchor point; a stretched axis fills the parent (both edges on the anchors).
			rect.AnchoredPosition[axis] = 0.0f;
			if (axes[axis] == AnchorPresetAxis::Stretch)
				rect.SizeDelta[axis] = 0.0f;
		}
	}

	bool RectTransformModel::IsStretched(const RectTransformComponent& rect, int axis)
	{
		return rect.AnchorMin[axis] != rect.AnchorMax[axis];
	}

	glm::vec2 RectTransformModel::GetSize(const RectTransformComponent& rect, const UIRect& parent)
	{
		return (rect.AnchorMax - rect.AnchorMin) * parent.GetSize() + rect.SizeDelta;
	}

	glm::vec4 RectTransformModel::GetEdges(const RectTransformComponent& rect)
	{
		const glm::vec2 offsetMin = RectLayout::GetOffsetMin(rect);
		const glm::vec2 offsetMax = RectLayout::GetOffsetMax(rect);
		return glm::vec4(offsetMin.x, offsetMin.y, -offsetMax.x, -offsetMax.y);
	}

	void RectTransformModel::ApplyEdit(RectTransformComponent& rect, const UIRect& parent, const RectEdit& edit)
	{
		if (edit.X)
			rect.AnchoredPosition.x = *edit.X;
		if (edit.Y)
			rect.AnchoredPosition.y = *edit.Y;
		// The size grows about the pivot: SizeDelta is the size minus the anchors' share of the parent.
		const glm::vec2 anchorShare = (rect.AnchorMax - rect.AnchorMin) * parent.GetSize();
		if (edit.Width)
			rect.SizeDelta.x = *edit.Width - anchorShare.x;
		if (edit.Height)
			rect.SizeDelta.y = *edit.Height - anchorShare.y;
		if (!edit.Left && !edit.Top && !edit.Right && !edit.Bottom)
			return;
		glm::vec2 offsetMin = RectLayout::GetOffsetMin(rect);
		glm::vec2 offsetMax = RectLayout::GetOffsetMax(rect);
		if (edit.Left)
			offsetMin.x = *edit.Left;
		if (edit.Top)
			offsetMin.y = *edit.Top;
		if (edit.Right)
			offsetMax.x = -*edit.Right;
		if (edit.Bottom)
			offsetMax.y = -*edit.Bottom;
		RectLayout::SetOffsets(rect, offsetMin, offsetMax);
	}

}
