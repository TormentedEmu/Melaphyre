#include "mppch.h"
#include "EnvironmentMapImporter.h"

#include "Melaphyre/Asset/Importers/ImageDecoding.h"
#include "Melaphyre/Core/FileSystem.h"

#include <glm/gtc/packing.hpp>

#include <charconv>

namespace Melaphyre {

	namespace {

		constexpr float HalfMax = 65504.0f;

	}

	const ImportSettingsSchema& EnvironmentMapImporter::GetSettingsSchema() const
	{
		static const ImportSettingsSchema s_Schema = {
			ImportSettingInfo::MakeChoice("CubeSize", "Auto", { "Auto", "64", "128", "256", "512", "1024", "2048" }, "Face size of the cube map the renderer builds"),
			ImportSettingInfo::MakeInt("MaxSourceWidth", 8192, 64, 16384, "Wider panoramas are downsampled"),
		};
		return s_Schema;
	}

	Result<Ref<Asset>> EnvironmentMapImporter::Import(ImportContext& context) const
	{
		MP_PROFILE_FUNCTION();

		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(context.SourcePath);
		if (bytes.IsError())
			return Error(bytes.GetError());
		Result<Ref<EnvironmentMap>> map = ImportFromMemory(bytes->GetSpan(), context.Settings);
		if (map.IsError())
			return Error(map.GetError());
		return std::static_pointer_cast<Asset>(*map);
	}

	Result<Ref<EnvironmentMap>> EnvironmentMapImporter::ImportFromMemory(std::span<const uint8_t> bytes, const ImportSettings& settings)
	{
		Result<DecodedHdrImage> image = ImageDecoding::DecodeHdr(bytes);
		if (image.IsError())
			return Error(image.GetError());

		uint32_t width = image->Width;
		uint32_t height = image->Height;
		std::vector<float> pixels = std::move(image->Pixels);
		for (float& value : pixels)
			value = std::isfinite(value) && value > 0.0f ? std::min(value, HalfMax) : 0.0f;

		const uint32_t maxWidth = static_cast<uint32_t>(std::clamp<int64_t>(settings.GetInt("MaxSourceWidth", 8192), 64, 16384));
		if (width > maxWidth)
		{
			uint32_t newWidth = width;
			uint32_t newHeight = height;
			while (newWidth > maxWidth)
			{
				newWidth = std::max(1u, newWidth / 2);
				newHeight = std::max(1u, newHeight / 2);
			}
			pixels = ImageDecoding::ResampleBox(pixels, width, height, 3, newWidth, newHeight);
			width = newWidth;
			height = newHeight;
		}

		std::vector<uint16_t> halves(static_cast<size_t>(width) * height * 4);
		const uint16_t one = glm::packHalf1x16(1.0f);
		for (size_t i = 0, count = static_cast<size_t>(width) * height; i < count; i++)
		{
			halves[i * 4 + 0] = glm::packHalf1x16(pixels[i * 3 + 0]);
			halves[i * 4 + 1] = glm::packHalf1x16(pixels[i * 3 + 1]);
			halves[i * 4 + 2] = glm::packHalf1x16(pixels[i * 3 + 2]);
			halves[i * 4 + 3] = one;
		}
		const uint32_t cubeSize = ResolveCubeSize(settings.GetString("CubeSize", "Auto"), width);
		return CreateRef<EnvironmentMap>(width, height, std::move(halves), cubeSize);
	}

	uint32_t EnvironmentMapImporter::ResolveCubeSize(std::string_view setting, uint32_t width)
	{
		uint32_t size = 0;
		const auto [end, error] = std::from_chars(setting.data(), setting.data() + setting.size(), size);
		if (error == std::errc() && end == setting.data() + setting.size() && size >= 64 && size <= 2048)
			return size;

		uint32_t automatic = 1;
		while (automatic * 2 <= width / 4)
			automatic *= 2;
		return std::clamp(automatic, 64u, 1024u);
	}

}
