#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	enum class AudioFileFormat
	{
		None = 0, // unknown, or samples created in memory
		Wav,
		Flac,
		Mp3,
		Vorbis
	};

	// How a clip's data reaches the mixer (Unity's "Load Type").
	enum class AudioClipLoadType
	{
		Auto = 0,         // streamed when the decoded size exceeds the streaming threshold
		DecompressOnLoad, // decoded once into memory; every voice plays the shared samples
		Streaming         // decoded from the file while playing; one file handle and ~2 s of pages per voice
	};

	std::string_view AudioFileFormatToString(AudioFileFormat format);
	std::string_view AudioClipLoadTypeToString(AudioClipLoadType type);

	struct AudioClipInfo
	{
		AudioFileFormat Format = AudioFileFormat::None;
		uint32_t Channels = 0;
		uint32_t SampleRate = 0;
		uint64_t LengthInFrames = 0; // exact: counted by decoding, never taken from headers

		double GetDuration() const { return SampleRate > 0 ? static_cast<double>(LengthInFrames) / SampleRate : 0.0; }
		// The memory a decoded copy takes (32-bit float samples).
		uint64_t GetDecodedSizeInBytes() const { return LengthInFrames * Channels * sizeof(float); }
	};

	// Audio data a source can play: either decoded 32-bit float samples (interleaved, at the file's
	// own channel count and sample rate; voices resample) or a reference to a file that is streamed
	// while playing. Immutable once created, so voices on miniaudio's threads read it safely.
	// AudioClipLoader creates clips from files; procedural audio uses CreateFromSamples().
	// An audio clip asset (AssetType::AudioClip), imported by AudioClipImporter.
	class AudioClip : public Asset
	{
	public:
		MP_ASSET_TYPE(AudioClip)

		// Clips are only made by the factories below, which validate them; only AudioClip can create
		// the key, so CreateRef works while nobody else can call the constructor.
		class ConstructorKey
		{
			ConstructorKey() = default;
			friend class AudioClip;
		};

		explicit AudioClip(ConstructorKey) {}

		// Wraps decoded samples. Fails when the layout is invalid (no frames, 0 or more than 254
		// channels, a zero sample rate, a sample count that is not a whole number of frames, or
		// non-finite samples).
		static Result<Ref<AudioClip>> CreateFromSamples(std::vector<float> interleavedSamples, uint32_t channels, uint32_t sampleRate, std::string name = {}, AudioFileFormat format = AudioFileFormat::None);
		// A clip streamed from `sourceFile` (an absolute path). `info` comes from importing the file;
		// the file is not touched until a voice opens it.
		static Result<Ref<AudioClip>> CreateStreamed(std::filesystem::path sourceFile, const AudioClipInfo& info);

		const std::string& GetName() const { return m_Name; }
		const AudioClipInfo& GetInfo() const { return m_Info; }
		uint32_t GetChannels() const { return m_Info.Channels; }
		uint32_t GetSampleRate() const { return m_Info.SampleRate; }
		uint64_t GetLengthInFrames() const { return m_Info.LengthInFrames; }
		// Seconds.
		float GetLength() const { return static_cast<float>(m_Info.GetDuration()); }

		bool IsStreamed() const { return m_Streamed; }
		// Decoded clips: every sample, interleaved. Empty for streamed clips.
		std::span<const float> GetSamples() const { return m_Samples; }
		// Streamed clips: the file played. Empty for decoded clips.
		const std::filesystem::path& GetSourcePath() const { return m_SourcePath; }
	private:
		std::string m_Name;
		AudioClipInfo m_Info;
		std::vector<float> m_Samples;
		std::filesystem::path m_SourcePath;
		bool m_Streamed = false;
	};

}
