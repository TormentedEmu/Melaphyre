#include "Widgets.h"

#include "UI/Icons.h"
#include "UI/Theme.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cstring>

namespace Melaphyre::Widgets {

	namespace {

		// Full rows start a little inside the labels, like the second line of Unity's narrow Inspector.
		float FullRowIndent()
		{
			return ImGui::GetStyle().IndentSpacing * 0.5f;
		}

		// The drag speed of a slider field's number: a 200-pixel drag crosses the range (ImGui scales it for
		// logarithmic ranges itself).
		float RangeDragSpeed(double minimum, double maximum, float smallest)
		{
			return std::max(static_cast<float>((maximum - minimum) * 0.005), smallest);
		}

		bool SliderFieldOf(const char* id, ImGuiDataType type, void* value, const void* minimum, const void* maximum, const char* format, ImGuiSliderFlags flags, float speed)
		{
			const ImGuiStyle& style = ImGui::GetStyle();
			const float width = ImGui::CalcItemWidth();
			// The number fits the range's longer end (and at least four digits).
			char text[64];
			float numberWidth = ImGui::CalcTextSize("0000").x;
			for (const void* end : { minimum, maximum })
			{
				ImGui::DataTypeFormatString(text, static_cast<int>(sizeof(text)), type, end, format);
				numberWidth = std::max(numberWidth, ImGui::CalcTextSize(text).x);
			}
			numberWidth += style.FramePadding.x * 2.0f;
			const float sliderWidth = width - numberWidth - style.ItemInnerSpacing.x;
			const bool showSlider = sliderWidth >= ImGui::GetFrameHeight() * 2.0f;

			ImGui::PushID(id);
			ImGui::BeginGroup();
			bool changed = false;
			if (showSlider)
			{
				// The slider keeps the number's format so it rounds like ImGui's sliders, with its text hidden
				// (the number beside it shows the value, or the mixed "-"). Typing goes to the number only.
				ImGui::SetNextItemWidth(sliderWidth);
				ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
				ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, false);
				ImGui::PushStyleColor(ImGuiCol_Text, Theme::WithAlpha(Theme::Text, 0.0f));
				changed = ImGui::SliderScalar("##slider", type, value, minimum, maximum, format, flags | ImGuiSliderFlags_NoInput);
				ImGui::PopStyleColor();
				ImGui::PopItemFlag();
				ImGui::PopItemFlag();
				ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
			}
			ImGui::SetNextItemWidth(showSlider ? numberWidth : std::max(width, 1.0f));
			changed |= ImGui::DragScalar("##number", type, value, speed, minimum, maximum, format, flags);
			if (const char* labelEnd = ImGui::FindRenderedTextEnd(id); labelEnd != id)
			{
				ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
				ImGui::TextUnformatted(id, labelEnd);
			}
			ImGui::EndGroup();
			ImGui::PopID();
			return changed;
		}

	}

	bool SliderField(const char* id, float* value, float minimum, float maximum, const char* format, ImGuiSliderFlags flags)
	{
		return SliderFieldOf(id, ImGuiDataType_Float, value, &minimum, &maximum, format, flags, RangeDragSpeed(minimum, maximum, 0.0f));
	}

	bool SliderField(const char* id, int* value, int minimum, int maximum, const char* format, ImGuiSliderFlags flags)
	{
		return SliderFieldOf(id, ImGuiDataType_S32, value, &minimum, &maximum, format, flags, RangeDragSpeed(minimum, maximum, 0.05f));
	}

	bool SliderField(const char* id, int64_t* value, int64_t minimum, int64_t maximum, const char* format, ImGuiSliderFlags flags)
	{
		return SliderFieldOf(id, ImGuiDataType_S64, value, &minimum, &maximum, format, flags, RangeDragSpeed(static_cast<double>(minimum), static_cast<double>(maximum), 0.05f));
	}

	Typing TrackTyping()
	{
		const ImGuiID id = ImGui::GetItemID();
		if (id == 0)
			return {};
		// Per item in the window's state storage: no state of our own to keep in step with widgets that come
		// and go.
		ImGuiStorage* storage = ImGui::GetStateStorage();
		const ImGuiID typedKey = ImHashStr("Typed", 0, id);
		const ImGuiID editedKey = ImHashStr("Edited", 0, id);
		const ImGuiID textingKey = ImHashStr("Texting", 0, id);
		if (ImGui::IsItemActivated())
		{
			storage->SetBool(typedKey, false);
			storage->SetBool(editedKey, false);
		}
		// ImGui keeps the last text input's state (and its per-frame flags) until another one starts: it is this
		// frame's only while the field types (it asks for text input as it draws) and in the frame after, which
		// runs it once more to end it (Enter, Escape, a click elsewhere).
		const ImGuiContext& g = *ImGui::GetCurrentContext();
		const bool texting = g.ActiveId == id && g.PlatformImeData.WantTextInput;
		Typing typing;
		const ImGuiInputTextState* state = ImGui::GetInputTextState(id);
		if (state && (texting || storage->GetBool(textingKey, false)))
		{
			const char* text = state->TextA.Data ? state->TextA.Data : "";
			const char* start = state->TextToRevertTo.Data ? state->TextToRevertTo.Data : "";
			storage->SetBool(typedKey, std::strcmp(text, start) != 0);
			if (state->EditedBefore || state->EditedThisFrame)
				storage->SetBool(editedKey, true);
			typing.Confirmed = state->ValidatedThisFrame;
		}
		storage->SetBool(textingKey, texting);
		typing.Typed = storage->GetBool(typedKey, false);
		typing.Edited = storage->GetBool(editedKey, false);
		return typing;
	}

	bool InputNumber(const char* id, float* value, const char* format)
	{
		const float stored = *value;
		const bool changed = ImGui::InputFloat(id, value, 0.0f, 0.0f, format);
		const Typing typing = TrackTyping();
		if (!changed)
			return false;
		// Left without typing (or after Escape), ImGui still wrote back what the shown text reads as (a rounded
		// value).
		if (typing.Typed)
			return true;
		*value = stored;
		return false;
	}

	bool SelectableText(const char* id, std::string_view text, bool selected, ImGuiSelectableFlags flags, ImVec2 size)
	{
		const ImVec2 start = ImGui::GetCursorScreenPos();
		if (size.y <= 0.0f)
			size.y = ImGui::GetTextLineHeight();
		const bool pressed = ImGui::Selectable(id, selected, flags | ImGuiSelectableFlags_AllowOverlap, size);
		// The text over the row, as an item of its own: it widens the content (long lines scroll) and moves
		// the cursor to the next row like the selectable did.
		ImGui::SetCursorScreenPos(start);
		ImGui::TextUnformatted(text.data(), text.data() + text.size());
		return pressed;
	}

	bool IconButton(const char* id, const char* icon, bool active, const char* tooltip, ImVec2 size)
	{
		ImGui::PushID(id);
		const float height = ImGui::GetFrameHeight();
		if (size.x <= 0.0f)
			size.x = height;
		if (size.y <= 0.0f)
			size.y = height;
		// Toggled buttons use a muted accent, like Unity's pressed tool buttons.
		const ImVec4 activeColor = Theme::Mix(Theme::Accent, Theme::PanelBg, 0.3f);
		ImGui::PushStyleColor(ImGuiCol_Button, active ? activeColor : Theme::WithAlpha(Theme::ButtonBg, 0.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? Theme::Mix(activeColor, Theme::Text, 0.12f) : Theme::HeaderHoverBg);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, active ? activeColor : Theme::ButtonActiveBg);
		ImGui::PushStyleColor(ImGuiCol_Border, Theme::WithAlpha(Theme::Border, 0.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
		const bool pressed = ImGui::Button(icon, size);
		ImGui::PopStyleVar();
		ImGui::PopStyleColor(4);
		if (tooltip && *tooltip)
			ImGui::SetItemTooltip("%s", tooltip);
		ImGui::PopID();
		return pressed;
	}

	bool ToolbarButton(const char* label, bool active, const char* tooltip)
	{
		ImGui::PushStyleColor(ImGuiCol_Button, active ? Theme::Accent : Theme::WithAlpha(Theme::ButtonBg, 0.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? Theme::Mix(Theme::Accent, Theme::Text, 0.15f) : Theme::HeaderHoverBg);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, Theme::ButtonActiveBg);
		ImGui::PushStyleColor(ImGuiCol_Border, Theme::WithAlpha(Theme::Border, 0.0f));
		const bool pressed = ImGui::Button(label);
		ImGui::PopStyleColor(4);
		if (tooltip && *tooltip)
			ImGui::SetItemTooltip("%s", tooltip);
		return pressed;
	}

	bool SearchField(const char* id, std::string& text, const char* hint, float width, bool* submitted)
	{
		if (submitted)
			*submitted = false;
		ImGui::PushID(id);
		const ImGuiStyle& style = ImGui::GetStyle();
		const float available = std::max(width < 0.0f ? ImGui::GetContentRegionAvail().x : width, 1.0f);
		const float frameHeight = ImGui::GetFrameHeight();
		const ImVec2 cursor = ImGui::GetCursorScreenPos();
		const float iconWidth = ImGui::GetFontSize() * 1.4f;
		// One frame holds the magnifier, the text and the clear button. While there is text the text
		// field stops where the button starts, so typed text never runs under it.
		const float clearWidth = text.empty() ? 0.0f : frameHeight;
		ImGui::RenderFrame(cursor, ImVec2(cursor.x + available, cursor.y + frameHeight), ImGui::GetColorU32(ImGuiCol_FrameBg), true, style.FrameRounding);
		ImGui::PushStyleColor(ImGuiCol_FrameBg, Theme::WithAlpha(Theme::FieldBg, 0.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(iconWidth + style.FramePadding.x * 0.5f, style.FramePadding.y));
		ImGui::SetNextItemWidth(std::max(available - clearWidth, 1.0f));
		// The clear button appears on the frame text is first typed, over the field's old width:
		// overlap lets the button take the mouse there.
		ImGui::SetNextItemAllowOverlap();
		const bool changed = ImGui::InputTextWithHint("##search", hint, &text);
		// Enter deactivates the field in the same call, so it is read here and not by the caller.
		if (submitted)
			*submitted = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Enter, false);
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor();
		ImGui::GetWindowDrawList()->AddText(ImVec2(cursor.x + style.FramePadding.x, cursor.y + (frameHeight - ImGui::GetFontSize()) * 0.5f), Theme::ToU32(Theme::TextDisabled), Icons::Search);
		if (!text.empty())
		{
			// The clear button at the right end of the frame.
			ImGui::SetCursorScreenPos(ImVec2(cursor.x + available - frameHeight, cursor.y));
			if (IconButton("clear", Icons::Close, false, "Clear"))
			{
				text.clear();
				ImGui::PopID();
				return true;
			}
		}
		ImGui::PopID();
		return changed;
	}

	const char* AssetIcon(AssetType type)
	{
		switch (type)
		{
			case AssetType::Scene: return Icons::Scene;
			case AssetType::Prefab: return Icons::Prefab;
			case AssetType::Model: return Icons::Model;
			case AssetType::StaticMesh: return Icons::Mesh;
			case AssetType::Material: return Icons::Material;
			case AssetType::Texture2D: return Icons::Texture;
			case AssetType::EnvironmentMap: return Icons::Hdri;
			case AssetType::AudioClip: return Icons::AudioClip;
			case AssetType::LuaScript: return Icons::LuaScript;
			case AssetType::Font: return Icons::Font;
			case AssetType::PluginAssembly: return Icons::Plugin;
			case AssetType::Skeleton: return Icons::Skeleton;
			case AssetType::AnimationClip: return Icons::AnimationClip;
			case AssetType::AnimatorController: return Icons::AnimatorController;
			case AssetType::Sprite: return Icons::Sprite;
			case AssetType::SurfaceShader: return Icons::SurfaceShader;
			case AssetType::NavMesh: return Icons::Navigation;
			case AssetType::None: return Icons::File;
		}
		return Icons::File;
	}

	void IconText(const char* icon, std::string_view text, const ImVec4& iconColor)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, iconColor);
		ImGui::TextUnformatted(icon);
		ImGui::PopStyleColor();
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
		ImGui::TextUnformatted(text.data(), text.data() + text.size());
	}

	void BeginPanelToolbar(const char* id, float height)
	{
		ImGui::PushStyleColor(ImGuiCol_ChildBg, Theme::PanelToolbarBg);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ImGui::GetStyle().WindowPadding.x, (height - ImGui::GetFrameHeight()) * 0.5f));
		ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
		ImGui::BeginChild(id, ImVec2(0.0f, height), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
	}

	void EndPanelToolbar()
	{
		ImGui::EndChild();
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor();
		// A crisp line under the toolbar.
		const ImVec2 min = ImGui::GetItemRectMin();
		const ImVec2 max = ImGui::GetItemRectMax();
		ImGui::GetWindowDrawList()->AddLine(ImVec2(min.x, max.y), ImVec2(max.x, max.y), Theme::ToU32(Theme::Border));
	}

	bool BeginProperties(const char* id)
	{
		if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_PadOuterX))
			return false;
		const float width = ImGui::GetContentRegionAvail().x;
		const float labelWidth = std::max(120.0f * ImGui::GetStyle().FontScaleDpi, width * 0.4f);
		ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, std::min(labelWidth, width * 0.6f));
		ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
		return true;
	}

	void EndProperties()
	{
		ImGui::EndTable();
	}

	void PropertyLabel(std::string_view label, std::string_view tooltip)
	{
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::AlignTextToFramePadding();
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::TextLabel);
		ClippedText(label, ImGui::GetContentRegionAvail().x);
		ImGui::PopStyleColor();
		if (!tooltip.empty())
			ImGui::SetItemTooltip("%.*s", static_cast<int>(tooltip.size()), tooltip.data());
		ImGui::TableSetColumnIndex(1);
		ImGui::SetNextItemWidth(-FLT_MIN);
	}

	float GetFullRowWidth()
	{
		const ImGuiTable* table = ImGui::GetCurrentTable();
		if (!table || table->ColumnsCount < 1)
			return 0.0f;
		return std::max(table->Columns[table->ColumnsCount - 1].WorkMaxX - table->Columns[0].WorkMinX - FullRowIndent(), 0.0f);
	}

	std::optional<ImVec2> BeginFullRow()
	{
		ImGuiTable* table = ImGui::GetCurrentTable();
		if (!table || table->ColumnsCount < 1)
			return std::nullopt;
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		// The table's background channel is clipped to the whole table (ImGui draws its rows that span all
		// columns there), so the widgets show and take the mouse beyond the label column.
		ImGui::TablePushBackgroundChannel();
		const ImVec2 start(table->Columns[0].WorkMinX + FullRowIndent(), ImGui::GetCursorScreenPos().y);
		ImGui::SetCursorScreenPos(start);
		return start;
	}

	void EndFullRow()
	{
		ImGui::TablePopBackgroundChannel();
	}

	void EmptyState(const char* icon, std::string_view title, std::string_view detail)
	{
		const ImVec2 available = ImGui::GetContentRegionAvail();
		const float iconSize = ImGui::GetFontSize() * 2.6f;
		const ImVec2 start = ImGui::GetCursorScreenPos();
		const float centerX = start.x + available.x * 0.5f;
		float y = start.y + std::max(available.y * 0.35f - iconSize, 8.0f);
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		ImFont* font = ImGui::GetFont();
		const ImVec2 iconExtent = font->CalcTextSizeA(iconSize, FLT_MAX, 0.0f, icon);
		drawList->AddText(font, iconSize, ImVec2(centerX - iconExtent.x * 0.5f, y), Theme::ToU32(Theme::TextDisabled, 0.6f), icon);
		y += iconExtent.y + ImGui::GetStyle().ItemSpacing.y * 2.0f;
		const std::string titleText(title);
		const ImVec2 titleSize = ImGui::CalcTextSize(titleText.c_str());
		drawList->AddText(ImVec2(centerX - titleSize.x * 0.5f, y), Theme::ToU32(Theme::TextLabel), titleText.c_str());
		y += titleSize.y + ImGui::GetStyle().ItemSpacing.y;
		if (!detail.empty())
		{
			const std::string detailText = Ellipsize(detail, std::max(available.x - 16.0f, 16.0f));
			const ImVec2 detailSize = ImGui::CalcTextSize(detailText.c_str());
			drawList->AddText(ImVec2(centerX - detailSize.x * 0.5f, y), Theme::ToU32(Theme::TextDisabled), detailText.c_str());
		}
		ImGui::Dummy(available);
	}

	void Divider()
	{
		const ImVec2 cursor = ImGui::GetCursorScreenPos();
		const float width = ImGui::GetContentRegionAvail().x;
		ImGui::GetWindowDrawList()->AddLine(cursor, ImVec2(cursor.x + width, cursor.y), Theme::ToU32(Theme::Separator));
		ImGui::Dummy(ImVec2(width, 1.0f));
	}

	void SectionTitle(std::string_view title)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::Text);
		ImGui::SeparatorText(std::string(title).c_str());
		ImGui::PopStyleColor();
	}

	void ClippedText(std::string_view text, float width)
	{
		const std::string clipped = Ellipsize(text, width);
		ImGui::TextUnformatted(clipped.c_str());
	}

	void HelpMarker(std::string_view text)
	{
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::TextDisabled);
		ImGui::TextUnformatted(Icons::Info);
		ImGui::PopStyleColor();
		ImGui::SetItemTooltip("%.*s", static_cast<int>(text.size()), text.data());
	}

	std::string Ellipsize(std::string_view text, float width)
	{
		const std::string full(text);
		if (full.empty() || ImGui::CalcTextSize(full.c_str()).x <= width)
			return full;
		const float ellipsisWidth = ImGui::CalcTextSize("...").x;
		// Not even one character fits beside the ellipsis (also a NaN width).
		if (!(width > ellipsisWidth))
			return "...";
		// Cut at UTF-8 character boundaries.
		std::string cut;
		float used = 0.0f;
		size_t i = 0;
		while (i < full.size())
		{
			size_t length = 1;
			const unsigned char lead = static_cast<unsigned char>(full[i]);
			if (lead >= 0xF0)
				length = 4;
			else if (lead >= 0xE0)
				length = 3;
			else if (lead >= 0xC0)
				length = 2;
			length = std::min(length, full.size() - i);
			const std::string character = full.substr(i, length);
			const float characterWidth = ImGui::CalcTextSize(character.c_str()).x;
			if (used + characterWidth + ellipsisWidth > width)
				break;
			cut += character;
			used += characterWidth;
			i += length;
		}
		return cut + "...";
	}

}
