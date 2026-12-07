#pragma once

#include "Melaphyre/Asset/Cache/ImportArtifact.h"
#include "Melaphyre/Core/Result.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// The import cache of a project: one artifact file per import result under
	// Library/ImportCache/<xx>/<key>.mpa (Docs/Design/AssetPipeline.md §2). Artifacts are never trusted:
	// a damaged one is deleted and counted as rejected, and the caller imports again.
	//
	// Load() and Store() are thread-safe (background imports call them from workers); Measure(), Trim()
	// and Clear() belong to the main thread.
	class ImportArtifactCache
	{
	public:
		static constexpr std::string_view ArtifactExtension = ".mpa";
		static constexpr uint64_t DefaultMaxBytes = 4ull << 30;

		struct Statistics
		{
			uint64_t Hits = 0;
			uint64_t Misses = 0;
			uint64_t Writes = 0;
			uint64_t Rejected = 0;      // damaged artifacts deleted
			uint64_t WriteFailures = 0; // artifacts that could not be written (the imports still succeeded)
			uint64_t Uncacheable = 0;   // results beyond the artifact format's limits (imported every time)
		};

		struct Usage
		{
			uint64_t Artifacts = 0;
			uint64_t Bytes = 0;
		};

		ImportArtifactCache(std::filesystem::path directory, uint64_t maxBytes = DefaultMaxBytes);

		const std::filesystem::path& GetDirectory() const { return m_Directory; }
		std::filesystem::path GetArtifactPath(uint64_t key) const;

		// The artifact stored under `key` when its key text is exactly `keyText`, it holds a `type` and
		// `dependenciesCurrent` (optional) accepts its dependencies; std::nullopt otherwise (a miss). A
		// hit refreshes the file's time, which orders the least recently used for Trim().
		std::optional<ImportArtifact> Load(uint64_t key, std::string_view keyText, AssetType type, const std::function<bool(const std::vector<ArtifactDependency>&)>& dependenciesCurrent = {});
		// Writes the artifact (temporary file, then rename); failures are counted and logged as warnings.
		// One that would not read back (ImportArtifactFormat::EncodeVerified) is counted as Uncacheable.
		void Store(uint64_t key, const ImportArtifact& artifact);
		// Writes bytes ImportArtifactFormat::EncodeVerified returned.
		void StoreVerified(uint64_t key, std::span<const uint8_t> bytes);

		Statistics GetStatistics() const;
		uint64_t GetMaxBytes() const { return m_MaxBytes; }
		void SetMaxBytes(uint64_t maxBytes) { m_MaxBytes = maxBytes; }

		// Walks the folder: artifact count and bytes (also resets the running total Trim() compares).
		Usage Measure();
		// Whether artifacts written since the last Measure() may have pushed the folder over its limit.
		bool IsOverLimit() const { return m_ApproximateBytes.load() > m_MaxBytes; }
		// Deletes the least recently used artifacts until the folder holds at most `targetBytes`, and
		// temporary files older than an hour (left by crashes). Returns what is left.
		Result<Usage> Trim(uint64_t targetBytes);
		// Trim() to 80 % of the limit when the folder is over it.
		void TrimIfNeeded();
		// Deletes every artifact; returns what was deleted.
		Result<Usage> Clear();
	private:
		void Reject(const std::filesystem::path& file, std::string_view reason);
	private:
		std::filesystem::path m_Directory;
		uint64_t m_MaxBytes = DefaultMaxBytes;
		std::atomic<uint64_t> m_ApproximateBytes = 0;
		std::atomic<uint64_t> m_Hits = 0;
		std::atomic<uint64_t> m_Misses = 0;
		std::atomic<uint64_t> m_Writes = 0;
		std::atomic<uint64_t> m_Rejected = 0;
		std::atomic<uint64_t> m_WriteFailures = 0;
		std::atomic<uint64_t> m_Uncacheable = 0;
	};

}
