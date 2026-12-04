#include "mppch.h"
#include "Font.h"

namespace Melaphyre {

	Font::Font(std::string name, const Metrics& metrics, std::vector<FontGlyph> glyphs, std::unordered_map<uint64_t, float> kerning, std::vector<uint8_t> atlas, uint32_t atlasSize)
		: m_Name(std::move(name)), m_Metrics(metrics), m_Glyphs(std::move(glyphs)), m_Kerning(std::move(kerning)), m_Atlas(std::move(atlas)), m_AtlasSize(atlasSize)
	{
		MP_CORE_ASSERT(std::is_sorted(m_Glyphs.begin(), m_Glyphs.end(), [](const FontGlyph& left, const FontGlyph& right) { return left.Codepoint < right.Codepoint; }), "Font glyphs must be sorted");
		MP_CORE_ASSERT(m_Atlas.size() == static_cast<size_t>(atlasSize) * atlasSize, "Font atlas size mismatch");
	}

	bool Font::HasGlyph(uint32_t codepoint) const
	{
		const auto it = std::lower_bound(m_Glyphs.begin(), m_Glyphs.end(), codepoint, [](const FontGlyph& glyph, uint32_t value) { return glyph.Codepoint < value; });
		return it != m_Glyphs.end() && it->Codepoint == codepoint;
	}

	const FontGlyph* Font::FindGlyph(uint32_t codepoint) const
	{
		for (uint32_t candidate : { codepoint, 0xFFFDu, static_cast<uint32_t>('?') })
		{
			const auto it = std::lower_bound(m_Glyphs.begin(), m_Glyphs.end(), candidate, [](const FontGlyph& glyph, uint32_t value) { return glyph.Codepoint < value; });
			if (it != m_Glyphs.end() && it->Codepoint == candidate)
				return &*it;
		}
		return nullptr;
	}

	float Font::GetKerning(uint32_t left, uint32_t right) const
	{
		const auto it = m_Kerning.find(MakeKerningKey(left, right));
		return it != m_Kerning.end() ? it->second : 0.0f;
	}

}
