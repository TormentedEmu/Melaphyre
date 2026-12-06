#include "mppch.h"
#include "TextLayout.h"

#include "Melaphyre/Asset/Font.h"

#include <limits>

namespace Melaphyre {

	namespace {

		constexpr uint32_t ReplacementCharacter = 0xFFFD;

		// The fraction of a container (or block) where an anchor sits.
		glm::vec2 AnchorFraction(TextAnchor anchor)
		{
			const uint32_t index = static_cast<uint32_t>(anchor);
			return glm::vec2(static_cast<float>(index % 3) * 0.5f, static_cast<float>(index / 3) * 0.5f);
		}

	}

	void TextLayout::DecodeUTF8(std::string_view text, std::vector<uint32_t>& codepoints)
	{
		size_t index = 0;
		while (index < text.size())
		{
			const uint8_t lead = static_cast<uint8_t>(text[index]);
			uint32_t length = 0;
			uint32_t codepoint = 0;
			uint32_t minimum = 0;
			if (lead < 0x80)
			{
				codepoints.push_back(lead);
				index++;
				continue;
			}
			if ((lead & 0xE0) == 0xC0)
			{
				length = 2;
				codepoint = lead & 0x1F;
				minimum = 0x80;
			}
			else if ((lead & 0xF0) == 0xE0)
			{
				length = 3;
				codepoint = lead & 0x0F;
				minimum = 0x800;
			}
			else if ((lead & 0xF8) == 0xF0)
			{
				length = 4;
				codepoint = lead & 0x07;
				minimum = 0x10000;
			}
			else
			{
				codepoints.push_back(ReplacementCharacter);
				index++;
				continue;
			}

			uint32_t consumed = 1;
			bool valid = true;
			while (consumed < length)
			{
				if (index + consumed >= text.size() || (static_cast<uint8_t>(text[index + consumed]) & 0xC0) != 0x80)
				{
					valid = false;
					break;
				}
				codepoint = (codepoint << 6) | (static_cast<uint8_t>(text[index + consumed]) & 0x3F);
				consumed++;
			}
			// Overlong forms, surrogates and values past U+10FFFF are invalid too.
			valid = valid && codepoint >= minimum && codepoint <= 0x10FFFF && (codepoint < 0xD800 || codepoint > 0xDFFF);
			codepoints.push_back(valid ? codepoint : ReplacementCharacter);
			index += consumed;
		}
	}

	glm::vec2 TextLayout::GetAnchorOffset(TextAnchor anchor, const glm::vec2& containerSize, const glm::vec2& blockSize)
	{
		const glm::vec2 fraction = AnchorFraction(anchor);
		return containerSize * fraction - blockSize * fraction;
	}

	void TextLayout::Layout(const Font& font, std::string_view text, const TextLayoutSettings& settings, TextBlock& block)
	{
		block.Glyphs.clear();
		block.Size = glm::vec2(0.0f);
		block.LineCount = 0;

		const float size = std::isfinite(settings.Size) ? std::max(settings.Size, 0.0f) : 0.0f;
		const float lineHeight = (font.GetAscent() - font.GetDescent() + font.GetLineGap()) * size;
		const float ascent = font.GetAscent() * size;
		const float atlasSize = static_cast<float>(std::max(font.GetAtlasSize(), 1u));
		const FontGlyph* space = font.FindGlyph(' ');
		const float spaceAdvance = space ? space->Advance * size : size * 0.25f;
		const float maxWidth = std::isfinite(settings.MaxWidth) ? std::max(settings.MaxWidth, 0.0f) : 0.0f;

		std::vector<uint32_t> codepoints;
		DecodeUTF8(text, codepoints);
		std::vector<LineRange> lines;
		BreakLines(font, codepoints, size, spaceAdvance, maxWidth, lines);

		std::vector<float> lineWidths;
		std::vector<size_t> lineStarts;
		float lineTop = 0.0f;
		for (const LineRange& line : lines)
		{
			lineStarts.push_back(block.Glyphs.size());
			float penX = 0.0f;
			float lineWidth = 0.0f;
			uint32_t previous = 0;
			for (size_t i = line.Begin; i < line.End; i++)
			{
				const uint32_t codepoint = codepoints[i];
				if (codepoint == '\t')
				{
					penX += spaceAdvance * 4.0f;
					lineWidth = std::max(lineWidth, penX);
					previous = 0;
					continue;
				}

				const FontGlyph* glyph = font.FindGlyph(codepoint);
				if (!glyph)
					continue;
				if (previous != 0)
					penX += font.GetKerning(previous, glyph->Codepoint) * size;
				previous = glyph->Codepoint;

				const float x = settings.SnapToPixels ? std::round(penX) : penX;
				const float baseline = lineTop + ascent;
				const float y = settings.SnapToPixels ? std::round(baseline) : baseline;
				if (glyph->AtlasRect.z > 0 && glyph->AtlasRect.w > 0)
				{
					LaidOutGlyph quad;
					quad.Rect = glm::vec4(x + glyph->PlaneBounds.x * size, y + glyph->PlaneBounds.y * size, x + glyph->PlaneBounds.z * size, y + glyph->PlaneBounds.w * size);
					quad.UVRect = glm::vec4(glyph->AtlasRect.x, glyph->AtlasRect.y, glyph->AtlasRect.x + glyph->AtlasRect.z, glyph->AtlasRect.y + glyph->AtlasRect.w) / atlasSize;
					block.Glyphs.push_back(quad);
				}
				penX += glyph->Advance * size;
				lineWidth = std::max(lineWidth, penX);
			}
			lineWidths.push_back(lineWidth);
			block.Size.x = std::max(block.Size.x, lineWidth);
			lineTop += lineHeight;
		}

		block.LineCount = static_cast<uint32_t>(lineWidths.size());
		block.Size.y = lineHeight * static_cast<float>(block.LineCount);

		// Per-line alignment inside the block.
		if (settings.Alignment != TextAlignment::Left)
		{
			for (size_t line = 0; line < lineWidths.size(); line++)
			{
				float shift = block.Size.x - lineWidths[line];
				if (settings.Alignment == TextAlignment::Center)
					shift *= 0.5f;
				if (settings.SnapToPixels)
					shift = std::round(shift);
				const size_t end = line + 1 < lineStarts.size() ? lineStarts[line + 1] : block.Glyphs.size();
				for (size_t index = lineStarts[line]; index < end; index++)
				{
					block.Glyphs[index].Rect.x += shift;
					block.Glyphs[index].Rect.z += shift;
				}
			}
		}
	}

	float TextLayout::MeasureAdvance(const Font& font, uint32_t codepoint, float size, float spaceAdvance, uint32_t& previous)
	{
		if (codepoint == '\t')
		{
			previous = 0;
			return spaceAdvance * 4.0f;
		}
		const FontGlyph* glyph = font.FindGlyph(codepoint);
		if (!glyph)
			return 0.0f;
		const float kerning = previous != 0 ? font.GetKerning(previous, glyph->Codepoint) * size : 0.0f;
		previous = glyph->Codepoint;
		return kerning + glyph->Advance * size;
	}

	void TextLayout::BreakLines(const Font& font, std::span<const uint32_t> codepoints, float size, float spaceAdvance, float maxWidth, std::vector<LineRange>& lines)
	{
		lines.clear();
		constexpr size_t None = std::numeric_limits<size_t>::max();
		size_t lineStart = 0;
		float penX = 0.0f;
		uint32_t previous = 0;
		size_t spaceRunStart = None; // the last run of spaces of the line: a place to break
		size_t spaceRunEnd = None;
		// The pen after the codepoints [from, to) of a line, and the glyph that ends them (for kerning).
		const auto measure = [&](size_t from, size_t to, uint32_t& last) {
			float pen = 0.0f;
			last = 0;
			for (size_t i = from; i < to; i++)
				pen += MeasureAdvance(font, codepoints[i], size, spaceAdvance, last);
			return pen;
		};

		for (size_t i = 0; i < codepoints.size(); i++)
		{
			const uint32_t codepoint = codepoints[i];
			if (codepoint == '\n' || codepoint == '\r')
			{
				lines.push_back({ lineStart, i });
				if (codepoint == '\r' && i + 1 < codepoints.size() && codepoints[i + 1] == '\n')
					i++; // "\r\n" breaks once
				lineStart = i + 1;
				penX = 0.0f;
				previous = 0;
				spaceRunStart = None;
				spaceRunEnd = None;
				continue;
			}

			uint32_t next = previous;
			float advance = MeasureAdvance(font, codepoint, size, spaceAdvance, next);
			const bool breakable = maxWidth > 0.0f && codepoint != ' ' && codepoint != '\t';
			if (breakable && i > lineStart && penX + advance > maxWidth)
			{
				if (spaceRunStart != None)
				{
					// Break before the word: the spaces between the lines are dropped.
					lines.push_back({ lineStart, spaceRunStart });
					lineStart = spaceRunEnd;
					penX = measure(lineStart, i, previous);
				}
				spaceRunStart = None;
				spaceRunEnd = None;
				next = previous;
				advance = MeasureAdvance(font, codepoint, size, spaceAdvance, next);
				// A word longer than the line breaks between characters.
				if (i > lineStart && penX + advance > maxWidth)
				{
					lines.push_back({ lineStart, i });
					lineStart = i;
					penX = 0.0f;
					next = 0;
					advance = MeasureAdvance(font, codepoint, size, spaceAdvance, next);
				}
			}
			if (codepoint == ' ')
			{
				if (spaceRunEnd != i)
					spaceRunStart = i;
				spaceRunEnd = i + 1;
			}
			penX += advance;
			previous = next;
		}
		lines.push_back({ lineStart, codepoints.size() });
	}

}
