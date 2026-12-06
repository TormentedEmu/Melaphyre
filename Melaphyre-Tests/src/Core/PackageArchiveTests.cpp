#include <doctest/doctest.h>

#include "TestUtils.h"

#include "Melaphyre/Core/BinaryStream.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/PackageArchive.h"
#include "Melaphyre/Core/VirtualFileSystem.h"

#include <string>
#include <vector>

// Package archives and the virtual file system (Docs/Design/AssetPipeline.md §5): round trips, and
// malformed archives as untrusted input.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	std::vector<uint8_t> Bytes(std::string_view text)
	{
		return std::vector<uint8_t>(text.begin(), text.end());
	}

	std::vector<uint8_t> Compressible(size_t size)
	{
		std::vector<uint8_t> bytes(size);
		for (size_t i = 0; i < size; i++)
			bytes[i] = static_cast<uint8_t>("abcabcabd"[i % 9]);
		return bytes;
	}

	// An archive with a compressed entry, a stored one, an incompressible one and an empty one.
	std::filesystem::path WriteSample(const TemporaryDirectory& directory)
	{
		const std::filesystem::path file = directory / "Assets.mpak";
		PackageArchiveWriter writer;
		REQUIRE(writer.Begin(file).IsOk());
		REQUIRE(writer.Add("Assets/Scripts/Main.lua", Compressible(4000), true).IsOk());
		REQUIRE(writer.Add("Assets/Audio/Music.ogg", Bytes("OggS stored bytes"), false).IsOk());
		std::vector<uint8_t> noise(512);
		uint32_t state = 12345;
		for (uint8_t& byte : noise)
		{
			state = state * 1664525u + 1013904223u;
			byte = static_cast<uint8_t>(state >> 24);
		}
		REQUIRE(writer.Add("Assets/Noise.bin", noise, true).IsOk());
		REQUIRE(writer.Add("AssetRegistry.yaml", Bytes("\xEF\xBB\xBF"
													   "FileVersion: 1\n"),
						  true)
				.IsOk());
		REQUIRE(writer.Add("Empty.txt", {}, true).IsOk());
		CHECK(writer.Add("Assets/Scripts/Main.lua", Bytes("again"), true).IsError());
		CHECK(writer.Add("../Escape.txt", Bytes("x"), true).IsError());
		REQUIRE(writer.Finish().IsOk());
		CHECK(writer.GetStoredBytes() < writer.GetOriginalBytes());
		return file;
	}

	std::vector<uint8_t> ReadFile(const std::filesystem::path& file)
	{
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(file);
		REQUIRE(bytes.IsOk());
		return std::vector<uint8_t>(bytes->GetSpan().begin(), bytes->GetSpan().end());
	}

	// Opens an archive made of `bytes` and reads every entry; true when everything succeeded.
	bool OpenAndReadAll(const TemporaryDirectory& directory, const std::vector<uint8_t>& bytes)
	{
		const std::filesystem::path file = directory / "Damaged.mpak";
		REQUIRE(FileSystem::WriteBinary(file, bytes).IsOk());
		Result<Ref<PackageArchive>> archive = PackageArchive::Open(file);
		if (archive.IsError())
			return false;
		bool all = true;
		for (const PackageEntry& entry : (*archive)->GetEntries())
			all = (*archive)->Read(entry).IsOk() && all;
		return all;
	}

	// Overwrites the TOC checksum in the footer so the entries themselves are what is tested.
	void FixTocChecksum(std::vector<uint8_t>& bytes)
	{
		BinaryReader header(std::span<const uint8_t>(bytes).subspan(16, 16));
		const uint64_t tocOffset = header.ReadU64();
		const uint64_t tocSize = header.ReadU64();
		const uint64_t hash = Hash::XXH3(std::span<const uint8_t>(bytes.data() + tocOffset, tocSize));
		for (int i = 0; i < 8; i++)
			bytes[bytes.size() - 24 + i] = static_cast<uint8_t>(hash >> (i * 8));
	}

}

TEST_SUITE("Core")
{
	TEST_CASE("PackageArchive: entries round-trip, compressed where it pays, sorted and checked")
	{
		TemporaryDirectory directory("MelaphyreArchive");
		Result<Ref<PackageArchive>> archive = PackageArchive::Open(WriteSample(directory));
		REQUIRE(archive.IsOk());
		const std::vector<PackageEntry>& entries = (*archive)->GetEntries();
		REQUIRE(entries.size() == 5);
		CHECK(entries.front().Path == "AssetRegistry.yaml");
		CHECK(std::is_sorted(entries.begin(), entries.end(), [](const PackageEntry& a, const PackageEntry& b) { return a.Path < b.Path; }));

		const PackageEntry* script = (*archive)->Find("Assets/Scripts/Main.lua");
		REQUIRE(script);
		CHECK(script->Compression == PackageCompression::Zstd);
		CHECK(script->StoredSize < script->Size);
		CHECK(script->Offset % 16 == 0);
		Result<ScopedBuffer> bytes = (*archive)->Read(*script);
		REQUIRE(bytes.IsOk());
		const std::vector<uint8_t> expected = Compressible(4000);
		CHECK(std::equal(expected.begin(), expected.end(), bytes->GetSpan().begin(), bytes->GetSpan().end()));

		CHECK((*archive)->Find("Assets/Audio/Music.ogg")->Compression == PackageCompression::None);
		CHECK((*archive)->Find("Assets/Noise.bin")->Compression == PackageCompression::None); // did not shrink
		CHECK((*archive)->Read(*(*archive)->Find("Empty.txt"))->Size() == 0);
		CHECK((*archive)->Find("Assets/Missing.txt") == nullptr);
		CHECK((*archive)->Find("assets/scripts/main.lua") == nullptr); // case-sensitive

		CHECK(PackageArchive::IsValidEntryPath("Assets/A b/c.png"));
		for (std::string_view bad : { "", "/abs", "a//b", "a/./b", "a/../b", "a\\b", "C:/x", "trailing/" })
			CHECK_FALSE(PackageArchive::IsValidEntryPath(bad));
	}

	TEST_CASE("PackageArchive: truncated, extended and damaged archives are errors, never crashes")
	{
		TemporaryDirectory directory("MelaphyreArchive");
		const std::vector<uint8_t> original = ReadFile(WriteSample(directory));
		CHECK(OpenAndReadAll(directory, original));

		// Cut anywhere, or one byte too many: the footer's size no longer matches.
		for (size_t length = 0; length < original.size(); length += 41)
			CHECK_FALSE(OpenAndReadAll(directory, std::vector<uint8_t>(original.begin(), original.begin() + static_cast<std::ptrdiff_t>(length))));
		std::vector<uint8_t> extended = original;
		extended.push_back(0);
		CHECK_FALSE(OpenAndReadAll(directory, extended));

		// Any changed byte: the header, a TOC checksum, an entry checksum or a frame check catches it.
		for (size_t position = 0; position < original.size(); position += 3)
		{
			std::vector<uint8_t> damaged = original;
			damaged[position] ^= 0x41;
			if (OpenAndReadAll(directory, damaged))
			{
				// Only the alignment padding between entries is unchecked.
				INFO("byte ", position);
				Result<Ref<PackageArchive>> archive = PackageArchive::Open(directory / "Damaged.mpak");
				REQUIRE(archive.IsOk());
				bool inEntry = false;
				for (const PackageEntry& entry : (*archive)->GetEntries())
					inEntry = inEntry || (position >= entry.Offset && position < entry.Offset + entry.StoredSize);
				CHECK_FALSE(inEntry);
			}
		}
	}

	TEST_CASE("PackageArchive: tables of contents with lying offsets, sizes, paths and order are refused")
	{
		TemporaryDirectory directory("MelaphyreArchive");
		const std::vector<uint8_t> original = ReadFile(WriteSample(directory));
		BinaryReader header(std::span<const uint8_t>(original).subspan(16, 16));
		const uint64_t tocOffset = header.ReadU64();
		const uint64_t tocSize = header.ReadU64();

		// Change every byte of the TOC (with a matching checksum): offsets, sizes, compression and path
		// bytes that point anywhere must be refused or read back as damaged, never crash.
		for (uint64_t position = tocOffset; position < tocOffset + tocSize; position++)
		{
			for (uint8_t value : { uint8_t(0x00), uint8_t(0xFF) })
			{
				std::vector<uint8_t> damaged = original;
				if (damaged[position] == value)
					continue;
				damaged[position] = value;
				FixTocChecksum(damaged);
				OpenAndReadAll(directory, damaged);
			}
		}

		// A huge entry count is refused before anything is allocated.
		std::vector<uint8_t> count = original;
		for (int i = 0; i < 4; i++)
			count[tocOffset + i] = 0xFF;
		FixTocChecksum(count);
		CHECK_FALSE(OpenAndReadAll(directory, count));
	}

	TEST_CASE("VirtualFileSystem: mounted archives serve their paths, everything else comes from disk")
	{
		TemporaryDirectory directory("MelaphyreArchive");
		const std::filesystem::path archiveFile = WriteSample(directory);
		const std::filesystem::path game = directory / "Game";
		std::filesystem::create_directories(game / "Assets");
		REQUIRE(FileSystem::WriteText(game / "Assets" / "Loose.txt", "loose").IsOk());
		REQUIRE(FileSystem::WriteText(game / "Assets" / "Noise.bin", "disk copy").IsOk());

		CHECK_FALSE(VirtualFileSystem::Exists(game / "AssetRegistry.yaml"));
		Result<Ref<PackageArchive>> archive = PackageArchive::Open(archiveFile);
		REQUIRE(archive.IsOk());
		VirtualFileSystem::Mount(game, *archive);
		CHECK(VirtualFileSystem::HasMounts());

		CHECK(VirtualFileSystem::Exists(game / "AssetRegistry.yaml"));
		CHECK(*VirtualFileSystem::ReadText(game / "AssetRegistry.yaml") == "FileVersion: 1\n"); // BOM dropped
		CHECK(*VirtualFileSystem::ReadText(game / "Assets" / ".." / "Assets" / "Loose.txt") == "loose");
		CHECK(VirtualFileSystem::ReadBinary(game / "Assets" / "Noise.bin")->Size() == 512); // the archive wins
		CHECK(VirtualFileSystem::ReadBinary(game / "Assets" / "Nothing.txt").IsError());

		// Streams: a stored entry read in place, a compressed one inflated, a loose file from disk.
		Result<Scope<VirtualFile>> stored = VirtualFileSystem::Open(game / "Assets" / "Audio" / "Music.ogg");
		REQUIRE(stored.IsOk());
		CHECK((*stored)->GetSize() == 17);
		std::string text(4, '\0');
		CHECK((*stored)->Read(text.data(), 4) == 4);
		CHECK(text == "OggS");
		CHECK((*stored)->Seek(12));
		CHECK((*stored)->Tell() == 12);
		text.assign(16, '\0');
		CHECK((*stored)->Read(text.data(), 16) == 5); // never past the entry
		CHECK_FALSE((*stored)->Seek(18));
		Result<Scope<VirtualFile>> compressed = VirtualFileSystem::Open(game / "Assets" / "Scripts" / "Main.lua");
		REQUIRE(compressed.IsOk());
		CHECK((*compressed)->GetSize() == 4000);
		Result<Scope<VirtualFile>> loose = VirtualFileSystem::Open(game / "Assets" / "Loose.txt");
		REQUIRE(loose.IsOk());
		CHECK((*loose)->GetSize() == 5);

		VirtualFileSystem::Unmount(game);
		CHECK_FALSE(VirtualFileSystem::HasMounts());
		CHECK(*VirtualFileSystem::ReadText(game / "Assets" / "Noise.bin") == "disk copy");
		CHECK_FALSE(VirtualFileSystem::Exists(game / "AssetRegistry.yaml"));
	}
}
