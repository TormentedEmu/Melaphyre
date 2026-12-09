#pragma once

#include "Commands/Json.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Reflection/Value.h"

#include <glm/glm.hpp>
#include <imgui.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Melaphyre {

	class EditorUI;

	// One edit made by a field widget: the new value on the wire (ValueJson conventions) for the whole
	// field, or for one element (Pointer "1" = the Y axis, an array index).
	struct FieldEdit
	{
		std::string Pointer;
		Json Value;
		// The edit belongs to a continuous gesture (drag, colour picker): it joins this merge session.
		std::string MergeKey;
	};

	// Reflection-driven widgets for every ValueType (Docs/Design/Editor.md §13.2): checkboxes, drags with
	// the field's step and range, per-axis vector drags with coloured X/Y/Z labels (on a line of their
	// own under the label when the value column is too narrow for them), Euler angles for
	// quaternions, colour editors, enum combos, single-validation text fields, entity and asset object
	// fields (drop targets, pickers, pings) and arrays. Several targets with different values show
	// ImGui's mixed state and write only the edited axis. Widgets never write: they return an edit for
	// the caller to submit through the command layer, with a merge key per widget activation. Callers
	// scope the widget IDs to the edited target (ImGui::PushID), so widget state never moves between
	// targets.
	class FieldDrawer
	{
	public:
		explicit FieldDrawer(EditorUI& ui);

		// Draws a labelled row in the current property table. `values` holds the field's value of every
		// target (at least one).
		std::optional<FieldEdit> DrawRow(const FieldInfo& field, std::span<const Value> values, bool readOnly);
		// The widget only (full width).
		std::optional<FieldEdit> DrawValue(const char* id, const FieldInfo& field, std::span<const Value> values, bool readOnly);
		// The screen rectangle of the value of the last row DrawRow drew: its value cell, or the line of a
		// vector's numbers under the label (tests).
		const std::pair<ImVec2, ImVec2>& GetLastRowRect() const { return m_LastRowRect; }
		// The screen rectangles of the X, Y and Z checkboxes of the last row DrawRow drew, when its field is a
		// set of axis toggles (FieldPresentation::AxisToggles); empty for any other row (tests).
		std::span<const std::pair<ImVec2, ImVec2>> GetLastAxisRects() const { return std::span<const std::pair<ImVec2, ImVec2>>(m_LastAxisRects.data(), m_LastAxisCount); }
		// Whether a merge session a widget started is still open (callers that hold back edits of a
		// gesture send the last one when it closes).
		bool IsSessionOpen(const std::string& key) const;
		// Ends the merge sessions of widgets that were not drawn this frame (the inspected target changed
		// during a drag, so the widget never reports its deactivation). Call once per frame after drawing.
		void EndFrame();

		// The label of a field without a display name: PascalCase split into words.
		static std::string MakeLabel(std::string_view name);
	private:
		struct Session
		{
			std::string Key;
			int LastFrame = 0;
		};

		struct PickerItem
		{
			uint64_t ID = 0; // entity UUID or asset handle
			std::string Label;
		};

		// The colour picker channel being typed into (DrawColor): its item, the colour from when its typing
		// started and the last frame it was typing.
		struct PickerTyping
		{
			ImGuiID Picker = 0;
			ImGuiID Field = 0;
			glm::vec4 Original = glm::vec4(0.0f);
			int LastFrame = 0;
		};
	private:
		std::optional<FieldEdit> DrawScalar(const FieldInfo& field, std::span<const Value> values);
		// `rowValue`: the value of a DrawRow row, which may put its numbers on a line of their own.
		std::optional<FieldEdit> DrawVector(const FieldInfo& field, std::span<const Value> values, int components, bool rowValue);
		std::optional<FieldEdit> DrawColor(const FieldInfo& field, std::span<const Value> values);
		std::optional<FieldEdit> DrawEnum(const FieldInfo& field, std::span<const Value> values);
		std::optional<FieldEdit> DrawString(std::span<const Value> values);
		std::optional<FieldEdit> DrawEntity(std::span<const Value> values);
		std::optional<FieldEdit> DrawAsset(const FieldInfo& field, std::span<const Value> values);
		std::optional<FieldEdit> DrawArray(const FieldInfo& field, std::span<const Value> values, bool readOnly);
		// Three booleans, one per axis, as X, Y and Z checkboxes on one row (FieldPresentation::AxisToggles).
		std::optional<FieldEdit> DrawAxisToggles(std::span<const Value> values);
		// A Vec2 (min, max) shown as one value or two, switched by a Constant/Random menu (FieldPresentation::RandomRange).
		std::optional<FieldEdit> DrawRandomRange(const FieldInfo& field, std::span<const Value> values);
		// An array of records with known keys (ElementFields): one block of rows per record, with a curve plot or a
		// gradient bar above the list for those presentations.
		std::optional<FieldEdit> DrawRecords(const FieldInfo& field, std::span<const Value> values, bool readOnly);
		// Merge keys for the item just drawn: one session from activation to deactivation.
		std::string TrackSession();
		// Draws the cached picker rows (clipped); returns the chosen item.
		const PickerItem* DrawPickerItems(uint64_t current);
	private:
		EditorUI& m_UI;
		std::unordered_map<ImGuiID, Session> m_Sessions;
		// The picker whose swatch was pressed while it was open (DrawColor): its release only closes it.
		ImGuiID m_ClosingSwatch = 0;
		std::optional<PickerTyping> m_PickerTyping;
		std::pair<ImVec2, ImVec2> m_LastRowRect;
		std::array<std::pair<ImVec2, ImVec2>, 3> m_LastAxisRects;
		size_t m_LastAxisCount = 0;
		// Set by DrawRow for the DrawValue call of its own value; nested values see it cleared.
		bool m_RowValuePending = false;
		// Where the numbers of the current row's vector start when they moved to a line of their own.
		std::optional<ImVec2> m_OwnLineStart;
		// The open picker's filtered rows, rebuilt when it opens or when its filter or inputs change
		// (formatting every candidate each frame is slow in large scenes and projects).
		std::string m_PickerFilter;
		std::vector<PickerItem> m_PickerItems;
		uint64_t m_PickerSignature = 0;
		bool m_PickerStale = true;
	};

}
