#pragma once

#include "Melaphyre/Asset/AssetDatabaseCache.h"
#include "Melaphyre/Asset/AssetDependencyGraph.h"
#include "Melaphyre/Asset/AssetFileWatcher.h"
#include "Melaphyre/Asset/AssetManager.h"

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	struct EditorAssetManagerSpecification
	{
		std::filesystem::path ProjectDirectory;
		std::filesystem::path AssetDirectory = "Assets"; // relative to ProjectDirectory
		// Tests pass a seed so new handles (and therefore .meta files) are reproducible.
		std::optional<uint64_t> HandleSeed;
		// Poll the asset directory on a background thread (hot reload). Without it, call
		// PollFileChanges() before Update() to look for changes.
		bool WatchFiles = true;
		std::chrono::milliseconds PollInterval = std::chrono::milliseconds(500);
		// Keep import results in Library/ImportCache (Docs/Design/AssetPipeline.md §2), trimmed to
		// ImportCacheMaxBytes (least recently used first).
		bool UseImportCache = true;
		uint64_t ImportCacheMaxBytes = ImportArtifactCache::DefaultMaxBytes;
	};

	struct AssetScanResult
	{
		size_t Registered = 0;     // source files known after the scan
		size_t CreatedMetas = 0;   // files that had no .meta (or an unreadable one)
		size_t RewrittenMetas = 0; // .meta files repaired, upgraded or given new sub-assets
		size_t RemovedOrphanMetas = 0;
		size_t CorruptMetas = 0;   // renamed to <name>.meta.corrupt and recreated
		size_t DuplicateHandles = 0;
		size_t Skipped = 0;        // files no importer handles
		size_t Failed = 0;         // files left out (meta from a newer engine, unreadable)
	};

	// The editor's asset database (Docs/Design/Assets.md §7.2): every file under the project's
	// Assets/ folder gets a .meta sidecar with a stable handle and import settings; sub-assets of
	// models get stable handles too. Assets import lazily, changed files hot-reload (polling), and
	// moves, copies and deletions keep references intact where possible.
	class EditorAssetManager : public AssetManagerBase
	{
	public:
		explicit EditorAssetManager(const EditorAssetManagerSpecification& specification);
		~EditorAssetManager() override;

		// Enumerates Assets/, reads or creates every .meta file, repairs duplicates and corrupt files,
		// deletes orphan .meta files, refreshes the sub-asset tables of changed models, and registers
		// everything. Called when the project opens; safe to call again.
		AssetScanResult Scan();
		// Processes the file changes found since the last call (re-imports, moves, additions,
		// removals, edited .meta files) and clears the per-frame import cache.
		void Update() override;
		// One synchronous poll of the file watcher (tests, or WatchFiles = false).
		void PollFileChanges();
		bool IsReadOnly() const override { return false; }

		// Registers a file under Assets/ (creating its .meta) and returns its handle; returns the
		// existing handle when it is registered already.
		Result<AssetHandle> ImportAsset(std::string_view path);
		// Re-imports a file (any of its handles): refreshes its sub-asset table and replaces every
		// loaded asset of the file. A failed import keeps the previous objects.
		Result<void> ReimportAsset(AssetHandle handle);
		// Writes a new file (atomically) and registers it.
		Result<AssetHandle> CreateAsset(std::string_view path, std::string_view contents);
		// Moves a file and its .meta; handles stay the same.
		Result<void> MoveAsset(std::string_view from, std::string_view to);
		// Copies a file; the copy gets new handles (also for its sub-assets).
		Result<AssetHandle> DuplicateAsset(std::string_view path, std::string_view newPath);
		// Deletes a file and its .meta; its assets are removed (AssetEvent::Removed).
		Result<void> DeleteAsset(std::string_view path);
		// Replaces a file's import settings (normalized), writes the .meta and re-imports.
		Result<void> SetImportSettings(AssetHandle handle, ImportSettings settings);

		// The assets whose files read the file of `handle` (a model's .bin or images).
		std::vector<AssetHandle> GetDependents(AssetHandle handle) const;
		// Writes AssetRegistry.yaml for an exported game (atomically).
		Result<void> WriteRegistry(const std::filesystem::path& file) const;
		// The encoded import artifact of a registered asset, from the import cache or a fresh import: the
		// cooked data an export ships (Docs/Design/AssetPipeline.md §5.4). Fails for assets whose importer
		// or type cannot be cached, and for imports that report errors.
		Result<std::vector<uint8_t>> CookAsset(AssetHandle handle);

		// "Assets/" (the asset directory's project-relative path with a trailing '/').
		const std::string& GetAssetPathPrefix() const { return m_AssetPrefix; }
	protected:
		void OnImported(const AssetRecord& record, const ImportContext& context) override;
		void OnImportDefaultsChanged(const ImportDefaults& previous) override;
		Result<AssetHandle> ResolveUnregisteredPath(std::string_view path) const override;
	private:
		struct ReadMetaResult
		{
			std::optional<AssetRecord> Record; // nullopt: no usable .meta
			bool NewerVersion = false;
			bool Corrupt = false;    // unparsable: renamed to .meta.corrupt
			bool ReadFailed = false; // exists but cannot be read now (locked by another program)
			bool NeedsWrite = false; // repaired or reformatted
		};

		std::filesystem::path Absolute(std::string_view projectPath) const;
		Result<std::string> NormalizeAssetPath(std::string_view path) const;
		// The path of an existing file with every segment in its on-disk case (file systems that
		// ignore case accept other spellings; the registry must not).
		Result<std::string> FindOnDiskPath(std::string_view path) const;
		ReadMetaResult ReadMeta(const std::string& assetPath, const AssetImporter& importer);
		AssetRecord CreateRecord(const std::string& assetPath, const AssetImporter& importer) const;
		// Writes the record's .meta unless the file already holds exactly that text; true when written.
		Result<bool> WriteMeta(const AssetRecord& record);
		// Rebuilds the record's sub-asset table from its file; true when the table changed.
		bool RefreshSubAssets(AssetRecord& record, const AssetImporter& importer, const std::function<bool(AssetHandle)>& isUsed);
		AssetHandle NewHandle(const std::function<bool(AssetHandle)>& isUsed);

		Result<AssetHandle> RegisterFile(const std::string& path);
		// Adds or replaces a record (removed sub-assets are forgotten, remembered failures cleared).
		Result<void> RegisterRecord(const AssetRecord& record);
		Result<void> RenameRecord(AssetHandle handle, const std::string& newPath);
		// A registered file that exists again: its .meta is written if missing, missing states end.
		void RestoreRecord(AssetHandle handle);
		// Handles of `record` are unique and not owned by any record other than `owner`.
		Result<void> CheckRecordHandles(const AssetRecord& record, AssetHandle owner) const;
		// Removes a record and sends AssetEvent::Removed for its loaded assets.
		void UnregisterRecord(AssetHandle handle);
		void MarkRecordMissing(AssetHandle handle);
		void ReimportRecord(AssetHandle handle, bool refreshSubAssets);
		void UpdateCacheEntry(const std::string& path);
		// Writes Library/AssetDatabase.yaml (Scan() does at once; other changes set m_CacheDirty and
		// are written at the end of Update() or on destruction).
		void SaveCache();

		void ProcessChanges(const std::vector<FileChange>& changes);
		void ProcessMetaChange(const std::string& metaPath, bool removed);
	private:
		EditorAssetManagerSpecification m_Specification;
		std::filesystem::path m_AssetDirectory; // absolute
		std::string m_AssetPrefix;              // "Assets/"
		AssetFileWatcher m_Watcher;
		AssetDependencyGraph m_Dependencies;
		AssetDatabaseCache m_Cache;
		std::unordered_map<std::string, uint64_t> m_KnownMetaHashes; // .meta path -> hash of the text we last read or wrote
		bool m_CacheDirty = false;
	};

}
