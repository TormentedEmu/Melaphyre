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
			case TextureFormat::BC7_SRGB:
			case TextureFormat::BC7_UNORM:
			case TextureFormat::BC5_UNORM:
			case TextureFormat::BC4_UNORM: return 0;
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
			case TextureFormat::BC7_SRGB: return "BC7_SRGB";
			case TextureFormat::BC7_UNORM: return "BC7_UNORM";
			case TextureFormat::BC5_UNORM: return "BC5_UNORM";
			case TextureFormat::BC4_UNORM: return "BC4_UNORM";
		}
		return "None";
	}

	bool IsBlockCompressedFormat(TextureFormat format)
	{
		return format == TextureFormat::BC7_SRGB || format == TextureFormat::BC7_UNORM || format == TextureFormat::BC5_UNORM || format == TextureFormat::BC4_UNORM;
	}

	uint64_t GetTextureLevelSize(TextureFormat format, uint32_t width, uint32_t height)
	{
		if (IsBlockCompressedFormat(format))
		{
			const uint64_t blocks = static_cast<uint64_t>((width + 3) / 4) * ((height + 3) / 4);
			return blocks * (format == TextureFormat::BC4_UNORM ? 8 : 16);
		}
		return static_cast<uint64_t>(width) * height * GetTextureFormatPixelSize(format);
	}

	uint64_t GetTextureDataSize(const TextureSpecification& specification)
	{
		if (specification.Width == 0 || specification.Height == 0 || specification.MipLevels == 0)
			return 0;
		uint64_t size = 0;
		uint32_t width = specification.Width;
		uint32_t height = specification.Height;
		for (uint32_t level = 0; level < specification.MipLevels; level++)
		{
			size += GetTextureLevelSize(specification.Format, width, height);
			width = std::max(width / 2, 1u);
			height = std::max(height / 2, 1u);
		}
		return size;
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
		MP_CORE_ASSERT(m_Pixels.Size() == GetTextureDataSize(specification), "Texture2D: {} bytes of pixels for a {}x{} {} texture with {} levels", m_Pixels.Size(), specification.Width, specification.Height,
			TextureFormatToString(specification.Format), specification.MipLevels);
	}

	std::span<const uint8_t> Texture2D::GetMipData(uint32_t level) const
	{
		if (!m_Pixels || level >= m_Specification.MipLevels)
			return {};
		uint64_t offset = 0;
		for (uint32_t i = 0; i < level; i++)
			offset += GetTextureLevelSize(m_Specification.Format, GetMipWidth(i), GetMipHeight(i));
		const uint64_t size = GetTextureLevelSize(m_Specification.Format, GetMipWidth(level), GetMipHeight(level));
		return m_Pixels.GetSpan().subspan(static_cast<size_t>(offset), static_cast<size_t>(size));
	}

	uint32_t Texture2D::GetMipWidth(uint32_t level) const
	{
		return std::max(level < 32 ? m_Specification.Width >> level : 0u, 1u);
	}

	uint32_t Texture2D::GetMipHeight(uint32_t level) const
	{
		return std::max(level < 32 ? m_Specification.Height >> level : 0u, 1u);
	}

	void Texture2D::SetSourceInfo(uint32_t channels, bool hasAlpha)
	{
		m_SourceChannels = channels;
		m_HasAlpha = hasAlpha;
	}

}
