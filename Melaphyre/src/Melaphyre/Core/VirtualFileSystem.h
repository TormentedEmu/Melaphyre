#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Buffer.h"
#include "Melaphyre/Core/PackageArchive.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace Melaphyre {

	// A file opened for streaming (audio clips read while they play): a loose file, a stored archive entry
	// read in place, or a compressed entry inflated into memory.
	class VirtualFile
	{
	public:
		virtual ~VirtualFile() = default;

		// Reads up to `size` bytes at the current position; returns the number read (0 at the end).
		virtual uint64_t Read(void* destination, uint64_t size) = 0;
		// Moves to an absolute position (at most the size); false when it is out of range.
		virtual bool Seek(uint64_t position) = 0;
		virtual uint64_t Tell() const = 0;
		virtual uint64_t GetSize() const = 0;

		enum class SeekOrigin : uint8_t
		{
			Start,
			Current,
			End
		};
		// Moves by `offset` from an origin, as C's fseek does; false (without moving) when the position would
		// lie before the start or past the end. Every offset is safe, INT64_MIN and INT64_MAX included.
		bool SeekRelative(int64_t offset, SeekOrigin origin);
	};

	// Where the runtime reads game data (Docs/Design/AssetPipeline.md §5.3): archives mounted at a
	// directory serve the paths under it, everything else comes from disk. Exported games mount their
	// Assets.mpak at the game folder; the editor mounts nothing and reads loose files.
	//
	// Thread-safe: mounts are guarded by a shared mutex (import workers and audio threads read through it).
	class VirtualFileSystem
	{
	public:
		// Serves `<root>/<entry path>` from the archive (a later mount of the same root replaces it).
		static void Mount(const std::filesystem::path& root, Ref<PackageArchive> archive);
		static void Unmount(const std::filesystem::path& root);
		static void UnmountAll();
		static bool HasMounts();

		// Like FileSystem::ReadBinary / ReadText (a UTF-8 byte order mark is dropped), through the mounts.
		static Result<ScopedBuffer> ReadBinary(const std::filesystem::path& path);
		static Result<std::string> ReadText(const std::filesystem::path& path);
		// A regular file on disk or an entry of a mounted archive.
		static bool Exists(const std::filesystem::path& path);
		// The size of a file (an entry's uncompressed size), without reading it; nullopt when it does not exist.
		static std::optional<uint64_t> GetFileSize(const std::filesystem::path& path);
		static Result<Scope<VirtualFile>> Open(const std::filesystem::path& path);
	};

}
