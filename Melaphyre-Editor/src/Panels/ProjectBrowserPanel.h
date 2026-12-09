#pragma once

#include "Panels/EditorPanel.h"
#include "Panels/Models/ProjectBrowserModel.h"

#include "Commands/Json.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Melaphyre {

	// The Project browser (Docs/Design/Editor.md §13.3): the Assets folder tree, breadcrumbs, a search over
	// every asset (words, "phrases", t:Type), a thumbnail grid or a list (zoom 0), inline rename, the
	// create and context menus, drag sources (assets, folders) and drop targets (move into folders,
	// entities become prefabs). Every change is a command.
	class ProjectBrowserPanel final : public EditorPanel
	{
	public:
		explicit ProjectBrowserPanel(EditorUI& ui);

		// Shows `folder` from the next draw on (between frames: a folder change replaces the entries the
		// view iterates). Missing or invalid folders show Assets.
		void SetFolder(const std::string& folder);
		const std::string& GetFolder() const { return m_Folder; }
		// The paths of the entries shown as selected (tests).
		const std::vector<std::string>& GetSelectedPaths() const { return m_Selected; }
		// Creates a kind of ProjectBrowserModel::GetCreateKinds() (its Id: "Folder", "Material",
		// "AnimatorController", ...) in the shown folder (Assets while searching) under a free name, and
		// renames it inline once it appears.
		void CreateAsset(std::string_view type);
		// A Create menu item's text: the kind's icon and label (every Create menu shows the same items).
		static std::string GetCreateItemLabel(const AssetCreateKind& kind);
		// Where new assets and prefabs go: the shown folder, Assets while searching.
		std::string GetTargetFolder() const;
		// The screen rectangle of an entry (by path) or of the empty area below the entries, drawn in the
		// last frame (tests); nullopt when not drawn.
		std::optional<std::pair<ImVec2, ImVec2>> GetEntryRect(std::string_view path) const;
		std::optional<std::pair<ImVec2, ImVec2>> GetBackgroundRect() const;
		// The screen rectangle of a control drawn in the last frame (tests): "tree:<folder>" (a folder tree
		// node), "tree" (the folder tree's area), "search" (the search field), "menu:<item>" (an item of the
		// open context menu, such as "menu:Create", "menu:Create/Folder" or "menu:Rename") and
		// "prompt:Delete"/"prompt:Cancel" (the delete prompt's buttons).
		std::optional<std::pair<ImVec2, ImVec2>> GetItemRect(std::string_view key) const;
	protected:
		void OnDraw() override;
		// A hidden tab still follows folder requests (other panels, the view state).
		void OnNotDrawn() override;
	private:
		void ApplyFolderRequest();
		// Shows `folder` (Assets when it is invalid or missing) and keeps the view state in step.
		void ShowFolder(std::string folder);
		void Refresh(bool force);
		const std::vector<std::string>& GetSubfolders(const std::string& folder);
		void DrawFolderTree(const std::string& folder, int depth);
		// A folder chosen in the tree (a click or a right-click): shown from the next draw on, ending a search.
		void ShowFromTree(const std::string& folder);
		void DrawBreadcrumbs();
		void DrawContent();
		void DrawEntry(size_t index, float tileSize, bool grid);
		// A context menu item that records its rectangle ("menu:<label>").
		bool ContextMenuItem(const char* label, const char* shortcut = nullptr, bool enabled = true);
		// The Create submenu (ProjectBrowserModel::GetCreateKinds()); its items create in `folder`.
		void DrawCreateMenu(const std::string& folder);
		// A folder tree node's menu: Create in it, rename (inline in the tree), delete, copy its path, show
		// it in the file browser.
		void DrawFolderMenu(const std::string& folder);
		void DrawContextMenu(const BrowserEntry* entry);
		void DrawDeletePrompt();
		void FolderDropTarget(const std::string& folder);
		void OpenEntry(const BrowserEntry& entry);
		void HandleClick(size_t index);
		void SelectOnly(const BrowserEntry& entry);
		// Selects the selected entries' assets (the Inspector shows them).
		void ShowSelection();
		// Starts the inline rename of an entry, or of a folder tree node (`inTree`).
		void BeginRename(const std::string& path, bool isFolder, bool inTree = false);
		// The inline rename field at the cursor: Enter or leaving the field renames (a file keeps its
		// extension), Escape cancels.
		void DrawRenameField(float width);
		// Renames the asset being renamed to the typed name (when it changed) and ends the rename.
		void CommitRename();
		// Ends a rename whose field stopped being drawn (see the definition), once a frame.
		void FinishUndrawnRename();
		// Ends, without renaming, a rename begun in a project that is no longer open.
		void DropRenameOfOtherProject();
		// asset.rename; a renamed folder that is shown, or holds the shown one, stays shown.
		void RenameAsset(const std::string& path, const std::string& newName);
		void CreateAssetIn(std::string_view type, const std::string& folder);
		void RecordRect(uint64_t key);
		void RecordRect(std::string_view key);
	private:
		struct ItemRect
		{
			ImVec2 Min;
			ImVec2 Max;
			int Frame = -1;
		};
	private:
		std::string m_Folder = "Assets";
		std::optional<std::string> m_RequestedFolder;
		std::string m_Search;
		std::string m_AppliedSearch;
		bool m_EndSearch = false; // a folder chosen in the tree ends the search (after the field drew)
		std::vector<BrowserEntry> m_Entries;
		// The folder tree's subfolders, listed once per refresh instead of every frame.
		std::unordered_map<std::string, std::vector<std::string>> m_Subfolders;
		std::vector<std::string> m_Selected; // paths
		std::string m_Anchor;
		// The entry pressed without modifiers: selected alone on release, unless the press became a drag (of the
		// selection it is part of, or of the entry alone), which selects nothing.
		std::string m_PendingClickRelease;
		std::string m_RenamePath;
		std::string m_RenameBuffer;
		bool m_RenameFocus = false;
		bool m_RenameIsFolder = false;
		std::filesystem::path m_RenameProject; // the project the rename began in
		// The rename field is the folder tree's, not the content's.
		bool m_RenameInTree = false;
		// The rename field was drawn this frame / since the rename began.
		bool m_RenameFieldDrawn = false;
		bool m_RenameFieldShown = false;
		std::string m_RenameAfterCreate;
		bool m_DeletePromptRequested = false;
		std::vector<std::string> m_DeleteTargets;
		float m_RefreshTimer = 0.0f;
		uint64_t m_LastExecuted = ~0ull;
		const void* m_LastAssets = nullptr;
		float m_TreeWidth = 200.0f;
		std::unordered_map<uint64_t, ItemRect> m_ItemRects;
		int m_RectFrame = -1;
	};

}
