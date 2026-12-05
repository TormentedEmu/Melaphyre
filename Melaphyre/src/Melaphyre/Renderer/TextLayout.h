#pragma once

#include "Melaphyre/Scene/Components.h"

#include <glm/glm.hpp>

#include <cstdint>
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
	};

	struct TextBlock
	{
		std::vector<LaidOutGlyph> Glyphs;
		glm::vec2 Size = glm::vec2(0.0f); // width of the longest line, height of all lines
		uint32_t LineCount = 0;
	};

	// UTF-8 text to glyph quads (Docs/Design/SceneRenderer.md §16.1): invalid sequences become U+FFFD,
	// "\n" and "\r\n" break lines, a tab advances four spaces, kerning comes from the font, missing glyphs
	// fall back to U+FFFD, then '?'; the line height is (ascent - descent + line gap) x size and each
	// line is aligned within the block. Pure CPU, unit-tested.
	class TextLayout
	{
	public:
		static void Layout(const Font& font, std::string_view text, const TextLayoutSettings& settings, TextBlock& block);
		// Decodes UTF-8; every invalid or truncated sequence becomes one U+FFFD.
		static void DecodeUTF8(std::string_view text, std::vector<uint32_t>& codepoints);
		// The offset of a block's top-left corner so that its anchor point sits on the container's anchor
		// point (for world-space text the container is empty: the entity's origin).
		static glm::vec2 GetAnchorOffset(TextAnchor anchor, const glm::vec2& containerSize, const glm::vec2& blockSize);
	};

}
