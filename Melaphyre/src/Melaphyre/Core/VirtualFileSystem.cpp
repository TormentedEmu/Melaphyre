#include "mppch.h"
#include "VirtualFileSystem.h"

#include "Melaphyre/Core/FileSystem.h"

#include <fstream>
#include <shared_mutex>

namespace Melaphyre {

	namespace {

		struct Mount
		{
			std::filesystem::path Root; // absolute, lexically normal
			Ref<PackageArchive> Archive;
		};

		struct MountTable
		{
			std::shared_mutex Mutex;
			std::vector<Mount> Mounts;
		};

		MountTable& GetMounts()
		{
			static MountTable s_Table;
			return s_Table;
		}

		std::filesystem::path Normalize(const std::filesystem::path& path)
		{
			std::error_code error;
			std::filesystem::path absolute = std::filesystem::absolute(path, error);
			return (error ? path : absolute).lexically_normal();
		}

		struct Located
		{
			Ref<PackageArchive> Archive;
			const PackageEntry* Entry = nullptr;
		};

		// The archive entry serving `path`, if a mount covers it and holds the entry.
		Located Locate(const std::filesystem::path& path)
		{
			MountTable& table = GetMounts();
			std::shared_lock lock(table.Mutex);
			if (table.Mounts.empty())
				return {};
			const std::filesystem::path normal = Normalize(path);
			for (const Mount& mount : table.Mounts)
			{
				const std::filesystem::path relative = normal.lexically_relative(mount.Root);
				if (relative.empty() || relative.is_absolute() || *relative.begin() == "..")
					continue;
				std::string key = FileSystem::ToUTF8(relative);
				std::replace(key.begin(), key.end(), '\\', '/');
				if (const PackageEntry* entry = mount.Archive->Find(key))
					return { mount.Archive, entry };
			}
			return {};
		}

		// A stored entry read in place from its archive, or a loose file (the whole file).
		class StoredEntryFile : public VirtualFile
		{
		public:
			StoredEntryFile(std::ifstream stream, uint64_t offset, uint64_t size)
				: m_Stream(std::move(stream)), m_Offset(offset), m_Size(size)
			{
			}

			uint64_t Read(void* destination, uint64_t size) override
			{
				const uint64_t count = std::min(size, m_Size - m_Position);
				if (count == 0)
					return 0;
				m_Stream.clear();
				m_Stream.seekg(static_cast<std::streamoff>(m_Offset + m_Position));
				m_Stream.read(static_cast<char*>(destination), static_cast<std::streamsize>(count));
				const uint64_t read = static_cast<uint64_t>(std::max<std::streamsize>(m_Stream.gcount(), 0));
				m_Position += read;
				return read;
			}

			bool Seek(uint64_t position) override
			{
				if (position > m_Size)
					return false;
				m_Position = position;
				return true;
			}

			uint64_t Tell() const override { return m_Position; }
			uint64_t GetSize() const override { return m_Size; }
		private:
			std::ifstream m_Stream;
			uint64_t m_Offset = 0;
			uint64_t m_Size = 0;
			uint64_t m_Position = 0;
		};

		// Bytes in memory (a compressed entry), or a loose file read in pieces.
		class MemoryFile : public VirtualFile
		{
		public:
			explicit MemoryFile(ScopedBuffer bytes)
				: m_Bytes(std::move(bytes))
			{
			}

			uint64_t Read(void* destination, uint64_t size) override
			{
				const uint64_t count = std::min(size, m_Bytes.Size() - m_Position);
				if (count > 0)
					std::memcpy(destination, m_Bytes.Data() + m_Position, static_cast<size_t>(count));
				m_Position += count;
				return count;
			}

			bool Seek(uint64_t position) override
			{
				if (position > m_Bytes.Size())
					return false;
				m_Position = position;
				return true;
			}

			uint64_t Tell() const override { return m_Position; }
			uint64_t GetSize() const override { return m_Bytes.Size(); }
		private:
			ScopedBuffer m_Bytes;
			uint64_t m_Position = 0;
		};

	}

	bool VirtualFile::SeekRelative(int64_t offset, SeekOrigin origin)
	{
		const uint64_t size = GetSize();
		const uint64_t base = origin == SeekOrigin::Start ? 0 : origin == SeekOrigin::Current ? Tell()
																							  : size;
		if (offset < 0)
		{
			// -(offset + 1) + 1 is the distance back without negating INT64_MIN.
			const uint64_t back = static_cast<uint64_t>(-(offset + 1)) + 1;
			return back <= base && Seek(base - back);
		}
		const uint64_t forward = static_cast<uint64_t>(offset);
		return base <= size && forward <= size - base && Seek(base + forward);
	}

	void VirtualFileSystem::Mount(const std::filesystem::path& root, Ref<PackageArchive> archive)
	{
		MountTable& table = GetMounts();
		std::unique_lock lock(table.Mutex);
		const std::filesystem::path normal = Normalize(root);
		std::erase_if(table.Mounts, [&](const struct Mount& mount) { return mount.Root == normal; });
		table.Mounts.push_back({ normal, std::move(archive) });
	}

	void VirtualFileSystem::Unmount(const std::filesystem::path& root)
	{
		MountTable& table = GetMounts();
		std::unique_lock lock(table.Mutex);
		const std::filesystem::path normal = Normalize(root);
		std::erase_if(table.Mounts, [&](const struct Mount& mount) { return mount.Root == normal; });
	}

	void VirtualFileSystem::UnmountAll()
	{
		MountTable& table = GetMounts();
		std::unique_lock lock(table.Mutex);
		table.Mounts.clear();
	}

	bool VirtualFileSystem::HasMounts()
	{
		MountTable& table = GetMounts();
		std::shared_lock lock(table.Mutex);
		return !table.Mounts.empty();
	}

	Result<ScopedBuffer> VirtualFileSystem::ReadBinary(const std::filesystem::path& path)
	{
		if (const Located located = Locate(path); located.Entry)
			return located.Archive->Read(*located.Entry);
		return FileSystem::ReadBinary(path);
	}

	Result<std::string> VirtualFileSystem::ReadText(const std::filesystem::path& path)
	{
		const Located located = Locate(path);
		if (!located.Entry)
			return FileSystem::ReadText(path);
		Result<ScopedBuffer> bytes = located.Archive->Read(*located.Entry);
		if (bytes.IsError())
			return Error(bytes.GetError());
		std::string text(reinterpret_cast<const char*>(bytes->Data()), static_cast<size_t>(bytes->Size()));
		constexpr std::string_view ByteOrderMark = "\xEF\xBB\xBF";
		if (text.starts_with(ByteOrderMark))
			text.erase(0, ByteOrderMark.size());
		return text;
	}

	bool VirtualFileSystem::Exists(const std::filesystem::path& path)
	{
		if (Locate(path).Entry)
			return true;
		std::error_code error;
		return std::filesystem::is_regular_file(path, error);
	}

	std::optional<uint64_t> VirtualFileSystem::GetFileSize(const std::filesystem::path& path)
	{
		if (const Located located = Locate(path); located.Entry)
			return located.Entry->Size;
		std::error_code error;
		if (!std::filesystem::is_regular_file(path, error))
			return std::nullopt;
		const uint64_t size = std::filesystem::file_size(path, error);
		if (error)
			return std::nullopt;
		return size;
	}

	Result<Scope<VirtualFile>> VirtualFileSystem::Open(const std::filesystem::path& path)
	{
		const Located located = Locate(path);
		if (located.Entry && located.Entry->Compression == PackageCompression::None)
		{
			std::ifstream stream(located.Archive->GetPath(), std::ios::binary);
			if (!stream)
				return Error("cannot open '{}'", FileSystem::ToUTF8(located.Archive->GetPath()));
			return Scope<VirtualFile>(CreateScope<StoredEntryFile>(std::move(stream), located.Entry->Offset, located.Entry->Size));
		}
		if (!located.Entry)
		{
			// Loose files stream from disk too.
			std::error_code error;
			const uint64_t size = std::filesystem::file_size(path, error);
			if (error)
				return Error("cannot open '{}': {}", FileSystem::ToUTF8(path), error.message());
			std::ifstream stream(path, std::ios::binary);
			if (!stream)
				return Error("cannot open '{}'", FileSystem::ToUTF8(path));
			return Scope<VirtualFile>(CreateScope<StoredEntryFile>(std::move(stream), 0, size));
		}
		// Compressed entries are inflated into memory.
		Result<ScopedBuffer> bytes = located.Archive->Read(*located.Entry);
		if (bytes.IsError())
			return Error(bytes.GetError());
		return Scope<VirtualFile>(CreateScope<MemoryFile>(std::move(*bytes)));
	}

}
