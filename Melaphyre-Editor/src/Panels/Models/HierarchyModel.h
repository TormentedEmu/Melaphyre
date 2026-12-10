#pragma once

#include "Melaphyre/Core/UUID.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	class Scene;

	enum class HierarchyIcon : uint8_t
	{
		Entity = 0,
		Camera,
		Light,
		Sun,
		Audio,
		Text,
		Mesh,
		Sky,
		Fog,
		PostProcess
	};

	struct HierarchyRow
	{
		UUID ID = 0;
		std::string Name;
		uint16_t Depth = 0;
		bool HasChildren = false;
		bool Expanded = false;
		bool ActiveInHierarchy = true;
		bool IsPrefabInstance = false;
		HierarchyIcon Icon = HierarchyIcon::Entity;
	};

	// A Hierarchy search: name words (all must match, case-insensitive substrings) and "t:Type" tokens
	// (the entity has one of these components).
	struct HierarchyFilter
	{
		std::vector<std::string> Words;
		std::vector<std::string> Types;

		static HierarchyFilter Parse(std::string_view text);
		bool IsEmpty() const { return Words.empty() && Types.empty(); }
		bool operator==(const HierarchyFilter&) const = default;
	};

	// The Hierarchy panel's rows without ImGui (Docs/Design/Editor.md §13.1): the depth-first flattening
	// of expanded entities in sibling order, or a flat list of matches while filtering, plus the tree
	// queries drag-and-drop and selection need. Pure: tested without a window.
	// Walks over the scene's hierarchy are bounded by its entity count (as Scene's own walks are), so a
	// corrupted hierarchy with a cycle cannot hang the editor.
	class HierarchyModel
	{
	public:
		// editor.select takes at most this many entities.
		static constexpr size_t MaxSelection = 10000;

		void Rebuild(const Scene& scene, const std::unordered_set<UUID>& expanded, const HierarchyFilter& filter);
		const std::vector<HierarchyRow>& GetRows() const { return m_Rows; }
		std::optional<size_t> IndexOf(UUID id) const;
		bool IsFiltered() const { return m_Filtered; }
		// The rows from `anchorIndex` to `index` (Shift+click), in row order: at most `limit`, the ones
		// next to the anchor.
		std::vector<UUID> GetRange(size_t anchorIndex, size_t index, size_t limit = MaxSelection) const;

		// The path shown for filtered rows ("Level/Enemies/Orc").
		static std::string GetPath(const Scene& scene, UUID id);
		// Selected entities whose ancestors are not selected (gizmos, duplicate, delete, reparent).
		static std::vector<UUID> GetSelectionRoots(const Scene& scene, std::span<const UUID> selection);
		// The entities in the order the Hierarchy shows them (depth first), not in selection order: a dragged
		// block keeps its on-screen order. Missing entities are dropped.
		static std::vector<UUID> SortInHierarchyOrder(const Scene& scene, std::span<const UUID> entities);
		// False when an entity would become its own ancestor (or a parent is missing).
		static bool CanParent(const Scene& scene, std::span<const UUID> entities, UUID newParent);
		// Expands every ancestor of `id` so its row is visible; returns whether anything changed.
		static bool ExpandAncestors(const Scene& scene, UUID id, std::unordered_set<UUID>& expanded);
		// The entity and its descendants, for Alt+click expand/collapse.
		static std::vector<UUID> GetSubtree(const Scene& scene, UUID root);
		// The siblingIndex of entity.setParent for `moving` dropped before or after `target`: the position
		// among the target's siblings that are not moved.
		static size_t GetDropSiblingIndex(const Scene& scene, std::span<const UUID> moving, UUID target, bool after);
		// An entity name made from untrusted text (an asset's name): '/' (the path separator) becomes '-',
		// control characters go, at most 256 bytes (UTF-8 kept whole); `fallback` when nothing is left.
		static std::string MakeEntityName(std::string_view text, std::string_view fallback);
	private:
		std::vector<HierarchyRow> m_Rows;
		std::unordered_map<UUID, size_t> m_Index;
		bool m_Filtered = false;
	};

}
