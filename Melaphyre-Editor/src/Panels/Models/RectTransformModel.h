#pragma once

#include "Melaphyre/UI/RectLayout.h"
#include "Melaphyre/UI/UIComponents.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace Melaphyre {

	// One axis of an anchor preset: both anchors at the start (left or top), the centre or the end (right
	// or bottom), or stretched from the start to the end.
	enum class AnchorPresetAxis : uint8_t
	{
		Start = 0,
		Center,
		End,
		Stretch
	};

	struct AnchorPreset
	{
		AnchorPresetAxis Horizontal = AnchorPresetAxis::Center;
		AnchorPresetAxis Vertical = AnchorPresetAxis::Center;

		bool operator==(const AnchorPreset&) const = default;
	};

	// The values the Inspector edits per axis (Docs/Design/UI.md §12), applied in this order: the position
	// (AnchoredPosition), the size of the rect, then the edges' distances from the anchors (Left/Top
	// move the start edge, Right/Bottom the end edge; positive values point inwards).
	struct RectEdit
	{
		std::optional<float> X;
		std::optional<float> Y;
		std::optional<float> Width;
		std::optional<float> Height;
		std::optional<float> Left;
		std::optional<float> Top;
		std::optional<float> Right;
		std::optional<float> Bottom;
	};

	// The editor's RectTransform editing: Unity's anchor presets and the position, size and edge values the
	// Inspector shows. Pure maths over the component and its parent's rect (UILayout gives that at the Game
	// view's resolution); the ui.setAnchors and ui.setRect commands apply it.
	class RectTransformModel
	{
	public:
		// "TopLeft", "TopCenter", ..., "StretchAll": the vertical part first, rows of four.
		static std::span<const std::string_view> GetPresetNames();
		static std::optional<AnchorPreset> ParsePreset(std::string_view name);
		static std::string_view GetPresetName(AnchorPreset preset);
		// The preset whose anchors these are, if any.
		static std::optional<AnchorPreset> FindPreset(const glm::vec2& anchorMin, const glm::vec2& anchorMax);
		static void GetPresetAnchors(AnchorPreset preset, glm::vec2& anchorMin, glm::vec2& anchorMax);
		// Where Shift puts the pivot: the preset's point (the middle of stretched axes).
		static glm::vec2 GetPresetPivot(AnchorPreset preset);

		// Sets the preset's anchors keeping the rect inside `parent`. `setPivot` (Shift) also moves the pivot
		// to the preset's point, keeping the rect; `setPosition` (Alt) then moves the rect onto the anchors
		// (its pivot on the anchor point; stretched axes fill the parent).
		static void ApplyPreset(RectTransformComponent& rect, const UIRect& parent, AnchorPreset preset, bool setPivot, bool setPosition);

		// Whether an axis (0: x, 1: y) is stretched, its anchors apart: the Inspector then shows the
		// distances of the edges instead of a position and a size.
		static bool IsStretched(const RectTransformComponent& rect, int axis);
		// The rect's size inside `parent`.
		static glm::vec2 GetSize(const RectTransformComponent& rect, const UIRect& parent);
		// Left, Top, Right, Bottom: the edges' distances from the anchors, positive inwards.
		static glm::vec4 GetEdges(const RectTransformComponent& rect);
		static void ApplyEdit(RectTransformComponent& rect, const UIRect& parent, const RectEdit& edit);
	};

}
