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
		// Every lane's samples and every GPU pass of every frame together (a 300-frame history of 2,000
		// scopes a frame is 0.6 Mi). The reader also refuses JSON with more values than such a capture has
		// (an array or object counts as four: it is a value and a heap container), discarding them while it
		// parses: loading never holds more than about half a GiB, whatever a small compressed file unpacks to.
		static constexpr uint64_t MaxSamples = 4ull * 1024 * 1024;
		static constexpr uint64_t MaxJsonValues = MaxSamples * 6 + 8ull * 1024 * 1024;
		// Every time is within ±2^61 ns of the first frame's start (and the file's time base within ±2^61);
		// a GPU pass lasts at most 2^36 ns (69 s). With children inside their parents and siblings in order,
		// sums of durations within a lane cannot overflow.
		static constexpr int64_t MaxTime = int64_t(1) << 61;
		static constexpr int64_t MaxGpuDuration = int64_t(1) << 36;

		static std::string ToJson(const ProfileCapture& capture);
		// Rejects anything malformed (the message names the member) rather than loading part of it, and JSON
		// with more than `maxValues` values (tests pass a small limit).
		static Result<ProfileCapture> FromJson(std::string_view text, uint64_t maxValues = MaxJsonValues);
		// What a capture must be to be written and read (FromJson and Encode both apply it): at most
		// MaxCaptureFrames frames and MaxSamples samples and passes; times within MaxTime of the first frame;
		// every frame and sample ending at or after it begins; a lane's samples in pre-order with every child
		// inside its parent and after its previous sibling; GPU passes nesting, of at most MaxGpuDuration;
		// scope, thread and counter indices within their tables. The message names the member.
		static Result<void> Validate(const ProfileCapture& capture);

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
