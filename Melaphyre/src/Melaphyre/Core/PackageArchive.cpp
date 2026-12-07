#include "mppch.h"
#include "PackageArchive.h"

#include "Melaphyre/Core/BinaryStream.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/UUID.h"

#include <zstd.h>

#include <algorithm>

namespace Melaphyre {

	namespace {

		constexpr std::array<uint8_t, 8> HeaderMagic = { 'M', 'P', 'A', 'K', '\r', '\n', 0x1A, '\n' };
		constexpr std::array<uint8_t, 8> EndMagic = { 'M', 'P', 'A', 'K', 'E', 'N', 'D', 0 };
		constexpr uint64_t HeaderSize = 32;
		constexpr uint64_t FooterSize = 24;
		constexpr uint64_t EntryAlignment = 16;
		// A TOC entry without its path: u16 path length, offset, stored size, size, compression, hash.
		constexpr uint64_t MinimumTocEntrySize = 2 + 8 + 8 + 8 + 1 + 8;

		Result<void> ReadAt(std::ifstream& stream, uint64_t offset, std::span<uint8_t> bytes)
		{
			stream.clear();
			stream.seekg(static_cast<std::streamoff>(offset));
			stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
			if (!stream || static_cast<uint64_t>(stream.gcount()) != bytes.size())
				return Error("cannot read {} bytes at offset {}", bytes.size(), offset);
			return {};
		}

		std::vector<uint8_t> MakeHeader(uint64_t tocOffset, uint64_t tocSize)
		{
			BinaryWriter writer;
			writer.WriteBytes(HeaderMagic);
			writer.WriteU32(PackageArchive::FileVersion);
			writer.WriteU32(0);
			writer.WriteU64(tocOffset);
			writer.WriteU64(tocSize);
			return writer.TakeBytes();
		}

	}

	bool PackageArchive::IsValidEntryPath(std::string_view path)
	{
		if (path.empty() || path.size() > MaxPathLength || path.front() == '/' || path.back() == '/')
			return false;
		size_t start = 0;
		while (start <= path.size())
		{
			const size_t end = std::min(path.find('/', start), path.size());
			const std::string_view segment = path.substr(start, end - start);
			if (segment.empty() || segment == "." || segment == "..")
				return false;
			for (char character : segment)
			{
				if (static_cast<unsigned char>(character) < 0x20 || character == '\\' || character == ':')
					return false;
			}
			start = end + 1;
		}
		return true;
	}

	Result<Ref<PackageArchive>> PackageArchive::Open(const std::filesystem::path& file)
	{
		MP_PROFILE_FUNCTION();

		const std::string name = FileSystem::ToUTF8(file);
		std::error_code error;
		const uint64_t fileSize = std::filesystem::file_size(file, error);
		if (error)
			return Error("cannot open the archive '{}': {}", name, error.message());
		if (fileSize < HeaderSize + FooterSize)
			return Error("'{}' is not a package archive (too short)", name);
		std::ifstream stream(file, std::ios::binary);
		if (!stream)
			return Error("cannot open the archive '{}'", name);

		std::array<uint8_t, HeaderSize> header = {};
		std::array<uint8_t, FooterSize> footer = {};
		if (Result<void> read = ReadAt(stream, 0, header); read.IsError())
			return Error("'{}': {}", name, read.GetError());
		if (Result<void> read = ReadAt(stream, fileSize - FooterSize, footer); read.IsError())
			return Error("'{}': {}", name, read.GetError());
		if (!std::equal(HeaderMagic.begin(), HeaderMagic.end(), header.begin()))
			return Error("'{}' is not a package archive", name);
		BinaryReader headerReader(std::span<const uint8_t>(header).subspan(8));
		const uint32_t version = headerReader.ReadU32();
		const uint32_t flags = headerReader.ReadU32();
		const uint64_t tocOffset = headerReader.ReadU64();
		const uint64_t tocSize = headerReader.ReadU64();
		if (version != FileVersion || flags != 0)
			return Error("'{}' is a package archive of version {} (this engine reads {})", name, version, FileVersion);

		BinaryReader footerReader(footer);
		const uint64_t tocHash = footerReader.ReadU64();
		const uint64_t declaredSize = footerReader.ReadU64();
		if (!std::equal(EndMagic.begin(), EndMagic.end(), footer.begin() + 16) || declaredSize != fileSize)
			return Error("'{}' is truncated or damaged (its footer does not match its size)", name);
		// fileSize >= HeaderSize + FooterSize (above), so neither subtraction wraps.
		if (tocOffset < HeaderSize || tocSize > fileSize - FooterSize || tocOffset > fileSize - FooterSize - tocSize)
			return Error("'{}' is damaged: its table of contents lies outside the file", name);

		std::vector<uint8_t> toc(static_cast<size_t>(tocSize));
		if (Result<void> read = ReadAt(stream, tocOffset, toc); read.IsError())
			return Error("'{}': {}", name, read.GetError());
		if (Hash::XXH3(toc) != tocHash)
			return Error("'{}' is damaged: the checksum of its table of contents does not match", name);

		Ref<PackageArchive> archive = CreateRef<PackageArchive>();
		archive->m_Path = file;
		BinaryReader reader(toc);
		const uint32_t count = reader.ReadCount(MinimumTocEntrySize, MaxEntries);
		archive->m_Entries.reserve(count);
		for (uint32_t i = 0; i < count && reader.IsOk(); i++)
		{
			PackageEntry entry;
			const uint16_t length = reader.ReadU16();
			const std::span<const uint8_t> path = reader.ReadBytes(length);
			entry.Path.assign(path.begin(), path.end());
			entry.Offset = reader.ReadU64();
			entry.StoredSize = reader.ReadU64();
			entry.Size = reader.ReadU64();
			const uint8_t compression = reader.ReadU8();
			entry.Hash = reader.ReadU64();
			if (!reader.IsOk())
				break;
			if (!IsValidEntryPath(entry.Path))
				return Error("'{}' is damaged: entry {} has an invalid path", name, i);
			if (compression > static_cast<uint8_t>(PackageCompression::Zstd))
				return Error("'{}' is damaged: '{}' uses an unknown compression ({})", name, entry.Path, compression);
			entry.Compression = static_cast<PackageCompression>(compression);
			if (entry.Size > MaxEntrySize || entry.StoredSize > MaxEntrySize)
				return Error("'{}': '{}' is larger than an entry may be", name, entry.Path);
			if (entry.Compression == PackageCompression::Zstd && entry.Size / MaxCompressionRatio > entry.StoredSize)
				return Error("'{}' is damaged: '{}' declares {} bytes for {} stored bytes", name, entry.Path, entry.Size, entry.StoredSize);
			if (entry.Compression == PackageCompression::None && entry.StoredSize != entry.Size)
				return Error("'{}' is damaged: '{}' has {} stored bytes for {} bytes", name, entry.Path, entry.StoredSize, entry.Size);
			if (entry.Offset < HeaderSize || entry.StoredSize > tocOffset || entry.Offset > tocOffset - entry.StoredSize)
				return Error("'{}' is damaged: '{}' lies outside the data area", name, entry.Path);
			if (i > 0 && !(archive->m_Entries.back().Path < entry.Path))
				return Error("'{}' is damaged: its entries are not sorted or repeat '{}'", name, entry.Path);
			archive->m_Entries.push_back(std::move(entry));
		}
		if (!reader.IsOk())
			return Error("'{}' is damaged: {}", name, reader.GetError());
		if (!reader.IsAtEnd())
			return Error("'{}' is damaged: {} unread bytes in its table of contents", name, reader.GetRemaining());
		return archive;
	}

	const PackageEntry* PackageArchive::Find(std::string_view path) const
	{
		const auto it = std::lower_bound(m_Entries.begin(), m_Entries.end(), path, [](const PackageEntry& entry, std::string_view value) { return entry.Path < value; });
		return it != m_Entries.end() && it->Path == path ? &*it : nullptr;
	}

	Result<ScopedBuffer> PackageArchive::Read(const PackageEntry& entry) const
	{
		MP_PROFILE_FUNCTION();

		const std::string name = FileSystem::ToUTF8(m_Path);
		std::ifstream stream(m_Path, std::ios::binary);
		if (!stream)
			return Error("cannot open the archive '{}'", name);
		// Sizes come from the archive: allocation failures are errors, not exceptions.
		ScopedBuffer stored;
		try
		{
			stored.Allocate(entry.StoredSize);
		}
		catch (const std::bad_alloc&)
		{
			return Error("'{}' in '{}': not enough memory for {} bytes", entry.Path, name, entry.StoredSize);
		}
		if (Result<void> read = ReadAt(stream, entry.Offset, stored.GetSpan()); read.IsError())
			return Error("'{}' in '{}': {}", entry.Path, name, read.GetError());

		ScopedBuffer bytes;
		if (entry.Compression == PackageCompression::None)
			bytes = std::move(stored);
		else
		{
			// The frame must declare exactly the entry's size, and decompress to exactly that.
			const unsigned long long frameSize = ZSTD_getFrameContentSize(stored.Data(), stored.Size());
			if (frameSize != entry.Size)
				return Error("'{}' in '{}' is damaged: its compressed data does not declare {} bytes", entry.Path, name, entry.Size);
			try
			{
				bytes.Allocate(entry.Size);
			}
			catch (const std::bad_alloc&)
			{
				return Error("'{}' in '{}': not enough memory for {} bytes", entry.Path, name, entry.Size);
			}
			const size_t written = ZSTD_decompress(bytes.Data(), bytes.Size(), stored.Data(), stored.Size());
			if (ZSTD_isError(written) || written != entry.Size)
				return Error("'{}' in '{}' is damaged: {}", entry.Path, name, ZSTD_isError(written) ? ZSTD_getErrorName(written) : "it decompresses to another size");
		}
		if (Hash::XXH3(bytes.GetSpan()) != entry.Hash)
			return Error("'{}' in '{}' is damaged: its checksum does not match", entry.Path, name);
		return bytes;
	}

	PackageArchiveWriter::~PackageArchiveWriter()
	{
		if (m_Stream.is_open())
		{
			m_Stream.close();
			std::error_code ignored;
			std::filesystem::remove(m_Temporary, ignored);
		}
	}

	Result<void> PackageArchiveWriter::Begin(const std::filesystem::path& file, int compressionLevel)
	{
		m_File = file;
		m_Temporary = file;
		m_Temporary += fmt::format(".{:016x}.tmp", static_cast<uint64_t>(UUID()));
		m_Level = std::clamp(compressionLevel, 1, ZSTD_maxCLevel());
		m_Entries.clear();
		m_Stream.open(m_Temporary, std::ios::binary | std::ios::trunc);
		if (!m_Stream)
			return Error("cannot write '{}'", FileSystem::ToUTF8(m_Temporary));
		// The header is rewritten with the TOC's place at the end.
		m_Offset = 0;
		m_OriginalBytes = 0;
		return WriteBytes(MakeHeader(0, 0));
	}

	Result<void> PackageArchiveWriter::WriteBytes(std::span<const uint8_t> bytes)
	{
		m_Stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		if (!m_Stream)
			return Error("cannot write '{}'", FileSystem::ToUTF8(m_Temporary));
		m_Offset += bytes.size();
		return {};
	}

	Result<void> PackageArchiveWriter::Add(std::string_view path, std::span<const uint8_t> bytes, bool compress)
	{
		if (!m_Stream.is_open())
			return Error("the archive was not begun");
		if (!PackageArchive::IsValidEntryPath(path))
			return Error("'{}' is not a valid archive path", path);
		if (bytes.size() > PackageArchive::MaxEntrySize)
			return Error("'{}' is larger than an archive entry may be ({} bytes)", path, bytes.size());
		if (std::any_of(m_Entries.begin(), m_Entries.end(), [&](const PackageEntry& entry) { return entry.Path == path; }))
			return Error("'{}' is in the archive already", path);

		// Entries start on 16-byte boundaries.
		const std::array<uint8_t, EntryAlignment> zeros = {};
		if (const uint64_t padding = (EntryAlignment - m_Offset % EntryAlignment) % EntryAlignment; padding > 0)
		{
			if (Result<void> written = WriteBytes(std::span<const uint8_t>(zeros.data(), padding)); written.IsError())
				return written;
		}

		PackageEntry entry;
		entry.Path = std::string(path);
		entry.Offset = m_Offset;
		entry.Size = bytes.size();
		entry.Hash = Hash::XXH3(bytes);
		std::span<const uint8_t> stored = bytes;
		std::vector<uint8_t> compressed;
		if (compress && !bytes.empty())
		{
			compressed.resize(ZSTD_compressBound(bytes.size()));
			const size_t size = ZSTD_compress(compressed.data(), compressed.size(), bytes.data(), bytes.size(), m_Level);
			if (ZSTD_isError(size))
				return Error("cannot compress '{}': {}", path, ZSTD_getErrorName(size));
			// Worth it only when it saves at least 5 % (and within the ratio readers accept, which zstd's
			// output never passes).
			if (size < bytes.size() - bytes.size() / 20 && bytes.size() / PackageArchive::MaxCompressionRatio <= size)
			{
				compressed.resize(size);
				stored = compressed;
				entry.Compression = PackageCompression::Zstd;
			}
		}
		entry.StoredSize = stored.size();
		if (Result<void> written = WriteBytes(stored); written.IsError())
			return written;
		m_OriginalBytes += bytes.size();
		m_Entries.push_back(std::move(entry));
		return {};
	}

	Result<void> PackageArchiveWriter::Finish()
	{
		if (!m_Stream.is_open())
			return Error("the archive was not begun");
		std::sort(m_Entries.begin(), m_Entries.end(), [](const PackageEntry& left, const PackageEntry& right) { return left.Path < right.Path; });
		BinaryWriter toc;
		toc.WriteU32(static_cast<uint32_t>(m_Entries.size()));
		for (const PackageEntry& entry : m_Entries)
		{
			toc.WriteU16(static_cast<uint16_t>(entry.Path.size()));
			toc.WriteBytes(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(entry.Path.data()), entry.Path.size()));
			toc.WriteU64(entry.Offset);
			toc.WriteU64(entry.StoredSize);
			toc.WriteU64(entry.Size);
			toc.WriteU8(static_cast<uint8_t>(entry.Compression));
			toc.WriteU64(entry.Hash);
		}
		const uint64_t tocOffset = m_Offset;
		const uint64_t tocSize = toc.GetSize();
		if (Result<void> written = WriteBytes(toc.GetBytes()); written.IsError())
			return written;
		BinaryWriter footer;
		footer.WriteU64(Hash::XXH3(toc.GetBytes()));
		footer.WriteU64(m_Offset + FooterSize);
		footer.WriteBytes(EndMagic);
		if (Result<void> written = WriteBytes(footer.GetBytes()); written.IsError())
			return written;

		const std::vector<uint8_t> header = MakeHeader(tocOffset, tocSize);
		m_Stream.seekp(0);
		m_Stream.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
		m_Stream.close();
		if (!m_Stream)
			return Error("cannot write '{}'", FileSystem::ToUTF8(m_Temporary));
		std::error_code error;
		std::filesystem::rename(m_Temporary, m_File, error);
		if (error)
		{
			const std::string message = error.message();
			std::filesystem::remove(m_Temporary, error);
			return Error("cannot write '{}': {}", FileSystem::ToUTF8(m_File), message);
		}
		return {};
	}

}
