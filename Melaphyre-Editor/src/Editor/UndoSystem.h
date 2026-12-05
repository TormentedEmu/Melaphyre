#pragma once

#include "Commands/CommandSpec.h"
#include "Editor/EditorSelection.h"

#include "Melaphyre/Asset/ImportSettings.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Reflection/Value.h"
#include "Melaphyre/Scene/Components.h"

#include <entt/entt.hpp>

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Melaphyre {

	class EditorContext;
	class Scene;

	// The state of one entity: its components through reflection (the Transform as an exact copy,
	// Euler hint included), its parent and its place among its siblings. Entity references are
	// UUIDs, so they survive destroy/recreate cycles.
	struct EntitySnapshot
	{
		UUID ID = 0;
		bool Exists = false;
		UUID Parent = 0;
		size_t SiblingIndex = 0;
		std::optional<TransformComponent> Transform;
		std::vector<std::pair<entt::id_type, Value>> Components; // reflection order; ID/Relationship/Transform excluded

		bool IsSameState(const EntitySnapshot& other) const;
		size_t EstimateMemory() const;

		static EntitySnapshot Capture(const Scene& scene, UUID id);
		// Restores a consistent set of snapshots: deletes what must not exist, creates what is
		// missing (with its UUID), applies the components, then rebuilds parents and sibling order.
		static void Restore(Scene& scene, const std::vector<const EntitySnapshot*>& snapshots);
	};

	// A file (or folder) under the project, as bytes: enough to recreate a deleted or overwritten
	// asset with its .meta (so its handle survives).
	struct UndoFileState
	{
		std::string Path; // project-relative
		bool Exists = false;
		bool IsFolder = false;
		std::string Content;
		std::optional<std::string> Meta; // the .meta text, when the file had one
		bool Captured = true; // false: too large or unreadable; restoring it would destroy the file

		bool IsSameState(const UndoFileState& other) const;
	};

	struct ImportSettingsSnapshot
	{
		AssetHandle Handle = 0;
		ImportSettings Settings;
	};

	// The changes one command (or one merged series of commands) made: before and after states of
	// every touched object (Docs/Design/Editor.md §6).
	struct UndoEntry
	{
		uint64_t ID = 0;
		std::string Name;
		std::string MergeKey;
		CommandSource Source = CommandSource::UI;
		SelectionState SelectionBefore;
		SelectionState SelectionAfter;
		std::vector<EntitySnapshot> EntitiesBefore;
		std::vector<EntitySnapshot> EntitiesAfter;
		std::vector<UndoFileState> FilesBefore; // a move is a deletion and a creation (the .meta keeps the handle)
		std::vector<UndoFileState> FilesAfter;
		std::vector<ImportSettingsSnapshot> ImportSettingsBefore;
		std::vector<ImportSettingsSnapshot> ImportSettingsAfter;
		std::optional<ProjectSettings> SettingsBefore;
		std::optional<ProjectSettings> SettingsAfter;
		size_t MemoryBytes = 0;

		bool AffectsScene() const { return !EntitiesBefore.empty(); }
		bool IsEmpty() const;
	};

	// Records what a running command touches. Every mutation calls the matching Touch function
	// *before* changing anything; the first touch of an object captures its "before" state.
	class UndoTransaction
	{
	public:
		UndoTransaction(std::string name, const CommandOptions& options, SelectionState selection);

		void TouchEntity(const Scene& scene, UUID id);
		// The entity and all its descendants.
		void TouchEntitySubtree(const Scene& scene, UUID root);
		// An entity created by this command whose UUID was chosen by the scene (duplicate, paste,
		// instantiate): its "before" state is "does not exist".
		void MarkCreated(UUID id);
		// A file or folder under the project (project-relative path), before it is written, moved
		// (touch both paths) or deleted.
		void TouchFile(const EditorContext& editor, const std::string& relativePath);
		void TouchImportSettings(AssetHandle handle, const ImportSettings& settings);
		void TouchProjectSettings(const ProjectSettings& settings);
		// The scene was saved while this transaction was open (scene.save inside an atomic batch).
		void NoteSceneSaved() { m_MutationsAtSave = m_MutationCount; }

		const std::string& GetName() const { return m_Name; }
		const CommandOptions& GetOptions() const { return m_Options; }
		bool HasTouchedEntity(UUID id) const { return m_TouchedEntities.contains(id); }
		const std::vector<EntitySnapshot>& GetEntitiesBefore() const { return m_EntitiesBefore; }
		// False when a snapshot could not be taken (a file too large to keep in memory): committing
		// then records nothing, and the change cannot be undone.
		bool IsCapturable() const { return m_Capturable; }
	private:
		friend class UndoSystem;

		// Adopts the "before" states of a finished nested transaction for objects this one has not
		// touched yet.
		void Absorb(UndoTransaction&& child);
		// Drops every snapshot (the scene or project was replaced while the transaction was open).
		void Reset();
	private:
		std::string m_Name;
		CommandOptions m_Options;
		SelectionState m_SelectionBefore;
		std::vector<EntitySnapshot> m_EntitiesBefore;
		std::unordered_set<UUID> m_TouchedEntities;
		std::vector<UndoFileState> m_FilesBefore;
		std::set<std::string> m_TouchedFiles;
		std::vector<ImportSettingsSnapshot> m_ImportSettingsBefore;
		std::optional<ProjectSettings> m_SettingsBefore;
		uint64_t m_MutationCount = 0;
		std::optional<uint64_t> m_MutationsAtSave;
		bool m_Capturable = true;
	};

	struct UndoHistoryEntry
	{
		uint64_t ID = 0;
		std::string Name;
		CommandSource Source = CommandSource::UI;
	};

	// Snapshot-based undo and redo for one scene context (the editor keeps one for edit mode and a
	// fresh one for each play session). Transactions nest: a command run by another command
	// (editor.batch steps) commits into its parent, and only the outermost one becomes an entry.
	class UndoSystem
	{
	public:
		static constexpr size_t MaxEntries = 1000;
		static constexpr size_t MaxMemoryBytes = 256ull * 1024 * 1024;
		// Files larger than this are not kept in memory; changing them cannot be undone.
		static constexpr size_t MaxFileSnapshotBytes = 64ull * 1024 * 1024;

		UndoTransaction& Begin(std::string name, const CommandOptions& options, const SelectionState& selection);
		// Ends the innermost transaction. Commit captures the "after" states and pushes an entry (or
		// merges into the open entry with the same merge key); a no-op records nothing. Rollback
		// restores every "before" state.
		void Commit(EditorContext& editor);
		void Rollback(EditorContext& editor);
		UndoTransaction* GetCurrentTransaction() { return m_Open.empty() ? nullptr : m_Open.back().get(); }
		bool HasOpenTransaction() const { return !m_Open.empty(); }
		size_t GetOpenTransactionCount() const { return m_Open.size(); }

		// Undoes / redoes up to `steps` entries; returns their names.
		Result<std::vector<std::string>> Undo(EditorContext& editor, uint32_t steps = 1);
		Result<std::vector<std::string>> Redo(EditorContext& editor, uint32_t steps = 1);
		bool CanUndo() const { return m_Position > 0; }
		bool CanRedo() const { return m_Position < m_Entries.size(); }

		// Ends the merge session `key`: later edits with that key start a new entry, and an entry
		// whose changes cancelled out (a drag returned to its start) is removed.
		void CloseMergeSession(std::string_view key);
		void CloseAllMergeSessions();

		// The scene was saved: the current position is the clean state.
		void MarkSaved();
		// Changes since the last save (or since Clear()).
		bool IsSceneDirty() const;
		// Forgets every entry (a new scene or project). Open transactions start over from now.
		void Clear();

		std::vector<UndoHistoryEntry> GetHistory() const;
		size_t GetPosition() const { return m_Position; }
		uint64_t GetVersion() const { return m_Version; }
		size_t GetMemoryBytes() const { return m_MemoryBytes; }
	private:
		UndoEntry BuildEntry(EditorContext& editor, UndoTransaction& transaction);
		static void Apply(EditorContext& editor, const UndoEntry& entry, bool undo);
		void Push(UndoEntry entry);
		void Evict();
		// ID of the newest applied entry that changed the scene (0: none).
		uint64_t GetSceneStateID() const;
	private:
		std::vector<std::unique_ptr<UndoTransaction>> m_Open;
		std::vector<UndoEntry> m_Entries;
		size_t m_Position = 0; // entries [0, m_Position) are applied
		std::string m_OpenMergeKey; // merge session of the top entry, while it stays open
		uint64_t m_SavedSceneState = 0;
		// A saved state no history position has: the scene stays dirty until the next save.
		static constexpr uint64_t UnreachableSceneState = ~0ull;
		uint64_t m_EvictedSceneState = 0; // newest scene change that was evicted (still applied)
		uint64_t m_NextEntryID = 1;
		uint64_t m_Version = 0;
		size_t m_MemoryBytes = 0;
	};

}
