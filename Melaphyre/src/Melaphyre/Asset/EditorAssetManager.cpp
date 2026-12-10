#include "mppch.h"
#include "EditorAssetManager.h"

#include "Melaphyre/Asset/AssetMeta.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"

#include <numeric>

namespace Melaphyre {

	namespace {

		constexpr std::string_view CacheFileName = "AssetDatabase.yaml";
		constexpr std::string_view ImportCacheFolderName = "ImportCache";

		uint64_t HashText(std::string_view text)
		{
			return Hash::FNV1a64(text);
		}

		std::vector<AssetHandle> GetRecordHandles(const AssetRecord& record)
		{
			std::vector<AssetHandle> handles = { record.Handle };
			for (const SubAssetEntry& entry : record.SubAssets)
				handles.push_back(entry.Handle);
			return handles;
		}

		std::string WithoutMetaExtension(std::string_view metaPath)
		{
			return std::string(metaPath.substr(0, metaPath.size() - std::string_view(".meta").size()));
		}

		// Two paths name the same file (on case-insensitive file systems, a case-only difference).
		bool IsSameFile(const std::filesystem::path& left, const std::filesystem::path& right)
		{
			std::error_code error;
			return std::filesystem::equivalent(left, right, error) && !error;
		}

	}

	EditorAssetManager::EditorAssetManager(const EditorAssetManagerSpecification& specification)
		: AssetManagerBase(specification.ProjectDirectory, specification.HandleSeed), m_Specification(specification), m_AssetDirectory((m_ProjectDirectory / specification.AssetDirectory).lexically_normal()), m_Watcher(m_AssetDirectory)
	{
		Result<std::string> prefix = AssetPath::Normalize(AssetPath::ToGenericUTF8(specification.AssetDirectory));
		m_AssetPrefix = (prefix ? *prefix : std::string("Assets")) + "/";
		if (specification.UseImportCache)
			SetArtifactCache(CreateRef<ImportArtifactCache>(m_ProjectDirectory / "Library" / ImportCacheFolderName, specification.ImportCacheMaxBytes));
	}

	EditorAssetManager::~EditorAssetManager()
	{
		m_Watcher.Stop();
		if (m_CacheDirty)
			SaveCache();
	}

	AssetScanResult EditorAssetManager::Scan()
	{
		MP_PROFILE_FUNCTION();

		AssetScanResult result;
		if (Result<void> created = FileSystem::CreateDirectories(m_AssetDirectory); created.IsError())
		{
			MP_CORE_ERROR("Cannot scan the assets: {}", created.GetError());
			return result;
		}
		m_Cache.Load(m_ProjectDirectory / "Library" / CacheFileName);

		const std::optional<FileSnapshot> listed = AssetFileWatcher::SnapshotDirectory(m_AssetDirectory);
		if (!listed)
		{
			// A partial listing would look like deleted files: change nothing.
			MP_CORE_ERROR("Cannot scan '{}': the folder could not be listed completely", FileSystem::ToUTF8(m_AssetDirectory));
			return result;
		}
		const FileSnapshot& snapshot = *listed;
		struct Candidate
		{
			AssetRecord Record;
			const AssetImporter* Importer = nullptr;
			int64_t MetaTime = std::numeric_limits<int64_t>::max(); // new metas claim handles last
			bool NeedsWrite = false;
			bool NeedsRefresh = false;
			bool Changed = false; // the file's content differs from the last scan
			bool Frozen = false;  // its .meta could not be read: neither refreshed nor written
		};
		std::vector<Candidate> candidates;

		for (const auto& [relative, stamp] : snapshot)
		{
			if (AssetPath::IsMetaFile(relative))
				continue;
			const std::string path = m_AssetPrefix + relative;
			const AssetImporter* importer = AssetImporterRegistry::FindByExtension(AssetPath::GetExtension(path));
			if (!importer)
			{
				result.Skipped++;
				continue;
			}

			Candidate candidate;
			candidate.Importer = importer;
			ReadMetaResult meta = ReadMeta(path, *importer);
			if (meta.NewerVersion)
			{
				result.Failed++;
				continue;
			}
			if (meta.ReadFailed)
			{
				// Keep what is known about the file until its .meta can be read again.
				result.Failed++;
				const AssetRecord* known = m_Registry.FindByExactPath(path);
				if (!known)
					continue;
				candidate.Record = *known;
				candidate.MetaTime = std::numeric_limits<int64_t>::min();
				candidate.Frozen = true;
				candidates.push_back(std::move(candidate));
				continue;
			}
			if (meta.Record)
			{
				candidate.Record = std::move(*meta.Record);
				candidate.NeedsWrite = meta.NeedsWrite;
				// A repaired .meta may have lost sub-asset entries: rebuild the table from the file.
				candidate.NeedsRefresh = candidate.Record.ImporterVersion < importer->GetVersion() || candidate.Record.ImporterName != importer->GetName() ||
					(meta.NeedsWrite && importer->HasSubAssets());
				if (const auto metaStamp = snapshot.find(relative + ".meta"); metaStamp != snapshot.end())
					candidate.MetaTime = metaStamp->second.Time;
			}
			else
			{
				candidate.Record = CreateRecord(path, *importer);
				candidate.NeedsWrite = true;
				candidate.NeedsRefresh = true;
				result.CreatedMetas++;
				if (meta.Corrupt)
					result.CorruptMetas++;
			}
			candidates.push_back(std::move(candidate));
		}

		// Duplicate handles (a file copied together with its .meta): the older .meta keeps the
		// handle (ties: the smaller path), the others get new ones.
		std::vector<size_t> order(candidates.size());
		std::iota(order.begin(), order.end(), size_t(0));
		std::stable_sort(order.begin(), order.end(), [&](size_t left, size_t right) {
			if (candidates[left].MetaTime != candidates[right].MetaTime)
				return candidates[left].MetaTime < candidates[right].MetaTime;
			return candidates[left].Record.Path < candidates[right].Record.Path;
		});
		std::unordered_map<AssetHandle, std::string> owners;
		const std::function<bool(AssetHandle)> isUsed = [&](AssetHandle handle) { return owners.contains(handle) || IsBuiltinAssetHandle(handle); };
		for (size_t index : order)
		{
			Candidate& candidate = candidates[index];
			AssetRecord& record = candidate.Record;
			if (static_cast<uint64_t>(record.Handle) != 0 && owners.contains(record.Handle))
			{
				MP_CORE_WARN("'{}' and '{}' have the same handle {}; '{}' gets a new one", owners[record.Handle], record.Path, record.Handle, record.Path);
				result.DuplicateHandles++;
				record.Handle = 0;
			}
			if (static_cast<uint64_t>(record.Handle) == 0)
			{
				record.Handle = NewHandle(isUsed);
				candidate.NeedsWrite = true;
			}
			owners[record.Handle] = record.Path;
			for (SubAssetEntry& entry : record.SubAssets)
			{
				if (owners.contains(entry.Handle) || entry.Handle == record.Handle)
				{
					entry.Handle = NewHandle(isUsed);
					candidate.NeedsWrite = true;
				}
				owners[entry.Handle] = record.Path;
			}
		}

		// Content hashes of files that changed since the last scan (or were never seen), which also
		// tells which models need their sub-asset tables rebuilt.
		for (Candidate& candidate : candidates)
		{
			const std::string& path = candidate.Record.Path;
			const AssetDatabaseCache::Entry* cached = m_Cache.Find(path);
			const auto stamp = snapshot.find(path.substr(m_AssetPrefix.size()));
			bool changed = !cached;
			if (cached && (stamp == snapshot.end() || !(stamp->second == cached->Stamp)))
			{
				const std::optional<AssetDatabaseCache::Entry> current = AssetDatabaseCache::Measure(Absolute(path));
				changed = !current || current->Hash != cached->Hash;
				if (current)
					m_Cache.Set(path, *current);
			}
			else if (!cached)
				UpdateCacheEntry(path);
			candidate.Changed = changed;

			if (candidate.Frozen || !candidate.Importer->HasSubAssets() || !(changed || candidate.NeedsRefresh))
				continue;
			if (RefreshSubAssets(candidate.Record, *candidate.Importer, isUsed))
				candidate.NeedsWrite = true;
			for (const SubAssetEntry& entry : candidate.Record.SubAssets)
				owners[entry.Handle] = path;
		}

		for (Candidate& candidate : candidates)
		{
			if (!candidate.NeedsWrite || candidate.Frozen)
				continue;
			Result<bool> written = WriteMeta(candidate.Record);
			if (written.IsError())
				MP_CORE_ERROR("Cannot write the .meta of '{}': {}", candidate.Record.Path, written.GetError());
			else if (*written && candidate.MetaTime != std::numeric_limits<int64_t>::max())
				result.RewrittenMetas++;
		}

		// Orphans: .meta files whose asset is gone (folder .meta files from other tools are kept).
		for (const auto& [relative, stamp] : snapshot)
		{
			if (!AssetPath::IsMetaFile(relative))
				continue;
			// Exists() also finds the asset under another case (case-insensitive file systems) and
			// folders.
			const std::string target = WithoutMetaExtension(relative);
			if (snapshot.contains(target) || FileSystem::Exists(m_AssetDirectory / FileSystem::FromUTF8(target)))
				continue;
			std::error_code error;
			if (std::filesystem::remove(m_AssetDirectory / FileSystem::FromUTF8(relative), error))
			{
				MP_CORE_INFO("Deleted '{}{}': its asset no longer exists", m_AssetPrefix, relative);
				m_KnownMetaHashes.erase(m_AssetPrefix + relative);
				result.RemovedOrphanMetas++;
			}
		}

		// Register: assets that disappeared since the previous scan are removed.
		std::unordered_set<AssetHandle> previous;
		for (AssetHandle handle : GetAllAssets())
			previous.insert(handle);
		m_Registry.Clear();
		for (Candidate& candidate : candidates)
		{
			if (Result<void> added = m_Registry.Add(candidate.Record); added.IsError())
			{
				MP_CORE_ERROR("Cannot register '{}': {}", candidate.Record.Path, added.GetError());
				result.Failed++;
				continue;
			}
			result.Registered++;
		}
		for (AssetHandle handle : previous)
		{
			if (!m_Registry.Contains(handle))
				ForgetAsset(handle);
		}
		// Files that exist again lose their missing or failed state; loaded assets whose files
		// changed while nobody watched are re-imported.
		for (const Candidate& candidate : candidates)
		{
			if (!m_Registry.FindRecord(candidate.Record.Handle))
				continue;
			bool loaded = false;
			for (AssetHandle handle : GetRecordHandles(candidate.Record))
			{
				const AssetState state = GetAssetState(handle);
				loaded = loaded || state == AssetState::Loaded;
				if (state == AssetState::Missing || state == AssetState::Failed)
				{
					UnloadAsset(handle);
					Notify(AssetEvent::Reloaded, handle);
				}
			}
			if (loaded && candidate.Changed)
				ReimportRecord(candidate.Record.Handle, false);
		}

		SaveCache();
		if (ImportArtifactCache* artifacts = GetArtifactCache())
		{
			artifacts->Measure();
			artifacts->TrimIfNeeded();
		}
		m_Watcher.Reset();
		if (m_Specification.WatchFiles && !m_Watcher.IsRunning())
			m_Watcher.Start(m_Specification.PollInterval);

		MP_CORE_INFO("Scanned '{}': {} assets, {} new .meta files, {} rewritten, {} orphans removed", FileSystem::ToUTF8(m_AssetDirectory), result.Registered, result.CreatedMetas, result.RewrittenMetas, result.RemovedOrphanMetas);
		return result;
	}

	void EditorAssetManager::Update()
	{
		MP_PROFILE_FUNCTION();

		std::vector<FileChange> changes = m_Watcher.TakeChanges();
		if (!changes.empty())
		{
			// Hashes and documents remembered earlier this frame may describe the old files.
			ClearImportCache();
			ProcessChanges(changes);
		}
		if (m_CacheDirty)
			SaveCache();
		if (ImportArtifactCache* artifacts = GetArtifactCache())
			artifacts->TrimIfNeeded();
		AssetManagerBase::Update();
	}

	void EditorAssetManager::PollFileChanges()
	{
		m_Watcher.Poll();
	}

	Result<AssetHandle> EditorAssetManager::ImportAsset(std::string_view path)
	{
		Result<std::string> normalized = NormalizeAssetPath(path);
		if (normalized.IsError())
			return Error(normalized.GetError());
		return RegisterFile(*normalized);
	}

	Result<void> EditorAssetManager::ReimportAsset(AssetHandle handle)
	{
		const AssetRecord* record = m_Registry.FindOwner(handle);
		if (!record)
			return Error("asset {} is not a project asset", handle);
		if (!FileSystem::Exists(Absolute(record->Path)))
			return Error("'{}' does not exist", record->Path);
		ReimportRecord(record->Handle, true);
		return {};
	}

	Result<AssetHandle> EditorAssetManager::CreateAsset(std::string_view path, std::string_view contents)
	{
		Result<std::string> normalized = NormalizeAssetPath(path);
		if (normalized.IsError())
			return Error(normalized.GetError());
		const std::filesystem::path file = Absolute(*normalized);
		if (FileSystem::Exists(file))
			return Error("'{}' already exists", *normalized);
		if (Result<void> created = FileSystem::CreateDirectories(file.parent_path()); created.IsError())
			return Error(created.GetError());
		if (Result<void> written = FileSystem::WriteTextAtomic(file, contents); written.IsError())
			return Error(written.GetError());
		return RegisterFile(*normalized);
	}

	Result<void> EditorAssetManager::MoveAsset(std::string_view from, std::string_view to)
	{
		Result<std::string> source = NormalizeAssetPath(from);
		if (source.IsError())
			return Error(source.GetError());
		Result<std::string> target = NormalizeAssetPath(to);
		if (target.IsError())
			return Error(target.GetError());
		const AssetRecord* record = m_Registry.FindByExactPath(*source);
		if (!record)
			return Error("'{}' is not a registered asset", *source);
		if (*source == *target)
			return {};
		if (AssetPath::GetExtension(*source) != AssetPath::GetExtension(*target))
			return Error("moving '{}' to '{}' would change its type", *source, *target);

		const std::filesystem::path sourceFile = Absolute(*source);
		const std::filesystem::path targetFile = Absolute(*target);
		const std::filesystem::path sourceMeta = Absolute(AssetPath::GetMetaPath(*source));
		const std::filesystem::path targetMeta = Absolute(AssetPath::GetMetaPath(*target));
		// A case-only rename names the same file on case-insensitive file systems.
		if (FileSystem::Exists(targetFile) && !IsSameFile(sourceFile, targetFile))
			return Error("'{}' already exists", *target);

		const AssetHandle handle = record->Handle;
		// A deleted file still registered at the target (missing) gives its path up.
		if (const AssetRecord* stale = m_Registry.FindByExactPath(*target); stale && stale->Handle != handle)
		{
			UnregisterRecord(stale->Handle);
			std::error_code ignored;
			std::filesystem::remove(targetMeta, ignored);
			m_KnownMetaHashes.erase(AssetPath::GetMetaPath(*target));
		}

		if (Result<void> created = FileSystem::CreateDirectories(targetFile.parent_path()); created.IsError())
			return Error(created.GetError());
		std::error_code error;
		std::filesystem::rename(sourceFile, targetFile, error);
		if (error)
			return Error("cannot move '{}' to '{}': {}", *source, *target, error.message());
		std::error_code metaError;
		std::filesystem::rename(sourceMeta, targetMeta, metaError);

		if (Result<void> renamed = RenameRecord(handle, *target); renamed.IsError())
		{
			// Put the files back so the disk and the database agree.
			std::error_code rollback;
			std::filesystem::rename(targetFile, sourceFile, rollback);
			if (!metaError)
				std::filesystem::rename(targetMeta, sourceMeta, rollback);
			return Error(renamed.GetError());
		}
		if (metaError)
		{
			MP_CORE_WARN("'{}': its .meta could not be moved ({}); it was rewritten", *target, metaError.message());
			if (Result<bool> written = WriteMeta(*m_Registry.FindRecord(handle)); written.IsError())
				MP_CORE_ERROR("Cannot write the .meta of '{}': {}", *target, written.GetError());
		}
		return {};
	}

	Result<AssetHandle> EditorAssetManager::DuplicateAsset(std::string_view path, std::string_view newPath)
	{
		Result<std::string> source = NormalizeAssetPath(path);
		if (source.IsError())
			return Error(source.GetError());
		Result<std::string> target = NormalizeAssetPath(newPath);
		if (target.IsError())
			return Error(target.GetError());
		const AssetRecord* record = m_Registry.FindByExactPath(*source);
		if (!record)
			return Error("'{}' is not a registered asset", *source);
		if (FileSystem::Exists(Absolute(*target)))
			return Error("'{}' already exists", *target);
		const ImportSettings settings = record->Settings;

		if (Result<void> created = FileSystem::CreateDirectories(Absolute(*target).parent_path()); created.IsError())
			return Error(created.GetError());
		std::error_code error;
		std::filesystem::copy_file(Absolute(*source), Absolute(*target), error);
		if (error)
			return Error("cannot copy '{}' to '{}': {}", *source, *target, error.message());
		Result<AssetHandle> copy = RegisterFile(*target);
		if (copy.IsError())
			return copy;
		// The copy imports like the original.
		if (Result<void> copied = SetImportSettings(*copy, settings); copied.IsError())
			MP_CORE_WARN("'{}': the import settings of '{}' could not be copied: {}", *target, *source, copied.GetError());
		return copy;
	}

	Result<void> EditorAssetManager::DeleteAsset(std::string_view path)
	{
		Result<std::string> normalized = NormalizeAssetPath(path);
		if (normalized.IsError())
			return Error(normalized.GetError());
		const AssetRecord* record = m_Registry.FindByExactPath(*normalized);
		if (!record)
			return Error("'{}' is not a registered asset", *normalized);

		std::error_code error;
		std::filesystem::remove(Absolute(*normalized), error);
		if (error)
			return Error("cannot delete '{}': {}", *normalized, error.message());
		std::filesystem::remove(Absolute(AssetPath::GetMetaPath(*normalized)), error);
		m_KnownMetaHashes.erase(AssetPath::GetMetaPath(*normalized));
		UnregisterRecord(record->Handle);
		return {};
	}

	Result<void> EditorAssetManager::SetImportSettings(AssetHandle handle, ImportSettings settings)
	{
		const AssetRecord* found = m_Registry.FindOwner(handle);
		if (!found)
			return Error("asset {} is not a project asset", handle);
		AssetRecord record = *found;
		const AssetImporter* importer = AssetImporterRegistry::FindForFile(record.Path, record.Type);
		if (!importer)
			return Error("'{}': no importer is registered for {} assets", record.Path, AssetTypeToString(record.Type));

		std::vector<std::string> warnings;
		settings.Normalize(importer->GetSettingsSchema(), &warnings);
		for (const std::string& warning : warnings)
			MP_CORE_WARN("'{}': {}", record.Path, warning);
		record.Settings = std::move(settings);
		if (Result<bool> written = WriteMeta(record); written.IsError())
			return Error(written.GetError());
		if (Result<void> registered = RegisterRecord(record); registered.IsError())
			return registered;
		ReimportRecord(record.Handle, true);
		return {};
	}

	std::vector<AssetHandle> EditorAssetManager::GetDependents(AssetHandle handle) const
	{
		std::vector<AssetHandle> dependents;
		const AssetRecord* record = m_Registry.FindOwner(handle);
		if (!record)
			return dependents;
		for (const std::string& path : m_Dependencies.GetDependents(record->Path))
		{
			if (const AssetRecord* dependent = m_Registry.FindByExactPath(path))
				dependents.push_back(dependent->Handle);
		}
		return dependents;
	}

	Result<void> EditorAssetManager::WriteRegistry(const std::filesystem::path& file) const
	{
		return m_Registry.SaveToFile(file);
	}

	Result<std::vector<uint8_t>> EditorAssetManager::CookAsset(AssetHandle handle)
	{
		const AssetRecord* found = m_Registry.FindOwner(handle);
		if (!found)
			return Error("asset {} is not registered", handle);
		const AssetRecord record = *found;
		const SubAssetEntry* entry = record.Handle == handle ? nullptr : record.FindSubAsset(handle);
		const AssetType type = entry ? entry->Type : record.Type;
		const AssetImporter* importer = AssetImporterRegistry::FindForFile(record.Path, record.Type);
		if (!importer)
			return Error("'{}': no importer is registered for {} assets", record.Path, AssetTypeToString(record.Type));
		ImportContext context = MakeImportContext(record, *importer, entry ? std::string_view(entry->Key) : std::string_view());
		FileHashMemo hashes;
		// Verified by Cook: a game can read it back (otherwise the export ships the source).
		Result<std::vector<uint8_t>> artifact = ImportPipeline::Cook(*importer, context, type, GetArtifactCache(), hashes);
		if (artifact.IsError())
			return Error("'{}{}{}': {}", record.Path, entry ? "#" : "", entry ? entry->Key : std::string(), artifact.GetError());
		return artifact;
	}

	void EditorAssetManager::OnImported(const AssetRecord& record, const ImportContext& context)
	{
		std::vector<std::string> dependencies;
		for (const std::filesystem::path& dependency : context.Dependencies)
		{
			if (std::optional<std::string> relative = AssetPath::MakeRelative(m_ProjectDirectory, dependency.lexically_normal()))
				dependencies.push_back(*relative);
		}
		m_Dependencies.AddDependencies(record.Path, dependencies);
	}

	Result<AssetHandle> EditorAssetManager::ResolveUnregisteredPath(std::string_view path) const
	{
		// A file an agent or tool has just written: register it now instead of waiting for the
		// watcher. Resolve() is const because IAssetReferenceResolver is; registering a file that
		// exists on disk only fills the database, and an EditorAssetManager is never a const object.
		const std::filesystem::path file = Absolute(path);
		if (!std::string_view(path).starts_with(m_AssetPrefix) || !FileSystem::Exists(file) || FileSystem::IsDirectory(file))
			return Error("no asset at '{}'", path);
		return const_cast<EditorAssetManager*>(this)->RegisterFile(std::string(path));
	}

	std::filesystem::path EditorAssetManager::Absolute(std::string_view projectPath) const
	{
		return AssetPath::ToAbsolute(m_ProjectDirectory, projectPath);
	}

	Result<std::string> EditorAssetManager::NormalizeAssetPath(std::string_view path) const
	{
		Result<std::string> normalized = AssetPath::Normalize(path);
		if (normalized.IsError())
			return normalized;
		if (!normalized->starts_with(m_AssetPrefix))
			return Error("'{}' is not inside {}", *normalized, m_AssetPrefix);
		if (AssetPath::IsIgnoredFileName(AssetPath::GetFileName(*normalized)))
			return Error("'{}' is a hidden, temporary or .meta file", *normalized);
		return normalized;
	}

	Result<std::string> EditorAssetManager::FindOnDiskPath(std::string_view path) const
	{
		std::string result;
		std::filesystem::path directory = m_ProjectDirectory;
		size_t start = 0;
		while (start < path.size())
		{
			const size_t end = std::min(path.find('/', start), path.size());
			const std::string_view segment = path.substr(start, end - start);
			start = end + 1;

			std::string exact;
			std::vector<std::string> folded;
			std::error_code error;
			for (std::filesystem::directory_iterator it(directory, error), last; !error && it != last; it.increment(error))
			{
				const std::string name = FileSystem::ToUTF8(it->path().filename());
				if (name == segment)
				{
					exact = name;
					break;
				}
				if (AssetPath::EqualsIgnoreCase(name, segment))
					folded.push_back(name);
			}
			if (exact.empty())
			{
				if (folded.size() != 1)
					return Error("'{}' does not exist", path);
				exact = folded.front();
			}
			result += result.empty() ? exact : "/" + exact;
			directory /= FileSystem::FromUTF8(exact);
		}
		if (result.empty())
			return Error("'{}' does not exist", path);
		return result;
	}

	EditorAssetManager::ReadMetaResult EditorAssetManager::ReadMeta(const std::string& assetPath, const AssetImporter& importer)
	{
		ReadMetaResult result;
		const std::string metaPath = AssetPath::GetMetaPath(assetPath);
		const std::filesystem::path metaFile = Absolute(metaPath);
		if (!FileSystem::Exists(metaFile))
			return result;

		Result<std::string> text = FileSystem::ReadText(metaFile);
		if (text.IsError())
		{
			// Locked by another program, for example: try again later, never start over.
			MP_CORE_ERROR("'{}' cannot be read ({}); the asset is left out for now", metaPath, text.GetError());
			result.ReadFailed = true;
			return result;
		}
		std::vector<std::string> warnings;
		bool newer = false;
		MetaReadOptions options;
		options.Warnings = &warnings;
		options.NewerVersion = &newer;
		Result<AssetRecord> record = AssetMetaSerializer::Deserialize(*text, options);
		if (record.IsError())
		{
			if (newer)
			{
				MP_CORE_ERROR("'{}': {}; the asset is left out", metaPath, record.GetError());
				result.NewerVersion = true;
				return result;
			}
			// Keep the unreadable file for the user and start over with a new handle.
			MP_CORE_WARN("'{}' is unreadable ({}); it was renamed to '{}.corrupt' and a new .meta was created", metaPath, record.GetError(), metaPath);
			std::error_code error;
			std::filesystem::rename(metaFile, Absolute(metaPath + ".corrupt"), error);
			result.Corrupt = true;
			return result;
		}

		m_KnownMetaHashes[metaPath] = HashText(*text);
		for (const std::string& warning : warnings)
			MP_CORE_WARN("'{}': {}", metaPath, warning);

		record->Path = assetPath;
		if (record->Type != importer.GetAssetType())
		{
			MP_CORE_WARN("'{}': the type {} was corrected to {}", metaPath, AssetTypeToString(record->Type), AssetTypeToString(importer.GetAssetType()));
			record->Type = importer.GetAssetType();
			record->SubAssets.clear();
		}
		std::vector<std::string> settingWarnings;
		record->Settings.Normalize(importer.GetSettingsSchema(), &settingWarnings);
		for (const std::string& warning : settingWarnings)
			MP_CORE_WARN("'{}': {}", metaPath, warning);
		if (!importer.HasSubAssets())
			record->SubAssets.clear();
		// Anything that does not read back to the same text (unknown keys, repaired values, old
		// formatting) is written again.
		result.NeedsWrite = AssetMetaSerializer::Serialize(*record) != *text;
		result.Record = std::move(*record);
		return result;
	}

	AssetRecord EditorAssetManager::CreateRecord(const std::string& assetPath, const AssetImporter& importer) const
	{
		AssetRecord record;
		record.Path = assetPath;
		record.Type = importer.GetAssetType();
		record.ImporterName = std::string(importer.GetName());
		record.ImporterVersion = importer.GetVersion();
		record.Settings = ImportSettings::FromSchema(importer.GetSettingsSchema());
		return record;
	}

	Result<bool> EditorAssetManager::WriteMeta(const AssetRecord& record)
	{
		const std::string metaPath = AssetPath::GetMetaPath(record.Path);
		const std::string text = AssetMetaSerializer::Serialize(record);
		const uint64_t hash = HashText(text);
		const auto known = m_KnownMetaHashes.find(metaPath);
		if (known != m_KnownMetaHashes.end() && known->second == hash && FileSystem::Exists(Absolute(metaPath)))
			return false;
		if (Result<void> written = FileSystem::WriteTextAtomic(Absolute(metaPath), text); written.IsError())
			return Error(written.GetError());
		m_KnownMetaHashes[metaPath] = hash;
		return true;
	}

	bool EditorAssetManager::RefreshSubAssets(AssetRecord& record, const AssetImporter& importer, const std::function<bool(AssetHandle)>& isUsed)
	{
		ImportContext context = MakeImportContext(record, importer, "");
		context.IsHandleUsed = isUsed;
		const Result<void> updated = importer.RunUpdateSubAssets(context);
		LogImportMessages(context);
		OnImported(record, context);
		if (updated.IsError())
		{
			MP_CORE_ERROR("'{}': {}", record.Path, updated.GetError());
			return false;
		}

		std::vector<SubAssetEntry> entries = std::move(context.SubAssets);
		std::sort(entries.begin(), entries.end(), [](const SubAssetEntry& left, const SubAssetEntry& right) { return left.Key < right.Key; });
		const bool changed = entries != record.SubAssets || record.ImporterVersion != importer.GetVersion() || record.ImporterName != importer.GetName();
		record.SubAssets = std::move(entries);
		record.ImporterName = std::string(importer.GetName());
		record.ImporterVersion = importer.GetVersion();
		return changed;
	}

	AssetHandle EditorAssetManager::NewHandle(const std::function<bool(AssetHandle)>& isUsed)
	{
		while (true)
		{
			const AssetHandle handle = GetHandleGenerator().GeneratePersistent();
			if (!isUsed(handle) && !IsHandleInUse(handle))
				return handle;
		}
	}

	Result<AssetHandle> EditorAssetManager::RegisterFile(const std::string& requestedPath)
	{
		Result<std::string> onDisk = FindOnDiskPath(requestedPath);
		if (onDisk.IsError())
			return Error(onDisk.GetError());
		const std::string& path = *onDisk;
		if (path != requestedPath)
			MP_CORE_WARN("Path case mismatch: '{}' is '{}' on disk", requestedPath, path);

		if (const AssetRecord* existing = m_Registry.FindByExactPath(path))
		{
			const AssetHandle handle = existing->Handle;
			RestoreRecord(handle);
			return handle;
		}

		const std::filesystem::path file = Absolute(path);
		if (FileSystem::IsDirectory(file))
			return Error("'{}' is a folder", path);
		const AssetImporter* importer = AssetImporterRegistry::FindByExtension(AssetPath::GetExtension(path));
		if (!importer)
			return Error("'{}': no importer handles '{}' files", path, AssetPath::GetExtension(path));

		ReadMetaResult meta = ReadMeta(path, *importer);
		if (meta.NewerVersion)
			return Error("'{}.meta' was written by a newer Melaphyre", path);
		if (meta.ReadFailed)
			return Error("'{}.meta' cannot be read", path);
		AssetRecord record = meta.Record ? std::move(*meta.Record) : CreateRecord(path, *importer);
		bool needsWrite = !meta.Record || meta.NeedsWrite;
		bool needsRefresh = !meta.Record || meta.NeedsWrite || record.ImporterVersion < importer->GetVersion();

		if (const AssetRecord* owner = static_cast<uint64_t>(record.Handle) != 0 ? m_Registry.FindOwner(record.Handle) : nullptr)
		{
			const std::filesystem::path ownerFile = Absolute(owner->Path);
			const bool sameFile = IsSameFile(ownerFile, file);
			if (owner->Handle == record.Handle && (sameFile || !FileSystem::Exists(ownerFile)))
			{
				// The handle's file is gone or is this file under another spelling: a move or rename
				// (with the .meta).
				const AssetHandle handle = owner->Handle;
				if (Result<void> renamed = RenameRecord(handle, path); renamed.IsError())
					return Error(renamed.GetError());
				return handle;
			}
			// Owned by a file that still exists: this file is a copy and gets new handles.
			MP_CORE_INFO("'{}' is a copy of '{}'; it gets new handles", path, owner->Path);
			record.Handle = 0;
			record.SubAssets.clear();
			needsRefresh = true;
		}

		const std::function<bool(AssetHandle)> isUsed = [this](AssetHandle handle) { return IsHandleInUse(handle); };
		if (static_cast<uint64_t>(record.Handle) == 0)
		{
			record.Handle = NewHandle(isUsed);
			needsWrite = true;
		}
		std::unordered_set<AssetHandle> seen = { record.Handle };
		for (SubAssetEntry& entry : record.SubAssets)
		{
			if (!seen.insert(entry.Handle).second || IsHandleInUse(entry.Handle))
			{
				entry.Handle = NewHandle(isUsed);
				seen.insert(entry.Handle);
				needsWrite = true;
			}
		}

		if (importer->HasSubAssets() && (needsRefresh || record.SubAssets.empty()))
			needsWrite = RefreshSubAssets(record, *importer, isUsed) || needsWrite;
		if (Result<void> valid = CheckRecordHandles(record, record.Handle); valid.IsError())
			return Error("'{}': {}", path, valid.GetError());
		UpdateCacheEntry(path);
		if (needsWrite)
		{
			if (Result<bool> written = WriteMeta(record); written.IsError())
				return Error("cannot write the .meta of '{}': {}", path, written.GetError());
		}
		if (Result<void> registered = RegisterRecord(record); registered.IsError())
			return Error(registered.GetError());
		m_CacheDirty = true;
		return record.Handle;
	}

	Result<void> EditorAssetManager::RegisterRecord(const AssetRecord& record)
	{
		const AssetRecord* previous = m_Registry.FindRecord(record.Handle);
		std::vector<AssetHandle> removed;
		if (previous)
		{
			for (const SubAssetEntry& entry : previous->SubAssets)
			{
				if (!record.FindSubAsset(entry.Handle))
					removed.push_back(entry.Handle);
			}
		}
		if (Result<void> added = m_Registry.Add(record); added.IsError())
			return Error("cannot register '{}': {}", record.Path, added.GetError());
		for (AssetHandle handle : removed)
			ForgetAsset(handle);
		// Forget remembered failures (for example "missing" from before the file existed).
		for (AssetHandle handle : GetRecordHandles(record))
		{
			if (GetAssetState(handle) != AssetState::Loaded)
				UnloadAsset(handle);
		}
		return {};
	}

	Result<void> EditorAssetManager::RenameRecord(AssetHandle handle, const std::string& newPath)
	{
		const AssetRecord* found = m_Registry.FindRecord(handle);
		if (!found)
			return Error("asset {} is not registered", handle);
		AssetRecord record = *found;
		const std::string oldPath = record.Path;
		record.Path = newPath;
		if (Result<void> added = m_Registry.Add(record); added.IsError())
			return Error("cannot move '{}' to '{}': {}", oldPath, newPath, added.GetError());
		m_Dependencies.Rename(oldPath, newPath);
		m_Cache.Rename(oldPath, newPath);
		// Jobs in flight read the old path: ask again with the new one.
		CancelImports(handle, true);
		if (const auto known = m_KnownMetaHashes.find(AssetPath::GetMetaPath(oldPath)); known != m_KnownMetaHashes.end())
		{
			const uint64_t hash = known->second;
			m_KnownMetaHashes.erase(known);
			m_KnownMetaHashes[AssetPath::GetMetaPath(newPath)] = hash;
		}
		RestoreRecord(handle);
		MP_CORE_INFO("'{}' moved to '{}'", oldPath, newPath);
		m_CacheDirty = true;
		return {};
	}

	void EditorAssetManager::RestoreRecord(AssetHandle handle)
	{
		const AssetRecord* found = m_Registry.FindRecord(handle);
		if (!found)
			return;
		const AssetRecord record = *found;
		const std::string metaPath = AssetPath::GetMetaPath(record.Path);
		if (FileSystem::Exists(Absolute(record.Path)) && !FileSystem::Exists(Absolute(metaPath)))
		{
			m_KnownMetaHashes.erase(metaPath);
			if (Result<bool> written = WriteMeta(record); written.IsError())
				MP_CORE_ERROR("Cannot write the .meta of '{}': {}", record.Path, written.GetError());
		}
		for (AssetHandle assetHandle : GetRecordHandles(record))
		{
			if (GetAssetState(assetHandle) == AssetState::Missing)
			{
				UnloadAsset(assetHandle);
				Notify(AssetEvent::Reloaded, assetHandle);
			}
		}
	}

	Result<void> EditorAssetManager::CheckRecordHandles(const AssetRecord& record, AssetHandle owner) const
	{
		std::unordered_set<AssetHandle> seen;
		for (AssetHandle handle : GetRecordHandles(record))
		{
			if (!IsPersistentAssetHandle(handle))
				return Error("{} is not a project asset handle", handle);
			if (!seen.insert(handle).second)
				return Error("handle {} is used twice", handle);
			const AssetRecord* other = m_Registry.FindOwner(handle);
			if (other && other->Handle != owner)
				return Error("handle {} belongs to '{}'", handle, other->Path);
		}
		return {};
	}

	void EditorAssetManager::UnregisterRecord(AssetHandle handle)
	{
		const AssetRecord* found = m_Registry.FindRecord(handle);
		if (!found)
			return;
		const AssetRecord record = *found;
		CancelImports(handle, false);
		m_Registry.Remove(handle);
		m_Dependencies.RemoveDependent(record.Path);
		m_Cache.Remove(record.Path);
		for (AssetHandle assetHandle : GetRecordHandles(record))
			ForgetAsset(assetHandle);
		m_CacheDirty = true;
	}

	void EditorAssetManager::MarkRecordMissing(AssetHandle handle)
	{
		const AssetRecord* record = m_Registry.FindRecord(handle);
		if (!record)
			return;
		MP_CORE_WARN("'{}' was deleted; references to it are missing", record->Path);
		CancelImports(handle, false);
		for (AssetHandle assetHandle : GetRecordHandles(*record))
		{
			SetAssetState(assetHandle, AssetState::Missing);
			Notify(AssetEvent::Removed, assetHandle);
		}
	}

	void EditorAssetManager::OnImportDefaultsChanged(const ImportDefaults& previous)
	{
		std::vector<AssetHandle> changed;
		for (const AssetRecord* record : m_Registry.GetRecords())
		{
			const AssetImporter* importer = AssetImporterRegistry::FindForFile(record->Path, record->Type);
			if (!importer)
				continue;
			ImportSettings before = record->Settings;
			ImportSettings after = record->Settings;
			importer->ApplyDefaults(before, previous);
			importer->ApplyDefaults(after, GetImportDefaults());
			if (before != after)
				changed.push_back(record->Handle);
		}
		for (AssetHandle handle : changed)
			ReimportRecord(handle, false);
	}

	void EditorAssetManager::ReimportRecord(AssetHandle handle, bool refreshSubAssets)
	{
		MP_PROFILE_FUNCTION();

		const AssetRecord* found = m_Registry.FindRecord(handle);
		if (!found)
			return;
		AssetRecord record = *found;
		const AssetImporter* importer = AssetImporterRegistry::FindForFile(record.Path, record.Type);
		if (!importer)
			return;
		// The file was just written: nothing remembered about it this frame holds.
		ClearImportCache();

		if (refreshSubAssets && importer->HasSubAssets())
		{
			const std::function<bool(AssetHandle)> isUsed = [this](AssetHandle candidate) { return IsHandleInUse(candidate); };
			if (RefreshSubAssets(record, *importer, isUsed))
			{
				if (Result<bool> written = WriteMeta(record); written.IsError())
					MP_CORE_ERROR("Cannot write the .meta of '{}': {}", record.Path, written.GetError());
				if (Result<void> registered = RegisterRecord(record); registered.IsError())
					MP_CORE_ERROR("{}", registered.GetError());
			}
		}
		UpdateCacheEntry(record.Path);
		m_CacheDirty = true;

		// Background imports (Docs/Design/AssetPipeline.md §3.2): a job in flight read the old file, so it
		// is cancelled and its first loads asked for again; loaded assets re-import on a worker and keep
		// their current object until the swap.
		CancelImports(record.Handle, true);
		const bool background = CanImportInBackground(record);
		for (AssetHandle assetHandle : GetRecordHandles(record))
		{
			const AssetState state = GetAssetState(assetHandle);
			if (state == AssetState::Unloaded || state == AssetState::Importing)
				continue;
			if (state != AssetState::Loaded)
			{
				// Failed or missing before: let the next GetAsset() try again.
				UnloadAsset(assetHandle);
				Notify(AssetEvent::Reloaded, assetHandle);
				continue;
			}
			if (background)
			{
				QueueImport(assetHandle);
				continue;
			}
			Result<Ref<Asset>> asset = ImportAssetObject(assetHandle);
			if (asset.IsError())
			{
				MP_CORE_ERROR("Re-import failed, the previous version stays loaded: {}", asset.GetError());
				continue;
			}
			ReplaceLoadedAsset(assetHandle, *asset);
		}
		if (background)
			MP_CORE_INFO("Re-importing '{}' in the background", record.Path);
		else
			MP_CORE_INFO("Re-imported '{}'", record.Path);
	}

	void EditorAssetManager::UpdateCacheEntry(const std::string& path)
	{
		if (std::optional<AssetDatabaseCache::Entry> entry = AssetDatabaseCache::Measure(Absolute(path)))
			m_Cache.Set(path, *entry);
	}

	void EditorAssetManager::SaveCache()
	{
		m_CacheDirty = false;
		if (Result<void> saved = m_Cache.Save(m_ProjectDirectory / "Library" / CacheFileName); saved.IsError())
			MP_CORE_WARN("Cannot save the asset database cache: {}", saved.GetError());
	}

	void EditorAssetManager::ProcessChanges(const std::vector<FileChange>& changes)
	{
		MP_PROFILE_FUNCTION();

		std::vector<std::string> added;
		std::vector<std::string> modified;
		std::vector<std::string> removed;
		std::vector<std::pair<std::string, bool>> metaChanges; // path, removed
		for (const FileChange& change : changes)
		{
			const std::string path = m_AssetPrefix + change.Path;
			if (AssetPath::IsMetaFile(path))
			{
				metaChanges.emplace_back(path, change.Type == FileChangeType::Removed);
				continue;
			}
			switch (change.Type)
			{
				case FileChangeType::Added: added.push_back(path); break;
				case FileChangeType::Modified: modified.push_back(path); break;
				case FileChangeType::Removed: removed.push_back(path); break;
			}
		}

		// Moves done outside the editor: the removal and the addition arrive in the same batch.
		std::unordered_set<std::string> consumed;
		for (const std::string& path : added)
		{
			if (const AssetRecord* existing = m_Registry.FindByExactPath(path))
			{
				// The file came back (an undone deletion) or was registered by the editor already.
				RestoreRecord(existing->Handle);
				continue;
			}
			if (!AssetImporterRegistry::FindByExtension(AssetPath::GetExtension(path)))
				continue;

			// Without a .meta: a removed file with the same size and time moved here.
			if (!FileSystem::Exists(Absolute(AssetPath::GetMetaPath(path))))
			{
				const AssetDatabaseCache::Entry* addedEntry = nullptr;
				std::optional<AssetDatabaseCache::Entry> measured = AssetDatabaseCache::Measure(Absolute(path));
				if (measured)
					addedEntry = &*measured;
				for (const std::string& candidate : removed)
				{
					const AssetDatabaseCache::Entry* removedEntry = m_Cache.Find(candidate);
					const AssetRecord* record = m_Registry.FindByExactPath(candidate);
					if (consumed.contains(candidate) || !record || !removedEntry || !addedEntry || removedEntry->Hash != addedEntry->Hash ||
						AssetPath::GetExtension(candidate) != AssetPath::GetExtension(path))
						continue;
					const AssetHandle handle = record->Handle;
					std::error_code error;
					std::filesystem::rename(Absolute(AssetPath::GetMetaPath(candidate)), Absolute(AssetPath::GetMetaPath(path)), error);
					if (Result<void> renamed = RenameRecord(handle, path); renamed.IsError())
					{
						MP_CORE_ERROR("{}", renamed.GetError());
						continue;
					}
					// RenameRecord wrote the .meta again if it could not be moved.
					consumed.insert(candidate);
					break;
				}
				if (m_Registry.FindByExactPath(path))
					continue;
			}

			Result<AssetHandle> registered = RegisterFile(path);
			if (registered.IsError())
			{
				MP_CORE_ERROR("Cannot import '{}': {}", path, registered.GetError());
				continue;
			}
			// RegisterFile renames the record when the .meta carries the handle of a removed file.
			for (const std::string& candidate : removed)
			{
				if (!m_Registry.FindByExactPath(candidate))
					consumed.insert(candidate);
			}
		}

		for (const std::string& path : removed)
		{
			if (consumed.contains(path))
				continue;
			if (const AssetRecord* record = m_Registry.FindByExactPath(path))
				MarkRecordMissing(record->Handle);
		}

		// Modified files and every file that depends on a changed file.
		std::vector<std::string> reimport;
		const auto queue = [&](const std::string& path) {
			if (std::find(reimport.begin(), reimport.end(), path) == reimport.end())
				reimport.push_back(path);
		};
		for (const std::string& path : modified)
		{
			if (m_Registry.FindByExactPath(path))
				queue(path);
		}
		for (const std::vector<std::string>* list : { &modified, &added, &removed })
		{
			for (const std::string& path : *list)
			{
				for (const std::string& dependent : m_Dependencies.GetDependents(path))
				{
					if (m_Registry.FindByExactPath(dependent))
						queue(dependent);
				}
			}
		}
		for (const std::string& path : reimport)
		{
			if (const AssetRecord* record = m_Registry.FindByExactPath(path); record && FileSystem::Exists(Absolute(path)))
				ReimportRecord(record->Handle, true);
		}

		for (const auto& [metaPath, metaRemoved] : metaChanges)
			ProcessMetaChange(metaPath, metaRemoved);
	}

	void EditorAssetManager::ProcessMetaChange(const std::string& metaPath, bool removed)
	{
		const std::string assetPath = WithoutMetaExtension(metaPath);
		const AssetRecord* found = m_Registry.FindByExactPath(assetPath);
		if (!found || !FileSystem::Exists(Absolute(assetPath)))
			return;
		const AssetRecord current = *found;

		if (removed || !FileSystem::Exists(Absolute(metaPath)))
		{
			// The asset is still there: write its .meta again so its handle survives.
			m_KnownMetaHashes.erase(metaPath);
			if (Result<bool> written = WriteMeta(current); written.IsError())
				MP_CORE_ERROR("Cannot restore '{}': {}", metaPath, written.GetError());
			else
				MP_CORE_INFO("Restored '{}' (it was deleted while its asset exists)", metaPath);
			return;
		}

		Result<std::string> text = FileSystem::ReadText(Absolute(metaPath));
		if (text.IsError())
			return;
		const auto known = m_KnownMetaHashes.find(metaPath);
		if (known != m_KnownMetaHashes.end() && known->second == HashText(*text))
			return; // our own write

		const AssetImporter* importer = AssetImporterRegistry::FindForFile(assetPath, current.Type);
		std::vector<std::string> warnings;
		bool newer = false;
		MetaReadOptions options;
		options.Warnings = &warnings;
		options.NewerVersion = &newer;
		Result<AssetRecord> edited = AssetMetaSerializer::Deserialize(*text, options);
		if (edited.IsError() || !importer)
		{
			MP_CORE_WARN("'{}' was edited but cannot be used ({}); the previous settings stay in effect", metaPath, edited.IsError() ? edited.GetError() : std::string("no importer"));
			return;
		}
		m_KnownMetaHashes[metaPath] = HashText(*text);
		for (const std::string& warning : warnings)
			MP_CORE_WARN("'{}': {}", metaPath, warning);

		AssetRecord record = current;
		record.Handle = edited->Handle;
		record.Settings = std::move(edited->Settings);
		record.Settings.Normalize(importer->GetSettingsSchema(), &warnings);
		if (importer->HasSubAssets())
		{
			// Edited handles of existing keys are taken; RefreshSubAssets adds and removes entries.
			for (const SubAssetEntry& entry : edited->SubAssets)
			{
				for (SubAssetEntry& existing : record.SubAssets)
				{
					if (existing.Key == entry.Key)
						existing.Handle = entry.Handle;
				}
			}
		}
		if (Result<void> valid = CheckRecordHandles(record, current.Handle); valid.IsError())
		{
			MP_CORE_WARN("'{}' was edited but cannot be used ({}); the previous settings stay in effect", metaPath, valid.GetError());
			return;
		}

		if (record.Handle != current.Handle)
		{
			// The handle was changed by hand: references to the old handle become missing.
			MP_CORE_WARN("'{}': the handle changed from {} to {}", metaPath, current.Handle, record.Handle);
			UnregisterRecord(current.Handle);
		}
		if (Result<bool> written = WriteMeta(record); written.IsError())
			MP_CORE_ERROR("Cannot write '{}': {}", metaPath, written.GetError());
		if (Result<void> registered = RegisterRecord(record); registered.IsError())
		{
			MP_CORE_ERROR("{}", registered.GetError());
			return;
		}
		ReimportRecord(record.Handle, true);
	}

}
