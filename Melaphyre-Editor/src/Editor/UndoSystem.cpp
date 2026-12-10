#include "UndoSystem.h"

#include "Editor/EditorContext.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <algorithm>
#include <unordered_map>

namespace Melaphyre {

	namespace {

		// Components whose state lives outside the reflected data of a snapshot.
		bool IsStructuralComponent(const ComponentInfo& info)
		{
			return info.TypeID == entt::type_hash<IDComponent>::value() || info.TypeID == entt::type_hash<RelationshipComponent>::value() ||
				info.TypeID == entt::type_hash<TransformComponent>::value() || !info.IsSerialized();
		}

		bool SameTransform(const TransformComponent& left, const TransformComponent& right)
		{
			return left.Translation == right.Translation && left.Rotation == right.Rotation && left.Scale == right.Scale && left.GetRotationEuler() == right.GetRotationEuler();
		}

		size_t EstimateValueMemory(const Value& value)
		{
			switch (value.GetType())
			{
				case ValueType::String: return 32 + value.GetString().size();
				case ValueType::Array:
				{
					size_t bytes = 32;
					for (const Value& element : value.GetArray())
						bytes += EstimateValueMemory(element);
					return bytes;
				}
				case ValueType::Map:
				{
					size_t bytes = 32;
					for (const auto& [key, element] : value.GetMap())
						bytes += key.size() + EstimateValueMemory(element);
					return bytes;
				}
				default: return 48;
			}
		}

		uint32_t GetDepth(Entity entity)
		{
			uint32_t depth = 0;
			for (Entity parent = entity.GetParent(); parent.IsValid() && depth < 100000; parent = parent.GetParent())
				depth++;
			return depth;
		}

		std::filesystem::path Absolute(const EditorContext& editor, const std::string& relativePath)
		{
			return AssetPath::ToAbsolute(editor.GetProjectDirectory(), relativePath);
		}

		std::optional<std::string> ReadFileIfExists(const std::filesystem::path& path)
		{
			if (!FileSystem::Exists(path))
				return std::nullopt;
			Result<ScopedBuffer> bytes = FileSystem::ReadBinary(path);
			if (bytes.IsError())
				return std::nullopt;
			return std::string(reinterpret_cast<const char*>(bytes->Data()), bytes->Size());
		}

		// Captures a file or folder; false when the file is too large to keep.
		bool CaptureFile(const EditorContext& editor, const std::string& relativePath, UndoFileState& snapshot)
		{
			snapshot = {};
			snapshot.Path = relativePath;
			const std::filesystem::path path = Absolute(editor, relativePath);
			std::error_code error;
			const std::filesystem::file_status status = std::filesystem::status(path, error);
			if (error || !std::filesystem::exists(status))
				return true;
			snapshot.Exists = true;
			if (std::filesystem::is_directory(status))
			{
				snapshot.IsFolder = true;
				return true;
			}
			const uintmax_t size = std::filesystem::file_size(path, error);
			if (error || size > UndoSystem::MaxFileSnapshotBytes)
				return false;
			std::optional<std::string> content = ReadFileIfExists(path);
			if (!content)
				return false;
			snapshot.Content = std::move(*content);
			snapshot.Meta = ReadFileIfExists(Absolute(editor, AssetPath::GetMetaPath(relativePath)));
			return true;
		}

		bool IsRegistrable(const EditorAssetManager& assets, const std::string& path)
		{
			return path.starts_with(assets.GetAssetPathPrefix()) && !AssetPath::IsIgnoredFileName(AssetPath::GetFileName(path)) &&
				AssetImporterRegistry::FindByExtension(AssetPath::GetExtension(path)) != nullptr;
		}

		void LogRestoreFailure(const std::string& path, const std::string& error)
		{
			MP_ERROR("Undo could not restore '{}': {}", path, error);
		}

		// Brings files and folders to the given states: folders that must exist first, then files that
		// must not exist are deleted (moves free their target paths), then files are written (the .meta
		// first, so a re-registered asset keeps its handle), then folders that must not exist.
		void RestoreFiles(EditorContext& editor, const std::vector<const UndoFileState*>& targets)
		{
			EditorAssetManager* assets = editor.GetAssetManager();
			std::vector<const UndoFileState*> sorted;
			for (const UndoFileState* target : targets)
			{
				if (target->Captured)
					sorted.push_back(target);
				else
					MP_WARN("Undo leaves '{}' as it is: it was too large to keep", target->Path);
			}
			std::sort(sorted.begin(), sorted.end(), [](const UndoFileState* left, const UndoFileState* right) { return left->Path.size() < right->Path.size(); });

			for (const UndoFileState* target : sorted)
			{
				if (target->Exists && target->IsFolder)
				{
					if (Result<void> created = FileSystem::CreateDirectories(Absolute(editor, target->Path)); created.IsError())
						LogRestoreFailure(target->Path, created.GetError());
				}
			}

			for (const UndoFileState* target : sorted)
			{
				if (target->Exists || target->IsFolder)
					continue;
				const std::filesystem::path file = Absolute(editor, target->Path);
				std::error_code error;
				if (!std::filesystem::is_regular_file(file, error))
					continue;
				if (assets && assets->GetRegistry().FindByExactPath(target->Path))
				{
					if (Result<void> deleted = assets->DeleteAsset(target->Path); deleted.IsError())
						LogRestoreFailure(target->Path, deleted.GetError());
					continue;
				}
				std::filesystem::remove(file, error);
				if (error)
					LogRestoreFailure(target->Path, error.message());
				std::filesystem::remove(Absolute(editor, AssetPath::GetMetaPath(target->Path)), error);
			}

			for (const UndoFileState* target : sorted)
			{
				if (!target->Exists || target->IsFolder)
					continue;
				UndoFileState current;
				CaptureFile(editor, target->Path, current);
				if (current.Exists && !current.IsFolder && current.Content == target->Content)
					continue;

				const std::filesystem::path file = Absolute(editor, target->Path);
				const bool registered = assets && assets->GetRegistry().FindByExactPath(target->Path) != nullptr;
				if (Result<void> folder = FileSystem::CreateDirectories(file.parent_path()); folder.IsError())
				{
					LogRestoreFailure(target->Path, folder.GetError());
					continue;
				}
				if (!registered && target->Meta)
				{
					if (Result<void> meta = FileSystem::WriteTextAtomic(Absolute(editor, AssetPath::GetMetaPath(target->Path)), *target->Meta); meta.IsError())
						LogRestoreFailure(target->Path, meta.GetError());
				}
				if (Result<void> written = FileSystem::WriteBinaryAtomic(file, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(target->Content.data()), target->Content.size())); written.IsError())
				{
					LogRestoreFailure(target->Path, written.GetError());
					continue;
				}
				if (!assets || !IsRegistrable(*assets, target->Path))
					continue;
				if (registered)
				{
					const AssetRecord* record = assets->GetRegistry().FindByExactPath(target->Path);
					if (Result<void> reimported = assets->ReimportAsset(record->Handle); reimported.IsError())
						LogRestoreFailure(target->Path, reimported.GetError());
				}
				else if (Result<AssetHandle> imported = assets->ImportAsset(target->Path); imported.IsError())
					LogRestoreFailure(target->Path, imported.GetError());
			}

			// Folders that must not exist (an absent snapshot does not know it was a folder: check the
			// disk), deepest first, and only once they are empty.
			for (auto it = sorted.rbegin(); it != sorted.rend(); ++it)
			{
				const UndoFileState* target = *it;
				if (target->Exists)
					continue;
				std::error_code error;
				const std::filesystem::path folder = Absolute(editor, target->Path);
				if (std::filesystem::is_directory(folder, error) && std::filesystem::is_empty(folder, error))
					std::filesystem::remove(folder, error);
			}
		}

		std::string SerializeSettings(const ProjectSettings& settings)
		{
			return ProjectSerializer::Serialize(settings);
		}

		template<typename T, typename Key>
		void DropUnchanged(std::vector<T>& before, std::vector<T>& after, Key&& sameState)
		{
			std::vector<T> keptBefore;
			std::vector<T> keptAfter;
			for (size_t i = 0; i < before.size(); i++)
			{
				if (!sameState(before[i], after[i]))
				{
					keptBefore.push_back(std::move(before[i]));
					keptAfter.push_back(std::move(after[i]));
				}
			}
			before = std::move(keptBefore);
			after = std::move(keptAfter);
		}

		bool ChangesHierarchy(const EntitySnapshot& before, const EntitySnapshot& after)
		{
			return before.Exists != after.Exists || (before.Exists && (before.Parent != after.Parent || before.SiblingIndex != after.SiblingIndex));
		}

		// Unchanged entities are dropped, except existing ones in an entry that changed the hierarchy:
		// an entity can keep its parent and index while the order around it changes (moving C and B
		// before A leaves B at index 1), and Restore only puts back the order of the entities it holds.
		void DropUnchangedEntities(std::vector<EntitySnapshot>& before, std::vector<EntitySnapshot>& after)
		{
			bool hierarchyChanged = false;
			for (size_t i = 0; i < before.size() && !hierarchyChanged; i++)
				hierarchyChanged = ChangesHierarchy(before[i], after[i]);
			DropUnchanged(before, after, [hierarchyChanged](const EntitySnapshot& left, const EntitySnapshot& right) { return left.IsSameState(right) && !(hierarchyChanged && left.Exists); });
		}

		size_t EstimateEntryMemory(const UndoEntry& entry)
		{
			size_t bytes = sizeof(UndoEntry) + entry.Name.size();
			for (const EntitySnapshot& snapshot : entry.EntitiesBefore)
				bytes += snapshot.EstimateMemory();
			for (const EntitySnapshot& snapshot : entry.EntitiesAfter)
				bytes += snapshot.EstimateMemory();
			for (const std::vector<UndoFileState>* files : { &entry.FilesBefore, &entry.FilesAfter })
			{
				for (const UndoFileState& file : *files)
					bytes += 64 + file.Path.size() + file.Content.size() + (file.Meta ? file.Meta->size() : 0);
			}
			bytes += (entry.ImportSettingsBefore.size() + entry.ImportSettingsAfter.size()) * 512;
			if (entry.SettingsBefore)
				bytes += 2 * sizeof(ProjectSettings);
			return bytes;
		}

	}

	// --- EntitySnapshot --------------------------------------------------------------------------

	bool EntitySnapshot::IsSameState(const EntitySnapshot& other) const
	{
		if (ID != other.ID || Exists != other.Exists)
			return false;
		if (!Exists)
			return true;
		if (Parent != other.Parent || SiblingIndex != other.SiblingIndex || Components != other.Components)
			return false;
		if (Transform.has_value() != other.Transform.has_value())
			return false;
		return !Transform || SameTransform(*Transform, *other.Transform);
	}

	size_t EntitySnapshot::EstimateMemory() const
	{
		size_t bytes = sizeof(EntitySnapshot);
		for (const auto& [type, value] : Components)
			bytes += sizeof(type) + EstimateValueMemory(value);
		return bytes;
	}

	EntitySnapshot EntitySnapshot::Capture(const Scene& scene, UUID id)
	{
		EntitySnapshot snapshot;
		snapshot.ID = id;
		const Entity entity = scene.GetEntityByUUID(id);
		// An entity waiting for its deferred destroy (play mode) is already gone for undo.
		if (!entity.IsValid() || scene.IsPendingDestroy(entity))
			return snapshot;

		snapshot.Exists = true;
		snapshot.Parent = entity.GetComponent<RelationshipComponent>().Parent;
		snapshot.SiblingIndex = scene.GetSiblingIndex(entity);
		snapshot.Transform = entity.GetTransform();
		const entt::registry& registry = scene.GetRegistry();
		for (const ComponentInfo* info : ComponentRegistry::GetAll())
		{
			if (IsStructuralComponent(*info) || !info->Has(registry, entity.GetHandle()))
				continue;
			snapshot.Components.emplace_back(info->TypeID, info->ToValue(info->GetConst(registry, entity.GetHandle())));
		}
		return snapshot;
	}

	void EntitySnapshot::Restore(Scene& scene, const std::vector<const EntitySnapshot*>& snapshots)
	{
		// 0. Detach every entity that must exist first: destroying a parent below takes its
		//    descendants along, and an entity moved under a doomed parent (with its own children)
		//    must survive. Step 4 attaches everything to the recorded parents again.
		for (const EntitySnapshot* snapshot : snapshots)
		{
			Entity entity = scene.GetEntityByUUID(snapshot->ID);
			if (snapshot->Exists && entity.IsValid() && entity.GetComponent<RelationshipComponent>().Parent != 0)
				static_cast<void>(scene.SetParent(entity, Entity(), false));
		}

		// 1. Entities that must not exist, deepest first (a parent takes its descendants along).
		std::vector<std::pair<uint32_t, UUID>> doomed;
		for (const EntitySnapshot* snapshot : snapshots)
		{
			const Entity entity = scene.GetEntityByUUID(snapshot->ID);
			if (!snapshot->Exists && entity.IsValid())
				doomed.emplace_back(GetDepth(entity), snapshot->ID);
		}
		std::sort(doomed.begin(), doomed.end(), [](const auto& left, const auto& right) { return left.first > right.first; });
		for (const auto& [depth, id] : doomed)
		{
			if (Entity entity = scene.GetEntityByUUID(id); entity.IsValid())
				scene.DestroyEntity(entity);
		}

		// 2. Entities that must exist, with their UUIDs.
		std::vector<const EntitySnapshot*> existing;
		for (const EntitySnapshot* snapshot : snapshots)
		{
			if (!snapshot->Exists)
				continue;
			existing.push_back(snapshot);
			if (!scene.GetEntityByUUID(snapshot->ID).IsValid())
				scene.CreateEntityWithUUID(snapshot->ID);
		}

		// 3. Component data.
		entt::registry& registry = scene.GetRegistry();
		for (const EntitySnapshot* snapshot : existing)
		{
			Entity entity = scene.GetEntityByUUID(snapshot->ID);
			if (!entity.IsValid())
				continue;
			if (snapshot->Transform)
			{
				entity.GetComponent<TransformComponent>() = *snapshot->Transform;
				if (const ComponentInfo* transform = ComponentRegistry::Find<TransformComponent>())
					scene.NotifyComponentChanged(entity, *transform);
			}
			for (const ComponentInfo* info : ComponentRegistry::GetAll())
			{
				if (IsStructuralComponent(*info))
					continue;
				const auto stored = std::find_if(snapshot->Components.begin(), snapshot->Components.end(), [info](const auto& entry) { return entry.first == info->TypeID; });
				const bool present = info->Has(registry, entity.GetHandle());
				if (stored == snapshot->Components.end())
				{
					if (present && !info->HasFlag(ComponentFlags::Required))
						static_cast<void>(scene.RemoveComponent(entity, *info));
					continue;
				}
				// Fields first, then the notification, so systems see the restored values.
				void* data = info->Add(registry, entity.GetHandle());
				if (Result<void> applied = info->ApplyValue(data, stored->second, true); applied.IsError())
					MP_ERROR("Undo could not restore {} on entity {}: {}", info->Name, snapshot->ID, applied.GetError());
				if (!present)
					scene.NotifyComponentAdded(entity, info->TypeID);
				else
					scene.NotifyComponentChanged(entity, *info);
			}
		}

		// 4. Hierarchy (everything was detached in step 0, so no intermediate step forms a cycle):
		//    attach to the recorded parents, which puts every restored entity after the siblings that
		//    keep their places (those are in their recorded order), then restore the recorded sibling
		//    positions in ascending order.
		for (const EntitySnapshot* snapshot : existing)
		{
			Entity entity = scene.GetEntityByUUID(snapshot->ID);
			if (!entity.IsValid())
				continue;
			if (snapshot->Parent == 0)
			{
				// A root stays a root: this only moves it after the other roots.
				static_cast<void>(scene.SetParent(entity, Entity(), false));
				continue;
			}
			Entity parent = scene.GetEntityByUUID(snapshot->Parent);
			if (!parent.IsValid())
			{
				MP_ERROR("Undo could not restore the parent {} of entity {}: it does not exist", snapshot->Parent, snapshot->ID);
				continue;
			}
			if (Result<void> parented = scene.SetParent(entity, parent, false); parented.IsError())
				MP_ERROR("Undo could not restore the parent of entity {}: {}", snapshot->ID, parented.GetError());
		}
		std::vector<const EntitySnapshot*> ordered = existing;
		std::stable_sort(ordered.begin(), ordered.end(), [](const EntitySnapshot* left, const EntitySnapshot* right) { return left->SiblingIndex < right->SiblingIndex; });
		for (const EntitySnapshot* snapshot : ordered)
		{
			if (Entity entity = scene.GetEntityByUUID(snapshot->ID); entity.IsValid())
				static_cast<void>(scene.SetSiblingIndex(entity, snapshot->SiblingIndex));
		}
		scene.UpdateWorldTransforms();
	}

	bool UndoFileState::IsSameState(const UndoFileState& other) const
	{
		return Path == other.Path && Exists == other.Exists && IsFolder == other.IsFolder && Content == other.Content && Meta == other.Meta;
	}

	bool UndoEntry::IsEmpty() const
	{
		return EntitiesBefore.empty() && FilesBefore.empty() && ImportSettingsBefore.empty() && !SettingsBefore;
	}

	// --- UndoTransaction -------------------------------------------------------------------------

	UndoTransaction::UndoTransaction(std::string name, const CommandOptions& options, SelectionState selection)
		: m_Name(std::move(name)), m_Options(options), m_SelectionBefore(std::move(selection))
	{
	}

	void UndoTransaction::TouchEntity(const Scene& scene, UUID id)
	{
		m_MutationCount++;
		if (m_TouchedEntities.insert(id).second)
			m_EntitiesBefore.push_back(EntitySnapshot::Capture(scene, id));
	}

	void UndoTransaction::TouchEntitySubtree(const Scene& scene, UUID root)
	{
		TouchEntity(scene, root);
		const Entity entity = scene.GetEntityByUUID(root);
		if (!entity.IsValid())
			return;
		for (const Entity& child : entity.GetChildren())
			TouchEntitySubtree(scene, child.GetUUID());
	}

	void UndoTransaction::MarkCreated(UUID id)
	{
		m_MutationCount++;
		if (m_TouchedEntities.insert(id).second)
		{
			EntitySnapshot snapshot;
			snapshot.ID = id;
			m_EntitiesBefore.push_back(std::move(snapshot));
		}
	}

	void UndoTransaction::TouchFile(const EditorContext& editor, const std::string& relativePath)
	{
		m_MutationCount++;
		if (!m_TouchedFiles.insert(relativePath).second)
			return;
		UndoFileState snapshot;
		if (!CaptureFile(editor, relativePath, snapshot))
		{
			MP_WARN("'{}' is too large to keep for undo; '{}' cannot be undone", relativePath, m_Name);
			m_Capturable = false;
			snapshot.Captured = false;
		}
		m_FilesBefore.push_back(std::move(snapshot));
	}

	void UndoTransaction::TouchImportSettings(AssetHandle handle, const ImportSettings& settings)
	{
		m_MutationCount++;
		for (const ImportSettingsSnapshot& snapshot : m_ImportSettingsBefore)
		{
			if (snapshot.Handle == handle)
				return;
		}
		m_ImportSettingsBefore.push_back({ handle, settings });
	}

	void UndoTransaction::TouchProjectSettings(const ProjectSettings& settings)
	{
		m_MutationCount++;
		if (!m_SettingsBefore)
			m_SettingsBefore = settings;
	}

	void UndoTransaction::Absorb(UndoTransaction&& child)
	{
		m_MutationCount += child.m_MutationCount;
		if (child.m_MutationsAtSave)
			m_MutationsAtSave = m_MutationCount - (child.m_MutationCount - *child.m_MutationsAtSave);
		m_Capturable = m_Capturable && child.m_Capturable;
		for (EntitySnapshot& snapshot : child.m_EntitiesBefore)
		{
			if (m_TouchedEntities.insert(snapshot.ID).second)
				m_EntitiesBefore.push_back(std::move(snapshot));
		}
		for (UndoFileState& snapshot : child.m_FilesBefore)
		{
			if (m_TouchedFiles.insert(snapshot.Path).second)
				m_FilesBefore.push_back(std::move(snapshot));
		}
		for (ImportSettingsSnapshot& snapshot : child.m_ImportSettingsBefore)
		{
			const bool known = std::any_of(m_ImportSettingsBefore.begin(), m_ImportSettingsBefore.end(), [&](const ImportSettingsSnapshot& existing) { return existing.Handle == snapshot.Handle; });
			if (!known)
				m_ImportSettingsBefore.push_back(std::move(snapshot));
		}
		if (!m_SettingsBefore && child.m_SettingsBefore)
			m_SettingsBefore = std::move(child.m_SettingsBefore);
	}

	void UndoTransaction::Reset()
	{
		m_EntitiesBefore.clear();
		m_TouchedEntities.clear();
		m_FilesBefore.clear();
		m_TouchedFiles.clear();
		m_ImportSettingsBefore.clear();
		m_SettingsBefore.reset();
		m_MutationsAtSave.reset();
		m_Capturable = true;
	}

	// --- UndoSystem ------------------------------------------------------------------------------

	UndoTransaction& UndoSystem::Begin(std::string name, const CommandOptions& options, const SelectionState& selection)
	{
		m_Open.push_back(std::make_unique<UndoTransaction>(std::move(name), options, selection));
		return *m_Open.back();
	}

	UndoEntry UndoSystem::BuildEntry(EditorContext& editor, UndoTransaction& transaction)
	{
		UndoEntry entry;
		entry.Name = transaction.m_Options.UndoName.empty() ? transaction.m_Name : transaction.m_Options.UndoName;
		entry.MergeKey = transaction.m_Options.MergeKey;
		entry.Source = transaction.m_Options.Source;
		entry.SelectionBefore = transaction.m_SelectionBefore;
		entry.SelectionAfter = editor.GetSelection().Get();

		const Scene& scene = editor.GetActiveScene();
		entry.EntitiesBefore = std::move(transaction.m_EntitiesBefore);
		for (const EntitySnapshot& before : entry.EntitiesBefore)
			entry.EntitiesAfter.push_back(EntitySnapshot::Capture(scene, before.ID));
		DropUnchangedEntities(entry.EntitiesBefore, entry.EntitiesAfter);

		entry.FilesBefore = std::move(transaction.m_FilesBefore);
		for (const UndoFileState& before : entry.FilesBefore)
		{
			UndoFileState after;
			CaptureFile(editor, before.Path, after);
			entry.FilesAfter.push_back(std::move(after));
		}
		DropUnchanged(entry.FilesBefore, entry.FilesAfter, [](const UndoFileState& left, const UndoFileState& right) { return left.IsSameState(right); });

		entry.ImportSettingsBefore = std::move(transaction.m_ImportSettingsBefore);
		EditorAssetManager* assets = editor.GetAssetManager();
		for (const ImportSettingsSnapshot& before : entry.ImportSettingsBefore)
		{
			ImportSettingsSnapshot after{ before.Handle, before.Settings };
			if (assets)
			{
				if (const AssetRecord* record = assets->GetRegistry().FindOwner(before.Handle))
					after.Settings = record->Settings;
			}
			entry.ImportSettingsAfter.push_back(std::move(after));
		}
		DropUnchanged(entry.ImportSettingsBefore, entry.ImportSettingsAfter, [](const ImportSettingsSnapshot& left, const ImportSettingsSnapshot& right) { return left.Settings == right.Settings; });

		if (transaction.m_SettingsBefore && editor.GetProject())
		{
			const ProjectSettings& current = editor.GetProject()->GetSettings();
			if (SerializeSettings(*transaction.m_SettingsBefore) != SerializeSettings(current))
			{
				entry.SettingsBefore = std::move(transaction.m_SettingsBefore);
				entry.SettingsAfter = current;
			}
		}
		entry.MemoryBytes = EstimateEntryMemory(entry);
		return entry;
	}

	void UndoSystem::Commit(EditorContext& editor)
	{
		MP_CORE_ASSERT(!m_Open.empty(), "UndoSystem::Commit without an open transaction");
		std::unique_ptr<UndoTransaction> transaction = std::move(m_Open.back());
		m_Open.pop_back();

		if (!m_Open.empty())
		{
			m_Open.back()->Absorb(std::move(*transaction));
			return;
		}
		if (!transaction->m_Capturable)
		{
			// The change cannot be undone, so older entries must not be undone across it (they
			// would silently drop it): the history ends here. The scene stays dirty if it was, or
			// if this change touched entities.
			const bool dirty = IsSceneDirty() || !transaction->m_EntitiesBefore.empty();
			Clear();
			if (dirty)
				m_SavedSceneState = UnreachableSceneState;
			m_Version++;
			return;
		}

		const bool savedInside = transaction->m_MutationsAtSave.has_value();
		const bool changedAfterSave = savedInside && *transaction->m_MutationsAtSave != transaction->m_MutationCount;
		UndoEntry entry = BuildEntry(editor, *transaction);
		if (entry.IsEmpty())
			return;

		const std::string& key = entry.MergeKey;
		const bool merge = !key.empty() && key == m_OpenMergeKey && m_Position == m_Entries.size() && m_Position > 0 && m_Entries.back().MergeKey == key;
		if (merge)
		{
			UndoEntry& top = m_Entries.back();
			m_MemoryBytes -= std::min(m_MemoryBytes, top.MemoryBytes);
			for (size_t i = 0; i < entry.EntitiesBefore.size(); i++)
			{
				auto it = std::find_if(top.EntitiesAfter.begin(), top.EntitiesAfter.end(), [&](const EntitySnapshot& snapshot) { return snapshot.ID == entry.EntitiesBefore[i].ID; });
				if (it != top.EntitiesAfter.end())
					*it = std::move(entry.EntitiesAfter[i]);
				else
				{
					top.EntitiesBefore.push_back(std::move(entry.EntitiesBefore[i]));
					top.EntitiesAfter.push_back(std::move(entry.EntitiesAfter[i]));
				}
			}
			for (size_t i = 0; i < entry.FilesBefore.size(); i++)
			{
				auto it = std::find_if(top.FilesAfter.begin(), top.FilesAfter.end(), [&](const UndoFileState& snapshot) { return snapshot.Path == entry.FilesBefore[i].Path; });
				if (it != top.FilesAfter.end())
					*it = std::move(entry.FilesAfter[i]);
				else
				{
					top.FilesBefore.push_back(std::move(entry.FilesBefore[i]));
					top.FilesAfter.push_back(std::move(entry.FilesAfter[i]));
				}
			}
			for (size_t i = 0; i < entry.ImportSettingsBefore.size(); i++)
			{
				auto it = std::find_if(top.ImportSettingsAfter.begin(), top.ImportSettingsAfter.end(), [&](const ImportSettingsSnapshot& snapshot) { return snapshot.Handle == entry.ImportSettingsBefore[i].Handle; });
				if (it != top.ImportSettingsAfter.end())
					*it = std::move(entry.ImportSettingsAfter[i]);
				else
				{
					top.ImportSettingsBefore.push_back(std::move(entry.ImportSettingsBefore[i]));
					top.ImportSettingsAfter.push_back(std::move(entry.ImportSettingsAfter[i]));
				}
			}
			if (entry.SettingsBefore)
			{
				if (!top.SettingsBefore)
					top.SettingsBefore = std::move(entry.SettingsBefore);
				top.SettingsAfter = std::move(entry.SettingsAfter);
			}
			top.SelectionAfter = entry.SelectionAfter;
			top.MemoryBytes = EstimateEntryMemory(top);
			m_MemoryBytes += top.MemoryBytes;
		}
		else
			Push(std::move(entry));

		if (savedInside && !changedAfterSave)
			m_SavedSceneState = GetSceneStateID();
		m_Version++;
		Evict();
	}

	void UndoSystem::Rollback(EditorContext& editor)
	{
		MP_CORE_ASSERT(!m_Open.empty(), "UndoSystem::Rollback without an open transaction");
		std::unique_ptr<UndoTransaction> transaction = std::move(m_Open.back());
		m_Open.pop_back();

		UndoEntry entry;
		entry.EntitiesBefore = std::move(transaction->m_EntitiesBefore);
		entry.FilesBefore = std::move(transaction->m_FilesBefore);
		entry.ImportSettingsBefore = std::move(transaction->m_ImportSettingsBefore);
		entry.SettingsBefore = std::move(transaction->m_SettingsBefore);
		entry.SelectionBefore = transaction->m_SelectionBefore;
		Apply(editor, entry, true);
		// Saved inside (scene.save in an atomic batch): the file keeps the rolled-back changes,
		// so the restored scene no longer matches it.
		if (transaction->m_MutationsAtSave && !entry.EntitiesBefore.empty())
			m_SavedSceneState = UnreachableSceneState;
		m_Version++;
	}

	void UndoSystem::Apply(EditorContext& editor, const UndoEntry& entry, bool undo)
	{
		const std::vector<EntitySnapshot>& entities = undo ? entry.EntitiesBefore : entry.EntitiesAfter;
		if (!entities.empty())
		{
			std::vector<const EntitySnapshot*> targets;
			for (const EntitySnapshot& snapshot : entities)
				targets.push_back(&snapshot);
			EntitySnapshot::Restore(editor.GetActiveScene(), targets);
		}

		const std::vector<UndoFileState>& files = undo ? entry.FilesBefore : entry.FilesAfter;
		if (!files.empty())
		{
			std::vector<const UndoFileState*> targets;
			for (const UndoFileState& snapshot : files)
				targets.push_back(&snapshot);
			RestoreFiles(editor, targets);
		}

		if (EditorAssetManager* assets = editor.GetAssetManager())
		{
			for (const ImportSettingsSnapshot& snapshot : undo ? entry.ImportSettingsBefore : entry.ImportSettingsAfter)
			{
				if (Result<void> applied = assets->SetImportSettings(snapshot.Handle, snapshot.Settings); applied.IsError())
					MP_ERROR("Undo could not restore the import settings of asset {}: {}", snapshot.Handle, applied.GetError());
			}
		}

		const std::optional<ProjectSettings>& settings = undo ? entry.SettingsBefore : entry.SettingsAfter;
		if (settings && editor.GetProject())
		{
			editor.GetProject()->GetSettings() = *settings;
			if (std::optional<CommandError> saved = editor.SaveProjectSettings())
				MP_ERROR("Undo could not save the project settings: {}", saved->Message);
			editor.OnProjectSettingsChanged();
		}

		// Restored prefab files: the entry restored their instances too. (In play mode it is the edit
		// scene's instances that wait, which this did not touch.)
		if (!files.empty() && !editor.IsPlaying())
			editor.ForgetChangedPrefabs();
		editor.GetSelection().Set(undo ? entry.SelectionBefore : entry.SelectionAfter);
		editor.GetSelection().Prune(editor.GetActiveScene());
		editor.BumpStateVersion();
	}

	void UndoSystem::Push(UndoEntry entry)
	{
		// A new change discards the redo branch.
		for (size_t i = m_Position; i < m_Entries.size(); i++)
			m_MemoryBytes -= std::min(m_MemoryBytes, m_Entries[i].MemoryBytes);
		m_Entries.resize(m_Position);

		// A different change ends the open merge session (and drops it if it cancelled out).
		if (!m_OpenMergeKey.empty() && m_OpenMergeKey != entry.MergeKey)
			CloseMergeSession(std::string(m_OpenMergeKey));

		entry.ID = m_NextEntryID++;
		m_OpenMergeKey = entry.MergeKey;
		m_MemoryBytes += entry.MemoryBytes;
		m_Entries.push_back(std::move(entry));
		m_Position = m_Entries.size();
	}

	void UndoSystem::Evict()
	{
		while (!m_Entries.empty() && m_Position > 0 && (m_Entries.size() > MaxEntries || m_MemoryBytes > MaxMemoryBytes))
		{
			const UndoEntry& oldest = m_Entries.front();
			if (oldest.AffectsScene())
				m_EvictedSceneState = oldest.ID;
			if (m_Entries.size() <= MaxEntries)
				MP_INFO("Undo history is over {} MiB: '{}' can no longer be undone", MaxMemoryBytes / (1024 * 1024), oldest.Name);
			m_MemoryBytes -= std::min(m_MemoryBytes, oldest.MemoryBytes);
			m_Entries.erase(m_Entries.begin());
			m_Position--;
			if (m_Entries.empty())
				m_OpenMergeKey.clear();
		}
	}

	Result<std::vector<std::string>> UndoSystem::Undo(EditorContext& editor, uint32_t steps)
	{
		if (!m_Open.empty())
			return Error("a command is still running");
		std::vector<std::string> names;
		for (uint32_t i = 0; i < steps && m_Position > 0; i++)
		{
			const UndoEntry& entry = m_Entries[--m_Position];
			Apply(editor, entry, true);
			names.push_back(entry.Name);
		}
		m_OpenMergeKey.clear();
		m_Version++;
		return names;
	}

	Result<std::vector<std::string>> UndoSystem::Redo(EditorContext& editor, uint32_t steps)
	{
		if (!m_Open.empty())
			return Error("a command is still running");
		std::vector<std::string> names;
		for (uint32_t i = 0; i < steps && m_Position < m_Entries.size(); i++)
		{
			const UndoEntry& entry = m_Entries[m_Position++];
			Apply(editor, entry, false);
			names.push_back(entry.Name);
		}
		m_OpenMergeKey.clear();
		m_Version++;
		return names;
	}

	void UndoSystem::CloseMergeSession(std::string_view key)
	{
		if (key.empty() || m_OpenMergeKey != key)
			return;
		m_OpenMergeKey.clear();
		if (m_Position == 0 || m_Position != m_Entries.size())
			return;

		// A session whose edits cancelled out (a drag returned to its start) leaves no entry.
		UndoEntry& top = m_Entries.back();
		DropUnchangedEntities(top.EntitiesBefore, top.EntitiesAfter);
		DropUnchanged(top.FilesBefore, top.FilesAfter, [](const UndoFileState& left, const UndoFileState& right) { return left.IsSameState(right); });
		DropUnchanged(top.ImportSettingsBefore, top.ImportSettingsAfter, [](const ImportSettingsSnapshot& left, const ImportSettingsSnapshot& right) { return left.Settings == right.Settings; });
		if (top.SettingsBefore && top.SettingsAfter && SerializeSettings(*top.SettingsBefore) == SerializeSettings(*top.SettingsAfter))
		{
			top.SettingsBefore.reset();
			top.SettingsAfter.reset();
		}
		if (top.IsEmpty())
		{
			m_MemoryBytes -= std::min(m_MemoryBytes, top.MemoryBytes);
			m_Entries.pop_back();
			m_Position--;
		}
		m_Version++;
	}

	void UndoSystem::CloseAllMergeSessions()
	{
		if (!m_OpenMergeKey.empty())
			CloseMergeSession(std::string(m_OpenMergeKey));
	}

	void UndoSystem::MarkSaved()
	{
		m_OpenMergeKey.clear();
		m_SavedSceneState = GetSceneStateID();
		m_Version++;
	}

	bool UndoSystem::IsSceneDirty() const
	{
		return GetSceneStateID() != m_SavedSceneState;
	}

	uint64_t UndoSystem::GetSceneStateID() const
	{
		for (size_t i = m_Position; i > 0; i--)
		{
			if (m_Entries[i - 1].AffectsScene())
				return m_Entries[i - 1].ID;
		}
		return m_EvictedSceneState;
	}

	void UndoSystem::Clear()
	{
		m_Entries.clear();
		m_Position = 0;
		m_OpenMergeKey.clear();
		m_SavedSceneState = 0;
		m_EvictedSceneState = 0;
		m_MemoryBytes = 0;
		for (std::unique_ptr<UndoTransaction>& transaction : m_Open)
			transaction->Reset();
		m_Version++;
	}

	std::vector<UndoHistoryEntry> UndoSystem::GetHistory() const
	{
		std::vector<UndoHistoryEntry> history;
		history.reserve(m_Entries.size());
		for (const UndoEntry& entry : m_Entries)
			history.push_back({ entry.ID, entry.Name, entry.Source });
		return history;
	}

}
