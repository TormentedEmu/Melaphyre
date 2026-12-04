#include "mppch.h"
#include "AudioClip.h"

#include "Melaphyre/Core/FileSystem.h"

namespace Melaphyre {

	namespace {

		// miniaudio's limit (MA_MAX_CHANNELS); checked here so the header needs no miniaudio.
		constexpr uint32_t MaxChannels = 254;

		Result<void> ValidateLayout(std::string_view name, uint32_t channels, uint32_t sampleRate, uint64_t frames)
		{
			if (channels == 0 || channels > MaxChannels)
				return Error("audio clip '{}': {} channels (1 to {} are supported)", name, channels, MaxChannels);
			if (sampleRate == 0)
				return Error("audio clip '{}': the sample rate is 0", name);
			if (frames == 0)
				return Error("audio clip '{}' contains no audio", name);
			return {};
		}

	}

	std::string_view AudioFileFormatToString(AudioFileFormat format)
	{
		switch (format)
		{
			case AudioFileFormat::None: return "None";
			case AudioFileFormat::Wav: return "Wav";
			case AudioFileFormat::Flac: return "Flac";
			case AudioFileFormat::Mp3: return "Mp3";
			case AudioFileFormat::Vorbis: return "Vorbis";
		}
		return "None";
	}

	std::string_view AudioClipLoadTypeToString(AudioClipLoadType type)
	{
		switch (type)
		{
			case AudioClipLoadType::Auto: return "Auto";
			case AudioClipLoadType::DecompressOnLoad: return "DecompressOnLoad";
			case AudioClipLoadType::Streaming: return "Streaming";
		}
		return "Auto";
	}

	Result<Ref<AudioClip>> AudioClip::CreateFromSamples(std::vector<float> interleavedSamples, uint32_t channels, uint32_t sampleRate, std::string name, AudioFileFormat format)
	{
		if (name.empty())
			name = "<memory>";
		if (channels != 0 && interleavedSamples.size() % channels != 0)
			return Error("audio clip '{}': {} samples are not a whole number of {}-channel frames", name, interleavedSamples.size(), channels);
		const uint64_t frames = channels != 0 ? interleavedSamples.size() / channels : 0;
		if (Result<void> valid = ValidateLayout(name, channels, sampleRate, frames); valid.IsError())
			return Error(valid.GetError());
		for (size_t i = 0; i < interleavedSamples.size(); i++)
		{
			if (!std::isfinite(interleavedSamples[i]))
				return Error("audio clip '{}': sample {} is not a finite number", name, i);
		}

		Ref<AudioClip> clip = CreateRef<AudioClip>(ConstructorKey());
		clip->m_Name = std::move(name);
		clip->m_Info.Format = format;
		clip->m_Info.Channels = channels;
		clip->m_Info.SampleRate = sampleRate;
		clip->m_Info.LengthInFrames = frames;
		clip->m_Samples = std::move(interleavedSamples);
		return clip;
	}

	Result<Ref<AudioClip>> AudioClip::CreateStreamed(std::filesystem::path sourceFile, const AudioClipInfo& info)
	{
		const std::string name = FileSystem::ToUTF8(sourceFile.filename());
		// Relative paths would depend on the working directory of whoever opens the stream.
		if (!sourceFile.is_absolute())
			return Error("audio clip '{}': streamed clips need an absolute path, got '{}'", name, FileSystem::ToUTF8(sourceFile));
		if (Result<void> valid = ValidateLayout(name, info.Channels, info.SampleRate, info.LengthInFrames); valid.IsError())
			return Error(valid.GetError());

		Ref<AudioClip> clip = CreateRef<AudioClip>(ConstructorKey());
		clip->m_Name = name;
		clip->m_Info = info;
		clip->m_SourcePath = std::move(sourceFile);
		clip->m_Streamed = true;
		return clip;
	}

}
