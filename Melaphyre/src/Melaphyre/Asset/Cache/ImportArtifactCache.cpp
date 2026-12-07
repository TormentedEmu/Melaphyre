#include "mppch.h"
#include "ImportArtifactCache.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/UUID.h"

namespace Melaphyre {

	namespace {

		constexpr std::string_view TemporaryExtension = ".tmp";
		constexpr auto StaleTemporaryAge = std::chrono::hours(1);

		struct CacheFile
		{
			std::filesystem::path Path;
			uint64_t Size = 0;
			std::filesystem::file_time_type Time;
			bool Temporary = false;
		};

		// Every artifact and temporary file under the cache folder; nullopt when the listing failed.
		std::optional<std::vector<CacheFile>> ListFiles(const std::filesystem::path& directory)
		{
			std::vector<CacheFile> files;
			std::error_code error;
			if (!std::filesystem::exists(directory, error))
				return files;
			std::filesystem::recursive_directory_iterator it(directory, std::filesystem::directory_options::skip_permission_denied, error);
			if (error)
				return std::nullopt;
			for (const std::filesystem::recursive_directory_iterator end; it != end; it.increment(error))
			{
				if (error)
					return std::nullopt;
				if (!it->is_regular_file(error) || error)
					continue;
				const std::filesystem::path& path = it->path();
				const std::string extension = FileSystem::ToUTF8(path.extension());
				const bool temporary = extension == TemporaryExtension;
				if (!temporary && extension != ImportArtifactCache::ArtifactExtension)
					continue;
				CacheFile file;
				file.Path = path;
				file.Size = it->file_size(error);
				file.Time = it->last_write_time(error);
				file.Temporary = temporary;
				if (!error)
					files.push_back(std::move(file));
				error.clear();
			}
			return files;
		}

	}

	ImportArtifactCache::ImportArtifactCache(std::filesystem::path directory, uint64_t maxBytes)
		: m_Directory(std::move(directory)), m_MaxBytes(maxBytes)
	{
	}

	std::filesystem::path ImportArtifactCache::GetArtifactPath(uint64_t key) const
	{
		const std::string name = fmt::format("{:016x}", key);
		return m_Directory / name.substr(0, 2) / (name + std::string(ArtifactExtension));
	}

	std::optional<ImportArtifact> ImportArtifactCache::Load(uint64_t key, std::string_view keyText, AssetType type, const std::function<bool(const std::vector<ArtifactDependency>&)>& dependenciesCurrent)
	{
		MP_PROFILE_FUNCTION();

		const std::filesystem::path file = GetArtifactPath(key);
		std::error_code error;
		const uint64_t size = std::filesystem::file_size(file, error);
		if (error)
		{
			m_Misses++;
			return std::nullopt;
		}
		if (size > ImportArtifactFormat::MaxArtifactSize)
		{
			Reject(file, "larger than any artifact may be");
			m_Misses++;
			return std::nullopt;
		}
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(file);
		if (bytes.IsError())
		{
			// Locked or vanished in between (another thread replacing it): a miss, not damage.
			m_Misses++;
			return std::nullopt;
		}

		const auto acceptKey = [keyText](std::string_view stored) { return stored == keyText; };
		ArtifactDecodeResult decoded = ImportArtifactFormat::Decode(bytes->GetSpan(), type, acceptKey, dependenciesCurrent);
		if (decoded.Status != ArtifactDecodeStatus::Ok)
		{
			if (decoded.Status == ArtifactDecodeStatus::Corrupt)
				Reject(file, decoded.Error);
			m_Misses++;
			return std::nullopt;
		}

		// The least recently used artifacts go first when the folder is trimmed.
		std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now(), error);
		m_Hits++;
		return std::move(decoded.Artifact);
	}

	void ImportArtifactCache::Store(uint64_t key, const ImportArtifact& artifact)
	{
		Result<std::vector<uint8_t>> encoded = ImportArtifactFormat::EncodeVerified(artifact);
		if (encoded.IsError())
		{
			// Not an error of the import: the asset simply imports from its source every time.
			m_Uncacheable++;
			MP_CORE_INFO("Import cache: not cached ({})", encoded.GetError());
			return;
		}
		StoreVerified(key, *encoded);
	}

	void ImportArtifactCache::StoreVerified(uint64_t key, std::span<const uint8_t> bytes)
	{
		MP_PROFILE_FUNCTION();

		const std::filesystem::path file = GetArtifactPath(key);
		const auto fail = [&](std::string_view reason) {
			m_WriteFailures++;
			MP_CORE_WARN("Import cache: cannot write '{}': {}", FileSystem::ToUTF8(file), reason);
		};
		if (Result<void> created = FileSystem::CreateDirectories(file.parent_path()); created.IsError())
			return fail(created.GetError());

		// No fsync: a write torn by a crash is caught by the artifact's length and checksum. The
		// temporary name is unique per writer, so concurrent stores of one key never mix bytes.
		std::filesystem::path temporary = file;
		temporary += fmt::format(".{:016x}{}", static_cast<uint64_t>(UUID()), TemporaryExtension);
		if (Result<void> written = FileSystem::WriteBinary(temporary, bytes); written.IsError())
		{
			std::error_code ignored;
			std::filesystem::remove(temporary, ignored);
			return fail(written.GetError());
		}
		std::error_code error;
		std::filesystem::rename(temporary, file, error);
		if (error)
		{
			std::error_code ignored;
			std::filesystem::remove(temporary, ignored);
			return fail(error.message());
		}
		m_Writes++;
		m_ApproximateBytes += bytes.size();
	}

	ImportArtifactCache::Statistics ImportArtifactCache::GetStatistics() const
	{
		Statistics statistics;
		statistics.Hits = m_Hits.load();
		statistics.Misses = m_Misses.load();
		statistics.Writes = m_Writes.load();
		statistics.Rejected = m_Rejected.load();
		statistics.WriteFailures = m_WriteFailures.load();
		statistics.Uncacheable = m_Uncacheable.load();
		return statistics;
	}

	ImportArtifactCache::Usage ImportArtifactCache::Measure()
	{
		Usage usage;
		if (const std::optional<std::vector<CacheFile>> files = ListFiles(m_Directory))
		{
			for (const CacheFile& file : *files)
			{
				if (file.Temporary)
					continue;
				usage.Artifacts++;
				usage.Bytes += file.Size;
			}
		}
		m_ApproximateBytes = usage.Bytes;
		return usage;
	}

	Result<ImportArtifactCache::Usage> ImportArtifactCache::Trim(uint64_t targetBytes)
	{
		MP_PROFILE_FUNCTION();

		std::optional<std::vector<CacheFile>> files = ListFiles(m_Directory);
		if (!files)
			return Error("cannot list '{}'", FileSystem::ToUTF8(m_Directory));

		const auto now = std::filesystem::file_time_type::clock::now();
		std::vector<CacheFile> artifacts;
		Usage usage;
		for (CacheFile& file : *files)
		{
			std::error_code error;
			if (file.Temporary)
			{
				if (now - file.Time > StaleTemporaryAge)
					std::filesystem::remove(file.Path, error);
				continue;
			}
			usage.Artifacts++;
			usage.Bytes += file.Size;
			artifacts.push_back(std::move(file));
		}
		// Oldest first (ties by path, so trimming is deterministic).
		std::sort(artifacts.begin(), artifacts.end(), [](const CacheFile& left, const CacheFile& right) {
			if (left.Time != right.Time)
				return left.Time < right.Time;
			return left.Path < right.Path;
		});
		for (const CacheFile& file : artifacts)
		{
			if (usage.Bytes <= targetBytes)
				break;
			std::error_code error;
			if (std::filesystem::remove(file.Path, error))
			{
				usage.Artifacts--;
				usage.Bytes -= file.Size;
			}
		}
		m_ApproximateBytes = usage.Bytes;
		return usage;
	}

	void ImportArtifactCache::TrimIfNeeded()
	{
		if (!IsOverLimit())
			return;
		const uint64_t target = m_MaxBytes / 5 * 4;
		if (Result<Usage> trimmed = Trim(target); trimmed.IsError())
			MP_CORE_WARN("Import cache: {}", trimmed.GetError());
		else
			MP_CORE_INFO("Import cache: trimmed to {} artifacts ({} bytes, limit {})", trimmed->Artifacts, trimmed->Bytes, m_MaxBytes);
	}

	Result<ImportArtifactCache::Usage> ImportArtifactCache::Clear()
	{
		MP_PROFILE_FUNCTION();

		std::optional<std::vector<CacheFile>> files = ListFiles(m_Directory);
		if (!files)
			return Error("cannot list '{}'", FileSystem::ToUTF8(m_Directory));
		Usage deleted;
		for (const CacheFile& file : *files)
		{
			std::error_code error;
			if (std::filesystem::remove(file.Path, error) && !file.Temporary)
			{
				deleted.Artifacts++;
				deleted.Bytes += file.Size;
			}
		}
		m_ApproximateBytes = 0;
		return deleted;
	}

	void ImportArtifactCache::Reject(const std::filesystem::path& file, std::string_view reason)
	{
		m_Rejected++;
		MP_CORE_WARN("Import cache: discarded '{}': {}", FileSystem::ToUTF8(file), reason);
		std::error_code error;
		std::filesystem::remove(file, error);
	}

}
