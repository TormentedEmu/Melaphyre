#pragma once

#include "Commands/CommandError.h"
#include "Commands/CommandSpec.h"

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Scene/Entity.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class CommandRegistry;
	class EditorContext;
	class UndoTransaction;

	// Where a project path may point (CommandContext::ResolveProjectPath).
	enum class ProjectPathScope : uint8_t
	{
		Assets = 0, // inside the asset folder: commands that make or move assets
		Project     // anywhere in the project folder except the files the editor manages
	};

	// What a command handler sees: the editor, its parameters (with schema defaults), the undo
	// transaction to record changes in, and the reference resolvers of the wire protocol
	// (Docs/Design/RemoteControl.md §3.2).
	class CommandContext
	{
	public:
		CommandContext(CommandRegistry& registry, EditorContext& editor, const CommandSpec& specification, const CommandOptions& options, const Json& params, UndoTransaction* transaction);

		EditorContext& GetEditor() { return m_Editor; }
		CommandRegistry& GetRegistry() { return m_Registry; }
		const CommandSpec& GetSpec() const { return m_Specification; }
		const CommandOptions& GetOptions() const { return m_Options; }
		// The scene commands act on: the runtime scene while playing.
		Scene& GetScene();
		// Changes made now disappear at play.stop.
		bool IsTransient() const;

		// --- Parameters -------------------------------------------------------------------------
		// The parameter's value, else its schema default, else null.
		const Json& Param(std::string_view name) const;
		bool Has(std::string_view name) const;
		std::string GetString(std::string_view name) const;
		bool GetBool(std::string_view name) const;
		int64_t GetInteger(std::string_view name) const;
		double GetNumber(std::string_view name) const;

		// --- Undo (no effect for commands that are not undoable) -------------------------------
		void Touch(Entity entity);
		void TouchSubtree(Entity root);
		// Entities this command created with scene-chosen UUIDs (duplicate, paste, instantiate).
		void MarkCreatedSubtree(Entity root);
		void TouchFile(const std::string& relativePath);
		// The folders a new file at `relativePath` would create (undo removes them again).
		void TouchNewFolders(const std::string& relativePath);
		void TouchImportSettings(AssetHandle handle);
		void TouchProjectSettings();
		UndoTransaction* GetTransaction() { return m_Transaction; }

		// --- References -------------------------------------------------------------------------
		// An id string ("1795385630925148461"), an absolute path ("/Level/Player") or a unique name.
		Expected<Entity> ResolveEntity(const Json& reference);
		// Several references, duplicates removed, order kept.
		Expected<std::vector<Entity>> ResolveEntities(const Json& references);
		// A handle string, "Builtin/<Name>" or a project path (with an optional "#SubAsset").
		// `expected` (not None) is checked (TypeMismatch).
		Expected<AssetHandle> ResolveAsset(const Json& reference, AssetType expected = AssetType::None);
		// A normalized project-relative path. Refused: paths that leave the project
		// (PathOutsideProject), unusable names (InvalidValue), `.meta` files (ReadOnly), the files the
		// editor manages, Library/ and the project file (ProtectedPath), and with
		// ProjectPathScope::Assets anything outside the asset folder (PathOutsideAssets).
		Expected<std::string> ResolveProjectPath(const std::string& path, ProjectPathScope scope = ProjectPathScope::Assets);
		// ProtectedPath for a normalized project path the editor manages (Library/ and anything in it,
		// the project file); nullopt otherwise.
		std::optional<CommandError> CheckProtectedPath(const std::string& relativePath) const;

		// --- Results ----------------------------------------------------------------------------
		// { id, name, path } of an entity.
		static Json EntityInfo(Entity entity);
		// "/Parent/Child".
		static std::string EntityPath(Entity entity);
		// { handle, path, type } of an asset; null for handle 0.
		Json AssetInfo(AssetHandle handle) const;
		// { handle, path, type } of a project file or folder (handle null when it is not an asset).
		Json AssetInfoForPath(const std::string& relativePath) const;
		// Marks results of changes made in play mode as transient.
		Json Finish(Json result) const;
	private:
		Expected<Entity> ResolveEntityPath(std::string_view path);
		Expected<Entity> ResolveEntityName(std::string_view name);
		CommandError EntityNotFound(std::string_view reference, std::string message);
	private:
		CommandRegistry& m_Registry;
		EditorContext& m_Editor;
		const CommandSpec& m_Specification;
		const CommandOptions& m_Options;
		const Json& m_Params;
		UndoTransaction* m_Transaction = nullptr;
	};

}
