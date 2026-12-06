#pragma once

#include "Melaphyre/Scene/Components.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class Font;

	// One positioned glyph quad: a rectangle relative to the top-left of the text block (y down) in the
	// layout's units, and its rectangle in the font atlas (UV).
	struct LaidOutGlyph
	{
		glm::vec4 Rect = glm::vec4(0.0f);   // x0, y0, x1, y1
		glm::vec4 UVRect = glm::vec4(0.0f); // u0, v0, u1, v1
	};

	struct TextLayoutSettings
	{
		float Size = 32.0f; // units per em (pixels in screen space, metres in world space)
		TextAlignment Alignment = TextAlignment::Left;
		bool SnapToPixels = false; // round pen positions to whole units (screen space)
		// Word wrap: lines break before a word that would end past this width (at a space, whose run is
		// dropped at the break); a word longer than a line breaks between characters. 0 = no wrapping.
		float MaxWidth = 0.0f;
	};

	struct TextBlock
	{
		std::vector<LaidOutGlyph> Glyphs;
		glm::vec2 Size = glm::vec2(0.0f); // width of the longest line, height of all lines
		uint32_t LineCount = 0;
	};

	// UTF-8 text to glyph quads (Docs/Design/SceneRenderer.md §16.1): invalid sequences become U+FFFD,
	// "\n" and "\r\n" break lines, a tab advances four spaces, kerning comes from the font, missing glyphs
	// fall back to U+FFFD, then '?'; the line height is (ascent - descent + line gap) x size, lines may
	// wrap at MaxWidth, and each line is aligned within the block. Pure CPU, unit-tested.
	class TextLayout
	{
	public:
		static void Layout(const Font& font, std::string_view text, const TextLayoutSettings& settings, TextBlock& block);
		// Decodes UTF-8; every invalid or truncated sequence becomes one U+FFFD.
		static void DecodeUTF8(std::string_view text, std::vector<uint32_t>& codepoints);
		// The offset of a block's top-left corner so that its anchor point sits on the container's anchor
		// point (for world-space text the container is empty: the entity's origin).
		static glm::vec2 GetAnchorOffset(TextAnchor anchor, const glm::vec2& containerSize, const glm::vec2& blockSize);
	private:
		// Codepoints [Begin, End) of one line.
		struct LineRange
		{
			size_t Begin = 0;
			size_t End = 0;
		};

		// The pen advance of one codepoint after `previous` (kerning), which it updates.
		static float MeasureAdvance(const Font& font, uint32_t codepoint, float size, float spaceAdvance, uint32_t& previous);
		// Splits the text into lines at line breaks and, with a width, at word wraps.
		static void BreakLines(const Font& font, std::span<const uint32_t> codepoints, float size, float spaceAdvance, float maxWidth, std::vector<LineRange>& lines);
	};

}
