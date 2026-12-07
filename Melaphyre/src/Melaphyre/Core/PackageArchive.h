#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Buffer.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	enum class PackageCompression : uint8_t
	{
		None = 0,
		Zstd
	};

	struct PackageEntry
	{
		std::string Path;     // relative, '/'-separated ("Assets/Textures/Wood.png")
		uint64_t Offset = 0;  // of the stored bytes in the archive
		uint64_t StoredSize = 0;
		uint64_t Size = 0;    // after decompression
		PackageCompression Compression = PackageCompression::None;
		uint64_t Hash = 0;    // XXH3-64 of the uncompressed bytes
	};

	// A read-only package archive (.mpak, Docs/Design/AssetPipeline.md §5.2): a header, entry bodies, a
	// table of contents and a footer. Opening checks the footer, the TOC's checksum, every path and every
	// entry's range; reading checks each entry's decompressed size and checksum. An archive is untrusted
	// input: every failure is an error naming the archive and entry, never a crash.
	//
	// Thread-safe after Open(): each read opens its own stream.
	class PackageArchive
	{
	public:
		static constexpr std::string_view Extension = ".mpak";
		static constexpr uint32_t FileVersion = 1;
		static constexpr uint64_t MaxEntrySize = 2ull << 30;
		static constexpr uint32_t MaxEntries = 1u << 20;
		static constexpr uint32_t MaxPathLength = 4096;
		// A compressed entry may declare at most this many bytes per stored byte. A zstd block holds at most
		// 128 KiB and the smallest (an RLE block) takes 4 bytes, so real frames stay below it; a damaged or
		// hostile entry cannot make a reader allocate more than this multiple of what it read.
		static constexpr uint64_t MaxCompressionRatio = 32768;

		static Result<Ref<PackageArchive>> Open(const std::filesystem::path& file);

		const std::filesystem::path& GetPath() const { return m_Path; }
		// Entries sorted by path.
		const std::vector<PackageEntry>& GetEntries() const { return m_Entries; }
		const PackageEntry* Find(std::string_view path) const;

		// The entry's uncompressed bytes, checked against its size and checksum.
		Result<ScopedBuffer> Read(const PackageEntry& entry) const;

		// Whether a path is acceptable as an entry: relative, '/'-separated, no empty, "." or ".."
		// segments, no backslashes or control characters, at most MaxPathLength bytes.
		static bool IsValidEntryPath(std::string_view path);
	private:
		std::filesystem::path m_Path;
		std::vector<PackageEntry> m_Entries;
	};

	// Writes a package archive: entries stream to a temporary file next to the target, which replaces the
	// target on Finish() (nothing is left behind when the writer is destroyed first).
	class PackageArchiveWriter
	{
	public:
		// zstd level for compressed entries (1 fastest .. 22 smallest).
		static constexpr int DefaultCompressionLevel = 9;

		PackageArchiveWriter() = default;
		~PackageArchiveWriter();
		PackageArchiveWriter(const PackageArchiveWriter&) = delete;
		PackageArchiveWriter& operator=(const PackageArchiveWriter&) = delete;

		Result<void> Begin(const std::filesystem::path& file, int compressionLevel = DefaultCompressionLevel);
		// Adds an entry. With `compress`, it is stored zstd-compressed unless that saves less than 5 %.
		Result<void> Add(std::string_view path, std::span<const uint8_t> bytes, bool compress);
		Result<void> Finish();

		uint64_t GetStoredBytes() const { return m_Offset; }
		uint64_t GetOriginalBytes() const { return m_OriginalBytes; }
	private:
		Result<void> WriteBytes(std::span<const uint8_t> bytes);
	private:
		std::filesystem::path m_File;
		std::filesystem::path m_Temporary;
		std::ofstream m_Stream;
		std::vector<PackageEntry> m_Entries;
		uint64_t m_Offset = 0;
		uint64_t m_OriginalBytes = 0;
		int m_Level = DefaultCompressionLevel;
	};

}
