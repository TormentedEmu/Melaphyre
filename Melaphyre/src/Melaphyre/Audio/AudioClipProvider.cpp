#include "mppch.h"
#include "AudioClipProvider.h"

#include "Melaphyre/Audio/AudioClip.h"
#include "Melaphyre/Core/FileSystem.h"

namespace Melaphyre {

	void AudioClipLibrary::Add(AssetHandle handle, Ref<AudioClip> clip)
	{
		Entry entry;
		entry.Clip = std::move(clip);
		m_Entries.insert_or_assign(handle, std::move(entry));
	}

	void AudioClipLibrary::AddFile(AssetHandle handle, std::filesystem::path path, const AudioClipLoadSettings& settings)
	{
		Entry entry;
		entry.Path = std::move(path);
		entry.Settings = settings;
		m_Entries.insert_or_assign(handle, std::move(entry));
	}

	void AudioClipLibrary::Remove(AssetHandle handle)
	{
		m_Entries.erase(handle);
	}

	void AudioClipLibrary::Clear()
	{
		m_Entries.clear();
	}

	bool AudioClipLibrary::Contains(AssetHandle handle) const
	{
		return m_Entries.contains(handle);
	}

	Ref<AudioClip> AudioClipLibrary::GetAudioClip(AssetHandle handle)
	{
		auto it = m_Entries.find(handle);
		if (it == m_Entries.end())
			return nullptr;

		Entry& entry = it->second;
		if (entry.Clip || entry.Failed || entry.Path.empty())
			return entry.Clip;

		Result<Ref<AudioClip>> clip = AudioClipLoader::Load(entry.Path, entry.Settings);
		if (clip.IsError())
		{
			MP_CORE_ERROR("Audio clip {} ('{}') cannot be loaded: {}", handle, FileSystem::ToUTF8(entry.Path), clip.GetError());
			entry.Failed = true;
			return nullptr;
		}
		entry.Clip = std::move(clip).GetValue();
		return entry.Clip;
	}

}
