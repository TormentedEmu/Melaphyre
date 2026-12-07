#pragma once

#include "Melaphyre/Asset/Cache/ImportArtifactCache.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>

namespace Melaphyre {

	// Content hashes of files, remembered by (size, modification time) so the sub-assets of one model
	// hash the model once. Owners clear it when files may have changed within a timestamp tick (every
	// frame, and before processing file changes). Not thread-safe: one per thread or job.
	class FileHashMemo
	{
	public:
		struct Digest
		{
			uint64_t Size = 0;
			uint64_t Hash = 0;
		};

		// The size and XXH3-64 of a file's bytes; std::nullopt when it cannot be read.
		std::optional<Digest> Get(const std::filesystem::path& path);
		void Clear() { m_Entries.clear(); }
	private:
		struct Entry
		{
			uint64_t Size = 0;
			std::filesystem::file_time_type Time;
			uint64_t Hash = 0;
		};
		std::unordered_map<std::string, Entry> m_Entries;
	};

	// One import through the import cache (Docs/Design/AssetPipeline.md §2.5): builds the key from the
	// importer, settings, sub-asset table and the source's hash, returns the cached object on a hit
	// (replaying its messages and dependencies into the context) and imports and stores it on a miss.
	// Without a cache, or for importers and types that cannot be cached, it simply imports.
	class ImportPipeline
	{
	public:
		static Result<Ref<Asset>> Run(const AssetImporter& importer, ImportContext& context, AssetType expectedType, ImportArtifactCache* cache, FileHashMemo& hashes);
		// The encoded artifact of an import, from the cache or a fresh import (stored in the cache when it
		// can be): what exports ship as cooked data (§5.4). Fails for imports that report errors, read a
		// file twice with different contents, or whose artifact a game could not read back.
		static Result<std::vector<uint8_t>> Cook(const AssetImporter& importer, ImportContext& context, AssetType type, ImportArtifactCache* cache, FileHashMemo& hashes);

		// Whether imports of `type` by `importer` go through the cache.
		static bool IsCacheable(const AssetImporter& importer, AssetType type);
		// Every key line except the source's (format version, platform, importer, asset, settings,
		// sub-asset table). Games check cooked artifacts against it (§5.4).
		static std::string BuildKeyIdentity(const AssetImporter& importer, const ImportContext& context, AssetType type);
		static std::string BuildKeyText(std::string_view identity, uint64_t sourceSize, uint64_t sourceHash);
	};

}
