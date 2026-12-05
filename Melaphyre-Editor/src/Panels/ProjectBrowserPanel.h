#pragma once

#include "Panels/EditorPanel.h"
#include "Panels/Models/ProjectBrowserModel.h"

#include "Commands/Json.h"

#include <cstdint>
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
		// Creates "Folder", "Scene", "Material" or "LuaScript" in the shown folder (Assets while
		// searching) under a free name, and renames it inline once it appears.
		void CreateAsset(std::string_view type);
		// The screen rectangle of an entry (by path) or of the empty area below the entries, drawn in the
		// last frame (tests); nullopt when not drawn.
		std::optional<std::pair<ImVec2, ImVec2>> GetEntryRect(std::string_view path) const;
		std::optional<std::pair<ImVec2, ImVec2>> GetBackgroundRect() const;
	protected:
		void OnDraw() override;
		// A hidden tab still follows folder requests (other panels, the view state).
		void OnNotDrawn() override;
	private:
		void ApplyFolderRequest();
		// Shows `folder` (Assets when it is invalid or missing) and keeps the view state in step.
		void ShowFolder(std::string folder);
		void Refresh(bool force);
		// Where new assets and prefabs go: the shown folder, Assets while searching.
		std::string GetTargetFolder() const;
		const std::vector<std::string>& GetSubfolders(const std::string& folder);
		void DrawFolderTree(const std::string& folder, int depth);
		void DrawBreadcrumbs();
		void DrawContent();
		void DrawEntry(size_t index, float tileSize, bool grid);
		void DrawContextMenu(const BrowserEntry* entry);
		void DrawDeletePrompt();
		void FolderDropTarget(const std::string& folder);
		void OpenEntry(const BrowserEntry& entry);
		void HandleClick(size_t index);
		void BeginRename(const std::string& path, bool isFolder);
		void RecordRect(uint64_t key);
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
		std::vector<BrowserEntry> m_Entries;
		// The folder tree's subfolders, listed once per refresh instead of every frame.
		std::unordered_map<std::string, std::vector<std::string>> m_Subfolders;
		std::vector<std::string> m_Selected; // paths
		std::string m_Anchor;
		std::string m_RenamePath;
		std::string m_RenameBuffer;
		bool m_RenameFocus = false;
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
