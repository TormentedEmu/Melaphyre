#pragma once

#include "Melaphyre/Asset/Asset.h"

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	struct FontGlyph
	{
		uint32_t Codepoint = 0;
		glm::u16vec4 AtlasRect = glm::u16vec4(0); // x, y, width, height in texels (incl. padding); 0 size = no bitmap
		glm::vec4 PlaneBounds = glm::vec4(0.0f);  // left, top, right, bottom in em units relative to the pen, y down
		float Advance = 0.0f;                     // em units
	};

	// The metrics and single-channel signed-distance atlas of a font. The atlas is square,
	// R8_UNORM, top row first: 128 is the glyph edge, larger values are inside, and +-Padding pixels
	// map to 255 / 0. Layout (UTF-8, kerning, line breaks) is done by the renderer's text layout.
	class Font : public Asset
	{
	public:
		MP_ASSET_TYPE(Font)

		struct Metrics
		{
			float Ascent = 0.0f;  // em units, positive up
			float Descent = 0.0f; // em units, negative below the baseline
			float LineGap = 0.0f;
			uint32_t GlyphSize = 48; // em size of the atlas in pixels
			uint32_t Padding = 6;
		};

		// `glyphs` must be sorted by codepoint; `atlas` holds atlasSize * atlasSize bytes.
		Font(std::string name, const Metrics& metrics, std::vector<FontGlyph> glyphs, std::unordered_map<uint64_t, float> kerning, std::vector<uint8_t> atlas, uint32_t atlasSize);

		const std::string& GetName() const { return m_Name; }
		const Metrics& GetMetrics() const { return m_Metrics; }
		float GetAscent() const { return m_Metrics.Ascent; }
		float GetDescent() const { return m_Metrics.Descent; }
		float GetLineGap() const { return m_Metrics.LineGap; }
		uint32_t GetGlyphSize() const { return m_Metrics.GlyphSize; }
		uint32_t GetPadding() const { return m_Metrics.Padding; }

		// The glyph of a codepoint; missing codepoints fall back to U+FFFD, then '?', then nullptr.
		const FontGlyph* FindGlyph(uint32_t codepoint) const;
		bool HasGlyph(uint32_t codepoint) const;
		// The kerning adjustment between two codepoints in em units (0 when none).
		float GetKerning(uint32_t left, uint32_t right) const;
		const std::vector<FontGlyph>& GetGlyphs() const { return m_Glyphs; }
		size_t GetKerningPairCount() const { return m_Kerning.size(); }
		// Kerning by MakeKerningKey(left, right), em units.
		const std::unordered_map<uint64_t, float>& GetKerningPairs() const { return m_Kerning; }

		std::span<const uint8_t> GetAtlas() const { return m_Atlas; }
		uint32_t GetAtlasSize() const { return m_AtlasSize; }

		static uint64_t MakeKerningKey(uint32_t left, uint32_t right) { return (static_cast<uint64_t>(left) << 32) | right; }
	private:
		std::string m_Name;
		Metrics m_Metrics;
		std::vector<FontGlyph> m_Glyphs;
		std::unordered_map<uint64_t, float> m_Kerning;
		std::vector<uint8_t> m_Atlas;
		uint32_t m_AtlasSize = 0;
	};

}
