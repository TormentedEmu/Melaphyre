#include "mppch.h"
#include "TextureImporter.h"

#include "Melaphyre/Asset/Importers/ImageDecoding.h"
#include "Melaphyre/Asset/Sprite.h"
#include "Melaphyre/Core/FileSystem.h"

#include <charconv>

namespace Melaphyre {

	namespace {

		constexpr std::string_view SingleSpriteKey = "Sprite";
		constexpr std::string_view GridSpriteKeyPrefix = "Sprite";

		SpriteMode ParseSpriteMode(std::string_view name)
		{
			if (name == "Single")
				return SpriteMode::Single;
			if (name == "Grid")
				return SpriteMode::Grid;
			return SpriteMode::None;
		}

		// "Assets/Art/Hero.png" -> "Hero".
		std::string FileStem(std::string_view assetPath)
		{
			const size_t slash = assetPath.find_last_of('/');
			std::string_view name = slash == std::string_view::npos ? assetPath : assetPath.substr(slash + 1);
			const size_t dot = name.find_last_of('.');
			if (dot != std::string_view::npos && dot > 0)
				name = name.substr(0, dot);
			return std::string(name);
		}

		std::string SpriteKey(SpriteMode mode, size_t index)
		{
			return mode == SpriteMode::Single ? std::string(SingleSpriteKey) : fmt::format("{}{}", GridSpriteKeyPrefix, index);
		}

		std::string SpriteName(SpriteMode mode, std::string_view stem, size_t index)
		{
			return mode == SpriteMode::Single ? std::string(stem) : fmt::format("{}_{}", stem, index);
		}

		// The index of a sprite key in `mode`, or nullopt.
		std::optional<size_t> ParseSpriteKey(SpriteMode mode, std::string_view key)
		{
			if (mode == SpriteMode::Single)
				return key == SingleSpriteKey ? std::optional<size_t>(0) : std::nullopt;
			if (mode != SpriteMode::Grid || !key.starts_with(GridSpriteKeyPrefix) || key.size() == GridSpriteKeyPrefix.size())
				return std::nullopt;
			const std::string_view digits = key.substr(GridSpriteKeyPrefix.size());
			size_t index = 0;
			const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), index);
			if (error != std::errc() || end != digits.data() + digits.size() || (digits.size() > 1 && digits[0] == '0'))
				return std::nullopt;
			return index;
		}

		struct ImageSize
		{
			std::pair<uint32_t, uint32_t> Size;
			ImportFileRecord File; // the read that measured it
		};

		// The image's size from its header; cached for the frame (the sprites of a sheet share it).
		Result<std::pair<uint32_t, uint32_t>> ReadImageSize(ImportContext& context)
		{
			const std::string cacheKey = fmt::format("TextureSize:{}", FileSystem::ToUTF8(context.SourcePath));
			if (context.Cache)
			{
				if (Ref<ImageSize> cached = context.Cache->Find<ImageSize>(cacheKey))
				{
					context.RecordFile(cached->File);
					return cached->Size;
				}
			}
			Result<ScopedBuffer> bytes = context.ReadFile(context.SourcePath);
			if (bytes.IsError())
				return Error(bytes.GetError());
			Result<std::pair<uint32_t, uint32_t>> size = ImageDecoding::ReadSize(bytes->GetSpan());
			if (size.IsError())
				return Error(size.GetError());
			const std::filesystem::path source = context.SourcePath.lexically_normal();
			const auto file = std::find_if(context.FilesRead.begin(), context.FilesRead.end(), [&](const ImportFileRecord& record) { return record.Path == source; });
			if (context.Cache && file != context.FilesRead.end())
				context.Cache->Store(cacheKey, std::make_shared<ImageSize>(ImageSize{ *size, *file }));
			return *size;
		}

		void WarnAboutSprites(ImportContext& context, const SpriteImportOptions& options, const std::vector<glm::vec4>& rects, uint32_t width, uint32_t height)
		{
			if (options.Mode == SpriteMode::Grid && rects.empty())
				context.Warn("no {}x{} grid cell fits the {}x{} image (offset {}, {}): it has no sprites", options.CellSize.x, options.CellSize.y, width, height, options.Offset.x, options.Offset.y);
			if (options.Mode == SpriteMode::Grid && rects.size() == SpriteImportOptions::MaxSpritesPerTexture)
				context.Warn("the grid is cut after {} sprites", SpriteImportOptions::MaxSpritesPerTexture);
			if (!rects.empty())
			{
				const glm::vec4& rect = rects.front();
				if (options.Border.x + options.Border.z > rect.z || options.Border.y + options.Border.w > rect.w)
					context.Warn("the sprite border ({}, {}, {}, {}) is larger than the {}x{} sprite; it is scaled down to fit", options.Border.x, options.Border.y, options.Border.z, options.Border.w, rect.z, rect.w);
			}
		}

	}

	SpriteImportOptions SpriteImportOptions::FromSettings(const ImportSettings& settings)
	{
		SpriteImportOptions options;
		options.Mode = ParseSpriteMode(settings.GetString("SpriteMode", "None"));
		options.PixelsPerUnit = static_cast<float>(settings.GetFloat("PixelsPerUnit", 100.0));
		options.Pivot = glm::vec2(static_cast<float>(settings.GetFloat("SpritePivotX", 0.5)), static_cast<float>(settings.GetFloat("SpritePivotY", 0.5)));
		options.Border = glm::vec4(static_cast<float>(settings.GetInt("SpriteBorderLeft", 0)), static_cast<float>(settings.GetInt("SpriteBorderTop", 0)), static_cast<float>(settings.GetInt("SpriteBorderRight", 0)),
			static_cast<float>(settings.GetInt("SpriteBorderBottom", 0)));
		options.CellSize = glm::uvec2(static_cast<uint32_t>(settings.GetInt("GridCellWidth", 64)), static_cast<uint32_t>(settings.GetInt("GridCellHeight", 64)));
		options.Offset = glm::uvec2(static_cast<uint32_t>(settings.GetInt("GridOffsetX", 0)), static_cast<uint32_t>(settings.GetInt("GridOffsetY", 0)));
		options.Spacing = glm::uvec2(static_cast<uint32_t>(settings.GetInt("GridSpacingX", 0)), static_cast<uint32_t>(settings.GetInt("GridSpacingY", 0)));
		return options;
	}

	const ImportSettingsSchema& SpriteImportOptions::GetSchema()
	{
		static const ImportSettingsSchema s_Schema = [] {
			ImportSettingsSchema schema;
			schema.push_back(ImportSettingInfo::MakeChoice("SpriteMode", "None", { "None", "Single", "Grid" }, "None: a plain texture. Single: the image is one sprite. Grid: a sheet of equal cells, each a sprite"));
			schema.push_back(ImportSettingInfo::MakeFloat("PixelsPerUnit", 100.0, 0.01, 10000.0, "Sprite pixels per world unit"));
			schema.push_back(ImportSettingInfo::MakeFloat("SpritePivotX", 0.5, 0.0, 1.0, "Pivot of each sprite: 0 = left edge, 1 = right edge"));
			schema.push_back(ImportSettingInfo::MakeFloat("SpritePivotY", 0.5, 0.0, 1.0, "Pivot of each sprite: 0 = top edge, 1 = bottom edge"));
			schema.push_back(ImportSettingInfo::MakeInt("SpriteBorderLeft", 0, 0, 32768, "9-slice border of each sprite in pixels"));
			schema.push_back(ImportSettingInfo::MakeInt("SpriteBorderTop", 0, 0, 32768, "9-slice border of each sprite in pixels"));
			schema.push_back(ImportSettingInfo::MakeInt("SpriteBorderRight", 0, 0, 32768, "9-slice border of each sprite in pixels"));
			schema.push_back(ImportSettingInfo::MakeInt("SpriteBorderBottom", 0, 0, 32768, "9-slice border of each sprite in pixels"));
			schema.push_back(ImportSettingInfo::MakeInt("GridCellWidth", 64, 1, 32768, "Grid: cell width in pixels"));
			schema.push_back(ImportSettingInfo::MakeInt("GridCellHeight", 64, 1, 32768, "Grid: cell height in pixels"));
			schema.push_back(ImportSettingInfo::MakeInt("GridOffsetX", 0, 0, 32768, "Grid: left edge of the first cell"));
			schema.push_back(ImportSettingInfo::MakeInt("GridOffsetY", 0, 0, 32768, "Grid: top edge of the first cell"));
			schema.push_back(ImportSettingInfo::MakeInt("GridSpacingX", 0, 0, 32768, "Grid: horizontal gap between cells"));
			schema.push_back(ImportSettingInfo::MakeInt("GridSpacingY", 0, 0, 32768, "Grid: vertical gap between cells"));
			return schema;
		}();
		return s_Schema;
	}

	std::vector<glm::vec4> SpriteImportOptions::ComputeRects(uint32_t imageWidth, uint32_t imageHeight) const
	{
		std::vector<glm::vec4> rects;
		if (Mode == SpriteMode::Single)
		{
			if (imageWidth > 0 && imageHeight > 0)
				rects.emplace_back(0.0f, 0.0f, static_cast<float>(imageWidth), static_cast<float>(imageHeight));
			return rects;
		}
		if (Mode != SpriteMode::Grid || CellSize.x == 0 || CellSize.y == 0)
			return rects;

		// 64-bit arithmetic: offsets, cells and gaps of up to 32768 pixels each never overflow.
		const uint64_t strideX = static_cast<uint64_t>(CellSize.x) + Spacing.x;
		const uint64_t strideY = static_cast<uint64_t>(CellSize.y) + Spacing.y;
		for (uint64_t y = Offset.y; y + CellSize.y <= imageHeight; y += strideY)
		{
			for (uint64_t x = Offset.x; x + CellSize.x <= imageWidth; x += strideX)
			{
				if (rects.size() >= MaxSpritesPerTexture)
					return rects;
				rects.emplace_back(static_cast<float>(x), static_cast<float>(y), static_cast<float>(CellSize.x), static_cast<float>(CellSize.y));
			}
		}
		return rects;
	}

	std::optional<glm::vec4> SpriteImportOptions::ComputeRect(uint32_t imageWidth, uint32_t imageHeight, size_t index) const
	{
		if (Mode == SpriteMode::Single)
		{
			if (index != 0 || imageWidth == 0 || imageHeight == 0)
				return std::nullopt;
			return glm::vec4(0.0f, 0.0f, static_cast<float>(imageWidth), static_cast<float>(imageHeight));
		}
		if (Mode != SpriteMode::Grid || CellSize.x == 0 || CellSize.y == 0)
			return std::nullopt;
		// The cells ComputeRects visits, row by row, up to MaxSpritesPerTexture.
		const auto cellsAlong = [](uint64_t offset, uint64_t cell, uint64_t gap, uint64_t extent) -> uint64_t {
			return offset + cell > extent ? 0 : (extent - offset - cell) / (cell + gap) + 1;
		};
		const uint64_t columns = cellsAlong(Offset.x, CellSize.x, Spacing.x, imageWidth);
		const uint64_t rows = cellsAlong(Offset.y, CellSize.y, Spacing.y, imageHeight);
		const uint64_t count = std::min<uint64_t>(columns * rows, MaxSpritesPerTexture);
		if (index >= count)
			return std::nullopt;
		const uint64_t x = Offset.x + (index % columns) * (static_cast<uint64_t>(CellSize.x) + Spacing.x);
		const uint64_t y = Offset.y + (index / columns) * (static_cast<uint64_t>(CellSize.y) + Spacing.y);
		return glm::vec4(static_cast<float>(x), static_cast<float>(y), static_cast<float>(CellSize.x), static_cast<float>(CellSize.y));
	}

	const ImportSettingsSchema& TextureImporter::GetSettingsSchema() const
	{
		static const ImportSettingsSchema s_Schema = [] {
			ImportSettingsSchema schema = TextureImportOptions::GetSchema();
			const ImportSettingsSchema& sprites = SpriteImportOptions::GetSchema();
			schema.insert(schema.end(), sprites.begin(), sprites.end());
			return schema;
		}();
		return s_Schema;
	}

	void TextureImporter::ApplyDefaults(ImportSettings& settings, const ImportDefaults& defaults) const
	{
		// Pixel art would blur, and pixels kept in memory are never compressed.
		const TextureImportOptions options = TextureImportOptions::FromSettings(settings);
		defaults.ApplyToTextures(settings, "Compression", "MaxSize", options.Filter != TextureFilter::Point && !options.ReadWrite);
	}

	Result<void> TextureImporter::UpdateSubAssets(ImportContext& context) const
	{
		MP_PROFILE_FUNCTION();

		const SpriteImportOptions options = SpriteImportOptions::FromSettings(context.Settings);
		std::vector<SubAssetEntry> previous = std::move(context.SubAssets);
		context.SubAssets.clear();
		if (options.Mode == SpriteMode::None)
			return {};

		Result<std::pair<uint32_t, uint32_t>> size = ReadImageSize(context);
		if (size.IsError())
			return Error(size.GetError());
		const std::vector<glm::vec4> rects = options.ComputeRects(size->first, size->second);
		WarnAboutSprites(context, options, rects, size->first, size->second);

		// Handles stay with their keys, so references survive re-imports and setting changes.
		const std::string stem = FileStem(context.AssetPath);
		std::vector<SubAssetEntry> entries;
		entries.reserve(rects.size());
		for (size_t index = 0; index < rects.size(); index++)
		{
			SubAssetEntry entry;
			entry.Key = SpriteKey(options.Mode, index);
			entry.Name = SpriteName(options.Mode, stem, index);
			entry.Type = AssetType::Sprite;
			const auto kept = std::find_if(previous.begin(), previous.end(), [&](const SubAssetEntry& old) { return old.Key == entry.Key && old.Type == AssetType::Sprite; });
			if (kept != previous.end())
				entry.Handle = kept->Handle;
			entries.push_back(std::move(entry));
		}
		// AllocateHandle checks context.SubAssets for collisions, so new handles are assigned in place.
		context.SubAssets = std::move(entries);
		for (SubAssetEntry& entry : context.SubAssets)
		{
			if (static_cast<uint64_t>(entry.Handle) == 0)
				entry.Handle = context.AllocateHandle();
		}
		return {};
	}

	Result<Ref<Asset>> TextureImporter::Import(ImportContext& context) const
	{
		MP_PROFILE_FUNCTION();

		if (!context.SubAssetKey.empty())
		{
			const SpriteImportOptions options = SpriteImportOptions::FromSettings(context.Settings);
			const std::optional<size_t> index = ParseSpriteKey(options.Mode, context.SubAssetKey);
			if (!index)
				return Error("there is no sprite '{}' (SpriteMode is {})", context.SubAssetKey, context.Settings.GetString("SpriteMode", "None"));
			Result<std::pair<uint32_t, uint32_t>> size = ReadImageSize(context);
			if (size.IsError())
				return Error(size.GetError());
			const std::optional<glm::vec4> rect = options.ComputeRect(size->first, size->second, *index);
			if (!rect)
				return Error("there is no sprite '{}': the image has {} sprite(s)", context.SubAssetKey, options.ComputeRects(size->first, size->second).size());

			SpriteSpecification specification;
			specification.Texture = context.Handle;
			specification.TextureSize = glm::vec2(static_cast<float>(size->first), static_cast<float>(size->second));
			specification.Rect = *rect;
			specification.Pivot = options.Pivot;
			specification.Border = options.Border;
			specification.PixelsPerUnit = options.PixelsPerUnit;
			const SubAssetEntry* entry = nullptr;
			for (const SubAssetEntry& candidate : context.SubAssets)
			{
				if (candidate.Key == context.SubAssetKey)
					entry = &candidate;
			}
			const std::string name = entry ? entry->Name : SpriteName(options.Mode, FileStem(context.AssetPath), *index);
			return std::static_pointer_cast<Asset>(CreateRef<Sprite>(specification, name));
		}

		Result<ScopedBuffer> bytes = context.ReadFile(context.SourcePath);
		if (bytes.IsError())
			return Error(bytes.GetError());
		Result<DecodedImage> image = ImageDecoding::Decode(bytes->GetSpan());
		if (image.IsError())
			return Error(image.GetError());
		Result<Ref<Texture2D>> texture = ImageDecoding::CreateTexture(*image, TextureImportOptions::FromSettings(context.Settings), context.Cancelled);
		if (texture.IsError())
			return Error(texture.GetError());
		return std::static_pointer_cast<Asset>(*texture);
	}

}
