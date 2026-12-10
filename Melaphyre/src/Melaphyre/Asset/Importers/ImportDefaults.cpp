#include "mppch.h"
#include "ImportDefaults.h"

#include "Melaphyre/Asset/ImportSettings.h"

#include <bit>

namespace Melaphyre {

	Result<void> ImportDefaults::Validate() const
	{
		if (MaxTextureSize < MinTextureSize || MaxTextureSize > MaxTextureSizeLimit || !std::has_single_bit(MaxTextureSize))
			return Error("Assets.MaxTextureSize must be a power of two from {} to {} (got {})", MinTextureSize, MaxTextureSizeLimit, MaxTextureSize);
		return {};
	}

	void ImportDefaults::ApplyToTextures(ImportSettings& settings, std::string_view compressionSetting, std::string_view maxSizeSetting, bool compressible) const
	{
		if (settings.GetString(compressionSetting, ProjectChoice) == ProjectChoice)
		{
			const TextureCompressionQuality quality = compressible ? TextureCompression : TextureCompressionQuality::None;
			settings.Set(std::string(compressionSetting), Value::String(std::string(TextureCompressionQualityToString(quality))));
		}
		const int64_t largest = MaxTextureSize;
		if (settings.GetInt(maxSizeSetting, MaxTextureSizeLimit) > largest)
			settings.Set(std::string(maxSizeSetting), Value::Int(largest));
	}

}
