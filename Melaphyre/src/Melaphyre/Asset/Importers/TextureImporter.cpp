#include "mppch.h"
#include "TextureImporter.h"

#include "Melaphyre/Asset/Importers/ImageDecoding.h"
#include "Melaphyre/Core/FileSystem.h"

namespace Melaphyre {

	const ImportSettingsSchema& TextureImporter::GetSettingsSchema() const
	{
		return TextureImportOptions::GetSchema();
	}

	Result<Ref<Asset>> TextureImporter::Import(ImportContext& context) const
	{
		MP_PROFILE_FUNCTION();

		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(context.SourcePath);
		if (bytes.IsError())
			return Error(bytes.GetError());
		Result<DecodedImage> image = ImageDecoding::Decode(bytes->GetSpan());
		if (image.IsError())
			return Error(image.GetError());
		return std::static_pointer_cast<Asset>(ImageDecoding::CreateTexture(*image, TextureImportOptions::FromSettings(context.Settings)));
	}

}
