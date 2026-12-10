#include "mppch.h"
#include "ImageDecoding.h"

#include "Melaphyre/Asset/ColorSpace.h"
#include "Melaphyre/Asset/Importers/ImportDefaults.h"

#include <glm/gtc/packing.hpp>
#include <stb_image.h>

namespace Melaphyre {

	namespace {

		// Larger sources are refused before decoding: 2^27 pixels (16384 x 8192) are 512 MiB as 8-bit
		// RGBA, and a resize needs four floats per pixel on top.
		constexpr uint64_t MaxPixelCount = 1ull << 27;

		struct StbImageDeleter
		{
			void operator()(void* pixels) const { stbi_image_free(pixels); }
		};

		std::string_view FailureReason()
		{
			const char* reason = stbi_failure_reason();
			return reason ? std::string_view(reason) : std::string_view("unknown error");
		}

		std::string_view ImageTypeName(int type)
		{
			switch (type)
			{
				case STBI_type_gif: return "GIF";
				case STBI_type_psd: return "PSD";
				case STBI_type_pnm: return "PNM";
				case STBI_type_hdr: return "HDR";
				default: return "this";
			}
		}

		Result<stbi_info_res> ReadInfo(std::span<const uint8_t> bytes)
		{
			if (bytes.empty())
				return Error("the file is empty");
			if (bytes.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
				return Error("the file is larger than 2 GiB");

			const stbi_info_res info = stbi_info2_from_memory(bytes.data(), static_cast<int>(bytes.size()));
			if (info.type == STBI_type_unsupported)
				return Error("not a supported image (stb_image: {})", FailureReason());
			if (info.x <= 0 || info.y <= 0)
				return Error("the image has no pixels");
			if (static_cast<uint32_t>(info.x) > ImageDecoding::MaxDimension || static_cast<uint32_t>(info.y) > ImageDecoding::MaxDimension ||
				static_cast<uint64_t>(info.x) * static_cast<uint64_t>(info.y) > MaxPixelCount)
				return Error("the image is {}x{}; the largest supported size is {} pixels per side and {} pixels in total", info.x, info.y, ImageDecoding::MaxDimension, MaxPixelCount);
			return info;
		}

		// The header of an image the texture importer accepts (PNG, JPEG, TGA, BMP).
		Result<stbi_info_res> ReadTextureInfo(std::span<const uint8_t> bytes)
		{
			Result<stbi_info_res> info = ReadInfo(bytes);
			if (info.IsError())
				return info;
			switch (info->type)
			{
				case STBI_type_png:
				case STBI_type_jpeg:
				case STBI_type_tga:
				case STBI_type_bmp: break;
				case STBI_type_hdr: return Error("HDR images are imported as environment maps (.hdr), not as textures");
				default: return Error("{} images are not supported (use PNG, JPEG, TGA or BMP)", ImageTypeName(info->type));
			}
			if (info->is_iphone_png)
				return Error("Apple-optimized (CgBI) PNG files are not supported; re-export the image");
			return info;
		}

		bool IsColorChannel(size_t index)
		{
			return index % 4 != 3;
		}

		struct SourceLines
		{
			std::span<const float> Data;
			size_t Count = 0;      // samples per line
			size_t Stride = 0;     // values between consecutive samples
			size_t LineStride = 0; // values between consecutive lines
		};

		struct TargetLines
		{
			std::span<float> Data;
			size_t Stride = 0;
			size_t LineStride = 0;
		};

		// Box-resamples every line to `newCount` samples: each output sample averages the source
		// interval it covers, weighting partially covered samples by their overlap.
		void ResampleLines(const SourceLines& source, size_t newCount, size_t lines, size_t channels, const TargetLines& target)
		{
			const double scale = static_cast<double>(source.Count) / static_cast<double>(newCount);
			for (size_t line = 0; line < lines; line++)
			{
				for (size_t o = 0; o < newCount; o++)
				{
					const double begin = static_cast<double>(o) * scale;
					const double end = begin + scale;
					for (size_t c = 0; c < channels; c++)
					{
						double sum = 0.0;
						for (size_t s = static_cast<size_t>(begin); s < source.Count && static_cast<double>(s) < end; s++)
						{
							const double overlap = std::min(end, static_cast<double>(s + 1)) - std::max(begin, static_cast<double>(s));
							sum += overlap * source.Data[line * source.LineStride + s * source.Stride + c];
						}
						target.Data[line * target.LineStride + o * target.Stride + c] = static_cast<float>(sum / scale);
					}
				}
			}
		}

	}

	TextureImportOptions TextureImportOptions::FromSettings(const ImportSettings& settings)
	{
		TextureImportOptions options;
		const std::string usage = settings.GetString("Usage", "Color");
		options.Usage = usage == "Normal" ? TextureUsage::Normal : usage == "Linear" ? TextureUsage::Linear
																					 : TextureUsage::Color;
		options.FlipGreen = settings.GetBool("FlipGreen", false);
		options.GenerateMipmaps = settings.GetBool("GenerateMipmaps", true);
		const std::string filter = settings.GetString("Filter", "Trilinear");
		options.Filter = filter == "Point" ? TextureFilter::Point : filter == "Bilinear" ? TextureFilter::Bilinear
																						 : TextureFilter::Trilinear;
		options.Anisotropy = static_cast<uint32_t>(std::clamp<int64_t>(settings.GetInt("Anisotropy", 8), 1, 16));
		const auto wrap = [](const std::string& name) { return name == "Clamp" ? TextureWrap::Clamp : name == "Mirror" ? TextureWrap::Mirror
																													   : TextureWrap::Repeat; };
		options.WrapU = wrap(settings.GetString("WrapU", "Repeat"));
		options.WrapV = wrap(settings.GetString("WrapV", "Repeat"));
		options.MaxSize = static_cast<uint32_t>(std::clamp<int64_t>(settings.GetInt("MaxSize", 8192), 32, 16384));
		options.ReadWrite = settings.GetBool("ReadWrite", false);
		options.Compression = TextureCompressionQualityFromString(settings.GetString("Compression", "None"));
		return options;
	}

	const ImportSettingsSchema& TextureImportOptions::GetSchema()
	{
		static const ImportSettingsSchema s_Schema = [] {
			ImportSettingsSchema schema;
			schema.push_back(ImportSettingInfo::MakeChoice("Usage", "Color", { "Color", "Normal", "Linear" }, "Color: sRGB colour. Normal: tangent-space normal map. Linear: other data"));
			schema.push_back(ImportSettingInfo::MakeBool("FlipGreen", false, "Normal maps: convert DirectX-style (green down) to OpenGL-style"));
			schema.push_back(ImportSettingInfo::MakeBool("GenerateMipmaps", true, "Generate the full mip chain on upload"));
			schema.push_back(ImportSettingInfo::MakeChoice("Filter", "Trilinear", { "Point", "Bilinear", "Trilinear" }, "Sampling filter"));
			schema.push_back(ImportSettingInfo::MakeInt("Anisotropy", 8, 1, 16, "Anisotropic filtering level"));
			schema.push_back(ImportSettingInfo::MakeChoice("WrapU", "Repeat", { "Repeat", "Clamp", "Mirror" }, "Horizontal addressing"));
			schema.push_back(ImportSettingInfo::MakeChoice("WrapV", "Repeat", { "Repeat", "Clamp", "Mirror" }, "Vertical addressing"));
			ImportSettingInfo maxSize = ImportSettingInfo::MakeInt("MaxSize", 8192, 32, 16384, "Larger images are downsampled to fit");
			maxSize.PowerOfTwo = true;
			schema.push_back(std::move(maxSize));
			schema.push_back(ImportSettingInfo::MakeBool("ReadWrite", false, "Keep the pixels in memory after the GPU upload"));
			schema.push_back(ImportSettingInfo::MakeChoice("Compression", std::string(ImportDefaults::ProjectChoice), { std::string(ImportDefaults::ProjectChoice), "None", "Fast", "Normal", "High" },
				"Block compression at import: BC7 for colour and data, BC5 for normal maps, BC4 for one channel (smaller, faster to sample, slightly lossy). Project: the project's own choice (Project Settings, Assets), except with the Point filter. Fast/Normal/High trade import time for quality. ReadWrite textures stay uncompressed"));
			return schema;
		}();
		return s_Schema;
	}

	Result<std::pair<uint32_t, uint32_t>> ImageDecoding::ReadSize(std::span<const uint8_t> bytes)
	{
		Result<stbi_info_res> info = ReadTextureInfo(bytes);
		if (info.IsError())
			return Error(info.GetError());
		return std::pair<uint32_t, uint32_t>(static_cast<uint32_t>(info->x), static_cast<uint32_t>(info->y));
	}

	Result<DecodedImage> ImageDecoding::Decode(std::span<const uint8_t> bytes)
	{
		Result<stbi_info_res> info = ReadTextureInfo(bytes);
		if (info.IsError())
			return Error(info.GetError());

		DecodedImage image;
		int width = 0;
		int height = 0;
		int channels = 0;
		const int size = static_cast<int>(bytes.size());
		if (info->is_16_bit)
		{
			std::unique_ptr<stbi_us, StbImageDeleter> pixels(stbi_load_16_from_memory(bytes.data(), size, &width, &height, &channels, 4));
			if (!pixels)
				return Error("stb_image: {}", FailureReason());
			image.Is16Bit = true;
			image.Pixels16.assign(pixels.get(), pixels.get() + static_cast<size_t>(width) * height * 4);
		}
		else
		{
			std::unique_ptr<stbi_uc, StbImageDeleter> pixels(stbi_load_from_memory(bytes.data(), size, &width, &height, &channels, 4));
			if (!pixels)
				return Error("stb_image: {}", FailureReason());
			image.Pixels8.assign(pixels.get(), pixels.get() + static_cast<size_t>(width) * height * 4);
		}
		image.Width = static_cast<uint32_t>(width);
		image.Height = static_cast<uint32_t>(height);
		image.SourceChannels = static_cast<uint32_t>(channels);
		return image;
	}

	Result<DecodedHdrImage> ImageDecoding::DecodeHdr(std::span<const uint8_t> bytes)
	{
		Result<stbi_info_res> info = ReadInfo(bytes);
		if (info.IsError())
			return Error(info.GetError());
		if (info->type != STBI_type_hdr)
			return Error("not a Radiance HDR (.hdr) image");

		int width = 0;
		int height = 0;
		int channels = 0;
		// Three channels: four would fail stb_image's size check for large panoramas.
		std::unique_ptr<float, StbImageDeleter> pixels(stbi_loadf_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &channels, 3));
		if (!pixels)
			return Error("stb_image: {}", FailureReason());

		DecodedHdrImage image;
		image.Width = static_cast<uint32_t>(width);
		image.Height = static_cast<uint32_t>(height);
		image.Pixels.assign(pixels.get(), pixels.get() + static_cast<size_t>(width) * height * 3);
		return image;
	}

	Result<Ref<Texture2D>> ImageDecoding::CreateTexture(const DecodedImage& image, const TextureImportOptions& options, const std::atomic<bool>* cancelled)
	{
		MP_PROFILE_FUNCTION();

		const size_t valueCount = static_cast<size_t>(image.Width) * image.Height * 4;
		const bool color = options.Usage == TextureUsage::Color;
		const bool flipGreen = options.FlipGreen && options.Usage == TextureUsage::Normal;

		// Alpha matters only when the source has an alpha channel with a value below the maximum.
		bool hasAlpha = false;
		if (image.SourceChannels == 2 || image.SourceChannels == 4)
		{
			for (size_t i = 3; i < valueCount && !hasAlpha; i += 4)
				hasAlpha = image.Is16Bit ? image.Pixels16[i] < 65535 : image.Pixels8[i] < 255;
		}

		// Normalized values in [0, 1]; colour channels of colour textures in linear light. Only a
		// resize needs them all in memory at once (the box filter works in linear light).
		const auto [width, height] = FitSize(image.Width, image.Height, options.MaxSize);
		const bool resize = width != image.Width || height != image.Height;
		const bool linearize = color && (image.Is16Bit || resize);
		const auto sourceValue = [&](size_t i) {
			float value = image.Is16Bit ? image.Pixels16[i] / 65535.0f : image.Pixels8[i] / 255.0f;
			if (flipGreen && i % 4 == 1)
				value = 1.0f - value;
			return linearize && IsColorChannel(i) ? ColorSpace::SrgbToLinear(value) : value;
		};

		std::vector<float> values;
		if (resize)
		{
			values.resize(valueCount);
			for (size_t i = 0; i < valueCount; i++)
				values[i] = sourceValue(i);
			values = ResampleBox(values, image.Width, image.Height, 4, width, height);
		}
		const auto valueAt = [&](size_t i) { return resize ? values[i] : sourceValue(i); };

		TextureSpecification specification;
		specification.Width = width;
		specification.Height = height;
		specification.GenerateMipmaps = options.GenerateMipmaps;
		specification.Filter = options.Filter;
		specification.Anisotropy = options.Anisotropy;
		specification.WrapU = options.WrapU;
		specification.WrapV = options.WrapV;
		specification.ReadWrite = options.ReadWrite;

		const size_t outputCount = static_cast<size_t>(width) * height * 4;
		// The encoders take 8-bit pixels: 16-bit sources are reduced first.
		const bool compress = options.Compression != TextureCompressionQuality::None && !options.ReadWrite;
		ScopedBuffer pixels;
		if (!image.Is16Bit || compress)
		{
			specification.Format = color ? TextureFormat::RGBA8_SRGB : TextureFormat::RGBA8_UNORM;
			pixels.Allocate(outputCount);
			uint8_t* out = pixels.Data();
			if (!resize && !image.Is16Bit)
			{
				std::memcpy(out, image.Pixels8.data(), outputCount);
				if (flipGreen)
				{
					for (size_t i = 1; i < outputCount; i += 4)
						out[i] = static_cast<uint8_t>(255 - out[i]);
				}
			}
			else
			{
				for (size_t i = 0; i < outputCount; i++)
				{
					const float value = linearize && IsColorChannel(i) ? ColorSpace::LinearToSrgb(valueAt(i)) : valueAt(i);
					out[i] = static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
				}
			}
		}
		else if (color)
		{
			// No 16-bit sRGB GPU format exists: decode to linear half floats.
			specification.Format = TextureFormat::RGBA16_FLOAT;
			pixels.Allocate(outputCount * sizeof(uint16_t));
			uint16_t* out = pixels.As<uint16_t>();
			for (size_t i = 0; i < outputCount; i++)
				out[i] = glm::packHalf1x16(valueAt(i));
		}
		else
		{
			specification.Format = TextureFormat::RGBA16_UNORM;
			pixels.Allocate(outputCount * sizeof(uint16_t));
			uint16_t* out = pixels.As<uint16_t>();
			for (size_t i = 0; i < outputCount; i++)
				out[i] = static_cast<uint16_t>(std::lround(std::clamp(valueAt(i), 0.0f, 1.0f) * 65535.0f));
		}

		if (compress)
		{
			const TextureFormat format = TextureCompression::ChooseFormat(options.Usage, options.RedChannelOnly);
			const TextureMipChain chain = TextureCompression::BuildMipChain(pixels.GetSpan(), width, height, options.Usage, options.GenerateMipmaps);
			Result<ScopedBuffer> blocks = TextureCompression::Compress(chain, format, options.Compression, cancelled);
			if (blocks.IsError())
				return Error(blocks.GetError());
			specification.Format = format;
			specification.MipLevels = static_cast<uint32_t>(chain.Levels.size());
			pixels = std::move(*blocks);
		}

		Ref<Texture2D> texture = CreateRef<Texture2D>(specification, std::move(pixels));
		texture->SetSourceInfo(image.SourceChannels, hasAlpha);
		return texture;
	}

	std::vector<float> ImageDecoding::ResampleBox(std::span<const float> pixels, uint32_t width, uint32_t height, uint32_t channels, uint32_t newWidth, uint32_t newHeight)
	{
		// Separable: rows first, then columns.
		std::vector<float> horizontal(static_cast<size_t>(newWidth) * height * channels);
		ResampleLines({ pixels, width, channels, static_cast<size_t>(width) * channels }, newWidth, height, channels, { horizontal, channels, static_cast<size_t>(newWidth) * channels });
		std::vector<float> result(static_cast<size_t>(newWidth) * newHeight * channels);
		// Columns: a "line" is a column (one pixel apart), its samples are rows.
		ResampleLines({ horizontal, height, static_cast<size_t>(newWidth) * channels, channels }, newHeight, newWidth, channels, { result, static_cast<size_t>(newWidth) * channels, channels });
		return result;
	}

	std::pair<uint32_t, uint32_t> ImageDecoding::FitSize(uint32_t width, uint32_t height, uint32_t maxSize)
	{
		maxSize = std::max(maxSize, 1u);
		while (width > maxSize || height > maxSize)
		{
			width = std::max(1u, width / 2);
			height = std::max(1u, height / 2);
		}
		return { width, height };
	}

}
