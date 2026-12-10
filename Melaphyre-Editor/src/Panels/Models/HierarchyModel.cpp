#include "HierarchyModel.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <algorithm>
#include <cctype>

namespace Melaphyre {

	namespace {

		std::string Lower(std::string_view text)
		{
			std::string lower(text);
			std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return lower;
		}

		HierarchyIcon IconOf(const Entity& entity)
		{
			if (entity.HasComponent<CameraComponent>())
				return HierarchyIcon::Camera;
			if (const LightComponent* light = entity.TryGetComponent<LightComponent>())
				return light->Type == LightType::Directional ? HierarchyIcon::Sun : HierarchyIcon::Light;
			if (entity.HasComponent<SkyLightComponent>())
				return HierarchyIcon::Sky;
			if (entity.HasComponent<FogComponent>())
				return HierarchyIcon::Fog;
			if (entity.HasComponent<PostProcessComponent>())
				return HierarchyIcon::PostProcess;
			if (entity.HasComponent<AudioSourceComponent>() || entity.HasComponent<AudioListenerComponent>())
				return HierarchyIcon::Audio;
			if (entity.HasComponent<TextRendererComponent>())
				return HierarchyIcon::Text;
			if (entity.HasComponent<MeshRendererComponent>())
				return HierarchyIcon::Mesh;
			return HierarchyIcon::Entity;
		}

		bool MatchesTypes(const Scene& scene, const Entity& entity, const std::vector<std::string>& types)
		{
			if (types.empty())
				return true;
			const entt::registry& registry = scene.GetRegistry();
			for (const ComponentInfo* info : ComponentRegistry::GetAll())
			{
				if (!info->Has(registry, entity.GetHandle()))
					continue;
				const std::string name = Lower(info->Name);
				const std::string display = Lower(info->DisplayName);
				for (const std::string& type : types)
				{
					if (name.find(type) != std::string::npos || display.find(type) != std::string::npos)
						return true;
				}
			}
			return false;
		}

		HierarchyRow MakeRow(const Scene& scene, const Entity& entity, uint16_t depth, bool expanded)
		{
			HierarchyRow row;
			row.ID = entity.GetUUID();
			row.Name = entity.GetName();
			row.Depth = depth;
			row.HasChildren = !entity.GetComponent<RelationshipComponent>().Children.empty();
			row.Expanded = expanded && row.HasChildren;
			row.ActiveInHierarchy = scene.IsActiveInHierarchy(entity);
			row.IsPrefabInstance = entity.HasComponent<PrefabInstanceComponent>();
			row.Icon = IconOf(entity);
			return row;
		}

	}

	HierarchyFilter HierarchyFilter::Parse(std::string_view text)
	{
		HierarchyFilter filter;
		size_t start = 0;
		while (start < text.size())
		{
			while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start])))
				start++;
			size_t end = start;
			while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end])))
				end++;
			if (end > start)
			{
				const std::string word = Lower(text.substr(start, end - start));
				if (word.size() > 2 && word.starts_with("t:"))
					filter.Types.push_back(word.substr(2));
				else if (word != "t:")
					filter.Words.push_back(word);
			}
			start = end;
		}
		return filter;
	}

	void HierarchyModel::Rebuild(const Scene& scene, const std::unordered_set<UUID>& expanded, const HierarchyFilter& filter)
	{
		m_Rows.clear();
		m_Index.clear();
		m_Filtered = !filter.IsEmpty();

		if (m_Filtered)
		{
			for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
			{
				const std::string name = Lower(entity.GetName());
				const bool nameMatches = std::all_of(filter.Words.begin(), filter.Words.end(), [&name](const std::string& word) { return name.find(word) != std::string::npos; });
				if (!nameMatches || !MatchesTypes(scene, entity, filter.Types))
					continue;
				m_Index[entity.GetUUID()] = m_Rows.size();
				m_Rows.push_back(MakeRow(scene, entity, 0, false));
			}
			return;
		}

		// Depth-first over expanded nodes, iteratively (deep hierarchies must not overflow the stack).
		struct Item
		{
			UUID ID;
			uint16_t Depth;
		};
		std::vector<Item> stack;
		const std::vector<UUID>& roots = scene.GetRootEntities();
		for (auto it = roots.rbegin(); it != roots.rend(); ++it)
			stack.push_back({ *it, 0 });
		// Each entity has one row: more rows than entities can only come from a corrupted hierarchy.
		while (!stack.empty() && m_Rows.size() < scene.GetEntityCount())
		{
			const Item item = stack.back();
			stack.pop_back();
			const Entity entity = scene.GetEntityByUUID(item.ID);
			if (!entity)
				continue;
			const bool isExpanded = expanded.contains(item.ID);
			m_Index[item.ID] = m_Rows.size();
			m_Rows.push_back(MakeRow(scene, entity, item.Depth, isExpanded));
			if (!isExpanded || item.Depth == UINT16_MAX)
				continue;
			const std::vector<UUID>& children = entity.GetComponent<RelationshipComponent>().Children;
			for (auto child = children.rbegin(); child != children.rend(); ++child)
				stack.push_back({ *child, static_cast<uint16_t>(item.Depth + 1) });
		}
	}

	std::optional<size_t> HierarchyModel::IndexOf(UUID id) const
	{
		const auto it = m_Index.find(id);
		return it != m_Index.end() ? std::optional<size_t>(it->second) : std::nullopt;
	}

	std::vector<UUID> HierarchyModel::GetRange(size_t anchorIndex, size_t index, size_t limit) const
	{
		std::vector<UUID> ids;
		if (m_Rows.empty() || limit == 0)
			return ids;
		anchorIndex = std::min(anchorIndex, m_Rows.size() - 1);
		index = std::min(index, m_Rows.size() - 1);
		size_t from = std::min(anchorIndex, index);
		size_t to = std::max(anchorIndex, index);
		if (to - from >= limit)
		{
			// The range grows from the anchor, so the rows next to it are kept.
			if (anchorIndex <= index)
				to = from + limit - 1;
			else
				from = to - (limit - 1);
		}
		ids.reserve(to - from + 1);
		for (size_t i = from; i <= to; i++)
			ids.push_back(m_Rows[i].ID);
		return ids;
	}

	std::string HierarchyModel::GetPath(const Scene& scene, UUID id)
	{
		std::vector<std::string> names;
		Entity entity = scene.GetEntityByUUID(id);
		while (entity && names.size() < 1024)
		{
			names.push_back(entity.GetName());
			entity = scene.GetEntityByUUID(entity.GetComponent<RelationshipComponent>().Parent);
		}
		std::string path;
		for (auto it = names.rbegin(); it != names.rend(); ++it)
		{
			if (!path.empty())
				path += '/';
			path += *it;
		}
		return path;
	}

	std::vector<UUID> HierarchyModel::GetSelectionRoots(const Scene& scene, std::span<const UUID> selection)
	{
		const std::unordered_set<UUID> selected(selection.begin(), selection.end());
		std::vector<UUID> roots;
		for (UUID id : selection)
		{
			Entity entity = scene.GetEntityByUUID(id);
			if (!entity)
				continue;
			bool hasSelectedAncestor = false;
			UUID parent = entity.GetComponent<RelationshipComponent>().Parent;
			for (size_t depth = 0; parent != 0 && !hasSelectedAncestor && depth <= scene.GetEntityCount(); depth++)
			{
				hasSelectedAncestor = selected.contains(parent);
				const Entity parentEntity = scene.GetEntityByUUID(parent);
				parent = parentEntity ? parentEntity.GetComponent<RelationshipComponent>().Parent : UUID(0);
			}
			if (!hasSelectedAncestor && std::find(roots.begin(), roots.end(), id) == roots.end())
				roots.push_back(id);
		}
		return roots;
	}

	std::vector<UUID> HierarchyModel::SortInHierarchyOrder(const Scene& scene, std::span<const UUID> entities)
	{
		// Each entity's sibling indices from the root down; their lexicographic order is the row order.
		std::vector<std::pair<std::vector<size_t>, UUID>> keyed;
		keyed.reserve(entities.size());
		for (UUID id : entities)
		{
			Entity entity = scene.GetEntityByUUID(id);
			if (!entity)
				continue;
			std::vector<size_t> path;
			for (size_t depth = 0; entity && depth <= scene.GetEntityCount(); depth++)
			{
				path.push_back(scene.GetSiblingIndex(entity));
				entity = entity.GetParent();
			}
			std::reverse(path.begin(), path.end());
			keyed.emplace_back(std::move(path), id);
		}
		std::stable_sort(keyed.begin(), keyed.end(), [](const auto& left, const auto& right) { return left.first < right.first; });
		std::vector<UUID> sorted;
		sorted.reserve(keyed.size());
		for (const auto& [path, id] : keyed)
		{
			if (sorted.empty() || sorted.back() != id)
				sorted.push_back(id);
		}
		return sorted;
	}

	bool HierarchyModel::CanParent(const Scene& scene, std::span<const UUID> entities, UUID newParent)
	{
		if (newParent == 0)
			return true;
		const Entity parent = scene.GetEntityByUUID(newParent);
		if (!parent)
			return false;
		for (UUID id : entities)
		{
			const Entity entity = scene.GetEntityByUUID(id);
			if (!entity || id == newParent || scene.IsDescendantOf(parent, entity))
				return false;
		}
		return true;
	}

	bool HierarchyModel::ExpandAncestors(const Scene& scene, UUID id, std::unordered_set<UUID>& expanded)
	{
		bool changed = false;
		Entity entity = scene.GetEntityByUUID(id);
		UUID parent = entity ? entity.GetComponent<RelationshipComponent>().Parent : UUID(0);
		for (size_t depth = 0; parent != 0 && depth <= scene.GetEntityCount(); depth++)
		{
			changed = expanded.insert(parent).second || changed;
			const Entity parentEntity = scene.GetEntityByUUID(parent);
			parent = parentEntity ? parentEntity.GetComponent<RelationshipComponent>().Parent : UUID(0);
		}
		return changed;
	}

	std::vector<UUID> HierarchyModel::GetSubtree(const Scene& scene, UUID root)
	{
		std::vector<UUID> ids;
		std::unordered_set<UUID> visited;
		std::vector<UUID> stack = { root };
		while (!stack.empty())
		{
			const UUID id = stack.back();
			stack.pop_back();
			const Entity entity = scene.GetEntityByUUID(id);
			if (!entity || !visited.insert(id).second)
				continue;
			ids.push_back(id);
			for (UUID child : entity.GetComponent<RelationshipComponent>().Children)
				stack.push_back(child);
		}
		return ids;
	}

	size_t HierarchyModel::GetDropSiblingIndex(const Scene& scene, std::span<const UUID> moving, UUID target, bool after)
	{
		const Entity targetEntity = scene.GetEntityByUUID(target);
		if (!targetEntity)
			return 0;
		const Entity parent = scene.GetEntityByUUID(targetEntity.GetComponent<RelationshipComponent>().Parent);
		const std::vector<UUID>& siblings = parent ? parent.GetComponent<RelationshipComponent>().Children : scene.GetRootEntities();
		const std::unordered_set<UUID> moved(moving.begin(), moving.end());
		size_t index = 0;
		for (UUID sibling : siblings)
		{
			// Dropping next to a moved entity keeps the block where that entity was.
			if (sibling == target)
				return after && !moved.contains(target) ? index + 1 : index;
			if (!moved.contains(sibling))
				index++;
		}
		return index;
	}

	std::string HierarchyModel::MakeEntityName(std::string_view text, std::string_view fallback)
	{
		constexpr size_t MaxNameBytes = 256;
		std::string name;
		name.reserve(std::min(text.size(), MaxNameBytes));
		for (char character : text)
		{
			const unsigned char byte = static_cast<unsigned char>(character);
			if (byte < 0x20 || byte == 0x7F)
				continue;
			name += character == '/' ? '-' : character;
		}
		const size_t first = name.find_first_not_of(' ');
		const size_t last = name.find_last_not_of(' ');
		name = first == std::string::npos ? std::string() : name.substr(first, last - first + 1);
		if (name.size() > MaxNameBytes)
		{
			// Cut before a UTF-8 continuation byte, never inside a character.
			size_t cut = MaxNameBytes;
			while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80)
				cut--;
			name.resize(cut);
		}
		return name.empty() ? std::string(fallback) : name;
	}

}
