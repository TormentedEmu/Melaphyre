#pragma once

#include "Melaphyre/Audio/AudioClip.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace Melaphyre {

	// Import settings of an audio clip (the .meta file's importer settings).
	struct AudioClipLoadSettings
	{
		AudioClipLoadType LoadType = AudioClipLoadType::Auto;
		// Auto streams clips whose decoded size exceeds this (the project setting, Architecture §4.10;
		// never more than MaxDecodedSizeBytes).
		uint64_t StreamingThresholdBytes = 1024 * 1024;
	};

	// Decodes WAV, FLAC, MP3 and Ogg Vorbis files with miniaudio (the AudioClip importer). Pure CPU
	// work without an AudioEngine, safe on any thread. Files are read through FileSystem (UTF-8 paths
	// on every OS); bad data returns an error naming the clip, never crashes.
	class AudioClipLoader
	{
	public:
		// Decoded clips above this size are refused (use Streaming).
		static constexpr uint64_t MaxDecodedSizeBytes = 1024ull * 1024 * 1024;

		// Decodes encoded file bytes completely. `name` names the clip in errors; the format is
		// detected from the data (`formatHint`, usually from the extension, is tried first).
		static Result<Ref<AudioClip>> Decode(std::span<const uint8_t> fileData, std::string_view name, AudioFileFormat formatHint = AudioFileFormat::None);
		// Format, channels, sample rate and exact length, counted by decoding the whole file (without
		// keeping the samples).
		static Result<AudioClipInfo> ReadInfo(const std::filesystem::path& path);
		static Result<AudioClipInfo> ReadInfo(std::span<const uint8_t> fileData, std::string_view name, AudioFileFormat formatHint = AudioFileFormat::None);

		// Loads a clip for playback: decoded or streamed as `settings` decide (Auto: by decoded size).
		// The file is decoded once; streamed clips keep only their metadata.
		static Result<Ref<AudioClip>> Load(const std::filesystem::path& path, const AudioClipLoadSettings& settings = {});
		// Loads a clip whose metadata was recorded at import (exported games): streamed clips are
		// created without touching the file; decoded clips are checked against `importedInfo`.
		static Result<Ref<AudioClip>> Load(const std::filesystem::path& path, const AudioClipLoadSettings& settings, const AudioClipInfo& importedInfo);

		// DecompressOnLoad or Streaming for `requested` (Auto resolves by the decoded size).
		static AudioClipLoadType ResolveLoadType(AudioClipLoadType requested, const AudioClipInfo& info, uint64_t streamingThresholdBytes);
		// The format the extension suggests (".wav", ".flac", ".mp3", ".ogg", any case); None otherwise.
		static AudioFileFormat FormatFromExtension(const std::filesystem::path& path);
	};

}
