#include "mppch.h"
#include "PrefabInstance.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/Scene.h"

#include <algorithm>
#include <charconv>

namespace Melaphyre {

	namespace {

		constexpr std::string_view ParentPath = "Relationship/Parent";
		constexpr std::string_view RemovedEntityPrefix = "-Entity/";

		PrefabInstance::PrefabProvider& GetProvider()
		{
			static PrefabInstance::PrefabProvider s_Provider;
			return s_Provider;
		}

		Ref<Prefab> LoadPrefab(AssetHandle handle)
		{
			const Ref<Prefab> prefab = GetProvider() ? GetProvider()(handle) : nullptr;
			if (prefab)
				prefab->UpdateNestedInstances();
			return prefab;
		}

		const PrefabInstanceComponent* GetLink(Entity entity)
		{
			return entity.TryGetComponent<PrefabInstanceComponent>();
		}

		// The components an instance shares with its prefab.
		bool IsSynchronized(const ComponentInfo& info)
		{
			return info.IsSerialized() && info.TypeID != entt::type_hash<IDComponent>::value() && info.TypeID != entt::type_hash<RelationshipComponent>::value() &&
				info.TypeID != entt::type_hash<PrefabInstanceComponent>::value();
		}

		bool IsSynchronized(const FieldInfo& field)
		{
			return field.IsSerialized() && !field.HasFlag(FieldFlags::ReadOnly);
		}

		// Where an instance stands and what it is called are its own (Unity's default overrides).
		bool IsRootsOwn(const ComponentInfo& info, const FieldInfo& field)
		{
			if (info.Name == "Transform")
				return field.Name == "Translation" || field.Name == "Rotation";
			return info.Name == "RectTransform" || (info.Name == "EntityInfo" && field.Name == "Name");
		}

		// --- Override paths ---------------------------------------------------------------------

		std::string EscapeToken(std::string_view token)
		{
			std::string escaped;
			for (char character : token)
			{
				if (character == '~')
					escaped += "~0";
				else if (character == '/')
					escaped += "~1";
				else
					escaped += character;
			}
			return escaped;
		}

		std::string UnescapeToken(std::string_view token)
		{
			std::string text;
			for (size_t i = 0; i < token.size(); i++)
			{
				if (token[i] == '~' && i + 1 < token.size() && (token[i + 1] == '0' || token[i + 1] == '1'))
					text += token[++i] == '0' ? '~' : '/';
				else
					text += token[i];
			}
			return text;
		}

		bool AreRecords(const ValueArray& elements)
		{
			return std::ranges::any_of(elements, [](const Value& element) { return element.GetType() == ValueType::Map; });
		}

		// The paths at which `own` differs from `base`: inside maps, and inside the records of lists that
		// have as many in both (a script's properties); other lists differ as a whole.
		void CollectDifferences(const Value& own, const Value& base, const std::string& path, std::vector<std::string>& out)
		{
			if (own == base)
				return;
			if (own.GetType() == ValueType::Map && base.GetType() == ValueType::Map)
			{
				for (const auto& [key, value] : own.GetMap())
				{
					const std::string child = path + "/" + EscapeToken(key);
					if (const Value* other = base.Find(key))
						CollectDifferences(value, *other, child, out);
					else
						out.push_back(child);
				}
				for (const auto& [key, value] : base.GetMap())
				{
					if (!own.Find(key))
						out.push_back(path + "/" + EscapeToken(key));
				}
				return;
			}
			if (own.GetType() == ValueType::Array && base.GetType() == ValueType::Array && own.GetArray().size() == base.GetArray().size() && AreRecords(base.GetArray()))
			{
				for (size_t i = 0; i < base.GetArray().size(); i++)
					CollectDifferences(own.GetArray()[i], base.GetArray()[i], fmt::format("{}/{}", path, i), out);
				return;
			}
			out.push_back(path);
		}

		// Puts what `own` has at `path` (relative, "" for all of it) into `target`. Places the target no
		// longer has are left out.
		void CopyAt(Value& target, const Value& own, std::string_view path)
		{
			if (path.empty())
			{
				target = own;
				return;
			}
			path.remove_prefix(1); // the slash
			const size_t slash = path.find('/');
			const std::string token = UnescapeToken(path.substr(0, slash));
			const std::string_view rest = slash == std::string_view::npos ? std::string_view() : path.substr(slash);
			if (target.GetType() == ValueType::Map && own.GetType() == ValueType::Map)
			{
				const Value* ownValue = own.Find(token);
				Value* targetValue = target.Find(token);
				if (!ownValue)
					std::erase_if(target.GetMap(), [&token](const auto& entry) { return entry.first == token; });
				else if (targetValue)
					CopyAt(*targetValue, *ownValue, rest);
				else if (rest.empty())
					target.Set(token, *ownValue);
				return;
			}
			if (target.GetType() == ValueType::Array && own.GetType() == ValueType::Array)
			{
				size_t index = 0;
				const auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), index);
				if (error == std::errc() && end == token.data() + token.size() && index < target.GetArray().size() && index < own.GetArray().size())
					CopyAt(target.GetArray()[index], own.GetArray()[index], rest);
			}
		}

		bool Contains(const std::vector<std::string>& paths, std::string_view path)
		{
			return std::ranges::find(paths, path) != paths.end();
		}

		const std::vector<std::string>& FindPaths(const PrefabOverrides& overrides, UUID source)
		{
			static const std::vector<std::string> s_None;
			const auto found = overrides.Paths.find(source);
			return found != overrides.Paths.end() ? found->second : s_None;
		}

		std::vector<Entity> GetSubtree(Entity root)
		{
			std::vector<Entity> entities;
			std::vector<Entity> stack = { root };
			while (!stack.empty())
			{
				Entity entity = stack.back();
				stack.pop_back();
				entities.push_back(entity);
				const std::vector<Entity> children = entity.GetChildren();
				stack.insert(stack.end(), children.rbegin(), children.rend());
			}
			return entities;
		}

		// An entity inside a prefab that is the root of an instance of another prefab.
		bool IsNestedSource(Entity source)
		{
			return source.HasComponent<PrefabInstanceComponent>();
		}

		bool IsInstanceRoot(Entity entity)
		{
			const PrefabInstanceComponent* link = GetLink(entity);
			if (!link)
				return false;
			const Entity parent = entity.GetParent();
			const PrefabInstanceComponent* parentLink = parent ? GetLink(parent) : nullptr;
			if (!parentLink || parentLink->Prefab != link->Prefab)
				return true;
			// An instance below another one of the same prefab.
			const Ref<Prefab> prefab = LoadPrefab(link->Prefab);
			return prefab && prefab->GetRootEntity() && prefab->GetRootEntity().GetUUID() == link->SourceEntity;
		}

	}

	PrefabInstance::PrefabInstance(Entity root, Ref<Prefab> prefab)
		: m_Root(root), m_Prefab(std::move(prefab))
	{
		MP_CORE_ASSERT(m_Root.IsValid() && m_Root.HasComponent<PrefabInstanceComponent>(), "A prefab instance needs a root with a prefab link");
		MP_CORE_ASSERT(m_Prefab && m_Prefab->GetRootEntity(), "A prefab instance needs its prefab");

		const Entity sourceRoot = m_Prefab->GetRootEntity();
		std::vector<Entity> stack = { sourceRoot };
		while (!stack.empty())
		{
			Entity source = stack.back();
			stack.pop_back();
			m_Sources.push_back(source);
			const std::vector<Entity> children = source.GetChildren();
			for (auto child = children.rbegin(); child != children.rend(); ++child)
			{
				if (!IsNestedSource(*child))
					stack.push_back(*child);
			}
		}

		m_Linked = GetLink(m_Root)->SourceEntity == sourceRoot.GetUUID();
		if (m_Linked)
			PairByLinks();
		else
			PairByNames();
	}

	void PrefabInstance::PairByLinks()
	{
		std::unordered_map<UUID, Entity> sources;
		for (Entity source : m_Sources)
			sources.emplace(source.GetUUID(), source);
		const PrefabInstanceComponent rootLink = *GetLink(m_Root);

		std::vector<Entity> stack = { m_Root };
		while (!stack.empty())
		{
			Entity entity = stack.back();
			stack.pop_back();
			const PrefabInstanceComponent* link = GetLink(entity);
			const bool anotherInstance = link && entity != m_Root && (link->Prefab != rootLink.Prefab || link->SourceEntity == rootLink.SourceEntity);
			if (anotherInstance)
			{
				m_Others.push_back(entity);
				continue;
			}
			const auto source = link ? sources.find(link->SourceEntity) : sources.end();
			if (source != sources.end() && m_Partners.emplace(source->first, entity).second)
				m_Pairs.emplace_back(entity, source->second);
			else if (link)
				m_Unpaired.push_back(entity);
			else
				m_Others.push_back(entity);
			const std::vector<Entity> children = entity.GetChildren();
			stack.insert(stack.end(), children.rbegin(), children.rend());
		}
	}

	void PrefabInstance::PairByNames()
	{
		const AssetHandle handle = GetLink(m_Root)->Prefab;
		std::vector<Pair> stack = { { m_Root, m_Prefab->GetRootEntity() } };
		std::unordered_set<UUID> paired;
		while (!stack.empty())
		{
			const auto [entity, source] = stack.back();
			stack.pop_back();
			m_Pairs.emplace_back(entity, source);
			m_Partners.emplace(source.GetUUID(), entity);
			paired.insert(entity.GetUUID());
			std::vector<Entity> candidates = entity.GetChildren();
			std::vector<Pair> found;
			for (Entity child : source.GetChildren())
			{
				if (IsNestedSource(child))
					continue;
				const auto match = std::ranges::find_if(candidates, [&](Entity candidate) {
					const PrefabInstanceComponent* link = GetLink(candidate);
					return link && link->Prefab == handle && candidate.GetName() == child.GetName();
				});
				if (match == candidates.end())
					continue;
				found.emplace_back(*match, child);
				candidates.erase(match);
			}
			stack.insert(stack.end(), found.rbegin(), found.rend());
		}
		std::vector<Entity> rest = { m_Root };
		while (!rest.empty())
		{
			Entity entity = rest.back();
			rest.pop_back();
			const PrefabInstanceComponent* link = GetLink(entity);
			const bool anotherInstance = link && link->Prefab != handle;
			if (!paired.contains(entity.GetUUID()))
				(link && !anotherInstance ? m_Unpaired : m_Others).push_back(entity);
			if (anotherInstance)
				continue;
			const std::vector<Entity> children = entity.GetChildren();
			rest.insert(rest.end(), children.rbegin(), children.rend());
		}
	}

	Entity PrefabInstance::FindPartner(UUID source) const
	{
		const auto found = m_Partners.find(source);
		return found != m_Partners.end() ? found->second : Entity();
	}

	std::unordered_map<UUID, UUID> PrefabInstance::MakeEntityMap() const
	{
		std::unordered_map<UUID, UUID> map;
		for (const auto& [source, entity] : m_Partners)
			map.emplace(source, entity.GetUUID());
		return map;
	}

	PrefabOverrides PrefabInstance::CollectOverrides() const
	{
		MP_PROFILE_FUNCTION();

		PrefabOverrides overrides;
		const std::unordered_map<UUID, UUID> entities = MakeEntityMap();
		const entt::registry& registry = m_Root.GetScene()->GetRegistry();
		const entt::registry& sourceRegistry = m_Prefab->GetScene()->GetRegistry();
		for (const auto& [entity, source] : m_Pairs)
		{
			std::vector<std::string> paths;
			for (const ComponentInfo* info : ComponentRegistry::GetAll())
			{
				if (!IsSynchronized(*info))
					continue;
				const bool has = info->Has(registry, entity.GetHandle());
				const bool sourceHas = info->Has(sourceRegistry, source.GetHandle());
				if (has != sourceHas)
				{
					paths.push_back((has ? "+" : "-") + info->Name);
					continue;
				}
				const void* component = has ? info->GetConst(registry, entity.GetHandle()) : nullptr;
				const void* sourceComponent = has ? info->GetConst(sourceRegistry, source.GetHandle()) : nullptr;
				if (!component || !sourceComponent)
					continue;
				for (const FieldInfo& field : info->Fields)
				{
					if (!IsSynchronized(field) || (entity == m_Root && IsRootsOwn(*info, field)))
						continue;
					Value base = field.Get(sourceComponent);
					Scene::RemapEntityReferences(base, entities);
					CollectDifferences(field.Get(component), base, info->Name + "/" + field.Name, paths);
				}
			}
			if (entity != m_Root && FindPartner(source.GetParent().GetUUID()) != entity.GetParent())
				paths.emplace_back(ParentPath);
			if (!paths.empty())
				overrides.Paths.emplace(source.GetUUID(), std::move(paths));
		}
		for (Entity source : m_Sources)
		{
			if (!m_Partners.contains(source.GetUUID()))
				overrides.Removed.insert(source.GetUUID());
		}
		for (Entity entity : m_Unpaired)
			overrides.Own.insert(entity.GetUUID());
		return overrides;
	}

	std::optional<PrefabOverrides> PrefabInstance::ReadOverrides() const
	{
		if (Contains(GetLink(m_Root)->Overrides, NotRecorded))
			return std::nullopt;
		PrefabOverrides overrides;
		for (const auto& [entity, source] : m_Pairs)
		{
			std::vector<std::string> paths = GetLink(entity)->Overrides;
			if (entity == m_Root)
			{
				std::erase_if(paths, [&overrides](const std::string& path) {
					if (!path.starts_with(RemovedEntityPrefix))
						return false;
					uint64_t id = 0;
					const char* end = path.data() + path.size();
					const auto [parsed, error] = std::from_chars(path.data() + RemovedEntityPrefix.size(), end, id);
					if (error == std::errc() && parsed == end && id != 0)
						overrides.Removed.insert(UUID(id));
					return true;
				});
			}
			if (!paths.empty())
				overrides.Paths.emplace(source.GetUUID(), std::move(paths));
		}
		for (Entity entity : m_Unpaired)
		{
			if (Contains(GetLink(entity)->Overrides, NotRecorded))
				overrides.Own.insert(entity.GetUUID());
		}
		return overrides;
	}

	void PrefabInstance::WriteLinks()
	{
		const AssetHandle handle = GetLink(m_Root)->Prefab;
		for (auto& [entity, source] : m_Pairs)
		{
			PrefabInstanceComponent& link = entity.HasComponent<PrefabInstanceComponent>() ? entity.GetComponent<PrefabInstanceComponent>() : entity.AddComponent<PrefabInstanceComponent>();
			link.Prefab = handle;
			link.SourceEntity = source.GetUUID();
		}
		m_Linked = true;
	}

	void PrefabInstance::Record()
	{
		const PrefabOverrides overrides = CollectOverrides();
		WriteLinks();
		for (auto& [entity, source] : m_Pairs)
		{
			std::vector<std::string> paths = FindPaths(overrides, source.GetUUID());
			if (entity == m_Root)
			{
				// In the prefab's order: scene files are stable.
				for (Entity candidate : m_Sources)
				{
					if (overrides.Removed.contains(candidate.GetUUID()))
						paths.push_back(fmt::format("{}{}", RemovedEntityPrefix, static_cast<uint64_t>(candidate.GetUUID())));
				}
			}
			entity.GetComponent<PrefabInstanceComponent>().Overrides = std::move(paths);
		}
		for (Entity entity : m_Unpaired)
			entity.GetComponent<PrefabInstanceComponent>().Overrides = { std::string(NotRecorded) };
	}

	Entity PrefabInstance::AddEntity(Entity source, Entity parent)
	{
		Scene& scene = *m_Root.GetScene();
		const entt::registry& sourceRegistry = source.GetScene()->GetRegistry();
		Entity entity = scene.CreateEntityWithUUID(UUID(), source.GetName(), parent);
		for (const ComponentInfo* info : ComponentRegistry::GetAll())
		{
			if (IsSynchronized(*info) && info->Has(sourceRegistry, source.GetHandle()))
				info->CopyTo(info->GetConst(sourceRegistry, source.GetHandle()), scene.GetRegistry(), entity.GetHandle());
		}
		PrefabInstanceComponent& link = entity.AddComponent<PrefabInstanceComponent>();
		link.Prefab = GetLink(m_Root)->Prefab;
		link.SourceEntity = source.GetUUID();
		link.Overrides.clear();
		static_cast<void>(scene.SetSiblingIndex(entity, source.GetScene()->GetSiblingIndex(source)));
		m_Pairs.emplace_back(entity, source);
		m_Partners.emplace(source.GetUUID(), entity);
		return entity;
	}

	void PrefabInstance::AddNested(Entity source, Entity parent, PrefabUpdate& update)
	{
		Scene& scene = *m_Root.GetScene();
		for (Entity child : source.GetChildren())
		{
			if (!IsNestedSource(child))
				continue;
			Entity copy = scene.CopyEntityFrom(*source.GetScene(), child, parent);
			static_cast<void>(scene.SetSiblingIndex(copy, source.GetScene()->GetSiblingIndex(child)));
			update.Created.push_back(copy);
			update.Changed = true;
		}
	}

	bool PrefabInstance::UpdateComponents(Entity target, Entity source, const std::vector<std::string>& paths, const std::unordered_map<UUID, UUID>& entities)
	{
		// Links written before overrides were recorded, or copied from elsewhere: the entity keeps its values.
		if (Contains(paths, NotRecorded))
			return false;
		Scene& scene = *m_Root.GetScene();
		entt::registry& registry = scene.GetRegistry();
		const entt::registry& sourceRegistry = source.GetScene()->GetRegistry();
		bool changed = false;
		for (const ComponentInfo* info : ComponentRegistry::GetAll())
		{
			if (!IsSynchronized(*info))
				continue;
			const bool has = info->Has(registry, target.GetHandle());
			if (!info->Has(sourceRegistry, source.GetHandle()))
			{
				if (has && !info->HasFlag(ComponentFlags::Required) && !Contains(paths, "+" + info->Name))
				{
					static_cast<void>(scene.RemoveComponent(target, *info));
					changed = true;
				}
				continue;
			}
			const void* sourceComponent = info->GetConst(sourceRegistry, source.GetHandle());
			if (!has)
			{
				if (Contains(paths, "-" + info->Name))
					continue;
				info->CopyTo(sourceComponent, registry, target.GetHandle());
				scene.NotifyComponentAdded(target, info->TypeID);
				changed = true;
			}
			if (!sourceComponent)
				continue;
			for (const FieldInfo& field : info->Fields)
			{
				if (!IsSynchronized(field) || (target == m_Root && IsRootsOwn(*info, field)))
					continue;
				Value value = field.Get(sourceComponent);
				Scene::RemapEntityReferences(value, entities);
				// Setting a field may rebuild the storage: the component is looked up for each one.
				const Value own = field.Get(info->GetConst(registry, target.GetHandle()));
				if (own == value)
					continue;
				const std::string prefix = info->Name + "/" + field.Name;
				for (const std::string& path : paths)
				{
					if (path.starts_with(prefix) && (path.size() == prefix.size() || path[prefix.size()] == '/'))
						CopyAt(value, own, std::string_view(path).substr(prefix.size()));
				}
				if (own == value)
					continue;
				if (Result<void> set = scene.SetComponentField(target, *info, field, value); set.IsError())
				{
					MP_CORE_WARN("Updating '{}' from its prefab: {}", target.GetName(), set.GetError());
					continue;
				}
				changed = true;
			}
		}
		return changed;
	}

	PrefabUpdate PrefabInstance::Update(const PrefabOverrides& overrides)
	{
		MP_PROFILE_FUNCTION();

		PrefabUpdate update;
		Scene& scene = *m_Root.GetScene();

		// 1. Entities the prefab no longer has; never by name alone (the links are then another prefab's).
		//    Children first; one with something of the instance's own below it stays, as a plain entity.
		if (m_Linked)
		{
			for (auto it = m_Unpaired.rbegin(); it != m_Unpaired.rend(); ++it)
			{
				Entity entity = *it;
				if (overrides.Own.contains(entity.GetUUID()))
					continue;
				if (entity.GetChildren().empty())
					scene.DestroyEntity(entity);
				else
					entity.RemoveComponent<PrefabInstanceComponent>();
				update.Changed = true;
			}
			m_Unpaired.clear();
		}

		// 2. Entities it has gained (parents before children).
		std::vector<Entity> added;
		for (Entity source : m_Sources)
		{
			if (m_Partners.contains(source.GetUUID()) || overrides.Removed.contains(source.GetUUID()))
				continue;
			const Entity parent = FindPartner(source.GetParent().GetUUID());
			if (!parent)
				continue;
			const bool insideCreated = std::ranges::any_of(update.Created, [&](Entity root) { return parent == root || scene.IsDescendantOf(parent, root); });
			Entity entity = AddEntity(source, parent);
			added.push_back(entity);
			if (!insideCreated)
				update.Created.push_back(entity);
			PrefabUpdate nested;
			AddNested(source, entity, nested);
			update.Changed = true;
		}

		// 3. Values, with references to the entities that now exist.
		const std::unordered_map<UUID, UUID> entities = MakeEntityMap();
		for (const auto& [entity, source] : m_Pairs)
		{
			const std::vector<std::string>& paths = FindPaths(overrides, source.GetUUID());
			update.Changed |= UpdateComponents(entity, source, paths, entities);
			if (entity == m_Root || Contains(paths, ParentPath) || Contains(paths, NotRecorded))
				continue;
			const Entity parent = FindPartner(source.GetParent().GetUUID());
			if (parent && parent != entity.GetParent() && !scene.IsDescendantOf(parent, entity))
			{
				static_cast<void>(scene.SetParent(entity, parent, false));
				update.Changed = true;
			}
		}
		WriteLinks();

		// While the scene runs its systems hear about the new entities' components, now that they are whole.
		for (Entity entity : added)
		{
			for (const ComponentInfo* info : ComponentRegistry::GetAll())
			{
				if (IsSynchronized(*info) && !info->HasFlag(ComponentFlags::Required) && info->Has(scene.GetRegistry(), entity.GetHandle()))
					scene.NotifyComponentAdded(entity, info->TypeID);
			}
		}
		return update;
	}

	PrefabUpdate PrefabInstance::Revert()
	{
		MP_PROFILE_FUNCTION();

		Scene& scene = *m_Root.GetScene();
		PrefabUpdate update;
		std::unordered_set<UUID> existing;
		for (const auto& [entity, source] : m_Pairs)
			existing.insert(entity.GetUUID());
		// What is not the prefab's: gone, with whatever is below it. An entity of the prefab that was moved
		// there comes out first.
		for (const auto& [entity, source] : m_Pairs)
		{
			if (entity != m_Root && !existing.contains(entity.GetParent().GetUUID()))
				static_cast<void>(scene.SetParent(entity, m_Root, false));
		}
		std::vector<UUID> foreign;
		for (Entity entity : GetSubtree(m_Root))
		{
			if (!existing.contains(entity.GetUUID()))
				foreign.push_back(entity.GetUUID());
		}
		for (UUID id : foreign)
		{
			if (Entity entity = scene.GetEntityByUUID(id))
			{
				scene.DestroyEntity(entity);
				update.Changed = true;
			}
		}
		m_Unpaired.clear();
		m_Others.clear();

		const std::vector<Pair> kept = m_Pairs;
		PrefabUpdate values = Update({});
		update.Changed |= values.Changed;
		update.Created = std::move(values.Created);
		for (const auto& [entity, source] : kept)
			AddNested(source, entity, update);
		for (auto& [entity, source] : m_Pairs)
			entity.GetComponent<PrefabInstanceComponent>().Overrides.clear();

		// The prefab's order of children.
		for (Entity source : m_Sources)
		{
			size_t index = 0;
			for (Entity child : source.GetChildren())
			{
				if (const Entity partner = FindPartner(child.GetUUID()))
					static_cast<void>(scene.SetSiblingIndex(partner, index));
				index++;
			}
		}
		return update;
	}

	void PrefabInstance::SetPrefabProvider(PrefabProvider provider)
	{
		GetProvider() = std::move(provider);
	}

	Entity PrefabInstance::FindRoot(Entity entity)
	{
		if (!entity.IsValid() || !GetLink(entity))
			return {};
		while (!IsInstanceRoot(entity))
			entity = entity.GetParent();
		return entity;
	}

	std::vector<Entity> PrefabInstance::FindRoots(const Scene& scene, AssetHandle prefab)
	{
		std::vector<Entity> roots;
		for (Entity entity : scene.GetEntitiesInHierarchyOrder())
		{
			const PrefabInstanceComponent* link = GetLink(entity);
			if (link && (prefab == 0 || link->Prefab == prefab) && IsInstanceRoot(entity))
				roots.push_back(entity);
		}
		return roots;
	}

	void PrefabInstance::RecordAll(Scene& scene)
	{
		MP_PROFILE_FUNCTION();

		for (Entity root : FindRoots(scene))
		{
			const Ref<Prefab> prefab = LoadPrefab(GetLink(root)->Prefab);
			if (prefab && prefab->GetRootEntity())
				PrefabInstance(root, prefab).Record();
		}
	}

	size_t PrefabInstance::UpdateAll(Scene& scene)
	{
		MP_PROFILE_FUNCTION();

		// By ID: updating an instance may destroy one further down.
		std::vector<UUID> ids;
		for (Entity root : FindRoots(scene))
			ids.push_back(root.GetUUID());
		size_t changed = 0;
		for (UUID id : ids)
		{
			const Entity root = scene.GetEntityByUUID(id);
			const PrefabInstanceComponent* link = root ? GetLink(root) : nullptr;
			if (!link || Contains(link->Overrides, NotRecorded))
				continue;
			const Ref<Prefab> prefab = LoadPrefab(link->Prefab);
			if (!prefab || !prefab->GetRootEntity())
				continue;
			PrefabInstance instance(root, prefab);
			const std::optional<PrefabOverrides> overrides = instance.ReadOverrides();
			// Links to other entities: this is another prefab than the one the scene was saved with.
			if (!overrides || !instance.IsLinked())
				continue;
			changed += instance.Update(*overrides).Changed ? 1 : 0;
		}
		return changed;
	}

}
