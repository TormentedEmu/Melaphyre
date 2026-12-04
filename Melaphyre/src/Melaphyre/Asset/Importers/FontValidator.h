#pragma once

#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <span>

namespace Melaphyre {

	// Bounds checks for everything stb_truetype reads, which trusts its input (stb_truetype.h:6).
	// Create() validates the sfnt header and table directory, the tables stb_truetype reads when it
	// opens a font (head, maxp, hhea, hmtx, loca, glyf, the character map it selects, kern), and
	// ValidateGlyph() checks a glyph outline (composites recursively) before it is rasterized. A font
	// that passes cannot make stb_truetype read outside the file, loop without end or assert.
	class FontValidator
	{
	public:
		static Result<FontValidator> Create(std::span<const uint8_t> bytes, int64_t fontIndex);

		// Offset of the font inside the file (non-zero inside collections).
		uint32_t GetFontOffset() const { return m_FontOffset; }
		uint16_t GetUnitsPerEm() const { return m_UnitsPerEm; }
		uint32_t GetGlyphCount() const { return m_GlyphCount; }

		Result<void> ValidateGlyph(uint32_t glyph) const;
		// Whether stb_truetype's GPOS kerning reader stays inside the file. When it does not, the
		// caller disables GPOS kerning instead of failing the import.
		bool IsGposSafe() const;
	private:
		explicit FontValidator(std::span<const uint8_t> bytes)
			: m_Bytes(bytes)
		{
		}

		bool Has(uint64_t offset, uint64_t size) const { return offset <= m_Bytes.size() && size <= m_Bytes.size() - offset; }
		uint16_t U16(uint64_t offset) const;
		uint32_t U32(uint64_t offset) const;
		uint64_t GlyphOffset(uint32_t glyph) const;

		Result<void> ValidateTables();
		Result<void> ValidateCharacterMap(uint64_t cmap, uint64_t length) const;
		Result<void> ValidateGlyph(uint32_t glyph, int depth, int& budget) const;
		bool IsCoverageSafe(uint64_t coverage, uint32_t& maxIndex) const;
		bool IsClassDefinitionSafe(uint64_t classDefinition) const;
	private:
		std::span<const uint8_t> m_Bytes;
		uint32_t m_FontOffset = 0;
		uint16_t m_UnitsPerEm = 0;
		uint32_t m_GlyphCount = 0;
		bool m_LongLoca = false;
		uint64_t m_Loca = 0;
		uint64_t m_Glyf = 0;
		uint64_t m_GlyfLength = 0;
		uint64_t m_Gpos = 0; // 0 = none
	};

}
