#include "mppch.h"
#include "TextLayout.h"

#include "Melaphyre/Asset/Font.h"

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

		std::vector<uint32_t> codepoints;
		DecodeUTF8(text, codepoints);

		size_t lineStart = 0; // first glyph of the current line in block.Glyphs
		float penX = 0.0f;
		float lineWidth = 0.0f;
		float lineTop = 0.0f;
		std::vector<float> lineWidths;
		std::vector<size_t> lineStarts;
		uint32_t previous = 0;

		const auto finishLine = [&]() {
			lineWidths.push_back(lineWidth);
			lineStarts.push_back(lineStart);
			block.Size.x = std::max(block.Size.x, lineWidth);
			lineStart = block.Glyphs.size();
			penX = 0.0f;
			lineWidth = 0.0f;
			lineTop += lineHeight;
			previous = 0;
		};

		for (size_t i = 0; i < codepoints.size(); i++)
		{
			const uint32_t codepoint = codepoints[i];
			if (codepoint == '\r')
			{
				if (i + 1 < codepoints.size() && codepoints[i + 1] == '\n')
					continue; // "\r\n" breaks once, at the '\n'
				finishLine();
				continue;
			}
			if (codepoint == '\n')
			{
				finishLine();
				continue;
			}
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
		finishLine();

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

}
