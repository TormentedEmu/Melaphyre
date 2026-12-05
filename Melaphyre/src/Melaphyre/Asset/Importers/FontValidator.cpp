#include "mppch.h"
#include "FontValidator.h"

namespace Melaphyre {

	namespace {

		constexpr uint32_t MakeTag(char a, char b, char c, char d)
		{
			return (static_cast<uint32_t>(static_cast<uint8_t>(a)) << 24) | (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 16) |
				(static_cast<uint32_t>(static_cast<uint8_t>(c)) << 8) | static_cast<uint32_t>(static_cast<uint8_t>(d));
		}

		struct TableEntry
		{
			uint64_t Offset = 0;
			uint64_t Length = 0;
		};

		// Composite glyphs may nest this deep and reference this many glyphs in total.
		constexpr int MaxCompositeDepth = 8;
		constexpr int MaxGlyphVisits = 1024;

	}

	uint16_t FontValidator::U16(uint64_t offset) const
	{
		return static_cast<uint16_t>((m_Bytes[offset] << 8) | m_Bytes[offset + 1]);
	}

	uint32_t FontValidator::U32(uint64_t offset) const
	{
		return (static_cast<uint32_t>(m_Bytes[offset]) << 24) | (static_cast<uint32_t>(m_Bytes[offset + 1]) << 16) | (static_cast<uint32_t>(m_Bytes[offset + 2]) << 8) | m_Bytes[offset + 3];
	}

	uint64_t FontValidator::GlyphOffset(uint32_t glyph) const
	{
		return m_LongLoca ? U32(m_Loca + 4ull * glyph) : 2ull * U16(m_Loca + 2ull * glyph);
	}

	Result<FontValidator> FontValidator::Create(std::span<const uint8_t> bytes, int64_t fontIndex)
	{
		if (bytes.size() < 12)
			return Error("the file is too short to be a font");
		if (bytes.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max()))
			return Error("the file is larger than 2 GiB");

		FontValidator validator(bytes);
		const uint32_t tag = validator.U32(0);
		uint64_t offset = 0;
		if (tag == MakeTag('t', 't', 'c', 'f'))
		{
			const uint32_t fontCount = validator.U32(8);
			if (!validator.Has(12, 4ull * fontCount))
				return Error("the font collection header is truncated");
			if (fontIndex < 0 || static_cast<uint64_t>(fontIndex) >= fontCount)
				return Error("the collection has {} fonts; FontIndex {} does not exist", fontCount, fontIndex);
			offset = validator.U32(12 + 4 * static_cast<uint64_t>(fontIndex));
		}
		else if (fontIndex != 0)
			return Error("the file holds one font; FontIndex {} does not exist", fontIndex);

		if (!validator.Has(offset, 12))
			return Error("the font header is truncated");
		const uint32_t version = validator.U32(offset);
		if (version == MakeTag('O', 'T', 'T', 'O'))
			return Error("CFF-flavoured OpenType fonts (PostScript outlines) are not supported; use a TrueType (.ttf) version of the font");
		if (version != 0x00010000u && version != MakeTag('t', 'r', 'u', 'e'))
			return Error("not a TrueType font");
		validator.m_FontOffset = static_cast<uint32_t>(offset);

		if (Result<void> tables = validator.ValidateTables(); tables.IsError())
			return Error(tables.GetError());
		return validator;
	}

	Result<void> FontValidator::ValidateTables()
	{
		const uint16_t tableCount = U16(m_FontOffset + 4);
		if (!Has(m_FontOffset + 12, 16ull * tableCount))
			return Error("the font's table directory is truncated");

		std::unordered_map<uint32_t, TableEntry> tables;
		for (uint16_t t = 0; t < tableCount; t++)
		{
			const uint64_t record = m_FontOffset + 12 + 16ull * t;
			const TableEntry entry = { U32(record + 8), U32(record + 12) };
			if (!Has(entry.Offset, entry.Length))
				return Error("the font is truncated (a table ends past the end of the file)");
			// stb_truetype uses the first table with a tag.
			tables.try_emplace(U32(record), entry);
		}
		const auto find = [&](uint32_t tableTag) { return tables.contains(tableTag) ? std::optional<TableEntry>(tables.at(tableTag)) : std::nullopt; };
		const std::optional<TableEntry> cmap = find(MakeTag('c', 'm', 'a', 'p'));
		const std::optional<TableEntry> head = find(MakeTag('h', 'e', 'a', 'd'));
		const std::optional<TableEntry> hhea = find(MakeTag('h', 'h', 'e', 'a'));
		const std::optional<TableEntry> hmtx = find(MakeTag('h', 'm', 't', 'x'));
		const std::optional<TableEntry> maxp = find(MakeTag('m', 'a', 'x', 'p'));
		const std::optional<TableEntry> loca = find(MakeTag('l', 'o', 'c', 'a'));
		const std::optional<TableEntry> glyf = find(MakeTag('g', 'l', 'y', 'f'));
		if (!cmap || !head || !hhea || !hmtx || !maxp || !loca || !glyf)
			return Error("the font lacks required tables (cmap, head, hhea, hmtx, maxp, loca, glyf)");

		if (head->Length < 54)
			return Error("the font's head table is truncated");
		m_UnitsPerEm = U16(head->Offset + 18);
		if (m_UnitsPerEm < 16 || m_UnitsPerEm > 16384)
			return Error("the font's unitsPerEm {} is outside 16..16384", m_UnitsPerEm);
		const uint16_t locaFormat = U16(head->Offset + 50);
		if (locaFormat > 1)
			return Error("the font's indexToLocFormat {} is invalid", locaFormat);
		m_LongLoca = locaFormat == 1;

		if (maxp->Length < 6 || U16(maxp->Offset + 4) == 0)
			return Error("the font's maxp table is invalid");
		m_GlyphCount = U16(maxp->Offset + 4);

		if (hhea->Length < 36)
			return Error("the font's hhea table is truncated");
		const uint32_t longMetrics = U16(hhea->Offset + 34);
		if (longMetrics == 0 || longMetrics > m_GlyphCount)
			return Error("the font's numberOfHMetrics {} is invalid", longMetrics);
		if (hmtx->Length < 4ull * longMetrics + 2ull * (m_GlyphCount - longMetrics))
			return Error("the font's hmtx table is truncated");

		m_Loca = loca->Offset;
		m_Glyf = glyf->Offset;
		m_GlyfLength = glyf->Length;
		if (loca->Length < (m_GlyphCount + 1ull) * (m_LongLoca ? 4 : 2))
			return Error("the font's loca table is truncated");
		uint64_t previous = 0;
		for (uint32_t glyph = 0; glyph <= m_GlyphCount; glyph++)
		{
			const uint64_t glyphOffset = GlyphOffset(glyph);
			if (glyphOffset < previous || glyphOffset > m_GlyfLength)
				return Error("the font's loca table points outside the glyf table");
			previous = glyphOffset;
		}

		if (Result<void> characterMap = ValidateCharacterMap(cmap->Offset, cmap->Length); characterMap.IsError())
			return characterMap;

		// The legacy kern table (stb_truetype reads its first subtable when there is no GPOS).
		if (const std::optional<TableEntry> kern = find(MakeTag('k', 'e', 'r', 'n')))
		{
			if (kern->Length < 4)
				return Error("the font's kern table is truncated");
			if (U16(kern->Offset + 2) >= 1)
			{
				if (kern->Length < 18 || (U16(kern->Offset + 8) == 1 && kern->Length < 18 + 6ull * U16(kern->Offset + 10)))
					return Error("the font's kern table is truncated");
			}
		}
		if (const std::optional<TableEntry> gpos = find(MakeTag('G', 'P', 'O', 'S')))
			m_Gpos = gpos->Offset;
		return {};
	}

	Result<void> FontValidator::ValidateCharacterMap(uint64_t cmap, uint64_t length) const
	{
		if (length < 4 || length < 4 + 8ull * U16(cmap + 2))
			return Error("the font's cmap table is truncated");

		// The subtable stb_truetype picks: the last Microsoft Unicode (3,1 / 3,10) or Unicode (0,*)
		// encoding record, else a Microsoft symbol one (3,0).
		std::optional<uint64_t> selected;
		std::optional<uint64_t> symbol;
		for (uint16_t i = 0, count = U16(cmap + 2); i < count; i++)
		{
			const uint64_t record = cmap + 4 + 8ull * i;
			const uint16_t platform = U16(record);
			const uint16_t encoding = U16(record + 2);
			if ((platform == 3 && (encoding == 1 || encoding == 10)) || platform == 0)
				selected = U32(record + 4);
			else if (platform == 3 && encoding == 0)
				symbol = U32(record + 4);
		}
		if (!selected)
			selected = symbol;
		if (!selected)
			return Error("the font has no Unicode character map");
		if (*selected + 4 > length)
			return Error("the font's character map is truncated");

		const uint64_t table = cmap + *selected;
		const uint16_t format = U16(table);
		switch (format)
		{
			case 0:
				if (!Has(table, U16(table + 2)))
					return Error("the font's character map (format 0) is truncated");
				return {};
			case 6:
				if (!Has(table, 10) || !Has(table + 10, 2ull * U16(table + 8)))
					return Error("the font's character map (format 6) is truncated");
				return {};
			case 4:
			{
				if (!Has(table, 14))
					return Error("the font's character map (format 4) is truncated");
				const uint32_t segmentsX2 = U16(table + 6);
				if (segmentsX2 == 0 || segmentsX2 % 2 != 0 || !Has(table, 16 + 4ull * segmentsX2))
					return Error("the font's character map (format 4) is truncated");
				// stb_truetype's binary search trusts these: they must have their defined values.
				const uint32_t segments = segmentsX2 / 2;
				uint32_t power = 1;
				uint32_t log = 0;
				while (power * 2 <= segments)
				{
					power *= 2;
					log++;
				}
				if (U16(table + 8) != 2 * power || U16(table + 10) != log || U16(table + 12) != segmentsX2 - 2 * power)
					return Error("the font's character map (format 4) has invalid search parameters");
				for (uint32_t s = 0; s < segments; s++)
				{
					const uint16_t end = U16(table + 14 + 2ull * s);
					const uint16_t start = U16(table + 16 + segmentsX2 + 2ull * s);
					const uint64_t rangeOffsetPosition = table + 16 + 3ull * segmentsX2 + 2ull * s;
					const uint16_t rangeOffset = U16(rangeOffsetPosition);
					if (rangeOffset != 0 && start <= end && !Has(rangeOffsetPosition + rangeOffset + 2ull * (end - start), 2))
						return Error("the font's character map (format 4) points past the end of the file");
				}
				return {};
			}
			case 12:
			case 13:
				if (!Has(table, 16) || !Has(table + 16, 12ull * U32(table + 12)))
					return Error("the font's character map (format {}) is truncated", format);
				return {};
			default: return Error("the font's character map format {} is not supported", format);
		}
	}

	Result<void> FontValidator::ValidateGlyph(uint32_t glyph) const
	{
		int budget = MaxGlyphVisits;
		if (Result<void> valid = ValidateGlyph(glyph, 0, budget); valid.IsError())
			return valid;
		// stb_truetype sizes the glyph's bitmap from the header's box (stbtt_GetGlyphSDF mallocs
		// width * height): an inverted box became a negative, then enormous, allocation size.
		const uint64_t start = GlyphOffset(glyph);
		if (GlyphOffset(glyph + 1) - start < 10)
			return {};
		const uint64_t header = m_Glyf + start;
		const auto xMin = static_cast<int16_t>(U16(header + 2));
		const auto yMin = static_cast<int16_t>(U16(header + 4));
		const auto xMax = static_cast<int16_t>(U16(header + 6));
		const auto yMax = static_cast<int16_t>(U16(header + 8));
		if (xMin > xMax || yMin > yMax)
			return Error("glyph {} has an inverted bounding box ({}, {}) to ({}, {})", glyph, xMin, yMin, xMax, yMax);
		return {};
	}

	Result<void> FontValidator::ValidateGlyph(uint32_t glyph, int depth, int& budget) const
	{
		if (--budget < 0)
			return Error("composite glyphs reference too many glyphs");
		if (glyph >= m_GlyphCount)
			return Error("glyph {} does not exist ({} glyphs)", glyph, m_GlyphCount);
		const uint64_t start = GlyphOffset(glyph);
		const uint64_t length = GlyphOffset(glyph + 1) - start;
		if (length == 0)
			return {};
		if (length < 10)
			return Error("glyph {} is truncated", glyph);
		const uint64_t base = m_Glyf + start;
		const int16_t contours = static_cast<int16_t>(U16(base));

		if (contours > 0)
		{
			uint64_t position = 10 + 2ull * static_cast<uint64_t>(contours) + 2;
			if (position > length)
				return Error("glyph {} is truncated", glyph);
			int64_t lastPoint = -1;
			for (int16_t c = 0; c < contours; c++)
			{
				const int64_t end = U16(base + 10 + 2ull * static_cast<uint64_t>(c));
				if (end <= lastPoint)
					return Error("glyph {} has contours out of order", glyph);
				lastPoint = end;
			}
			position += U16(base + 10 + 2ull * static_cast<uint64_t>(contours));
			const uint64_t points = static_cast<uint64_t>(lastPoint + 1);

			// Flags (with repeats), then the x and y coordinates they describe.
			uint64_t coordinateBytes = 0;
			for (uint64_t point = 0; point < points;)
			{
				if (position >= length)
					return Error("glyph {} is truncated", glyph);
				const uint8_t flag = m_Bytes[base + position++];
				uint64_t repeat = 1;
				if (flag & 8)
				{
					if (position >= length)
						return Error("glyph {} is truncated", glyph);
					repeat += m_Bytes[base + position++];
				}
				repeat = std::min(repeat, points - point);
				const uint64_t xBytes = (flag & 2) ? 1 : ((flag & 16) ? 0 : 2);
				const uint64_t yBytes = (flag & 4) ? 1 : ((flag & 32) ? 0 : 2);
				coordinateBytes += (xBytes + yBytes) * repeat;
				point += repeat;
			}
			if (position + coordinateBytes > length)
				return Error("glyph {} is truncated", glyph);
			return {};
		}
		if (contours == 0)
			return {};

		// A composite glyph: components with offsets and optional scales.
		if (depth >= MaxCompositeDepth)
			return Error("composite glyph {} nests too deeply", glyph);
		uint64_t position = 10;
		bool more = true;
		while (more)
		{
			if (position + 4 > length)
				return Error("composite glyph {} is truncated", glyph);
			const uint16_t flags = U16(base + position);
			const uint16_t component = U16(base + position + 2);
			position += 4;
			if (!(flags & 2))
				return Error("composite glyph {} positions components by matching points, which is not supported", glyph);
			position += (flags & 1) ? 4 : 2;
			if (flags & 8)
				position += 2;
			else if (flags & 0x40)
				position += 4;
			else if (flags & 0x80)
				position += 8;
			if (position > length)
				return Error("composite glyph {} is truncated", glyph);
			if (Result<void> valid = ValidateGlyph(component, depth + 1, budget); valid.IsError())
				return valid;
			more = (flags & 0x20) != 0;
		}
		return {};
	}

	bool FontValidator::IsCoverageSafe(uint64_t coverage, uint32_t& maxIndex) const
	{
		maxIndex = 0;
		if (!Has(coverage, 4))
			return false;
		const uint16_t format = U16(coverage);
		const uint16_t count = U16(coverage + 2);
		if (format == 1)
		{
			maxIndex = count;
			return Has(coverage + 4, 2ull * count);
		}
		if (format == 2)
		{
			if (!Has(coverage + 4, 6ull * count))
				return false;
			for (uint16_t r = 0; r < count; r++)
			{
				const uint64_t range = coverage + 4 + 6ull * r;
				const uint16_t start = U16(range);
				const uint16_t end = U16(range + 2);
				if (end >= start)
					maxIndex = std::max<uint32_t>(maxIndex, U16(range + 4) + (end - start) + 1u);
			}
		}
		// Other formats are not read (no glyph is covered).
		return true;
	}

	bool FontValidator::IsClassDefinitionSafe(uint64_t classDefinition) const
	{
		if (!Has(classDefinition, 2))
			return false;
		switch (U16(classDefinition))
		{
			case 1: return Has(classDefinition, 6) && Has(classDefinition + 6, 2ull * U16(classDefinition + 4));
			case 2: return Has(classDefinition, 4) && Has(classDefinition + 4, 6ull * U16(classDefinition + 2));
			default: return true; // not read
		}
	}

	bool FontValidator::IsGposSafe() const
	{
		// Mirrors stb__GetGlyphGPOSInfoAdvance (stb_truetype 1.28): every offset it follows must stay
		// inside the file, including the pair-set offset it reads before checking the coverage index.
		if (m_Gpos == 0)
			return true;
		if (!Has(m_Gpos, 10))
			return false;
		if (U16(m_Gpos) != 1 || U16(m_Gpos + 2) > 1)
			return true; // a version stb_truetype ignores
		const uint64_t lookupList = m_Gpos + U16(m_Gpos + 8);
		if (!Has(lookupList, 2) || !Has(lookupList + 2, 2ull * U16(lookupList)))
			return false;
		for (uint16_t l = 0, lookups = U16(lookupList); l < lookups; l++)
		{
			const uint64_t lookup = lookupList + U16(lookupList + 2 + 2ull * l);
			if (!Has(lookup, 6) || !Has(lookup + 6, 2ull * U16(lookup + 4)))
				return false;
			const uint16_t type = U16(lookup);
			if (type != 2 && type != 9)
				continue;
			for (uint16_t s = 0, subtables = U16(lookup + 4); s < subtables; s++)
			{
				uint64_t table = lookup + U16(lookup + 6 + 2ull * s);
				if (type == 9)
				{
					if (!Has(table, 8))
						return false;
					if (U16(table) != 1 || U16(table + 2) != 2)
						continue;
					table += U32(table + 4);
				}
				if (!Has(table, 8))
					return false;
				uint32_t covered = 0;
				if (!IsCoverageSafe(table + U16(table + 2), covered))
					return false;
				const uint16_t format = U16(table);
				const uint16_t valueFormat1 = U16(table + 4);
				const uint16_t valueFormat2 = U16(table + 6);
				if (!((valueFormat1 == 4 || valueFormat1 == 68) && valueFormat2 == 0))
					continue;
				const uint64_t recordSize = valueFormat1 == 68 ? 4 : 2;
				if (format == 1)
				{
					if (!Has(table, 10) || !Has(table + 10, 2ull * covered))
						return false;
					const uint32_t pairSets = std::min<uint32_t>(U16(table + 8), covered);
					for (uint32_t p = 0; p < pairSets; p++)
					{
						const uint64_t pairSet = table + U16(table + 10 + 2ull * p);
						if (!Has(pairSet, 2) || !Has(pairSet + 2, (2 + recordSize) * U16(pairSet)))
							return false;
					}
				}
				else if (format == 2)
				{
					if (!Has(table, 16) || !IsClassDefinitionSafe(table + U16(table + 8)) || !IsClassDefinitionSafe(table + U16(table + 10)))
						return false;
					if (!Has(table + 16, recordSize * U16(table + 12) * U16(table + 14)))
						return false;
				}
			}
		}
		return true;
	}

}
