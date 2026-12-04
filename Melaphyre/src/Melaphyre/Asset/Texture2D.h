#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Core/Buffer.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace Melaphyre {

	enum class TextureFormat : uint8_t
	{
		None = 0,
		RGBA8_SRGB,   // 8-bit colour textures (sRGB-encoded, the GPU decodes on sampling)
		RGBA8_UNORM,  // 8-bit normal maps and linear data
		RGBA16_UNORM, // 16-bit normal maps and linear data
		RGBA16_FLOAT, // 16-bit colour textures (already decoded to linear) and HDR data
		R8_UNORM      // single-channel data (font atlases)
	};

	// Bytes per pixel of a format (0 for None).
	uint32_t GetTextureFormatPixelSize(TextureFormat format);
	std::string_view TextureFormatToString(TextureFormat format);

	enum class TextureUsage : uint8_t
	{
		Color = 0, // sRGB colour (base colour, emissive)
		Normal,    // tangent-space normal map
		Linear     // any other data (metallic-roughness, occlusion, masks)
	};

	enum class TextureFilter : uint8_t
	{
		Point = 0,
		Bilinear,
		Trilinear
	};

	enum class TextureWrap : uint8_t
	{
		Repeat = 0,
		Clamp,
		Mirror
	};

	struct TextureSpecification
	{
		uint32_t Width = 1;
		uint32_t Height = 1;
		TextureFormat Format = TextureFormat::RGBA8_SRGB;
		// The renderer generates the full mip chain on the GPU at upload; false means one level.
		bool GenerateMipmaps = true;
		TextureFilter Filter = TextureFilter::Trilinear;
		uint32_t Anisotropy = 8; // 1..16
		TextureWrap WrapU = TextureWrap::Repeat;
		TextureWrap WrapV = TextureWrap::Repeat;
		// Keep the CPU pixels after the GPU upload (scripts and tools read them).
		bool ReadWrite = false;

		// floor(log2(max(Width, Height))) + 1 with GenerateMipmaps, else 1.
		uint32_t GetMipLevelCount() const;
	};

	// A 2D texture: the top-level mip as tightly packed rows, top row first (stb_image's first pixel
	// is the top-left corner, matching glTF UVs and the GPU texture origin; nothing is ever flipped).
	class Texture2D : public Asset
	{
	public:
		MP_ASSET_TYPE(Texture2D)

		// `pixels` must hold exactly Width * Height * GetTextureFormatPixelSize(Format) bytes.
		Texture2D(const TextureSpecification& specification, ScopedBuffer pixels);

		const TextureSpecification& GetSpecification() const { return m_Specification; }
		uint32_t GetWidth() const { return m_Specification.Width; }
		uint32_t GetHeight() const { return m_Specification.Height; }
		TextureFormat GetFormat() const { return m_Specification.Format; }

		// Empty after ReleaseCpuData().
		std::span<const uint8_t> GetPixels() const { return m_Pixels.GetSpan(); }
		bool HasCpuData() const { return static_cast<bool>(m_Pixels); }
		// Frees the pixels; the renderer calls it after uploading a texture without ReadWrite. This is
		// the one mutation allowed on a shared texture (main thread only).
		void ReleaseCpuData() { m_Pixels.Release(); }

		// Metadata of the source image.
		uint32_t GetSourceChannels() const { return m_SourceChannels; }
		bool HasAlpha() const { return m_HasAlpha; }
		void SetSourceInfo(uint32_t channels, bool hasAlpha);
	private:
		TextureSpecification m_Specification;
		ScopedBuffer m_Pixels;
		uint32_t m_SourceChannels = 4;
		bool m_HasAlpha = false;
	};

}
