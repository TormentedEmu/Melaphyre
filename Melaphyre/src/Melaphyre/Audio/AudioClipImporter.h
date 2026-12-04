#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Audio/AudioClipProvider.h"

namespace Melaphyre {

	// Imports WAV, FLAC, MP3 and Ogg Vorbis files as AudioClip assets through AudioClipLoader.
	// Settings: LoadType (Auto, DecompressOnLoad, Streaming).
	class AudioClipImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "AudioClip"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::AudioClip; }
		std::vector<std::string> GetExtensions() const override { return { ".wav", ".flac", ".mp3", ".ogg" }; }
		const ImportSettingsSchema& GetSettingsSchema() const override;
		Result<Ref<Asset>> Import(ImportContext& context) const override;
	};

	// Resolves AudioSourceComponent clips through the active asset manager (which caches them).
	class AssetAudioClipProvider : public IAudioClipProvider
	{
	public:
		Ref<AudioClip> GetAudioClip(AssetHandle handle) override;
	};

}
