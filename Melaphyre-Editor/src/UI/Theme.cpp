#include "Theme.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace Melaphyre::Theme {

	namespace {

		constexpr ImVec4 Transparent = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);

		float Linearize(float channel)
		{
			return channel <= 0.04045f ? channel / 12.92f : std::pow((channel + 0.055f) / 1.055f, 2.4f);
		}

		float RelativeLuminance(const ImVec4& color)
		{
			return 0.2126f * Linearize(color.x) + 0.7152f * Linearize(color.y) + 0.0722f * Linearize(color.z);
		}

	}

	std::array<ImVec4, ImGuiCol_COUNT> BuildColors()
	{
		// NaN marks entries this function forgets to set; the theme test fails on them.
		std::array<ImVec4, ImGuiCol_COUNT> colors;
		colors.fill(ImVec4(NAN, NAN, NAN, NAN));

		colors[ImGuiCol_Text] = Text;
		colors[ImGuiCol_TextDisabled] = TextDisabled;
		colors[ImGuiCol_WindowBg] = PanelBg;
		colors[ImGuiCol_ChildBg] = Transparent;
		colors[ImGuiCol_PopupBg] = PopupBg;
		colors[ImGuiCol_Border] = Border;
		colors[ImGuiCol_BorderShadow] = Transparent;
		colors[ImGuiCol_FrameBg] = FieldBg;
		colors[ImGuiCol_FrameBgHovered] = FieldHoverBg;
		colors[ImGuiCol_FrameBgActive] = FieldActiveBg;
		colors[ImGuiCol_TitleBg] = AppBg;
		colors[ImGuiCol_TitleBgActive] = AppBg;
		colors[ImGuiCol_TitleBgCollapsed] = AppBg;
		colors[ImGuiCol_MenuBarBg] = AppBg;
		colors[ImGuiCol_ScrollbarBg] = ScrollbarBg;
		colors[ImGuiCol_ScrollbarGrab] = ScrollbarGrab;
		colors[ImGuiCol_ScrollbarGrabHovered] = ScrollbarGrabHover;
		colors[ImGuiCol_ScrollbarGrabActive] = ScrollbarGrabActive;
		colors[ImGuiCol_CheckMark] = Text;
		colors[ImGuiCol_CheckboxSelectedBg] = Accent;
		colors[ImGuiCol_SliderGrab] = SliderGrab;
		colors[ImGuiCol_SliderGrabActive] = SliderGrabActive;
		colors[ImGuiCol_Button] = ButtonBg;
		colors[ImGuiCol_ButtonHovered] = ButtonHoverBg;
		colors[ImGuiCol_ButtonActive] = ButtonActiveBg;
		colors[ImGuiCol_Header] = Selection;
		colors[ImGuiCol_HeaderHovered] = RowHover;
		colors[ImGuiCol_HeaderActive] = Selection;
		colors[ImGuiCol_Separator] = Separator;
		colors[ImGuiCol_SeparatorHovered] = WithAlpha(Accent, 0.6f);
		colors[ImGuiCol_SeparatorActive] = Accent;
		colors[ImGuiCol_ResizeGrip] = Transparent;
		colors[ImGuiCol_ResizeGripHovered] = WithAlpha(Accent, 0.6f);
		colors[ImGuiCol_ResizeGripActive] = Accent;
		colors[ImGuiCol_InputTextCursor] = Text;
		colors[ImGuiCol_TabHovered] = HeaderHoverBg;
		colors[ImGuiCol_Tab] = TabBg;
		colors[ImGuiCol_TabSelected] = TabSelectedBg;
		colors[ImGuiCol_TabSelectedOverline] = Accent;
		colors[ImGuiCol_TabDimmed] = TabBg;
		colors[ImGuiCol_TabDimmedSelected] = TabSelectedBg;
		colors[ImGuiCol_TabDimmedSelectedOverline] = Transparent;
		colors[ImGuiCol_DockingPreview] = WithAlpha(Accent, 0.45f);
		colors[ImGuiCol_DockingEmptyBg] = Hex(0x202020);
		colors[ImGuiCol_PlotLines] = TextLabel;
		colors[ImGuiCol_PlotLinesHovered] = Accent;
		colors[ImGuiCol_PlotHistogram] = Accent;
		colors[ImGuiCol_PlotHistogramHovered] = Mix(Accent, Text, 0.3f);
		colors[ImGuiCol_TableHeaderBg] = HeaderBg;
		colors[ImGuiCol_TableBorderStrong] = Border;
		colors[ImGuiCol_TableBorderLight] = Separator;
		colors[ImGuiCol_TableRowBg] = Transparent;
		colors[ImGuiCol_TableRowBgAlt] = ImVec4(1.0f, 1.0f, 1.0f, 0.02f);
		colors[ImGuiCol_TextLink] = Link;
		colors[ImGuiCol_TextSelectedBg] = WithAlpha(Accent, 0.4f);
		colors[ImGuiCol_TreeLines] = Separator;
		colors[ImGuiCol_DragDropTarget] = Accent;
		colors[ImGuiCol_DragDropTargetBg] = WithAlpha(Accent, 0.15f);
		colors[ImGuiCol_UnsavedMarker] = Text;
		colors[ImGuiCol_NavCursor] = Accent;
		colors[ImGuiCol_NavWindowingHighlight] = ImVec4(1.0f, 1.0f, 1.0f, 0.7f);
		colors[ImGuiCol_NavWindowingDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.35f);
		colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.45f);
		return colors;
	}

	ImGuiStyle BuildStyle(const ImVec4& tint)
	{
		ImGuiStyle style;
		style.WindowPadding = ImVec2(8.0f, 6.0f);
		style.FramePadding = ImVec2(6.0f, 3.0f);
		style.ItemSpacing = ImVec2(6.0f, 4.0f);
		style.ItemInnerSpacing = ImVec2(4.0f, 4.0f);
		style.CellPadding = ImVec2(4.0f, 2.0f);
		style.IndentSpacing = 14.0f;
		style.ScrollbarSize = 12.0f;
		style.ScrollbarRounding = 6.0f;
		style.GrabMinSize = 10.0f;
		style.GrabRounding = 3.0f;
		style.WindowRounding = 0.0f;
		style.ChildRounding = 3.0f;
		style.FrameRounding = 3.0f;
		style.PopupRounding = 4.0f;
		style.TabRounding = 3.0f;
		style.TabBarOverlineSize = 2.0f;
		style.WindowBorderSize = 1.0f;
		style.FrameBorderSize = 1.0f;
		style.PopupBorderSize = 1.0f;
		style.TabBorderSize = 0.0f;
		style.DockingSeparatorSize = 2.0f;
		style.SeparatorSize = 1.0f;
		style.TreeLinesFlags = ImGuiTreeNodeFlags_DrawLinesNone;
		style.WindowMenuButtonPosition = ImGuiDir_None;
		style.DockingNodeHasCloseButton = false;
		style.TabCloseButtonMinWidthUnselected = FLT_MAX;
		style.AntiAliasedLineEnds = true;
		style.ColorButtonPosition = ImGuiDir_Left;
		style.WindowTitleAlign = ImVec2(0.0f, 0.5f);
		style.SelectableTextAlign = ImVec2(0.0f, 0.5f);

		const std::array<ImVec4, ImGuiCol_COUNT> colors = BuildColors();
		for (int i = 0; i < ImGuiCol_COUNT; i++)
		{
			const ImVec4& color = colors[static_cast<size_t>(i)];
			style.Colors[i] = ImVec4(color.x * tint.x, color.y * tint.y, color.z * tint.z, color.w);
		}
		return style;
	}

	ImGuiStyle BuildScaledStyle(float uiScale, float baseFontSize, const ImVec4& tint)
	{
		// ScaleAllSizes is not idempotent: always start from a fresh style.
		const float scale = std::isfinite(uiScale) ? std::clamp(uiScale, 0.5f, 4.0f) : 1.0f;
		ImGuiStyle style = BuildStyle(tint);
		style.ScaleAllSizes(scale);
		style.FontSizeBase = baseFontSize;
		style.FontScaleDpi = scale;
		return style;
	}

	float ContrastRatio(const ImVec4& a, const ImVec4& b)
	{
		const float la = RelativeLuminance(a);
		const float lb = RelativeLuminance(b);
		return (std::max(la, lb) + 0.05f) / (std::min(la, lb) + 0.05f);
	}

	ImU32 ToU32(const ImVec4& color, float alphaScale)
	{
		return ImGui::ColorConvertFloat4ToU32(ImVec4(color.x, color.y, color.z, color.w * alphaScale));
	}

	ImVec4 WithAlpha(const ImVec4& color, float alpha)
	{
		return ImVec4(color.x, color.y, color.z, alpha);
	}

	ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t)
	{
		return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
	}

}
