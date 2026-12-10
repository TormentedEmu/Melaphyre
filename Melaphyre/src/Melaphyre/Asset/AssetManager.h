#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Asset/AssetHandleGenerator.h"
#include "Melaphyre/Asset/AssetMetadata.h"
#include "Melaphyre/Asset/AssetImportQueue.h"
#include "Melaphyre/Asset/AssetRegistry.h"
#include "Melaphyre/Asset/Cache/ImportArtifactCache.h"
#include "Melaphyre/Asset/Cache/ImportPipeline.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Reflection/ValueSerialization.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	enum class AssetEvent : uint8_t
	{
		Reloaded = 0, // the asset object was replaced (re-import) or modified in place (version bumped)
		Removed       // the asset no longer exists (file deleted, sub-asset gone from its file)
	};

	using AssetEventCallback = std::function<void(AssetEvent, AssetHandle)>;

	struct AssetImportStatus
	{
		uint32_t Threads = 0;
		uint32_t Requested = 0; // asked for this frame, queued at the next Update()
		uint32_t Queued = 0;    // jobs waiting for a worker
		uint32_t Running = 0;   // jobs on a worker
		uint32_t Finished = 0;  // jobs done, applied at the next Update()
		uint64_t Completed = 0; // assets swapped in since the project opened
		uint64_t Failed = 0;    // background imports that failed since the project opened
		std::vector<std::string> Files; // files of requested, queued and running jobs
	};

	// What every asset manager offers (Docs/Architecture.md §4.7): loading by handle with lazy import,
	// built-in and memory assets, reference resolution, versions and change events. The editor
	// implementation scans a project's Assets/ folder and writes .meta files; the runtime
	// implementation reads an exported game's AssetRegistry.yaml.
	//
	// Main thread only. Loading is synchronous; failures are logged once (per version) and return
	// nullptr so callers fall back to defaults.
	class AssetManagerBase : public IAssetReferenceResolver
	{
	public:
		~AssetManagerBase() override;

		AssetManagerBase(const AssetManagerBase&) = delete;
		AssetManagerBase& operator=(const AssetManagerBase&) = delete;

		// The asset, importing it on first use; nullptr for unknown, missing or failed assets.
		Ref<Asset> GetAsset(AssetHandle handle);

		// nullptr also for an asset of another type, reported once per handle and expected type: renderers
		// and the UI ask every frame, and a wrong handle in a scene must not flood the log.
		template<typename T>
		Ref<T> GetAsset(AssetHandle handle)
		{
			Ref<Asset> asset = GetAsset(handle);
			if (!asset)
				return nullptr;
			if (asset->GetAssetType() != T::GetStaticType())
			{
				if (IsFirstTypeMismatch(handle, T::GetStaticType()))
					MP_CORE_ERROR("Asset {} is a {}, expected a {}", handle, AssetTypeToString(asset->GetAssetType()), AssetTypeToString(T::GetStaticType()));
				return nullptr;
			}
			return std::static_pointer_cast<T>(asset);
		}

		// The asset when it is loaded. Otherwise starts its import: on an import worker when the manager
		// has import threads and the importer supports it (the state becomes Importing and nullptr comes
		// back until a later Update() swaps the object in; callers draw a placeholder meanwhile), else at
		// once like GetAsset (Docs/Design/AssetPipeline.md §3.3).
		Ref<Asset> RequestAsset(AssetHandle handle);

		template<typename T>
		Ref<T> RequestAsset(AssetHandle handle)
		{
			// Loaded by now when not null: GetAsset<T> only checks (and reports) the type.
			return RequestAsset(handle) ? GetAsset<T>(handle) : nullptr;
		}

		// Import worker threads (0: none, every import runs on the main thread). Changing the count
		// cancels the imports in flight: first imports import again when next requested, re-imports of
		// loaded assets are queued again on the new workers (or run at once without any).
		void SetImportThreads(uint32_t count);
		// Joins the workers and drops every import (shutdown): first imports return to Unloaded,
		// re-imports are abandoned and the loaded objects stay.
		void StopImports();
		uint32_t GetImportThreads() const;
		// Imports requested, queued, running or finished but not yet applied.
		bool HasPendingImports() const;
		AssetImportStatus GetImportStatus() const;
		// Applies finished background imports and waits for the rest, up to `timeout`; true when none is
		// left. Applying sends the usual events (AssetEvent::Reloaded for re-imports).
		bool WaitForImports(std::chrono::milliseconds timeout);
		// While held, finished imports are not applied (they wait in the queue) and WaitForImports returns
		// at once: the Lua debugger holds them while the game is stopped in the middle of a frame, because
		// assets are only swapped between frames. Counted.
		void HoldImports() { m_ImportHolds++; }
		void ReleaseImports()
		{
			if (m_ImportHolds > 0)
				m_ImportHolds--;
		}
		bool AreImportsHeld() const { return m_ImportHolds > 0; }

		// While one exists, RequestAsset imports on the main thread and waits for imports in flight
		// (exact renders: screenshots, thumbnails).
		class ScopedSynchronousImports
		{
		public:
			explicit ScopedSynchronousImports(AssetManagerBase& manager);
			~ScopedSynchronousImports();
			ScopedSynchronousImports(const ScopedSynchronousImports&) = delete;
			ScopedSynchronousImports& operator=(const ScopedSynchronousImports&) = delete;
		private:
			AssetManagerBase& m_Manager;
		};

		// Known to this manager (built-in, memory or registered), loaded or not.
		bool IsAssetHandleValid(AssetHandle handle) const;
		bool IsAssetLoaded(AssetHandle handle) const;
		AssetType GetAssetType(AssetHandle handle) const;
		AssetState GetAssetState(AssetHandle handle) const;
		std::optional<AssetMetadata> GetMetadata(AssetHandle handle) const;
		// Increments every time the asset object is replaced or modified; 0 = never loaded. The
		// renderer compares versions to know when to rebuild GPU resources.
		uint64_t GetAssetVersion(AssetHandle handle) const;
		// Increments whenever any asset is loaded, reloaded, modified, added, moved or removed: a cache
		// over many assets compares this one number per frame instead of every version.
		uint64_t GetGeneration() const { return m_Generation; }
		// Every registered handle (main and sub-assets) of a type (None = all), sorted.
		std::vector<AssetHandle> GetAllAssets(AssetType type = AssetType::None) const;
		const AssetRegistry& GetRegistry() const { return m_Registry; }
		const std::filesystem::path& GetProjectDirectory() const { return m_ProjectDirectory; }
		// The import cache (Docs/Design/AssetPipeline.md §2), or nullptr when the manager has none.
		ImportArtifactCache* GetArtifactCache() const { return m_ArtifactCache.get(); }

		// Resolves a text reference: "Builtin/Cube", "Assets/Materials/Red.mat",
		// "Assets/Models/Helmet.glb#Mesh0" (key) or "...#Mesh:Visor" (kind and name). A path that
		// differs only in case resolves with a warning. When `expectedType` names a type the main
		// asset does not have, a file with exactly one sub-asset of that type resolves to it
		// ("Assets/Models/Box.glb" for a mesh field).
		Result<AssetHandle> ResolveReference(std::string_view reference, AssetType expectedType = AssetType::None) const;
		// The text reference of a handle ("Builtin/Cube", "Assets/a.png", "Assets/b.glb#Mesh0"), or ""
		// for memory and unknown handles.
		std::string GetReferenceText(AssetHandle handle) const;

		// IAssetReferenceResolver: ResolveReference with failures logged as warnings.
		std::optional<AssetHandle> Resolve(std::string_view reference, AssetType expectedType) const override;

		// Memory assets live until removed (or the manager is destroyed) and are never serialized.
		AssetHandle AddMemoryAsset(Ref<Asset> asset);
		bool RemoveMemoryAsset(AssetHandle handle);
		// Bumps the version of an asset edited in place (a material in the inspector) and sends
		// AssetEvent::Reloaded.
		void MarkAssetModified(AssetHandle handle);

		// While listeners hear AssetEvent::Reloaded of a re-imported asset: the object it replaces (null for
		// other events).
		const Ref<Asset>& GetReplacedAsset() const { return m_ReplacedAsset; }

		// Subscribes to asset events; returns an id for RemoveListener.
		uint64_t AddListener(AssetEventCallback callback);
		void RemoveListener(uint64_t id);

		// What the project decides for the textures it imports; a change imports the loaded assets it affects
		// again (editor).
		void SetImportDefaults(const ImportDefaults& defaults);
		const ImportDefaults& GetImportDefaults() const { return m_ImportDefaults; }

		// Once per frame on the main thread: processes file changes (editor) and drops the per-frame
		// import cache.
		virtual void Update();
		// True for exported games: nothing is written, files are never watched.
		virtual bool IsReadOnly() const = 0;
	protected:
		AssetManagerBase(std::filesystem::path projectDirectory, std::optional<uint64_t> handleSeed);

		// Imports a registered asset (main or sub-asset) without storing it; logs the importer's
		// messages. The error names the file.
		Result<Ref<Asset>> ImportAssetObject(AssetHandle handle);
		// ImportAssetObject, then stores the asset (or the Failed state, logged); nullptr on failure.
		Ref<Asset> ImportRegisteredAsset(AssetHandle handle);
		// Fills an import context for a record (settings normalized, sub-asset table, resolver, cache).
		ImportContext MakeImportContext(const AssetRecord& record, const AssetImporter& importer, std::string_view subAssetKey);
		// Logs an import's messages with the file (and sub-asset) they belong to.
		static void LogImportMessages(const ImportContext& context);

		// Hooks for the editor manager.
		virtual void OnImported(const AssetRecord& record, const ImportContext& context);
		virtual void OnImportDefaultsChanged(const ImportDefaults& previous);
		virtual Result<AssetHandle> ResolveUnregisteredPath(std::string_view path) const;
		// Exported games: the asset's cooked artifact (Docs/Design/AssetPipeline.md §5.4), or nullptr to
		// import it from its source.
		virtual Ref<Asset> LoadCookedAsset(AssetHandle handle, const AssetImporter& importer, ImportContext& context, AssetType type);

		// Loaded-asset bookkeeping for derived managers.
		void SetAssetState(AssetHandle handle, AssetState state);
		// Replaces a loaded asset after a re-import (version bump + event).
		void ReplaceLoadedAsset(AssetHandle handle, Ref<Asset> asset);
		// Drops a loaded asset (state Unloaded) without an event.
		void UnloadAsset(AssetHandle handle);
		// Drops a loaded asset and sends AssetEvent::Removed.
		void ForgetAsset(AssetHandle handle);
		void Notify(AssetEvent event, AssetHandle handle);
		// Drops the per-frame scratch (parsed documents, remembered file hashes): files may have changed.
		void ClearImportCache();
		void SetArtifactCache(Ref<ImportArtifactCache> cache) { m_ArtifactCache = std::move(cache); }

		AssetHandleGenerator& GetHandleGenerator() { return m_Handles; }
		bool IsHandleInUse(AssetHandle handle) const;

		// Background imports (§3). Whether `record`'s assets may import on a worker now.
		bool CanImportInBackground(const AssetRecord& record) const;
		// Asks for a background import of `handle` (a re-import when it is loaded: the old object stays
		// until the swap); requests of one file in a frame become one job.
		void QueueImport(AssetHandle handle);
		// Cancels the jobs of a file (it changed again, moved or went away). Assets whose first import
		// was cancelled go back to Unloaded unless `requeue`, which asks for them again.
		void CancelImports(AssetHandle recordHandle, bool requeue);
	protected:
		AssetRegistry m_Registry;
		std::filesystem::path m_ProjectDirectory;
		std::filesystem::path m_ResourcesDirectory;
	private:
		struct LoadedAsset
		{
			Ref<Asset> Object;
			AssetState State = AssetState::Unloaded;
		};

		// A background import job in flight.
		struct PendingImport
		{
			AssetHandle Record = 0;
			std::vector<AssetHandle> Handles;
			std::shared_ptr<std::atomic<bool>> Cancelled;
		};

		// True the first time `handle` is asked for as an `expected` it is not (until it is replaced).
		bool IsFirstTypeMismatch(AssetHandle handle, AssetType expected);
		// Background imports: queues this frame's requests (one job per file), applies finished jobs in
		// submission order, and forgets a request of one asset.
		void SubmitImportRequests();
		void ApplyCompletedImports();
		void ApplyImport(ImportJob& job, ImportJob::Item& item);
		void DropImportRequest(AssetHandle handle);

		std::unordered_map<AssetHandle, LoadedAsset> m_Loaded; // project and built-in assets
		std::unordered_map<AssetHandle, uint64_t> m_Versions;  // survives unloads so versions only grow
		// GetAsset<T> type mismatches already reported: a bit per expected AssetType.
		std::unordered_map<AssetHandle, uint64_t> m_ReportedTypeMismatches;
		std::unordered_map<AssetHandle, Ref<Asset>> m_MemoryAssets;
		AssetHandleGenerator m_Handles;
		ImportDefaults m_ImportDefaults;
		ImportCache m_ImportCache;
		FileHashMemo m_FileHashes;
		Ref<ImportArtifactCache> m_ArtifactCache; // the project's Library/ImportCache (editor only)
		// Background imports: requests of this frame (by file), jobs in flight, and which job each asset
		// waits for.
		Scope<AssetImportQueue> m_ImportQueue;
		// Files in the order of their first request (jobs are submitted, and applied, in that order).
		std::vector<std::pair<AssetHandle, std::vector<AssetHandle>>> m_ImportRequests;
		std::map<uint64_t, PendingImport> m_PendingImports;
		std::unordered_map<AssetHandle, uint64_t> m_ImportingHandles; // 0 = requested, not yet submitted
		uint32_t m_SynchronousImports = 0;
		uint32_t m_ImportHolds = 0;
		uint64_t m_ImportsCompleted = 0;
		uint64_t m_ImportsFailed = 0;
		std::vector<std::pair<uint64_t, AssetEventCallback>> m_Listeners;
		Ref<Asset> m_ReplacedAsset;
		uint64_t m_NextListenerID = 1;
		uint64_t m_Generation = 0;
	};

	// The active asset manager, Hazel style. Without a project it is a manager with only built-in and
	// memory assets, so the API works in tools and tests. Engine::Initialize/Shutdown set it.
	class AssetManager
	{
	public:
		// nullptr installs the project-less manager.
		static void SetActive(Ref<AssetManagerBase> manager);
		static AssetManagerBase& GetActive();
		static const Ref<AssetManagerBase>& GetActiveRef();

		static Ref<Asset> GetAsset(AssetHandle handle) { return GetActive().GetAsset(handle); }

		template<typename T>
		static Ref<T> GetAsset(AssetHandle handle)
		{
			return GetActive().GetAsset<T>(handle);
		}

		static bool IsAssetHandleValid(AssetHandle handle) { return GetActive().IsAssetHandleValid(handle); }
		static AssetType GetAssetType(AssetHandle handle) { return GetActive().GetAssetType(handle); }
		static AssetHandle AddMemoryAsset(Ref<Asset> asset) { return GetActive().AddMemoryAsset(std::move(asset)); }
		static bool RemoveMemoryAsset(AssetHandle handle) { return GetActive().RemoveMemoryAsset(handle); }
		static void Update() { GetActive().Update(); }
	};

}
