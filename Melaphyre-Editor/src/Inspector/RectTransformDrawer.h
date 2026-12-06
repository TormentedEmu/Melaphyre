#pragma once

#include "Inspector/FieldDrawer.h"
#include "Panels/Models/RectTransformModel.h"

#include "Commands/Json.h"

#include "Melaphyre/UI/UILayout.h"

#include <imgui.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Melaphyre {

	class EditorUI;
	class Entity;
	struct ComponentInfo;

	// The Inspector's RectTransform card (Docs/Design/UI.md §12): Unity's anchor preset grid (Shift also
	// sets the pivot, Alt also moves the element onto the anchors), the position and size of each axis, or
	// the distances of its edges when the axis is stretched, the anchors and the pivot (changed keeping the
	// rect), then rotation and scale. Values that depend on the parent are read at the Game view's
	// resolution. Edits go through ui.setRect, ui.setAnchors and component.setField.
	class RectTransformDrawer
	{
	public:
		RectTransformDrawer(EditorUI& ui, FieldDrawer& fields);

		// The card's rows for `entities` (each has a RectTransform), inside the card's header.
		void Draw(const ComponentInfo& info, std::span<const Entity> entities);

		// Tests: the anchor preset button of the last Draw, a row by label ("Pos X", "Left", "Anchor Min",
		// ...) and a preset's cell in the open preset grid; nullopt when it was not drawn.
		std::optional<std::pair<ImVec2, ImVec2>> GetRowRect(std::string_view label) const;
		std::optional<std::pair<ImVec2, ImVec2>> GetPresetButtonRect() const;
		std::optional<std::pair<ImVec2, ImVec2>> GetPresetCellRect(std::string_view preset) const;

		// Draws the icon of a preset (nullopt: anchors that match none) into a square.
		static void DrawPresetIcon(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, const std::optional<AnchorPreset>& preset);
	private:
		struct RecordedRect
		{
			std::string Key;
			ImVec2 Min;
			ImVec2 Max;
		};

		void DrawPresetRow(std::span<const Entity> entities, const Json& ids);
		void DrawAxisRows(std::span<const Entity> entities, const Json& ids, bool driven);
		void DrawAnchorRows(std::span<const Entity> entities, const Json& ids);
		void DrawTransformRows(const ComponentInfo& info, std::span<const Entity> entities, const Json& ids);
		UIRect GetParentRect(const Entity& entity) const;
		void Record(std::string key, const std::pair<ImVec2, ImVec2>& rect);
	private:
		EditorUI& m_UI;
		FieldDrawer& m_Fields;
		UILayout m_Layout;
		std::vector<RecordedRect> m_Rects;
		int m_RectFrame = -1;
	};

}
