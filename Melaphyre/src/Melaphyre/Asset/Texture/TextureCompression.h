#pragma once

#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/Buffer.h"
#include "Melaphyre/Core/Result.h"

#include <atomic>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// How hard the encoders search (Docs/Design/AssetPipeline.md §4.2); None stores pixels uncompressed.
	enum class TextureCompressionQuality : uint8_t
	{
		None = 0,
		Fast,
		Normal,
		High
	};

	std::string_view TextureCompressionQualityToString(TextureCompressionQuality quality);
	// "None", "Fast", "Normal" or "High"; None for anything else.
	TextureCompressionQuality TextureCompressionQualityFromString(std::string_view name);

	// A CPU mip chain of RGBA8 pixels: level 0 first, each level tightly packed, top row first.
	struct TextureMipChain
	{
		uint32_t Width = 0;
		uint32_t Height = 0;
		std::vector<std::vector<uint8_t>> Levels;
	};

	// Block compression of textures at import (bc7enc_rdo: bc7enc for BC7, rgbcx for BC4/BC5) and the
	// CPU decoders the renderer falls back to when a GPU has no BC support. Thread-safe: the encoders'
	// tables are built once, before the first use.
	class TextureCompression
	{
	public:
		// The block format for a texture of `usage`: BC7 sRGB for colour, BC5 for normal maps (X, Y), BC4
		// for data every reader samples through .r only (`redChannelOnly`: occlusion-only textures, which
		// GPUs then sample as (R, 0, 0, 1)), BC7 otherwise.
		static TextureFormat ChooseFormat(TextureUsage usage, bool redChannelOnly);

		// Builds the mip chain of RGBA8 pixels: a 2x2 box filter (the last row or column repeated for odd
		// sizes) in linear light for sRGB colour (alpha straight), on the values for linear data, and on
		// renormalized vectors for normal maps; down to 1x1 when `mipmaps`, else level 0 only.
		static TextureMipChain BuildMipChain(std::span<const uint8_t> rgba8, uint32_t width, uint32_t height, TextureUsage usage, bool mipmaps);

		// Encodes every level into `format`'s 4x4 blocks (edge pixels repeat into partial blocks); the
		// levels follow each other in the result. Returns an error when `cancelled` is set midway.
		static Result<ScopedBuffer> Compress(const TextureMipChain& chain, TextureFormat format, TextureCompressionQuality quality, const std::atomic<bool>* cancelled = nullptr);

		// Decodes one level of blocks to RGBA8 as a GPU samples them (BC4: (R, 0, 0, 255)), except BC5,
		// whose B is rebuilt as Z (sqrt(1 - X² - Y²)) so the fallback is an ordinary normal map.
		static std::vector<uint8_t> Decompress(std::span<const uint8_t> blocks, TextureFormat format, uint32_t width, uint32_t height);
	};

}
