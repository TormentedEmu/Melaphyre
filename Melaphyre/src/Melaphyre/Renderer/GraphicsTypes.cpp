#include "mppch.h"
#include "GraphicsTypes.h"

#include <glm/gtc/packing.hpp>

namespace Melaphyre {

	namespace {

		uint8_t FloatToUnorm8(float value)
		{
			// NaN maps to 0; std::clamp would keep it.
			const float clamped = value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f;
			return static_cast<uint8_t>(clamped * 255.0f + 0.5f);
		}

		bool IsConvertibleToRGBA8(nvrhi::Format format)
		{
			switch (format)
			{
				case nvrhi::Format::RGBA8_UNORM:
				case nvrhi::Format::SRGBA8_UNORM:
				case nvrhi::Format::BGRA8_UNORM:
				case nvrhi::Format::SBGRA8_UNORM:
				case nvrhi::Format::RGBA16_FLOAT:
				case nvrhi::Format::RGBA32_FLOAT: return true;
				default: return false;
			}
		}

		// Writes the pixel at `source` (in `format`) as RGBA8 into `destination`. False for an
		// unsupported format.
		bool ConvertPixel(nvrhi::Format format, const uint8_t* source, uint8_t* destination)
		{
			switch (format)
			{
				case nvrhi::Format::RGBA8_UNORM:
				case nvrhi::Format::SRGBA8_UNORM:
					std::memcpy(destination, source, 4);
					return true;
				case nvrhi::Format::BGRA8_UNORM:
				case nvrhi::Format::SBGRA8_UNORM:
					destination[0] = source[2];
					destination[1] = source[1];
					destination[2] = source[0];
					destination[3] = source[3];
					return true;
				case nvrhi::Format::RGBA16_FLOAT:
					for (size_t channel = 0; channel < 4; channel++)
					{
						uint16_t half = 0;
						std::memcpy(&half, source + channel * sizeof(uint16_t), sizeof(uint16_t));
						destination[channel] = FloatToUnorm8(glm::unpackHalf1x16(half));
					}
					return true;
				case nvrhi::Format::RGBA32_FLOAT:
					for (size_t channel = 0; channel < 4; channel++)
					{
						float value = 0.0f;
						std::memcpy(&value, source + channel * sizeof(float), sizeof(float));
						destination[channel] = FloatToUnorm8(value);
					}
					return true;
				default:
					return false;
			}
		}

	}

	std::string_view GraphicsDeviceErrorToString(GraphicsDeviceError error)
	{
		switch (error)
		{
			case GraphicsDeviceError::None: return "None";
			case GraphicsDeviceError::LoaderNotFound: return "LoaderNotFound";
			case GraphicsDeviceError::NoVulkanDriver: return "NoVulkanDriver";
			case GraphicsDeviceError::InstanceCreationFailed: return "InstanceCreationFailed";
			case GraphicsDeviceError::ValidationLayerMissing: return "ValidationLayerMissing";
			case GraphicsDeviceError::SurfaceCreationFailed: return "SurfaceCreationFailed";
			case GraphicsDeviceError::NoSuitableDevice: return "NoSuitableDevice";
			case GraphicsDeviceError::DeviceCreationFailed: return "DeviceCreationFailed";
			case GraphicsDeviceError::SwapchainCreationFailed: return "SwapchainCreationFailed";
			case GraphicsDeviceError::DeviceAlreadyExists: return "DeviceAlreadyExists";
		}
		return "Unknown";
	}

	std::string_view GraphicsDeviceTypeToString(GraphicsDeviceType type)
	{
		switch (type)
		{
			case GraphicsDeviceType::Other: return "other";
			case GraphicsDeviceType::IntegratedGpu: return "integrated GPU";
			case GraphicsDeviceType::DiscreteGpu: return "discrete GPU";
			case GraphicsDeviceType::VirtualGpu: return "virtual GPU";
			case GraphicsDeviceType::Cpu: return "CPU";
		}
		return "unknown";
	}

	Result<std::vector<uint8_t>> TextureReadback::ToRGBA8() const
	{
		const nvrhi::FormatInfo& info = nvrhi::getFormatInfo(Format);
		if (!IsConvertibleToRGBA8(Format))
			return Error("cannot convert a {} readback to RGBA8", info.name);
		const size_t bytesPerPixel = info.bytesPerBlock;
		if (RowPitch < static_cast<size_t>(Width) * bytesPerPixel || Pixels.size() < RowPitch * Height)
			return Error("the {}x{} readback holds {} bytes with a row pitch of {}, too few for its size", Width, Height, Pixels.size(), RowPitch);

		std::vector<uint8_t> rgba(static_cast<size_t>(Width) * Height * 4);
		for (uint32_t y = 0; y < Height; y++)
		{
			const uint8_t* sourceRow = Pixels.data() + y * RowPitch;
			uint8_t* destinationRow = rgba.data() + static_cast<size_t>(y) * Width * 4;
			for (uint32_t x = 0; x < Width; x++)
				ConvertPixel(Format, sourceRow + x * bytesPerPixel, destinationRow + static_cast<size_t>(x) * 4);
		}
		return rgba;
	}

	std::array<uint8_t, 4> TextureReadback::GetPixelRGBA8(uint32_t x, uint32_t y) const
	{
		MP_CORE_ASSERT(x < Width && y < Height, "Pixel ({}, {}) is outside the {}x{} readback", x, y, Width, Height);
		const size_t bytesPerPixel = nvrhi::getFormatInfo(Format).bytesPerBlock;
		std::array<uint8_t, 4> pixel = {};
		const bool converted = ConvertPixel(Format, Pixels.data() + y * RowPitch + x * bytesPerPixel, pixel.data());
		MP_CORE_ASSERT(converted, "GetPixelRGBA8() does not support {} readbacks", nvrhi::getFormatInfo(Format).name);
		return pixel;
	}

	std::array<float, 4> TextureReadback::GetPixelRGBA32F(uint32_t x, uint32_t y) const
	{
		MP_CORE_ASSERT(Format == nvrhi::Format::RGBA32_FLOAT, "GetPixelRGBA32F() needs an RGBA32_FLOAT readback");
		MP_CORE_ASSERT(x < Width && y < Height, "Pixel ({}, {}) is outside the {}x{} readback", x, y, Width, Height);
		std::array<float, 4> pixel = {};
		std::memcpy(pixel.data(), Pixels.data() + y * RowPitch + static_cast<size_t>(x) * sizeof(pixel), sizeof(pixel));
		return pixel;
	}

}
