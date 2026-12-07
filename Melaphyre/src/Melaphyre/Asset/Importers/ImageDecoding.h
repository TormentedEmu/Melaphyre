#pragma once

#include "Melaphyre/Asset/ImportSettings.h"
#include "Melaphyre/Asset/Texture/TextureCompression.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <atomic>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace Melaphyre {

	// How a decoded image becomes a Texture2D (the Texture importer's settings).
	struct TextureImportOptions
	{
		TextureUsage Usage = TextureUsage::Color;
		bool FlipGreen = false; // Normal only: DirectX-style (green down) to OpenGL-style
		bool GenerateMipmaps = true;
		TextureFilter Filter = TextureFilter::Trilinear;
		uint32_t Anisotropy = 8;
		TextureWrap WrapU = TextureWrap::Repeat;
		TextureWrap WrapV = TextureWrap::Repeat;
		uint32_t MaxSize = 8192; // larger images are downsampled (box filter, linear light for colour)
		bool ReadWrite = false;
		// Block compression with CPU mips (Docs/Design/AssetPipeline.md §4); never for ReadWrite textures.
		TextureCompressionQuality Compression = TextureCompressionQuality::None;
		// Every reader samples only .r (set by model importers for occlusion-only textures): compressed
		// as BC4. Files imported on their own never set it (their use is unknown).
		bool RedChannelOnly = false;

		static TextureImportOptions FromSettings(const ImportSettings& settings);
		static const ImportSettingsSchema& GetSchema();
	};

	// A decoded LDR image, always expanded to RGBA (8 or 16 bits per channel), top row first.
	struct DecodedImage
	{
		uint32_t Width = 0;
		uint32_t Height = 0;
		uint32_t SourceChannels = 0; // 1 grey, 2 grey + alpha, 3 RGB, 4 RGBA
		bool Is16Bit = false;
		std::vector<uint8_t> Pixels8;   // Width * Height * 4 when !Is16Bit
		std::vector<uint16_t> Pixels16; // Width * Height * 4 when Is16Bit
	};

	// A decoded Radiance HDR image: linear RGB floats, top row first.
	struct DecodedHdrImage
	{
		uint32_t Width = 0;
		uint32_t Height = 0;
		std::vector<float> Pixels; // Width * Height * 3
	};

	// stb_image wrappers with the engine's limits (Docs/Design/Assets.md §12). They never use
	// stb_image's process-global options (vertical flip, premultiplication, iPhone PNG conversion).
	class ImageDecoding
	{
	public:
		static constexpr uint32_t MaxDimension = 32768;

		// PNG, JPEG (baseline and progressive), TGA, BMP; 8 or 16 bits per channel. Other formats
		// stb_image could decode (GIF, PSD, PNM, PIC, and HDR here) are refused.
		static Result<DecodedImage> Decode(std::span<const uint8_t> bytes);
		// The pixel size of an image Decode() accepts, read from its header only (the same checks).
		static Result<std::pair<uint32_t, uint32_t>> ReadSize(std::span<const uint8_t> bytes);
		static Result<DecodedHdrImage> DecodeHdr(std::span<const uint8_t> bytes);

		// Converts to the texture format of the usage (8-bit: RGBA8_SRGB for colour, RGBA8_UNORM
		// otherwise; 16-bit: colour decoded to linear RGBA16_FLOAT, otherwise RGBA16_UNORM), applies
		// FlipGreen and MaxSize. With Compression (and not ReadWrite): 8-bit pixels, their mip chain made on
		// the CPU, then BC7 / BC5 / BC4 blocks (TextureCompression::ChooseFormat); fails only when
		// `cancelled` is set during the compression.
		static Result<Ref<Texture2D>> CreateTexture(const DecodedImage& image, const TextureImportOptions& options, const std::atomic<bool>* cancelled = nullptr);

		// Area-weighted box resampling of RGBA float pixels.
		static std::vector<float> ResampleBox(std::span<const float> pixels, uint32_t width, uint32_t height, uint32_t channels, uint32_t newWidth, uint32_t newHeight);
		// The size after halving (rounding down, at least 1) until both sides fit `maxSize`.
		static std::pair<uint32_t, uint32_t> FitSize(uint32_t width, uint32_t height, uint32_t maxSize);
	};

}
