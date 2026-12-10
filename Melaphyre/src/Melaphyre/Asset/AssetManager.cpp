#include "mppch.h"
#include "AssetManager.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/Cache/ImportPipeline.h"
#include "Melaphyre/Asset/RuntimeAssetManager.h"
#include "Melaphyre/Core/FileSystem.h"

namespace Melaphyre {

	namespace {

		Ref<AssetManagerBase>& GetActiveStorage()
		{
			static Ref<AssetManagerBase> s_Active;
			return s_Active;
		}

		std::string_view SubAssetKind(AssetType type)
		{
			switch (type)
			{
				case AssetType::StaticMesh: return "Mesh";
				case AssetType::Material: return "Material";
				case AssetType::Texture2D: return "Texture";
				case AssetType::AnimationClip: return "Animation";
				default: return AssetTypeToString(type);
			}
		}

	}

	AssetManagerBase::AssetManagerBase(std::filesystem::path projectDirectory, std::optional<uint64_t> handleSeed)
		: m_ProjectDirectory(projectDirectory.empty() ? std::filesystem::path() : projectDirectory.lexically_normal()),
		  m_Handles(handleSeed ? AssetHandleGenerator(*handleSeed) : AssetHandleGenerator::CreateNondeterministic())
	{
		if (Result<std::filesystem::path> resources = FileSystem::GetResourcesDirectory(); resources.IsOk())
			m_ResourcesDirectory = *resources;
	}

	AssetManagerBase::~AssetManagerBase()
	{
		// Workers are cancelled and joined before anything they were given goes away.
		m_ImportQueue.reset();
	}

	Ref<Asset> AssetManagerBase::GetAsset(AssetHandle handle)
	{
		if (static_cast<uint64_t>(handle) == 0)
			return nullptr;
		if (IsMemoryAssetHandle(handle))
		{
			const auto it = m_MemoryAssets.find(handle);
			return it != m_MemoryAssets.end() ? it->second : nullptr;
		}

		if (const auto it = m_Loaded.find(handle); it != m_Loaded.end())
		{
			if (it->second.State != AssetState::Importing)
				return it->second.State == AssetState::Loaded ? it->second.Object : nullptr;
			// Wanted now: imported here; the background job's result for it will be ignored.
			DropImportRequest(handle);
		}

		if (IsBuiltinAssetHandle(handle))
		{
			Result<Ref<Asset>> asset = BuiltinAssets::Create(handle, m_ResourcesDirectory);
			if (asset.IsError())
			{
				MP_CORE_ERROR("Failed to create a built-in asset: {}", asset.GetError());
				m_Loaded[handle] = { nullptr, BuiltinAssets::Find(handle) ? AssetState::Failed : AssetState::Missing };
				return nullptr;
			}
			m_Loaded[handle] = { *asset, AssetState::Loaded };
			m_Versions[handle]++;
			m_Generation++;
			return *asset;
		}

		if (m_Registry.Contains(handle))
			return ImportRegisteredAsset(handle);

		MP_CORE_WARN("Asset {} does not exist", handle);
		m_Loaded[handle] = { nullptr, AssetState::Missing };
		return nullptr;
	}

	bool AssetManagerBase::IsAssetHandleValid(AssetHandle handle) const
	{
		if (IsMemoryAssetHandle(handle))
			return m_MemoryAssets.contains(handle);
		if (IsBuiltinAssetHandle(handle))
			return BuiltinAssets::Find(handle) != nullptr;
		return m_Registry.Contains(handle);
	}

	bool AssetManagerBase::IsAssetLoaded(AssetHandle handle) const
	{
		if (IsMemoryAssetHandle(handle))
			return m_MemoryAssets.contains(handle);
		const auto it = m_Loaded.find(handle);
		return it != m_Loaded.end() && it->second.State == AssetState::Loaded;
	}

	AssetType AssetManagerBase::GetAssetType(AssetHandle handle) const
	{
		if (IsMemoryAssetHandle(handle))
		{
			const auto it = m_MemoryAssets.find(handle);
			return it != m_MemoryAssets.end() ? it->second->GetAssetType() : AssetType::None;
		}
		if (const BuiltinAssetInfo* info = BuiltinAssets::Find(handle))
			return info->Type;
		const std::optional<AssetMetadata> metadata = m_Registry.GetMetadata(handle);
		return metadata ? metadata->Type : AssetType::None;
	}

	AssetState AssetManagerBase::GetAssetState(AssetHandle handle) const
	{
		if (IsMemoryAssetHandle(handle))
			return m_MemoryAssets.contains(handle) ? AssetState::Loaded : AssetState::Missing;
		if (const auto it = m_Loaded.find(handle); it != m_Loaded.end())
			return it->second.State;
		return IsAssetHandleValid(handle) ? AssetState::Unloaded : AssetState::Missing;
	}

	std::optional<AssetMetadata> AssetManagerBase::GetMetadata(AssetHandle handle) const
	{
		if (const BuiltinAssetInfo* info = BuiltinAssets::Find(handle))
		{
			AssetMetadata metadata;
			metadata.Handle = handle;
			metadata.Type = info->Type;
			metadata.Path = BuiltinAssets::GetReference(handle);
			metadata.Name = std::string(info->Name);
			return metadata;
		}
		if (IsMemoryAssetHandle(handle))
		{
			const auto it = m_MemoryAssets.find(handle);
			if (it == m_MemoryAssets.end())
				return std::nullopt;
			AssetMetadata metadata;
			metadata.Handle = handle;
			metadata.Type = it->second->GetAssetType();
			return metadata;
		}
		return m_Registry.GetMetadata(handle);
	}

	uint64_t AssetManagerBase::GetAssetVersion(AssetHandle handle) const
	{
		const auto it = m_Versions.find(handle);
		if (it != m_Versions.end())
			return it->second;
		return IsMemoryAssetHandle(handle) && m_MemoryAssets.contains(handle) ? 1 : 0;
	}

	std::vector<AssetHandle> AssetManagerBase::GetAllAssets(AssetType type) const
	{
		std::vector<AssetHandle> handles;
		for (const AssetRecord* record : m_Registry.GetRecords())
		{
			if (type == AssetType::None || record->Type == type)
				handles.push_back(record->Handle);
			for (const SubAssetEntry& entry : record->SubAssets)
			{
				if (type == AssetType::None || entry.Type == type)
					handles.push_back(entry.Handle);
			}
		}
		std::sort(handles.begin(), handles.end(), [](AssetHandle left, AssetHandle right) { return static_cast<uint64_t>(left) < static_cast<uint64_t>(right); });
		return handles;
	}

	Result<AssetHandle> AssetManagerBase::ResolveReference(std::string_view reference, AssetType expectedType) const
	{
		if (reference.empty())
			return Error("the reference is empty");

		AssetHandle handle = 0;
		AssetType type = AssetType::None;
		if (reference.starts_with(BuiltinAssets::ReferencePrefix))
		{
			const BuiltinAssetInfo* info = BuiltinAssets::Find(reference);
			if (!info)
				return Error("'{}' is not a built-in asset", reference);
			handle = info->Handle;
			type = info->Type;
		}
		else
		{
			// A file name may contain '#': the whole text as a path wins over a sub-asset selector.
			AssetReferenceParts parts = AssetPath::SplitReference(reference);
			if (!parts.SubAssetPart.empty())
			{
				if (Result<std::string> whole = AssetPath::Normalize(reference); whole.IsOk() && m_Registry.FindByExactPath(*whole))
					parts = { *whole, std::string() };
			}
			Result<std::string> path = AssetPath::Normalize(parts.FilePart);
			if (path.IsError())
				return Error(path.GetError());

			bool caseMismatch = false;
			Result<const AssetRecord*> found = m_Registry.FindByPath(*path, &caseMismatch);
			if (found.IsError())
				return Error(found.GetError());
			const AssetRecord* record = *found;
			if (!record)
			{
				Result<AssetHandle> registered = ResolveUnregisteredPath(*path);
				if (registered.IsError())
					return Error(registered.GetError());
				record = m_Registry.FindRecord(*registered);
				if (!record)
					return Error("no asset at '{}'", *path);
			}
			if (caseMismatch)
				MP_CORE_WARN("Path case mismatch: '{}' refers to '{}'", *path, record->Path);

			handle = record->Handle;
			type = record->Type;
			if (!parts.SubAssetPart.empty())
			{
				Result<SubAssetSelector> selector = AssetPath::ParseSubAsset(parts.SubAssetPart);
				if (selector.IsError())
					return Error(selector.GetError());

				const SubAssetEntry* match = nullptr;
				if (!selector->Key.empty())
					match = record->FindSubAsset(selector->Key);
				else
				{
					for (const SubAssetEntry& entry : record->SubAssets)
					{
						if (SubAssetKind(entry.Type) != selector->Kind || entry.Name != selector->Name)
							continue;
						if (match)
							return Error("'{}' has several {} sub-assets named '{}'; use a key such as '{}'", record->Path, selector->Kind, selector->Name, match->Key);
						match = &entry;
					}
				}
				if (!match)
					return Error("'{}' has no sub-asset '{}'", record->Path, parts.SubAssetPart);
				handle = match->Handle;
				type = match->Type;
			}
			else if (expectedType != AssetType::None && type != expectedType)
			{
				// "Assets/Models/Box.glb" for a mesh field: the file's only sub-asset of that type. Variants
				// ("Mesh0@LOD1", "Texture0@Linear") stand behind the sub-asset they vary.
				const SubAssetEntry* only = nullptr;
				size_t count = 0;
				for (const SubAssetEntry& entry : record->SubAssets)
				{
					if (entry.Type == expectedType && entry.Key.find('@') == std::string::npos)
					{
						only = &entry;
						count++;
					}
				}
				if (count == 1)
				{
					handle = only->Handle;
					type = only->Type;
				}
				else if (count > 1)
					return Error("'{}' has {} {} sub-assets; add '#' and a key, for example '{}#{}'", record->Path, count, AssetTypeToString(expectedType), record->Path, only->Key);
			}
		}

		if (expectedType != AssetType::None && type != expectedType)
			return Error("'{}' is a {}, expected a {}", reference, AssetTypeToString(type), AssetTypeToString(expectedType));
		return handle;
	}

	std::string AssetManagerBase::GetReferenceText(AssetHandle handle) const
	{
		if (IsBuiltinAssetHandle(handle))
			return BuiltinAssets::GetReference(handle);
		const AssetRecord* record = m_Registry.FindOwner(handle);
		if (!record)
			return {};
		if (record->Handle == handle)
			return record->Path;
		return fmt::format("{}#{}", record->Path, record->FindSubAsset(handle)->Key);
	}

	std::optional<AssetHandle> AssetManagerBase::Resolve(std::string_view reference, AssetType expectedType) const
	{
		Result<AssetHandle> handle = ResolveReference(reference, expectedType);
		if (handle.IsError())
		{
			MP_CORE_WARN("Asset reference '{}': {}", reference, handle.GetError());
			return std::nullopt;
		}
		return *handle;
	}

	AssetHandle AssetManagerBase::AddMemoryAsset(Ref<Asset> asset)
	{
		MP_CORE_ASSERT(asset, "AddMemoryAsset: null asset");
		AssetHandle handle = 0;
		do
			handle = m_Handles.GenerateMemory();
		while (m_MemoryAssets.contains(handle));
		asset->SetHandle(handle);
		m_MemoryAssets[handle] = std::move(asset);
		m_Versions[handle] = 1;
		m_Generation++;
		return handle;
	}

	bool AssetManagerBase::RemoveMemoryAsset(AssetHandle handle)
	{
		if (m_MemoryAssets.erase(handle) == 0)
			return false;
		m_Versions.erase(handle);
		Notify(AssetEvent::Removed, handle);
		return true;
	}

	void AssetManagerBase::MarkAssetModified(AssetHandle handle)
	{
		if (!IsAssetLoaded(handle))
			return;
		m_Versions[handle]++;
		m_Generation++;
		Notify(AssetEvent::Reloaded, handle);
	}

	uint64_t AssetManagerBase::AddListener(AssetEventCallback callback)
	{
		const uint64_t id = m_NextListenerID++;
		m_Listeners.emplace_back(id, std::move(callback));
		return id;
	}

	void AssetManagerBase::RemoveListener(uint64_t id)
	{
		std::erase_if(m_Listeners, [id](const auto& listener) { return listener.first == id; });
	}

	void AssetManagerBase::Update()
	{
		ApplyCompletedImports();
		SubmitImportRequests();
		ClearImportCache();
	}

	void AssetManagerBase::ClearImportCache()
	{
		m_ImportCache.Clear();
		m_FileHashes.Clear();
	}

	Result<Ref<Asset>> AssetManagerBase::ImportAssetObject(AssetHandle handle)
	{
		MP_PROFILE_FUNCTION();

		const AssetRecord* found = m_Registry.FindOwner(handle);
		if (!found)
			return Error("asset {} is not registered", handle);
		// A copy: importing may register files on demand, which changes the registry.
		const AssetRecord record = *found;
		const SubAssetEntry* entry = record.Handle == handle ? nullptr : record.FindSubAsset(handle);
		const std::string key = entry ? entry->Key : std::string();
		const AssetType expectedType = entry ? entry->Type : record.Type;
		const std::string label = entry ? fmt::format("{}#{}", record.Path, key) : record.Path;

		const AssetImporter* importer = AssetImporterRegistry::FindForFile(record.Path, record.Type);
		if (!importer)
			return Error("'{}': no importer is registered for {} assets", label, AssetTypeToString(record.Type));

		ImportContext context = MakeImportContext(record, *importer, key);
		Result<Ref<Asset>> result = Error("not imported");
		if (Ref<Asset> cooked = LoadCookedAsset(handle, *importer, context, expectedType))
			result = cooked;
		else
			result = ImportPipeline::Run(*importer, context, expectedType, m_ArtifactCache.get(), m_FileHashes);
		LogImportMessages(context);
		OnImported(record, context);

		if (result.IsError())
			return Error("'{}': {}", label, result.GetError());
		Ref<Asset> asset = *result;
		if (!asset || asset->GetAssetType() != expectedType)
			return Error("'{}': the {} importer produced a {}, expected a {}", label, importer->GetName(), asset ? AssetTypeToString(asset->GetAssetType()) : "null asset", AssetTypeToString(expectedType));
		asset->SetHandle(handle);
		return asset;
	}

	Ref<Asset> AssetManagerBase::ImportRegisteredAsset(AssetHandle handle)
	{
		Result<Ref<Asset>> asset = ImportAssetObject(handle);
		if (asset.IsError())
		{
			MP_CORE_ERROR("Failed to import {}", asset.GetError());
			SetAssetState(handle, AssetState::Failed);
			return nullptr;
		}
		m_Loaded[handle] = { *asset, AssetState::Loaded };
		m_Versions[handle]++;
		m_Generation++;
		return *asset;
	}

	ImportContext AssetManagerBase::MakeImportContext(const AssetRecord& record, const AssetImporter& importer, std::string_view subAssetKey)
	{
		ImportContext context;
		context.SourcePath = AssetPath::ToAbsolute(m_ProjectDirectory, record.Path);
		context.AssetPath = record.Path;
		context.ProjectDirectory = m_ProjectDirectory;
		context.Handle = record.Handle;
		context.Settings = record.Settings;
		std::vector<std::string> warnings;
		context.Settings.Normalize(importer.GetSettingsSchema(), &warnings);
		for (const std::string& warning : warnings)
			context.Warn("{}", warning);
		importer.ApplyDefaults(context.Settings, m_ImportDefaults);
		context.SubAssets = record.SubAssets;
		context.SubAssetKey = std::string(subAssetKey);
		context.Handles = IsReadOnly() ? nullptr : &m_Handles;
		context.IsHandleUsed = [this](AssetHandle handle) { return IsHandleInUse(handle); };
		context.Resolver = this;
		context.Cache = &m_ImportCache;
		context.AllowCompilation = !IsReadOnly();
		return context;
	}

	void AssetManagerBase::LogImportMessages(const ImportContext& context)
	{
		const std::string label = context.SubAssetKey.empty() ? context.AssetPath : fmt::format("{}#{}", context.AssetPath, context.SubAssetKey);
		for (const ImportMessage& message : context.Messages)
		{
			switch (message.Severity)
			{
				case ImportMessageSeverity::Info: MP_CORE_INFO("{}: {}", label, message.Text); break;
				case ImportMessageSeverity::Warning: MP_CORE_WARN("{}: {}", label, message.Text); break;
				case ImportMessageSeverity::Error: MP_CORE_ERROR("{}: {}", label, message.Text); break;
			}
		}
	}

	void AssetManagerBase::OnImported(const AssetRecord&, const ImportContext&)
	{
	}

	void AssetManagerBase::OnImportDefaultsChanged(const ImportDefaults&)
	{
	}

	void AssetManagerBase::SetImportDefaults(const ImportDefaults& defaults)
	{
		if (m_ImportDefaults == defaults)
			return;
		const ImportDefaults previous = m_ImportDefaults;
		m_ImportDefaults = defaults;
		OnImportDefaultsChanged(previous);
	}

	Ref<Asset> AssetManagerBase::LoadCookedAsset(AssetHandle, const AssetImporter&, ImportContext&, AssetType)
	{
		return nullptr;
	}

	Result<AssetHandle> AssetManagerBase::ResolveUnregisteredPath(std::string_view path) const
	{
		return Error("no asset at '{}'", path);
	}

	void AssetManagerBase::SetAssetState(AssetHandle handle, AssetState state)
	{
		LoadedAsset& loaded = m_Loaded[handle];
		loaded.State = state;
		if (state != AssetState::Loaded)
			loaded.Object = nullptr;
	}

	void AssetManagerBase::ReplaceLoadedAsset(AssetHandle handle, Ref<Asset> asset)
	{
		asset->SetHandle(handle);
		LoadedAsset& loaded = m_Loaded[handle];
		m_ReplacedAsset = std::move(loaded.Object);
		loaded = { std::move(asset), AssetState::Loaded };
		m_Versions[handle]++;
		m_Generation++;
		// A re-imported asset may have another type: mismatches are reported again.
		m_ReportedTypeMismatches.erase(handle);
		Notify(AssetEvent::Reloaded, handle);
		m_ReplacedAsset = nullptr;
	}

	bool AssetManagerBase::IsFirstTypeMismatch(AssetHandle handle, AssetType expected)
	{
		const uint64_t bit = uint64_t(1) << (static_cast<uint32_t>(expected) % 64u);
		uint64_t& reported = m_ReportedTypeMismatches[handle];
		const bool first = (reported & bit) == 0;
		reported |= bit;
		return first;
	}

	void AssetManagerBase::UnloadAsset(AssetHandle handle)
	{
		DropImportRequest(handle);
		m_Loaded.erase(handle);
	}

	void AssetManagerBase::ForgetAsset(AssetHandle handle)
	{
		DropImportRequest(handle);
		m_Loaded.erase(handle);
		m_ReportedTypeMismatches.erase(handle);
		Notify(AssetEvent::Removed, handle);
	}

	void AssetManagerBase::Notify(AssetEvent event, AssetHandle handle)
	{
		m_Generation++;
		// A copy: callbacks may add or remove listeners.
		const auto listeners = m_Listeners;
		for (const auto& [id, callback] : listeners)
			callback(event, handle);
	}

	bool AssetManagerBase::IsHandleInUse(AssetHandle handle) const
	{
		return IsBuiltinAssetHandle(handle) || m_MemoryAssets.contains(handle) || m_Registry.Contains(handle);
	}

	// --- Background imports (Docs/Design/AssetPipeline.md §3) --------------------------------------------

	Ref<Asset> AssetManagerBase::RequestAsset(AssetHandle handle)
	{
		if (const auto it = m_Loaded.find(handle); it != m_Loaded.end())
		{
			if (it->second.State == AssetState::Loaded)
				return it->second.Object;
			if (it->second.State == AssetState::Importing && m_SynchronousImports == 0)
				return nullptr;
		}
		else if (!IsMemoryAssetHandle(handle) && !IsBuiltinAssetHandle(handle))
		{
			const AssetRecord* record = m_Registry.FindOwner(handle);
			if (record && CanImportInBackground(*record))
			{
				m_Loaded[handle] = { nullptr, AssetState::Importing };
				QueueImport(handle);
				return nullptr;
			}
		}
		return GetAsset(handle);
	}

	void AssetManagerBase::SetImportThreads(uint32_t count)
	{
		if (count == GetImportThreads())
			return;
		// A re-import of a loaded asset is asked for again on the new workers, or runs here without any,
		// so its new version is not lost.
		std::vector<AssetHandle> reimports;
		for (const auto& [handle, sequence] : m_ImportingHandles)
		{
			if (GetAssetState(handle) == AssetState::Loaded)
				reimports.push_back(handle);
		}
		StopImports();
		if (count > 0)
			m_ImportQueue = CreateScope<AssetImportQueue>(count);
		std::sort(reimports.begin(), reimports.end(), [](AssetHandle left, AssetHandle right) { return static_cast<uint64_t>(left) < static_cast<uint64_t>(right); });
		for (AssetHandle handle : reimports)
		{
			if (!m_Registry.FindOwner(handle))
				continue;
			if (m_ImportQueue)
			{
				QueueImport(handle);
				continue;
			}
			Result<Ref<Asset>> asset = ImportAssetObject(handle);
			if (asset.IsError())
				MP_CORE_ERROR("Re-import failed, the previous version stays loaded: {}", asset.GetError());
			else
				ReplaceLoadedAsset(handle, *asset);
		}
	}

	void AssetManagerBase::StopImports()
	{
		m_ImportQueue.reset();
		m_PendingImports.clear();
		m_ImportRequests.clear();
		for (const auto& [handle, sequence] : m_ImportingHandles)
		{
			if (const auto loaded = m_Loaded.find(handle); loaded != m_Loaded.end() && loaded->second.State == AssetState::Importing)
				m_Loaded.erase(loaded);
		}
		m_ImportingHandles.clear();
	}

	uint32_t AssetManagerBase::GetImportThreads() const
	{
		return m_ImportQueue ? m_ImportQueue->GetThreadCount() : 0;
	}

	bool AssetManagerBase::HasPendingImports() const
	{
		return !m_ImportingHandles.empty() || (m_ImportQueue && !m_ImportQueue->IsIdle());
	}

	AssetImportStatus AssetManagerBase::GetImportStatus() const
	{
		AssetImportStatus status;
		status.Threads = GetImportThreads();
		status.Completed = m_ImportsCompleted;
		status.Failed = m_ImportsFailed;
		if (m_ImportQueue)
		{
			ImportQueueStatus queue = m_ImportQueue->GetStatus();
			status.Queued = queue.Queued;
			status.Running = queue.Running;
			status.Finished = queue.Finished;
			status.Files = std::move(queue.Files);
		}
		status.Requested = static_cast<uint32_t>(m_ImportRequests.size());
		for (const auto& [record, handles] : m_ImportRequests)
		{
			if (const AssetRecord* found = m_Registry.FindRecord(record))
				status.Files.push_back(found->Path);
		}
		return status;
	}

	bool AssetManagerBase::WaitForImports(std::chrono::milliseconds timeout)
	{
		MP_PROFILE_FUNCTION();

		if (m_ImportHolds > 0)
			return !HasPendingImports();
		const auto deadline = std::chrono::steady_clock::now() + timeout;
		SubmitImportRequests();
		ApplyCompletedImports();
		while (HasPendingImports())
		{
			const auto now = std::chrono::steady_clock::now();
			if (now >= deadline || !m_ImportQueue)
				return false;
			// Bounded waits: a job may finish between the check above and the wait.
			m_ImportQueue->WaitForCompletion(std::min(deadline, now + std::chrono::milliseconds(100)));
			SubmitImportRequests();
			ApplyCompletedImports();
		}
		return true;
	}

	AssetManagerBase::ScopedSynchronousImports::ScopedSynchronousImports(AssetManagerBase& manager)
		: m_Manager(manager)
	{
		// Re-imports in flight finish first, so what is drawn is the current version of every asset.
		m_Manager.WaitForImports(std::chrono::minutes(5));
		m_Manager.m_SynchronousImports++;
	}

	AssetManagerBase::ScopedSynchronousImports::~ScopedSynchronousImports()
	{
		m_Manager.m_SynchronousImports--;
	}

	bool AssetManagerBase::CanImportInBackground(const AssetRecord& record) const
	{
		if (!m_ImportQueue || m_SynchronousImports > 0)
			return false;
		const AssetImporter* importer = AssetImporterRegistry::FindForFile(record.Path, record.Type);
		return importer && importer->SupportsBackgroundImport();
	}

	void AssetManagerBase::QueueImport(AssetHandle handle)
	{
		const AssetRecord* record = m_Registry.FindOwner(handle);
		if (!record)
			return;
		auto request = std::find_if(m_ImportRequests.begin(), m_ImportRequests.end(), [&](const auto& entry) { return entry.first == record->Handle; });
		if (request == m_ImportRequests.end())
			request = m_ImportRequests.insert(m_ImportRequests.end(), { record->Handle, {} });
		std::vector<AssetHandle>& handles = request->second;
		if (std::find(handles.begin(), handles.end(), handle) == handles.end())
			handles.push_back(handle);
		// 0: requested; a job already running for it is superseded (its result is ignored).
		m_ImportingHandles[handle] = 0;
	}

	void AssetManagerBase::CancelImports(AssetHandle recordHandle, bool requeue)
	{
		std::vector<AssetHandle> handles;
		if (const auto requested = std::find_if(m_ImportRequests.begin(), m_ImportRequests.end(), [&](const auto& entry) { return entry.first == recordHandle; }); requested != m_ImportRequests.end())
		{
			handles = std::move(requested->second);
			m_ImportRequests.erase(requested);
		}
		for (auto it = m_PendingImports.begin(); it != m_PendingImports.end(); ++it)
		{
			if (it->second.Record != recordHandle)
				continue;
			it->second.Cancelled->store(true);
			for (AssetHandle handle : it->second.Handles)
			{
				const auto importing = m_ImportingHandles.find(handle);
				if (importing != m_ImportingHandles.end() && importing->second == it->first && std::find(handles.begin(), handles.end(), handle) == handles.end())
					handles.push_back(handle);
			}
		}
		for (AssetHandle handle : handles)
		{
			if (requeue && m_Registry.FindOwner(handle))
			{
				QueueImport(handle);
				continue;
			}
			m_ImportingHandles.erase(handle);
			if (const auto loaded = m_Loaded.find(handle); loaded != m_Loaded.end() && loaded->second.State == AssetState::Importing)
				m_Loaded.erase(loaded);
		}
	}

	void AssetManagerBase::SubmitImportRequests()
	{
		if (!m_ImportQueue || m_ImportRequests.empty())
			return;
		std::vector<std::pair<AssetHandle, std::vector<AssetHandle>>> requests = std::exchange(m_ImportRequests, {});
		for (auto& [recordHandle, handles] : requests)
		{
			const AssetRecord* record = m_Registry.FindRecord(recordHandle);
			const AssetImporter* importer = record ? AssetImporterRegistry::FindForFile(record->Path, record->Type) : nullptr;
			Scope<ImportJob> job = CreateScope<ImportJob>();
			std::vector<AssetHandle> submitted;
			if (record && importer)
			{
				job->Record = *record;
				job->Importer = importer;
				job->Cache = m_ArtifactCache;
				for (AssetHandle handle : handles)
				{
					const SubAssetEntry* entry = handle == record->Handle ? nullptr : record->FindSubAsset(handle);
					if (handle != record->Handle && !entry)
						continue;
					ImportJob::Item& item = job->Items.emplace_back();
					item.Handle = handle;
					item.ExpectedType = entry ? entry->Type : record->Type;
					item.Context = MakeImportContext(*record, *importer, entry ? std::string_view(entry->Key) : std::string_view());
					// Nothing of the main thread goes along (§3.1).
					item.Context.Resolver = nullptr;
					item.Context.Handles = nullptr;
					item.Context.IsHandleUsed = nullptr;
					item.Context.Cache = nullptr;
					submitted.push_back(handle);
				}
			}
			for (AssetHandle handle : handles)
			{
				if (std::find(submitted.begin(), submitted.end(), handle) != submitted.end())
					continue;
				// Gone since it was asked for: back to unknown.
				m_ImportingHandles.erase(handle);
				if (const auto loaded = m_Loaded.find(handle); loaded != m_Loaded.end() && loaded->second.State == AssetState::Importing)
					m_Loaded.erase(loaded);
			}
			if (submitted.empty())
				continue;
			PendingImport pending;
			pending.Record = recordHandle;
			pending.Handles = submitted;
			pending.Cancelled = job->Cancelled;
			const uint64_t sequence = m_ImportQueue->Submit(std::move(job));
			for (AssetHandle handle : submitted)
				m_ImportingHandles[handle] = sequence;
			m_PendingImports[sequence] = std::move(pending);
		}
	}

	void AssetManagerBase::ApplyCompletedImports()
	{
		if (!m_ImportQueue || m_ImportHolds > 0)
			return;
		for (Scope<ImportJob>& job : m_ImportQueue->TakeCompleted())
		{
			m_PendingImports.erase(job->Sequence);
			for (ImportJob::Item& item : job->Items)
				ApplyImport(*job, item);
		}
	}

	void AssetManagerBase::ApplyImport(ImportJob& job, ImportJob::Item& item)
	{
		// Superseded (asked for again, imported on the main thread meanwhile) or cancelled.
		const auto importing = m_ImportingHandles.find(item.Handle);
		if (importing == m_ImportingHandles.end() || importing->second != job.Sequence || job.Cancelled->load())
			return;
		m_ImportingHandles.erase(importing);
		if (!m_Registry.FindOwner(item.Handle))
			return;

		const std::string label = item.Context.SubAssetKey.empty() ? job.Record.Path : fmt::format("{}#{}", job.Record.Path, item.Context.SubAssetKey);
		LogImportMessages(item.Context);
		OnImported(job.Record, item.Context);
		const bool reimport = GetAssetState(item.Handle) == AssetState::Loaded;

		Result<Ref<Asset>>& object = item.Object;
		if (object.IsOk() && (!*object || (*object)->GetAssetType() != item.ExpectedType))
			object = Error("the {} importer produced a {}, expected a {}", job.Importer->GetName(), *object ? AssetTypeToString((*object)->GetAssetType()) : "null asset", AssetTypeToString(item.ExpectedType));
		if (object.IsError())
		{
			m_ImportsFailed++;
			if (reimport)
				MP_CORE_ERROR("Re-import failed, the previous version stays loaded: '{}': {}", label, object.GetError());
			else
			{
				MP_CORE_ERROR("Failed to import '{}': {}", label, object.GetError());
				SetAssetState(item.Handle, AssetState::Failed);
			}
			return;
		}

		m_ImportsCompleted++;
		if (reimport)
		{
			ReplaceLoadedAsset(item.Handle, *object);
			return;
		}
		(*object)->SetHandle(item.Handle);
		m_Loaded[item.Handle] = { *object, AssetState::Loaded };
		m_Versions[item.Handle]++;
		m_Generation++;
	}

	void AssetManagerBase::DropImportRequest(AssetHandle handle)
	{
		if (m_ImportingHandles.erase(handle) == 0)
			return;
		for (auto it = m_ImportRequests.begin(); it != m_ImportRequests.end(); ++it)
		{
			if (std::erase(it->second, handle) > 0)
			{
				if (it->second.empty())
					m_ImportRequests.erase(it);
				break;
			}
		}
		if (const auto loaded = m_Loaded.find(handle); loaded != m_Loaded.end() && loaded->second.State == AssetState::Importing)
			m_Loaded.erase(loaded);
	}

	void AssetManager::SetActive(Ref<AssetManagerBase> manager)
	{
		GetActiveStorage() = std::move(manager);
	}

	AssetManagerBase& AssetManager::GetActive()
	{
		return *GetActiveRef();
	}

	const Ref<AssetManagerBase>& AssetManager::GetActiveRef()
	{
		Ref<AssetManagerBase>& active = GetActiveStorage();
		if (!active)
			active = CreateRef<RuntimeAssetManager>(std::filesystem::path(), AssetRegistry());
		return active;
	}

}
