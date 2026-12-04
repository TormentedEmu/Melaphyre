#include "mppch.h"
#include "FontImporter.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/Importers/FontValidator.h"
#include "Melaphyre/Core/FileSystem.h"

#include <stb_rect_pack.h>
#include <stb_truetype.h>

namespace Melaphyre {

	namespace {

		// Decodes UTF-8; invalid sequences are skipped and counted.
		size_t DecodeUTF8(std::string_view text, std::vector<uint32_t>& codepoints)
		{
			size_t invalid = 0;
			for (size_t i = 0; i < text.size();)
			{
				const uint8_t lead = static_cast<uint8_t>(text[i]);
				size_t length = 0;
				uint32_t codepoint = 0;
				if (lead < 0x80)
				{
					length = 1;
					codepoint = lead;
				}
				else if ((lead & 0xE0) == 0xC0)
				{
					length = 2;
					codepoint = lead & 0x1F;
				}
				else if ((lead & 0xF0) == 0xE0)
				{
					length = 3;
					codepoint = lead & 0x0F;
				}
				else if ((lead & 0xF8) == 0xF0)
				{
					length = 4;
					codepoint = lead & 0x07;
				}

				bool valid = length > 0 && i + length <= text.size();
				for (size_t k = 1; valid && k < length; k++)
				{
					const uint8_t continuation = static_cast<uint8_t>(text[i + k]);
					valid = (continuation & 0xC0) == 0x80;
					codepoint = (codepoint << 6) | (continuation & 0x3F);
				}
				constexpr uint32_t minimum[] = { 0, 0, 0x80, 0x800, 0x10000 };
				valid = valid && codepoint >= minimum[length] && codepoint <= 0x10FFFF && (codepoint < 0xD800 || codepoint > 0xDFFF);
				if (valid)
				{
					codepoints.push_back(codepoint);
					i += length;
				}
				else
				{
					invalid++;
					i++;
				}
			}
			return invalid;
		}

		void AddRange(std::vector<uint32_t>& codepoints, uint32_t first, uint32_t last)
		{
			for (uint32_t codepoint = first; codepoint <= last; codepoint++)
				codepoints.push_back(codepoint);
		}

		void Warn(std::vector<std::string>* warnings, std::string message)
		{
			if (warnings)
				warnings->push_back(std::move(message));
		}

		struct SdfDeleter
		{
			void operator()(unsigned char* bitmap) const { stbtt_FreeSDF(bitmap, nullptr); }
		};

		struct GlyphBitmap
		{
			std::unique_ptr<unsigned char, SdfDeleter> Pixels;
			int Width = 0;
			int Height = 0;
		};

	}

	const ImportSettingsSchema& FontImporter::GetSettingsSchema() const
	{
		static const ImportSettingsSchema s_Schema = [] {
			ImportSettingsSchema schema;
			schema.push_back(ImportSettingInfo::MakeInt("FontIndex", 0, 0, 1023, "Font inside a collection (.ttc)"));
			schema.push_back(ImportSettingInfo::MakeInt("GlyphSize", 48, 8, 256, "Em size of the atlas glyphs in pixels"));
			schema.push_back(ImportSettingInfo::MakeInt("Padding", 6, 1, 32, "Distance range of the signed-distance field in pixels"));
			schema.push_back(ImportSettingInfo::MakeStringList("CharacterSets", { "BasicLatin", "Latin1Supplement", "GeneralPunctuation" }, "BasicLatin, Latin1Supplement, GeneralPunctuation"));
			schema.push_back(ImportSettingInfo::MakeString("CustomCharacters", "", "Additional characters (UTF-8)"));
			ImportSettingInfo atlasMaxSize = ImportSettingInfo::MakeInt("AtlasMaxSize", 4096, 512, 8192, "Largest atlas size in pixels");
			atlasMaxSize.PowerOfTwo = true;
			schema.push_back(std::move(atlasMaxSize));
			return schema;
		}();
		return s_Schema;
	}

	ImportSettings FontImporter::GetDefaultSettings()
	{
		static const FontImporter s_Importer;
		return ImportSettings::FromSchema(s_Importer.GetSettingsSchema());
	}

	Result<Ref<Asset>> FontImporter::Import(ImportContext& context) const
	{
		MP_PROFILE_FUNCTION();

		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(context.SourcePath);
		if (bytes.IsError())
			return Error(bytes.GetError());
		std::vector<std::string> warnings;
		Result<Ref<Font>> font = ImportFromMemory(bytes->GetSpan(), context.Settings, AssetPath::GetStem(context.AssetPath), &warnings);
		for (const std::string& warning : warnings)
			context.Warn("{}", warning);
		if (font.IsError())
			return Error(font.GetError());
		return std::static_pointer_cast<Asset>(*font);
	}

	Result<Ref<Font>> FontImporter::ImportFromMemory(std::span<const uint8_t> bytes, const ImportSettings& settings, std::string name, std::vector<std::string>* warnings)
	{
		const int64_t fontIndex = settings.GetInt("FontIndex", 0);
		const uint32_t glyphSize = static_cast<uint32_t>(std::clamp<int64_t>(settings.GetInt("GlyphSize", 48), 8, 256));
		const uint32_t padding = static_cast<uint32_t>(std::clamp<int64_t>(settings.GetInt("Padding", 6), 1, 32));
		const uint32_t atlasMaxSize = static_cast<uint32_t>(std::clamp<int64_t>(settings.GetInt("AtlasMaxSize", 4096), 512, 8192));

		Result<FontValidator> validator = FontValidator::Create(bytes, fontIndex);
		if (validator.IsError())
			return Error(validator.GetError());

		stbtt_fontinfo info = {};
		if (!stbtt_InitFont(&info, bytes.data(), static_cast<int>(validator->GetFontOffset())))
			return Error("stb_truetype could not read the font");
		if (info.cff.size != 0)
			return Error("CFF-flavoured OpenType fonts (PostScript outlines) are not supported; use a TrueType (.ttf) version of the font");
		if (!validator->IsGposSafe())
		{
			// Kerning from a malformed GPOS table would make stb_truetype read outside the file.
			info.gpos = 0;
			Warn(warnings, "the font's GPOS table is malformed; its kerning was ignored");
		}

		// The characters to bake.
		std::vector<uint32_t> codepoints;
		const std::vector<std::string> sets = settings.Find("CharacterSets") ? settings.GetStringList("CharacterSets") : std::vector<std::string>{ "BasicLatin", "Latin1Supplement", "GeneralPunctuation" };
		for (const std::string& set : sets)
		{
			if (set == "BasicLatin")
				AddRange(codepoints, 0x20, 0x7E);
			else if (set == "Latin1Supplement")
			{
				// Without U+00AD (soft hyphen): an invisible formatting character many fonts lack.
				AddRange(codepoints, 0xA0, 0xAC);
				AddRange(codepoints, 0xAE, 0xFF);
			}
			else if (set == "GeneralPunctuation")
				codepoints.insert(codepoints.end(), { 0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC });
			else
				Warn(warnings, fmt::format("unknown character set '{}' was ignored (BasicLatin, Latin1Supplement, GeneralPunctuation)", set));
		}
		if (const size_t invalid = DecodeUTF8(settings.GetString("CustomCharacters", ""), codepoints); invalid > 0)
			Warn(warnings, fmt::format("CustomCharacters: {} invalid UTF-8 bytes were skipped", invalid));
		codepoints.push_back(0xFFFD);
		codepoints.push_back('?');
		std::sort(codepoints.begin(), codepoints.end());
		codepoints.erase(std::unique(codepoints.begin(), codepoints.end()), codepoints.end());

		const float scale = stbtt_ScaleForMappingEmToPixels(&info, static_cast<float>(glyphSize));
		const float toEm = scale / static_cast<float>(glyphSize);
		int ascent = 0;
		int descent = 0;
		int lineGap = 0;
		stbtt_GetFontVMetrics(&info, &ascent, &descent, &lineGap);

		std::vector<FontGlyph> glyphs;
		std::vector<int> glyphIndices;
		std::vector<GlyphBitmap> bitmaps;
		std::vector<uint32_t> missing;
		std::vector<uint32_t> invalid;
		for (uint32_t codepoint : codepoints)
		{
			const int glyphIndex = stbtt_FindGlyphIndex(&info, static_cast<int>(codepoint));
			if (glyphIndex == 0)
			{
				if (codepoint != 0xFFFD && codepoint != '?')
					missing.push_back(codepoint);
				continue;
			}
			// Every glyph is checked before stb_truetype reads it.
			if (validator->ValidateGlyph(static_cast<uint32_t>(glyphIndex)).IsError())
			{
				invalid.push_back(codepoint);
				continue;
			}
			int x0 = 0;
			int y0 = 0;
			int x1 = 0;
			int y1 = 0;
			stbtt_GetGlyphBitmapBox(&info, glyphIndex, scale, scale, &x0, &y0, &x1, &y1);
			if (x1 - x0 > 4096 || y1 - y0 > 4096)
				return Error("glyph U+{:04X} is {}x{} pixels; reduce GlyphSize", codepoint, x1 - x0, y1 - y0);

			int advance = 0;
			int leftSideBearing = 0;
			stbtt_GetGlyphHMetrics(&info, glyphIndex, &advance, &leftSideBearing);

			GlyphBitmap bitmap;
			int xOffset = 0;
			int yOffset = 0;
			bitmap.Pixels.reset(stbtt_GetGlyphSDF(&info, scale, glyphIndex, static_cast<int>(padding), 128, 128.0f / static_cast<float>(padding), &bitmap.Width, &bitmap.Height, &xOffset, &yOffset));
			if (!bitmap.Pixels)
			{
				bitmap.Width = 0;
				bitmap.Height = 0;
			}

			FontGlyph glyph;
			glyph.Codepoint = codepoint;
			glyph.Advance = static_cast<float>(advance) * toEm;
			glyph.PlaneBounds = glm::vec4(static_cast<float>(xOffset), static_cast<float>(yOffset), static_cast<float>(xOffset + bitmap.Width), static_cast<float>(yOffset + bitmap.Height)) / static_cast<float>(glyphSize);
			glyphs.push_back(glyph);
			glyphIndices.push_back(glyphIndex);
			bitmaps.push_back(std::move(bitmap));
		}
		if (glyphs.empty())
			return Error("the font has none of the requested characters");
		if (!missing.empty())
			Warn(warnings, fmt::format("{} of the requested characters have no glyph in the font (first: U+{:04X})", missing.size(), missing.front()));
		if (!invalid.empty())
			Warn(warnings, fmt::format("{} glyphs are malformed and were left out (first: U+{:04X})", invalid.size(), invalid.front()));

		// Pack the bitmaps with a one-texel gutter into the smallest square atlas that fits.
		std::vector<stbrp_rect> rects;
		for (size_t i = 0; i < bitmaps.size(); i++)
		{
			if (bitmaps[i].Width > 0 && bitmaps[i].Height > 0)
			{
				stbrp_rect rect = {};
				rect.id = static_cast<int>(i);
				rect.w = bitmaps[i].Width + 1;
				rect.h = bitmaps[i].Height + 1;
				rects.push_back(rect);
			}
		}

		uint32_t atlasSize = 0;
		for (uint32_t size = 512; size <= atlasMaxSize && atlasSize == 0; size *= 2)
		{
			std::vector<stbrp_node> nodes(size);
			stbrp_context packer = {};
			stbrp_init_target(&packer, static_cast<int>(size), static_cast<int>(size), nodes.data(), static_cast<int>(nodes.size()));
			for (stbrp_rect& rect : rects)
				rect.was_packed = 0;
			if (rects.empty() || stbrp_pack_rects(&packer, rects.data(), static_cast<int>(rects.size())))
				atlasSize = size;
		}
		if (atlasSize == 0)
			return Error("the glyphs do not fit a {}x{} atlas; reduce GlyphSize or the character set", atlasMaxSize, atlasMaxSize);

		std::vector<uint8_t> atlas(static_cast<size_t>(atlasSize) * atlasSize, 0);
		for (const stbrp_rect& rect : rects)
		{
			const GlyphBitmap& bitmap = bitmaps[static_cast<size_t>(rect.id)];
			for (int row = 0; row < bitmap.Height; row++)
			{
				const unsigned char* source = bitmap.Pixels.get() + static_cast<size_t>(row) * bitmap.Width;
				std::memcpy(&atlas[(static_cast<size_t>(rect.y) + row) * atlasSize + static_cast<size_t>(rect.x)], source, static_cast<size_t>(bitmap.Width));
			}
			glyphs[static_cast<size_t>(rect.id)].AtlasRect = glm::u16vec4(rect.x, rect.y, bitmap.Width, bitmap.Height);
		}

		// Kerning between every pair of baked glyphs (stb_truetype reads GPOS and the legacy kern
		// table).
		std::unordered_map<uint64_t, float> kerning;
		for (size_t left = 0; left < glyphs.size(); left++)
		{
			for (size_t right = 0; right < glyphs.size(); right++)
			{
				const int adjustment = stbtt_GetGlyphKernAdvance(&info, glyphIndices[left], glyphIndices[right]);
				if (adjustment != 0)
					kerning[Font::MakeKerningKey(glyphs[left].Codepoint, glyphs[right].Codepoint)] = static_cast<float>(adjustment) * toEm;
			}
		}

		Font::Metrics metrics;
		metrics.Ascent = static_cast<float>(ascent) * toEm;
		metrics.Descent = static_cast<float>(descent) * toEm;
		metrics.LineGap = static_cast<float>(lineGap) * toEm;
		metrics.GlyphSize = glyphSize;
		metrics.Padding = padding;
		return CreateRef<Font>(std::move(name), metrics, std::move(glyphs), std::move(kerning), std::move(atlas), atlasSize);
	}

}
