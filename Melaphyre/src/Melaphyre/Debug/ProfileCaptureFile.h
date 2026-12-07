#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Debug/ProfileTypes.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// Profiler capture files (Docs/Design/Profiler.md §7): JSON with PascalCase keys and a FileVersion,
	// compressed with zstd when large (the reader tells by the content, whatever the extension; ".mprof" by
	// convention). The Chrome trace event format is an export only: chrome://tracing and
	// https://ui.perfetto.dev open it.
	class ProfileCaptureFile
	{
	public:
		static constexpr uint32_t FileVersion = 1;
		static constexpr std::string_view FormatName = "Melaphyre Profile Capture";
		static constexpr std::string_view Extension = ".mprof";
		// JSON larger than this is written compressed.
		static constexpr size_t CompressThreshold = 1024 * 1024;
		// Readers refuse files (or decompressed contents) larger than this.
		static constexpr uint64_t MaxFileBytes = 1024ull * 1024 * 1024;
		// Every lane's samples of every frame together.
		static constexpr uint64_t MaxSamples = 64ull * 1024 * 1024;

		static std::string ToJson(const ProfileCapture& capture);
		// Rejects anything malformed (the message names the member) rather than loading part of it.
		static Result<ProfileCapture> FromJson(std::string_view text);

		// The file's bytes: the JSON, compressed when larger than CompressThreshold (or always/never).
		enum class Compression : uint8_t
		{
			Auto = 0,
			Always,
			Never
		};
		static Result<std::vector<uint8_t>> Encode(const ProfileCapture& capture, Compression compression = Compression::Auto);
		static Result<ProfileCapture> Decode(std::span<const uint8_t> bytes);
		// Whether encoded bytes are zstd-compressed (rather than plain JSON).
		static bool IsCompressed(std::span<const uint8_t> bytes);

		// Writes atomically (temporary file, then rename); creates the folder.
		static Result<void> Save(const ProfileCapture& capture, const std::filesystem::path& path, Compression compression = Compression::Auto);
		static Result<ProfileCapture> Load(const std::filesystem::path& path);

		// Chrome trace event format: one "X" event per CPU sample (pid 1, a tid per thread), GPU passes on a
		// "GPU" track laid end to end in each frame (the GPU reports durations, not start times), counters
		// as "C" events, thread names as metadata. Times in microseconds from the first frame.
		static std::string ToChromeTrace(const ProfileCapture& capture);
		static Result<void> SaveChromeTrace(const ProfileCapture& capture, const std::filesystem::path& path);
	};

}
