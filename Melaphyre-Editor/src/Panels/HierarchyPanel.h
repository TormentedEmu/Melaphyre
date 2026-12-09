#pragma once

#include "Panels/EditorPanel.h"
#include "Panels/Models/AssetDropModel.h"
#include "Panels/Models/HierarchyModel.h"

#include "Commands/Json.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Melaphyre {

	class Scene;

	// The Hierarchy (Docs/Design/Editor.md §13.1): the scene's entity tree with search (name words and
	// t:Type), click/Ctrl/Shift multi-selection, inline rename, drag-and-drop reparenting and reordering
	// (asset drops instantiate prefabs, attach scripts, assign materials), the create and context menus
	// and the panel's shortcuts. Every change is a command.
	class HierarchyPanel final : public EditorPanel
	{
	public:
		explicit HierarchyPanel(EditorUI& ui);

		std::unordered_set<UUID>& GetExpanded() { return m_Expanded; }
		// The screen rectangle of a row drawn in the last frame (tests and pings); nullopt when clipped.
		std::optional<std::pair<ImVec2, ImVec2>> GetRowRect(UUID id) const;
		// The empty area below the rows in the last frame (tests); nullopt when the rows fill the panel.
		const std::optional<std::pair<ImVec2, ImVec2>>& GetEmptyAreaRect() const { return m_EmptyRect; }
		// The entity the context menu drawn last acted on; 0 when it offered only the Create items (tests).
		UUID GetContextMenuTarget() const { return m_MenuTarget; }
	protected:
		void OnDraw() override;
	private:
		void RebuildIfNeeded(const Scene& scene);
		// Expands the entity's ancestors and scrolls to its row unless the row is in view.
		void Reveal(const Scene& scene, UUID id);
		bool IsRowVisible(UUID id) const;
		// Changes the selection from this panel (which never scrolls the tree).
		void Select(const std::vector<UUID>& entities, std::string_view mode = "replace");
		void DrawRow(const Scene& scene, size_t index);
		void HandleClick(size_t index);
		// Drops on a row and between rows (Docs/Design/Editor.md §13.1), and below the rows.
		void DrawRowDropTarget(const Scene& scene, const HierarchyRow& row);
		void DrawEmptyAreaDropTarget(const Scene& scene);
		// What dropping assets there does (AssetDropModel, shared with the Scene view).
		// `delivery`: the drop itself, planned against the disk as it is (hovering uses the drag's lookups).
		AssetDropPlan PlanAssetDrop(std::span<const UUID> assets, const AssetDropTarget& target, bool delivery = false);
		// The create items, then the entity items when `target` exists.
		void DrawContextMenu(const Scene& scene, UUID target);
		void MoveEntities(const Scene& scene, const std::vector<UUID>& entities, UUID parent, std::optional<size_t> siblingIndex);
		void BeginRename(UUID id, const std::string& name);
	private:
		HierarchyModel m_Model;
		std::unordered_set<UUID> m_Expanded;
		std::string m_Filter;
		HierarchyFilter m_AppliedFilter;
		uint64_t m_Signature = ~0ull;
		const Scene* m_Scene = nullptr;
		UUID m_Anchor = 0; // Shift+click range start
		UUID m_RenameId = 0;
		std::string m_RenameBuffer;
		bool m_RenameFocus = false;
		// The row pressed without modifiers: selected alone on release, unless the press became a drag.
		UUID m_PendingClickRelease = 0;
		UUID m_LastSelectionActive = 0;
		uint64_t m_LastSelectionVersion = ~0ull;
		UUID m_LastPinged = 0;
		UUID m_ScrollTarget = 0;
		UUID m_MenuTarget = 0;
		std::unordered_map<UUID, std::pair<ImVec2, ImVec2>> m_RowRects;
		std::pair<ImVec2, ImVec2> m_TreeRect;
		std::optional<std::pair<ImVec2, ImVec2>> m_EmptyRect;
	};

}
