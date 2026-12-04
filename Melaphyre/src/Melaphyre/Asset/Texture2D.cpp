#include "mppch.h"
#include "Texture2D.h"

namespace Melaphyre {

	uint32_t GetTextureFormatPixelSize(TextureFormat format)
	{
		switch (format)
		{
			case TextureFormat::None: return 0;
			case TextureFormat::RGBA8_SRGB:
			case TextureFormat::RGBA8_UNORM: return 4;
			case TextureFormat::RGBA16_UNORM:
			case TextureFormat::RGBA16_FLOAT: return 8;
			case TextureFormat::R8_UNORM: return 1;
		}
		return 0;
	}

	std::string_view TextureFormatToString(TextureFormat format)
	{
		switch (format)
		{
			case TextureFormat::None: return "None";
			case TextureFormat::RGBA8_SRGB: return "RGBA8_SRGB";
			case TextureFormat::RGBA8_UNORM: return "RGBA8_UNORM";
			case TextureFormat::RGBA16_UNORM: return "RGBA16_UNORM";
			case TextureFormat::RGBA16_FLOAT: return "RGBA16_FLOAT";
			case TextureFormat::R8_UNORM: return "R8_UNORM";
		}
		return "None";
	}

	uint32_t TextureSpecification::GetMipLevelCount() const
	{
		if (!GenerateMipmaps)
			return 1;
		uint32_t size = std::max(Width, Height);
		uint32_t levels = 1;
		while (size > 1)
		{
			size /= 2;
			levels++;
		}
		return levels;
	}

	Texture2D::Texture2D(const TextureSpecification& specification, ScopedBuffer pixels)
		: m_Specification(specification), m_Pixels(std::move(pixels))
	{
		MP_CORE_ASSERT(m_Pixels.Size() == static_cast<uint64_t>(specification.Width) * specification.Height * GetTextureFormatPixelSize(specification.Format),
			"Texture2D: {} bytes of pixels for a {}x{} {} texture", m_Pixels.Size(), specification.Width, specification.Height, TextureFormatToString(specification.Format));
	}

	void Texture2D::SetSourceInfo(uint32_t channels, bool hasAlpha)
	{
		m_SourceChannels = channels;
		m_HasAlpha = hasAlpha;
	}

}
