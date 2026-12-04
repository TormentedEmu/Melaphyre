#include "mppch.h"
#include "AudioClipImporter.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Audio/AudioClip.h"
#include "Melaphyre/Audio/AudioClipLoader.h"

namespace Melaphyre {

	namespace {

		AudioClipLoadType ParseLoadType(std::string_view text)
		{
			if (text == AudioClipLoadTypeToString(AudioClipLoadType::DecompressOnLoad))
				return AudioClipLoadType::DecompressOnLoad;
			if (text == AudioClipLoadTypeToString(AudioClipLoadType::Streaming))
				return AudioClipLoadType::Streaming;
			return AudioClipLoadType::Auto;
		}

	}

	const ImportSettingsSchema& AudioClipImporter::GetSettingsSchema() const
	{
		static const ImportSettingsSchema s_Schema = {
			ImportSettingInfo::MakeChoice("LoadType", std::string(AudioClipLoadTypeToString(AudioClipLoadType::Auto)),
				{ std::string(AudioClipLoadTypeToString(AudioClipLoadType::Auto)), std::string(AudioClipLoadTypeToString(AudioClipLoadType::DecompressOnLoad)), std::string(AudioClipLoadTypeToString(AudioClipLoadType::Streaming)) },
				"Auto streams clips larger than 1 MiB decoded; DecompressOnLoad keeps samples in memory; Streaming decodes while playing"),
		};
		return s_Schema;
	}

	Result<Ref<Asset>> AudioClipImporter::Import(ImportContext& context) const
	{
		AudioClipLoadSettings settings;
		settings.LoadType = ParseLoadType(context.Settings.GetString("LoadType", AudioClipLoadTypeToString(AudioClipLoadType::Auto)));

		Result<Ref<AudioClip>> clip = AudioClipLoader::Load(context.SourcePath, settings);
		if (clip.IsError())
			return Error(clip.GetError());
		return std::static_pointer_cast<Asset>(*clip);
	}

	Ref<AudioClip> AssetAudioClipProvider::GetAudioClip(AssetHandle handle)
	{
		if (static_cast<uint64_t>(handle) == 0)
			return nullptr;
		return AssetManager::GetAsset<AudioClip>(handle);
	}

}
