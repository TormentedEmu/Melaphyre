#include "mppch.h"
#include "TextureCompression.h"

#include "Melaphyre/Asset/ColorSpace.h"

#include <bc7decomp.h>
#include <bc7enc.h>
#include <rgbcx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace Melaphyre {

	namespace {

		// The encoders fill lookup tables once; afterwards they only read them.
		void InitializeEncoders()
		{
			static std::once_flag s_Initialized;
			std::call_once(s_Initialized, [] {
				bc7enc_compress_block_init();
				rgbcx::init();
			});
		}

		// The linear value of every 8-bit sRGB code, and the inverse by rounding.
		const std::array<float, 256>& GetSrgbToLinearTable()
		{
			static const std::array<float, 256> s_Table = [] {
				std::array<float, 256> table = {};
				for (uint32_t i = 0; i < 256; i++)
					table[i] = ColorSpace::SrgbToLinear(i / 255.0f);
				return table;
			}();
			return s_Table;
		}

		uint8_t ToByte(float value)
		{
			return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
		}

		// One level down: 2x2 boxes, the last row or column repeated for odd sizes.
		std::vector<uint8_t> Downsample(const std::vector<uint8_t>& source, uint32_t width, uint32_t height, TextureUsage usage, uint32_t& outWidth, uint32_t& outHeight)
		{
			outWidth = std::max(width / 2, 1u);
			outHeight = std::max(height / 2, 1u);
			const std::array<float, 256>& srgb = GetSrgbToLinearTable();
			std::vector<uint8_t> result(static_cast<size_t>(outWidth) * outHeight * 4);
			for (uint32_t y = 0; y < outHeight; y++)
			{
				const uint32_t y0 = std::min(y * 2, height - 1);
				const uint32_t y1 = std::min(y * 2 + 1, height - 1);
				for (uint32_t x = 0; x < outWidth; x++)
				{
					const uint32_t x0 = std::min(x * 2, width - 1);
					const uint32_t x1 = std::min(x * 2 + 1, width - 1);
					const std::array<size_t, 4> taps = { (static_cast<size_t>(y0) * width + x0) * 4, (static_cast<size_t>(y0) * width + x1) * 4, (static_cast<size_t>(y1) * width + x0) * 4,
						(static_cast<size_t>(y1) * width + x1) * 4 };
					uint8_t* out = result.data() + (static_cast<size_t>(y) * outWidth + x) * 4;
					std::array<float, 4> sum = {};
					for (size_t tap : taps)
					{
						for (uint32_t c = 0; c < 4; c++)
						{
							const uint8_t value = source[tap + c];
							if (usage == TextureUsage::Color && c < 3)
								sum[c] += srgb[value];
							else if (usage == TextureUsage::Normal && c < 3)
								sum[c] += value / 127.5f - 1.0f;
							else
								sum[c] += value / 255.0f;
						}
					}
					for (float& value : sum)
						value *= 0.25f;
					if (usage == TextureUsage::Color)
					{
						for (uint32_t c = 0; c < 3; c++)
							out[c] = ToByte(ColorSpace::LinearToSrgb(sum[c]));
					}
					else if (usage == TextureUsage::Normal)
					{
						// Averaged unit vectors are shorter: renormalize (a zero average keeps up).
						const float length = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
						const std::array<float, 3> normal = length > 1e-6f ? std::array<float, 3>{ sum[0] / length, sum[1] / length, sum[2] / length } : std::array<float, 3>{ 0.0f, 0.0f, 1.0f };
						for (uint32_t c = 0; c < 3; c++)
							out[c] = ToByte(normal[c] * 0.5f + 0.5f);
					}
					else
					{
						for (uint32_t c = 0; c < 3; c++)
							out[c] = ToByte(sum[c]);
					}
					out[3] = ToByte(sum[3]);
				}
			}
			return result;
		}

		uint32_t GetBlockBytes(TextureFormat format)
		{
			return format == TextureFormat::BC4_UNORM ? 8 : 16;
		}

		// The 4x4 RGBA8 block at (blockX, blockY), edge pixels repeated past the level's border.
		void GatherBlock(const std::vector<uint8_t>& level, uint32_t width, uint32_t height, uint32_t blockX, uint32_t blockY, std::array<uint8_t, 64>& block)
		{
			for (uint32_t y = 0; y < 4; y++)
			{
				const uint32_t sourceY = std::min(blockY * 4 + y, height - 1);
				for (uint32_t x = 0; x < 4; x++)
				{
					const uint32_t sourceX = std::min(blockX * 4 + x, width - 1);
					std::memcpy(block.data() + (y * 4 + x) * 4, level.data() + (static_cast<size_t>(sourceY) * width + sourceX) * 4, 4);
				}
			}
		}

		void SetupBc7(TextureFormat format, TextureCompressionQuality quality, bc7enc_compress_block_params& params)
		{
			bc7enc_compress_block_params_init(&params);
			// Perceptual weights suit colour; data and linear textures weigh channels equally.
			if (format == TextureFormat::BC7_SRGB)
				bc7enc_compress_block_params_init_perceptual_weights(&params);
			else
				bc7enc_compress_block_params_init_linear_weights(&params);
			switch (quality)
			{
				case TextureCompressionQuality::Fast:
					params.m_uber_level = 0;
					params.m_max_partitions = 16;
					break;
				case TextureCompressionQuality::High:
					params.m_uber_level = 4;
					params.m_max_partitions = BC7ENC_MAX_PARTITIONS;
					break;
				default:
					params.m_uber_level = 2;
					params.m_max_partitions = BC7ENC_MAX_PARTITIONS;
					break;
			}
		}

		uint32_t GetBc4SearchRadius(TextureCompressionQuality quality)
		{
			switch (quality)
			{
				case TextureCompressionQuality::Fast: return 1;
				case TextureCompressionQuality::High: return 5;
				default: return 3;
			}
		}

	}

	std::string_view TextureCompressionQualityToString(TextureCompressionQuality quality)
	{
		switch (quality)
		{
			case TextureCompressionQuality::None: return "None";
			case TextureCompressionQuality::Fast: return "Fast";
			case TextureCompressionQuality::Normal: return "Normal";
			case TextureCompressionQuality::High: return "High";
		}
		return "None";
	}

	TextureCompressionQuality TextureCompressionQualityFromString(std::string_view name)
	{
		if (name == "Fast")
			return TextureCompressionQuality::Fast;
		if (name == "Normal")
			return TextureCompressionQuality::Normal;
		if (name == "High")
			return TextureCompressionQuality::High;
		return TextureCompressionQuality::None;
	}

	TextureFormat TextureCompression::ChooseFormat(TextureUsage usage, bool redChannelOnly)
	{
		switch (usage)
		{
			case TextureUsage::Color: return TextureFormat::BC7_SRGB;
			case TextureUsage::Normal: return TextureFormat::BC5_UNORM;
			case TextureUsage::Linear: return redChannelOnly ? TextureFormat::BC4_UNORM : TextureFormat::BC7_UNORM;
		}
		return TextureFormat::BC7_UNORM;
	}

	TextureMipChain TextureCompression::BuildMipChain(std::span<const uint8_t> rgba8, uint32_t width, uint32_t height, TextureUsage usage, bool mipmaps)
	{
		MP_PROFILE_FUNCTION();

		TextureMipChain chain;
		chain.Width = width;
		chain.Height = height;
		chain.Levels.emplace_back(rgba8.begin(), rgba8.end());
		uint32_t levelWidth = width;
		uint32_t levelHeight = height;
		while (mipmaps && (levelWidth > 1 || levelHeight > 1))
		{
			uint32_t nextWidth = 0;
			uint32_t nextHeight = 0;
			std::vector<uint8_t> next = Downsample(chain.Levels.back(), levelWidth, levelHeight, usage, nextWidth, nextHeight);
			chain.Levels.push_back(std::move(next));
			levelWidth = nextWidth;
			levelHeight = nextHeight;
		}
		return chain;
	}

	Result<ScopedBuffer> TextureCompression::Compress(const TextureMipChain& chain, TextureFormat format, TextureCompressionQuality quality, const std::atomic<bool>* cancelled)
	{
		MP_PROFILE_FUNCTION();

		if (!IsBlockCompressedFormat(format))
			return Error("{} is not a block-compressed format", TextureFormatToString(format));
		InitializeEncoders();

		TextureSpecification specification;
		specification.Width = chain.Width;
		specification.Height = chain.Height;
		specification.Format = format;
		specification.MipLevels = static_cast<uint32_t>(chain.Levels.size());
		ScopedBuffer blocks(GetTextureDataSize(specification));
		bc7enc_compress_block_params bc7;
		SetupBc7(format, quality, bc7);
		const uint32_t blockBytes = GetBlockBytes(format);

		uint8_t* out = blocks.Data();
		uint32_t width = chain.Width;
		uint32_t height = chain.Height;
		std::array<uint8_t, 64> block = {};
		for (const std::vector<uint8_t>& level : chain.Levels)
		{
			const uint32_t blocksX = (width + 3) / 4;
			const uint32_t blocksY = (height + 3) / 4;
			for (uint32_t by = 0; by < blocksY; by++)
			{
				if (cancelled && cancelled->load(std::memory_order_relaxed))
					return Error("the compression was cancelled");
				for (uint32_t bx = 0; bx < blocksX; bx++)
				{
					GatherBlock(level, width, height, bx, by, block);
					switch (format)
					{
						case TextureFormat::BC4_UNORM: rgbcx::encode_bc4_hq(out, block.data(), 4, GetBc4SearchRadius(quality)); break;
						case TextureFormat::BC5_UNORM: rgbcx::encode_bc5_hq(out, block.data(), 0, 1, 4, GetBc4SearchRadius(quality)); break;
						default: bc7enc_compress_block(out, block.data(), &bc7); break;
					}
					out += blockBytes;
				}
			}
			width = std::max(width / 2, 1u);
			height = std::max(height / 2, 1u);
		}
		MP_CORE_ASSERT(out == blocks.Data() + blocks.Size(), "TextureCompression: wrote {} of {} bytes", out - blocks.Data(), blocks.Size());
		return blocks;
	}

	std::vector<uint8_t> TextureCompression::Decompress(std::span<const uint8_t> blocks, TextureFormat format, uint32_t width, uint32_t height)
	{
		MP_PROFILE_FUNCTION();

		std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
		const uint32_t blockBytes = GetBlockBytes(format);
		const uint32_t blocksX = (width + 3) / 4;
		const uint32_t blocksY = (height + 3) / 4;
		if (blocks.size() < static_cast<size_t>(blocksX) * blocksY * blockBytes)
			return pixels;
		std::array<uint8_t, 64> block = {};
		for (uint32_t by = 0; by < blocksY; by++)
		{
			for (uint32_t bx = 0; bx < blocksX; bx++)
			{
				const uint8_t* source = blocks.data() + (static_cast<size_t>(by) * blocksX + bx) * blockBytes;
				block.fill(0);
				switch (format)
				{
					case TextureFormat::BC4_UNORM:
						// As GPUs sample a one-channel format: (R, 0, 0, 1).
						rgbcx::unpack_bc4(source, block.data(), 4);
						for (uint32_t i = 0; i < 16; i++)
						{
							block[i * 4 + 1] = 0;
							block[i * 4 + 2] = 0;
							block[i * 4 + 3] = 255;
						}
						break;
					case TextureFormat::BC5_UNORM:
						rgbcx::unpack_bc5(source, block.data(), 0, 1, 4);
						for (uint32_t i = 0; i < 16; i++)
						{
							// Z rebuilt like the shader does, so the fallback is an ordinary normal map.
							const float nx = block[i * 4] / 127.5f - 1.0f;
							const float ny = block[i * 4 + 1] / 127.5f - 1.0f;
							block[i * 4 + 2] = ToByte(std::sqrt(std::max(0.0f, 1.0f - nx * nx - ny * ny)) * 0.5f + 0.5f);
							block[i * 4 + 3] = 255;
						}
						break;
					default:
						bc7decomp::unpack_bc7(source, reinterpret_cast<bc7decomp::color_rgba*>(block.data()));
						break;
				}
				for (uint32_t y = 0; y < 4 && by * 4 + y < height; y++)
				{
					for (uint32_t x = 0; x < 4 && bx * 4 + x < width; x++)
						std::memcpy(pixels.data() + ((static_cast<size_t>(by) * 4 + y) * width + bx * 4 + x) * 4, block.data() + (y * 4 + x) * 4, 4);
				}
			}
		}
		return pixels;
	}

}
