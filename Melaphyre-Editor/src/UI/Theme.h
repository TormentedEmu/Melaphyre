#pragma once

#include <imgui.h>

#include <array>
#include <cstdint>

namespace Melaphyre {

	// "Melaphyre Dark" (Docs/Design/Editor.md §9): the editor's palette tokens, the ImGuiStyle built from
	// them, the play-mode tint and the UI scale. Colours are Melaphyre's own tokens, chosen to look like
	// Unity 6's dark skin. Every ImGuiCol is assigned from the token table (a test checks it), so the
	// play-mode tint can be applied and removed exactly.
	namespace Theme {

		// sRGB colour 0xRRGGBB to ImVec4 with an alpha.
		constexpr ImVec4 Hex(uint32_t rgb, float alpha = 1.0f)
		{
			return ImVec4(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((rgb >> 8) & 0xFF) / 255.0f, static_cast<float>(rgb & 0xFF) / 255.0f, alpha);
		}

		// --- Palette tokens ---------------------------------------------------------------------------
		inline constexpr ImVec4 AppBg = Hex(0x191919);
		inline constexpr ImVec4 PanelBg = Hex(0x383838);
		inline constexpr ImVec4 PanelToolbarBg = Hex(0x3C3C3C);
		inline constexpr ImVec4 TabBg = Hex(0x282828);
		inline constexpr ImVec4 TabSelectedBg = Hex(0x383838);
		inline constexpr ImVec4 HeaderBg = Hex(0x3E3E3E);
		inline constexpr ImVec4 HeaderHoverBg = Hex(0x474747);
		inline constexpr ImVec4 FieldBg = Hex(0x2A2A2A);
		inline constexpr ImVec4 FieldHoverBg = Hex(0x303030);
		inline constexpr ImVec4 FieldActiveBg = Hex(0x232323);
		inline constexpr ImVec4 PopupBg = Hex(0x2B2B2B);
		inline constexpr ImVec4 ButtonBg = Hex(0x585858);
		inline constexpr ImVec4 ButtonHoverBg = Hex(0x676767);
		inline constexpr ImVec4 ButtonActiveBg = Hex(0x464646);
		inline constexpr ImVec4 Border = Hex(0x1E1E1E);
		inline constexpr ImVec4 Separator = Hex(0x232323);
		inline constexpr ImVec4 RowHover = Hex(0x454545);
		inline constexpr ImVec4 Selection = Hex(0x2C5D87);
		inline constexpr ImVec4 SelectionInactive = Hex(0x4D4D4D);
		inline constexpr ImVec4 Accent = Hex(0x3A79BB);
		inline constexpr ImVec4 Text = Hex(0xD2D2D2);
		inline constexpr ImVec4 TextLabel = Hex(0xC4C4C4);
		inline constexpr ImVec4 TextDisabled = Hex(0x858585);
		inline constexpr ImVec4 Link = Hex(0x4C7EFF);
		inline constexpr ImVec4 PrefabText = Hex(0x7FAEEA);
		inline constexpr ImVec4 Info = Hex(0xC4C4C4);
		inline constexpr ImVec4 Warning = Hex(0xF4BC02);
		inline constexpr ImVec4 Error = Hex(0xFF5D5D);
		inline constexpr ImVec4 Success = Hex(0x6CC655);
		inline constexpr ImVec4 ScrollbarBg = Hex(0x2E2E2E);
		inline constexpr ImVec4 ScrollbarGrab = Hex(0x5F5F5F);
		inline constexpr ImVec4 ScrollbarGrabHover = Hex(0x6B6B6B);
		inline constexpr ImVec4 ScrollbarGrabActive = Hex(0x7A7A7A);
		inline constexpr ImVec4 SliderGrab = Hex(0x999999);
		inline constexpr ImVec4 SliderGrabActive = Hex(0xB5B5B5);
		inline constexpr ImVec4 AxisX = Hex(0xDB3E1D);
		inline constexpr ImVec4 AxisY = Hex(0x9AF348);
		inline constexpr ImVec4 AxisZ = Hex(0x3A7AF8);
		inline constexpr ImVec4 GizmoSelected = Hex(0xF6F232);
		inline constexpr ImVec4 DefaultPlayModeTint = Hex(0xCCCCCC);

		// The Profiler panel's category colours, in ProfileCategory order (Other, Input, Scripts, Plugins,
		// Physics, Animation, Audio, Navigation, Particles, UI, Networking, Assets, Rendering, Shadows,
		// PostProcessing, Editor, Wait): muted, distinct on the dark panel, Wait darkest.
		inline constexpr std::array<ImVec4, 17> ProfilerCategories = { Hex(0x8A8A8A), Hex(0xB98E5A), Hex(0x5DA5DA), Hex(0x8C6FD1), Hex(0xE07B53), Hex(0xD86FA9), Hex(0xC9B84E), Hex(0x4FB6A8),
			Hex(0xE85C5C), Hex(0x7FC97F), Hex(0x6E9FD8), Hex(0xA0785A), Hex(0x58B368), Hex(0x3F8F5A), Hex(0x9BC66B), Hex(0x7A7AAE), Hex(0x4A4A4A) };
		inline constexpr ImVec4 ProfilerGrid = Hex(0x505050);
		inline constexpr ImVec4 ProfilerGraphBg = Hex(0x2A2A2A);

		// Fixed sizes at UI scale 1.
		inline constexpr float ToolbarHeight = 36.0f;
		inline constexpr float StatusBarHeight = 24.0f;
		inline constexpr float PanelToolbarHeight = 28.0f;

		// The colour of every ImGuiCol, from the tokens (index = ImGuiCol_).
		std::array<ImVec4, ImGuiCol_COUNT> BuildColors();

		// A complete style at UI scale 1: metrics and colours multiplied by `tint` (RGB, play mode).
		ImGuiStyle BuildStyle(const ImVec4& tint = ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
		// The style for a UI scale (DPI x preference): ScaleAllSizes on a fresh style and the font scale.
		ImGuiStyle BuildScaledStyle(float uiScale, float baseFontSize, const ImVec4& tint = ImVec4(1.0f, 1.0f, 1.0f, 1.0f));

		// WCAG relative luminance contrast of two opaque colours (1 to 21).
		float ContrastRatio(const ImVec4& a, const ImVec4& b);

		// Token helpers for widgets.
		ImU32 ToU32(const ImVec4& color, float alphaScale = 1.0f);
		ImVec4 WithAlpha(const ImVec4& color, float alpha);
		ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t);

	}

}
