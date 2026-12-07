#pragma once

#include <imgui.h>

#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	// Small reusable widgets in the Melaphyre Dark style (Docs/Design/Editor.md §9). They only draw and
	// report interaction; edits go through the command layer in the caller.
	namespace Widgets {

		// A square icon button; `active` draws it in the accent colour (toggles, the current tool).
		bool IconButton(const char* id, const char* icon, bool active = false, const char* tooltip = nullptr, ImVec2 size = ImVec2(0.0f, 0.0f));
		// A text button with an optional icon, flat until hovered (panel toolbars).
		bool ToolbarButton(const char* label, bool active = false, const char* tooltip = nullptr);
		// A search field with a magnifier hint; returns true when the text changed. `submitted`, when given,
		// is set when Enter was pressed in the field this frame.
		bool SearchField(const char* id, std::string& text, const char* hint = "Search", float width = -1.0f, bool* submitted = nullptr);
		// An icon followed by text in one line.
		void IconText(const char* icon, std::string_view text, const ImVec4& iconColor);
		// A selectable row showing `text` as it is: `id` ("##line") is the widget's only label, so "##", "###"
		// or "%" in the text (source lines, script names, conditions) are shown, never read as an ID.
		bool SelectableText(const char* id, std::string_view text, bool selected = false, ImGuiSelectableFlags flags = 0, ImVec2 size = ImVec2(0.0f, 0.0f));
		// The panel-local toolbar strip (PanelToolbarBg) of the given height; End after the widgets.
		void BeginPanelToolbar(const char* id, float height);
		void EndPanelToolbar();
		// A two-column property table: the label column 40 % of the width (at least 120 px).
		bool BeginProperties(const char* id);
		void EndProperties();
		// Starts a property row with a label (and tooltip); the value widget follows with full width.
		void PropertyLabel(std::string_view label, std::string_view tooltip = {});
		// The width a full row of the current property table gives its widgets (from just inside the label
		// column to the end of the value column); 0 outside a table.
		float GetFullRowWidth();
		// Starts a row without a label whose widgets span every column of the current property table (a
		// vector field's numbers on a line of their own) and returns where they start; EndFullRow after
		// them. Outside a table it does nothing and returns nothing (no EndFullRow then).
		std::optional<ImVec2> BeginFullRow();
		void EndFullRow();
		// A centred, dimmed message for empty states ("Nothing selected").
		void EmptyState(const char* icon, std::string_view title, std::string_view detail = {});
		// A thin separator line with the separator colour.
		void Divider();
		// A section title (SemiBold when available).
		void SectionTitle(std::string_view title);
		// Text that is cut with "..." to fit `width`.
		void ClippedText(std::string_view text, float width);
		// A help marker "(?)" with a tooltip.
		void HelpMarker(std::string_view text);

		// The UTF-8 text cut to `width` pixels with an ellipsis (current font), at character boundaries;
		// unchanged when it fits, "..." alone when not even one character fits beside it.
		std::string Ellipsize(std::string_view text, float width);

	}

}
