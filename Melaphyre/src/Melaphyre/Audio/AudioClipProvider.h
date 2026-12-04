#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Audio/AudioClipLoader.h"
#include "Melaphyre/Core/Base.h"

#include <filesystem>
#include <unordered_map>

namespace Melaphyre {

	class AudioClip;

	// Resolves the clip handles stored in AudioSourceComponent::Clip. The asset manager implements it
	// once assets are integrated (AudioEngine::SetClipProvider); tests and tools use AudioClipLibrary.
	// Called on the main thread only.
	class IAudioClipProvider
	{
	public:
		virtual ~IAudioClipProvider() = default;

		// The clip with this handle, loaded; nullptr when the handle is unknown or the clip cannot be
		// loaded (the provider logs why). Called for every Play, so implementations cache.
		virtual Ref<AudioClip> GetAudioClip(AssetHandle handle) = 0;
	};

	// A simple provider: clips registered by handle, either in memory or as files loaded on first use
	// (and kept). A file that fails to load is reported once and not retried until it is re-added.
	class AudioClipLibrary : public IAudioClipProvider
	{
	public:
		void Add(AssetHandle handle, Ref<AudioClip> clip);
		void AddFile(AssetHandle handle, std::filesystem::path path, const AudioClipLoadSettings& settings = {});
		void Remove(AssetHandle handle);
		void Clear();
		bool Contains(AssetHandle handle) const;

		Ref<AudioClip> GetAudioClip(AssetHandle handle) override;
	private:
		struct Entry
		{
			Ref<AudioClip> Clip;
			std::filesystem::path Path; // files: loaded on first use
			AudioClipLoadSettings Settings;
			bool Failed = false;
		};
	private:
		std::unordered_map<AssetHandle, Entry> m_Entries;
	};

}
