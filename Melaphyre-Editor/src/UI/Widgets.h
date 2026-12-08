#pragma once

#include "Melaphyre/Asset/AssetTypes.h"

#include <imgui.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	// Small reusable widgets in the Melaphyre Dark style (Docs/Design/Editor.md §9). They only draw and
	// report interaction; edits go through the command layer in the caller.
	namespace Widgets {

		// The icon of an asset type (Project browser tiles, asset fields, a model's contents).
		const char* AssetIcon(AssetType type);
		// A square icon button; `active` draws it in the accent colour (toggles, the current tool).
		bool IconButton(const char* id, const char* icon, bool active = false, const char* tooltip = nullptr, ImVec2 size = ImVec2(0.0f, 0.0f));
		// A text button with an optional icon, flat until hovered (panel toolbars).
		bool ToolbarButton(const char* label, bool active = false, const char* tooltip = nullptr);
		// Unity's slider field: a slider with a number field beside it, together as wide as the next item
		// (the number alone when that is too narrow for a slider). Drag either, or click the number without
		// moving to type one: Enter, Tab or a click elsewhere applies it, Escape cancels. One group, so
		// IsItemActive() and IsItemDeactivated() after it cover both (GetItemID() is the active part's).
		// Returns true when `value` changed. The slider rounds to `format` like ImGui's sliders but shows no
		// text and takes none (the number is the only text field, and Tab skips the slider). `flags` apply to
		// both: with ImGuiSliderFlags_AlwaysClamp typed numbers are clamped to the range, without it they are
		// not (for callers that accept more than the slider shows and clamp themselves). Text before "##" in
		// `id` is shown after the number, like ImGui's labels.
		bool SliderField(const char* id, float* value, float minimum, float maximum, const char* format = "%.3f", ImGuiSliderFlags flags = 0);
		bool SliderField(const char* id, int* value, int minimum, int maximum, const char* format = "%d", ImGuiSliderFlags flags = 0);
		bool SliderField(const char* id, int64_t* value, int64_t minimum, int64_t maximum, const char* format = "%lld", ImGuiSliderFlags flags = 0);
		// A number typed into a text field (InputFloat without step buttons), applied once when the edit ends:
		// Enter, Tab or a click elsewhere; Escape cancels. Returns true only when something was typed: ImGui
		// reads the shown text back whenever the field is left, which would round a stored value with more
		// digits than `format` shows (1/60 as "0.01667") without anything typed.
		bool InputNumber(const char* id, float* value, const char* format = "%.3f");
		// What the person did in a field's text input (TrackTyping).
		struct Typing
		{
			// The text differs from the one the field started with (Escape, or undoing every edit, reverts it).
			bool Typed = false;
			// Something was typed or deleted since the field was activated, even if the text came back the same.
			bool Edited = false;
			// Confirmed with Enter this frame.
			bool Confirmed = false;
		};
		// Call right after a widget with text input, every frame it is drawn; kept per item in the window's
		// state storage. ImGui reports some ends of a text input as edits although nothing was typed: Enter in a
		// mixed field, and a field left that reads its shown text back.
		Typing TrackTyping();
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
