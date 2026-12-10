#include "mppch.h"
#include "Scene.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"

#include <atomic>

namespace Melaphyre {

	namespace {

		// The profiler category of a scene system's phases, from its registered name.
		ProfileCategory SystemProfileCategory(std::string_view system)
		{
			if (system == "Scripting")
				return ProfileCategory::Scripts;
			if (system == "Network")
				return ProfileCategory::Networking;
			return ProfileCategoryFromName(system).value_or(ProfileCategory::Other);
		}

		bool IsStructuralComponent(const ComponentInfo& info)
		{
			// Identity and hierarchy are rebuilt by the copy itself, never copied field by field.
			return info.TypeID == entt::type_hash<IDComponent>::value() || info.TypeID == entt::type_hash<RelationshipComponent>::value();
		}

	}

	namespace {

		// Scene instance IDs come from one process-wide counter, so two scenes never share one.
		uint64_t NextInstanceID()
		{
			static std::atomic<uint64_t> s_Next{ 1 };
			return s_Next.fetch_add(1, std::memory_order_relaxed);
		}

	}

	Scene::Scene(std::string name)
		: m_Name(std::move(name)), m_InstanceID(NextInstanceID())
	{
		ConnectStructureSignals();
	}

	Scene::~Scene()
	{
		if (m_IsRunning || m_IsSimulating)
			StopSystems();
		DisconnectStructureSignals();
	}

	void Scene::ConnectStructureSignals()
	{
		// Every entity has an ID (created and destroyed with it); LOD groups are what the renderer flattens
		// (RenderScene's LOD cache).
		m_Registry.on_construct<IDComponent>().connect<&Scene::OnEntityCreated>(*this);
		m_Registry.on_destroy<IDComponent>().connect<&Scene::OnEntityDestroyed>(*this);
		m_Registry.on_construct<LODGroupComponent>().connect<&Scene::OnLODGroupChanged>(*this);
		m_Registry.on_update<LODGroupComponent>().connect<&Scene::OnLODGroupChanged>(*this);
		m_Registry.on_destroy<LODGroupComponent>().connect<&Scene::OnLODGroupChanged>(*this);
	}

	void Scene::DisconnectStructureSignals()
	{
		m_Registry.on_construct<IDComponent>().disconnect(this);
		m_Registry.on_destroy<IDComponent>().disconnect(this);
		m_Registry.on_construct<LODGroupComponent>().disconnect(this);
		m_Registry.on_update<LODGroupComponent>().disconnect(this);
		m_Registry.on_destroy<LODGroupComponent>().disconnect(this);
	}

	void Scene::OnEntityCreated(entt::registry&, entt::entity entity)
	{
		RecordStructureChange(entity, true);
	}

	void Scene::OnEntityDestroyed(entt::registry&, entt::entity entity)
	{
		RecordStructureChange(entity, false);
	}

	void Scene::OnLODGroupChanged(entt::registry&, entt::entity)
	{
		m_LODGroupVersion++;
	}

	void Scene::RecordStructureChange(entt::entity entity, bool created)
	{
		if (m_StructureLog.empty())
			m_StructureLog.resize(StructureLogCapacity);
		StructureChange& change = m_StructureLog[m_StructureSequence % StructureLogCapacity];
		change.Handle = entity;
		// The ID is set when IDComponent is constructed (and still there while it is destroyed).
		const IDComponent* id = m_Registry.try_get<IDComponent>(entity);
		change.ID = id ? id->ID : UUID(0);
		change.Created = created;
		m_StructureSequence++;
	}

	const Scene::StructureChange* Scene::GetStructureChange(uint64_t sequence) const
	{
		if (sequence >= m_StructureSequence || m_StructureSequence - sequence > StructureLogCapacity || m_StructureLog.empty())
			return nullptr;
		return &m_StructureLog[sequence % StructureLogCapacity];
	}

	Ref<Scene> Scene::Copy(const Scene& source)
	{
		MP_PROFILE_FUNCTION();

		Ref<Scene> copy = CreateRef<Scene>(source.m_Name);
		copy->m_FixedTimestep = source.m_FixedTimestep;
		copy->m_MaxFixedStepsPerFrame = source.m_MaxFixedStepsPerFrame;
		copy->m_TimeScale = source.m_TimeScale;

		for (Entity sourceEntity : source.GetEntitiesInHierarchyOrder())
		{
			Entity entity = copy->CreateEntityWithUUID(sourceEntity.GetUUID(), sourceEntity.GetName());
			for (const ComponentInfo* info : ComponentRegistry::GetAll())
			{
				if (!info->IsSerialized() || info->TypeID == entt::type_hash<IDComponent>::value())
					continue;
				if (info->Has(source.m_Registry, sourceEntity.GetHandle()))
					info->CopyTo(info->GetConst(source.m_Registry, sourceEntity.GetHandle()), copy->m_Registry, entity.GetHandle());
			}
		}

		copy->m_RootEntities = source.m_RootEntities;
		copy->UpdateWorldTransforms();
		return copy;
	}

	Entity Scene::CreateEntity(const std::string& name)
	{
		return CreateEntityWithUUID(UUID(), name, Entity());
	}

	Entity Scene::CreateEntity(const std::string& name, Entity parent)
	{
		return CreateEntityWithUUID(UUID(), name, parent);
	}

	Entity Scene::CreateEntityWithUUID(UUID uuid, const std::string& name)
	{
		return CreateEntityWithUUID(uuid, name, Entity());
	}

	Entity Scene::CreateEntityWithUUID(UUID uuid, const std::string& name, Entity parent)
	{
		if (static_cast<uint64_t>(uuid) == 0 || m_EntityMap.contains(uuid))
		{
			MP_CORE_ERROR("Cannot create entity '{}': UUID {} is {}", name, uuid, static_cast<uint64_t>(uuid) == 0 ? "zero" : "already in use");
			return {};
		}

		Entity entity(m_Registry.create(), this);
		m_Registry.emplace<IDComponent>(entity.GetHandle(), uuid);
		EntityInfoComponent& info = m_Registry.emplace<EntityInfoComponent>(entity.GetHandle());
		if (!name.empty())
			info.Name = name;
		m_Registry.emplace<RelationshipComponent>(entity.GetHandle());
		m_Registry.emplace<TransformComponent>(entity.GetHandle());
		m_Registry.emplace<WorldTransformComponent>(entity.GetHandle());
		m_EntityMap.emplace(uuid, entity.GetHandle());

		const Entity attachedParent = parent.IsValid() && parent.GetScene() == this ? parent : Entity();
		AttachToParent(entity, attachedParent);
		// A new entity is active itself; under an inactive parent it starts inactive in the hierarchy.
		m_Registry.get<WorldTransformComponent>(entity.GetHandle()).ActiveInHierarchy = !attachedParent || IsActiveInHierarchy(attachedParent);
		for (RunningSystem& system : m_Systems)
			system.System->OnEntityCreated(entity);
		return entity;
	}

	void Scene::DestroyEntity(Entity entity)
	{
		if (!IsValid(entity))
			return;

		if (m_IsRunning || m_IsSimulating)
		{
			const UUID uuid = entity.GetUUID();
			if (m_PendingDestroySet.insert(uuid).second)
				m_PendingDestroy.push_back(uuid);
			return;
		}
		DestroyEntityImmediate(entity);
	}

	void Scene::DestroyEntityImmediate(Entity entity)
	{
		// Children first, so systems never see a child whose parent is already gone.
		std::vector<Entity> subtree;
		std::vector<Entity> stack = { entity };
		while (!stack.empty())
		{
			Entity current = stack.back();
			stack.pop_back();
			subtree.push_back(current);
			for (Entity child : current.GetChildren())
				stack.push_back(child);
		}

		DetachFromParent(entity);
		for (auto it = subtree.rbegin(); it != subtree.rend(); ++it)
		{
			for (RunningSystem& system : m_Systems)
				system.System->OnEntityDestroyed(*it);

			const UUID uuid = it->GetUUID();
			m_EntityMap.erase(uuid);
			m_PendingDestroySet.erase(uuid);
			m_Registry.destroy(it->GetHandle());
		}
	}

	void Scene::ProcessPendingDestroys()
	{
		if (m_PendingDestroy.empty())
			return;
		MP_PROFILE_FUNCTION();
		// Destroying can queue more destructions (OnDestroy callbacks); process until stable.
		while (!m_PendingDestroy.empty())
		{
			std::vector<UUID> pending = std::move(m_PendingDestroy);
			m_PendingDestroy.clear();
			for (UUID uuid : pending)
			{
				if (Entity entity = GetEntityByUUID(uuid))
					DestroyEntityImmediate(entity);
			}
		}
		m_PendingDestroySet.clear();
	}

	bool Scene::RemapEntityReferences(Value& value, const std::unordered_map<UUID, UUID>& mapping)
	{
		switch (value.GetType())
		{
			case ValueType::Entity:
			{
				auto it = mapping.find(value.GetEntity());
				if (it == mapping.end())
					return false;
				value = Value::Entity(it->second);
				return true;
			}
			case ValueType::Array:
			{
				bool changed = false;
				for (Value& element : value.GetArray())
					changed |= RemapEntityReferences(element, mapping);
				return changed;
			}
			case ValueType::Map:
			{
				bool changed = false;
				for (auto& [key, element] : value.GetMap())
					changed |= RemapEntityReferences(element, mapping);
				return changed;
			}
			default:
				return false;
		}
	}

	Entity Scene::DuplicateEntity(Entity entity)
	{
		if (!IsValid(entity))
			return {};

		std::unordered_map<UUID, UUID> mapping;
		Entity copy = CopySubtree(*this, entity, entity.GetParent(), GetSiblingIndex(entity) + 1, mapping);
		NotifySubtreeAdded(copy);
		return copy;
	}

	Entity Scene::CopyEntityFrom(const Scene& source, Entity sourceRoot)
	{
		return CopyEntityFrom(source, sourceRoot, Entity());
	}

	Entity Scene::CopyEntityFrom(const Scene& source, Entity sourceRoot, Entity parent)
	{
		if (!source.IsValid(sourceRoot))
			return {};

		std::unordered_map<UUID, UUID> ids;
		return CopyEntityFrom(source, sourceRoot, parent, ids);
	}

	Entity Scene::CopyEntityFrom(const Scene& source, Entity sourceRoot, Entity parent, std::unordered_map<UUID, UUID>& ids)
	{
		if (!source.IsValid(sourceRoot))
			return {};

		Entity copy = CopySubtree(source, sourceRoot, parent, std::nullopt, ids);
		NotifySubtreeAdded(copy);
		return copy;
	}

	void Scene::NotifySubtreeAdded(Entity root)
	{
		if (m_Systems.empty() || !root)
			return;

		// Parents before children, siblings in order: systems see a deterministic sequence.
		std::vector<Entity> stack = { root };
		while (!stack.empty())
		{
			Entity entity = stack.back();
			stack.pop_back();
			for (RunningSystem& system : m_Systems)
				system.System->OnEntityCreated(entity);
			for (const ComponentInfo* info : ComponentRegistry::GetAll())
			{
				// Required and runtime-only components are part of every entity, not news to systems.
				if (!info->HasFlag(ComponentFlags::Required) && info->IsSerialized() && info->Has(m_Registry, entity.GetHandle()))
					NotifyComponentAdded(entity, info->TypeID);
			}
			std::vector<Entity> children = entity.GetChildren();
			for (auto it = children.rbegin(); it != children.rend(); ++it)
				stack.push_back(*it);
		}
	}

	Entity Scene::Instantiate(const Prefab& prefab, std::optional<glm::vec3> position, std::optional<glm::quat> rotation)
	{
		return Instantiate(prefab, position, rotation, Entity());
	}

	Entity Scene::Instantiate(const Prefab& prefab, std::optional<glm::vec3> position, std::optional<glm::quat> rotation, Entity parent)
	{
		MP_PROFILE_FUNCTION();

		Entity sourceRoot = prefab.GetRootEntity();
		if (!sourceRoot)
		{
			MP_CORE_ERROR("Cannot instantiate prefab {}: it has no root entity", prefab.GetHandle());
			return {};
		}

		prefab.UpdateNestedInstances();
		std::unordered_map<UUID, UUID> mapping;
		Entity root = CopySubtree(*prefab.GetScene(), sourceRoot, parent, std::nullopt, mapping);
		if (!root)
			return {};

		std::vector<Entity> sources = { sourceRoot };
		while (!sources.empty())
		{
			const Entity source = sources.back();
			sources.pop_back();
			PrefabInstanceComponent& instance = m_Registry.emplace_or_replace<PrefabInstanceComponent>(GetEntityByUUID(mapping.at(source.GetUUID())).GetHandle());
			instance.Prefab = prefab.GetHandle();
			instance.SourceEntity = source.GetUUID();
			instance.Overrides.clear();
			for (Entity child : source.GetChildren())
			{
				// An instance of another prefab inside this one stays that prefab's.
				if (!child.HasComponent<PrefabInstanceComponent>())
					sources.push_back(child);
			}
		}

		TransformComponent& transform = root.GetTransform();
		if (position)
			transform.Translation = *position;
		if (rotation)
			transform.SetRotation(*rotation);

		NotifySubtreeAdded(root);
		return root;
	}

	Entity Scene::CopySubtree(const Scene& source, Entity sourceRoot, Entity targetParent, std::optional<size_t> index, std::unordered_map<UUID, UUID>& mapping)
	{
		// Source entities in hierarchy order (parents first).
		std::vector<Entity> sourceEntities;
		std::vector<Entity> stack = { sourceRoot };
		while (!stack.empty())
		{
			Entity current = stack.back();
			stack.pop_back();
			sourceEntities.push_back(current);
			std::vector<Entity> children = current.GetChildren();
			for (auto it = children.rbegin(); it != children.rend(); ++it)
				stack.push_back(*it);
		}

		std::vector<Entity> copies;
		copies.reserve(sourceEntities.size());
		for (Entity sourceEntity : sourceEntities)
		{
			const UUID uuid = mapping.try_emplace(sourceEntity.GetUUID(), UUID()).first->second;
			MP_CORE_ASSERT(!m_EntityMap.contains(uuid), "The UUID chosen for a copied entity is taken");
			Entity copy(m_Registry.create(), this);
			m_Registry.emplace<IDComponent>(copy.GetHandle(), uuid);
			m_EntityMap.emplace(uuid, copy.GetHandle());

			for (const ComponentInfo* info : ComponentRegistry::GetAll())
			{
				if (!info->IsSerialized() || IsStructuralComponent(*info))
					continue;
				if (info->Has(source.m_Registry, sourceEntity.GetHandle()))
					info->CopyTo(info->GetConst(source.m_Registry, sourceEntity.GetHandle()), m_Registry, copy.GetHandle());
			}
			m_Registry.emplace_or_replace<WorldTransformComponent>(copy.GetHandle());
			copies.push_back(copy);
		}

		// Rebuild the hierarchy inside the copy.
		for (size_t i = 0; i < sourceEntities.size(); i++)
		{
			const RelationshipComponent& sourceRelationship = sourceEntities[i].GetComponent<RelationshipComponent>();
			RelationshipComponent relationship;
			if (i > 0)
			{
				auto parent = mapping.find(sourceRelationship.Parent);
				relationship.Parent = parent != mapping.end() ? parent->second : copies.front().GetUUID();
			}
			for (UUID child : sourceRelationship.Children)
			{
				// Only children that were actually copied (inconsistent source data is skipped).
				if (auto copied = mapping.find(child); copied != mapping.end())
					relationship.Children.push_back(copied->second);
			}
			m_Registry.emplace<RelationshipComponent>(copies[i].GetHandle(), std::move(relationship));
		}
		AttachToParent(copies.front(), targetParent.IsValid() && targetParent.GetScene() == this ? targetParent : Entity(), index);
		// The copies' states are where they start, not changes (systems hear about the new entities).
		RefreshActiveStates(copies.front(), false);

		// References between copied entities now point at the copies.
		for (Entity copy : copies)
		{
			for (const ComponentInfo* info : ComponentRegistry::GetAll())
			{
				if (!info->IsSerialized() || IsStructuralComponent(*info))
					continue;
				void* component = info->Get(m_Registry, copy.GetHandle());
				if (!component)
					continue;
				for (const FieldInfo& field : info->Fields)
				{
					if (field.HasFlag(FieldFlags::ReadOnly) || !field.IsSerialized())
						continue;
					if (field.Type != ValueType::Entity && field.Type != ValueType::Array && field.Type != ValueType::Map)
						continue;
					Value value = field.Get(component);
					if (RemapEntityReferences(value, mapping))
					{
						if (Result<void> set = field.Set(component, value); set.IsError())
							MP_CORE_WARN("Copying '{}': cannot remap {}.{}: {}", copy.GetName(), info->Name, field.Name, set.GetError());
					}
				}
			}
		}
		return copies.front();
	}

	bool Scene::IsValid(Entity entity) const
	{
		return entity.GetScene() == this && m_Registry.valid(entity.GetHandle());
	}

	bool Scene::IsPendingDestroy(Entity entity) const
	{
		return IsValid(entity) && m_PendingDestroySet.contains(entity.GetUUID());
	}

	Entity Scene::GetEntityByUUID(UUID uuid) const
	{
		auto it = m_EntityMap.find(uuid);
		if (it == m_EntityMap.end())
			return {};
		return Entity(it->second, const_cast<Scene*>(this));
	}

	Entity Scene::FindEntityByName(std::string_view name) const
	{
		for (Entity entity : GetEntitiesInHierarchyOrder())
		{
			if (entity.GetName() == name)
				return entity;
		}
		return {};
	}

	std::vector<Entity> Scene::FindEntitiesWithTag(std::string_view tag) const
	{
		std::vector<Entity> result;
		for (Entity entity : GetEntitiesInHierarchyOrder())
		{
			if (entity.GetComponent<EntityInfoComponent>().Tag == tag)
				result.push_back(entity);
		}
		return result;
	}

	Entity Scene::GetPrimaryCameraEntity() const
	{
		// Only the cameras, not every entity: scripts ask once per call (Camera.main,
		// Camera.WorldToScreenPoint, every frame for HUDs that follow the world), and so do the renderer
		// and the audio listener. Walking the whole hierarchy each time made a 230-entity HUD game spend
		// most of its frame here.
		Entity best;
		int32_t bestDepth = 0;
		for (const entt::entity handle : m_Registry.view<const CameraComponent>())
		{
			const CameraComponent& camera = m_Registry.get<const CameraComponent>(handle);
			Entity entity(handle, const_cast<Scene*>(this));
			if (!camera.Primary || !IsActiveInHierarchy(entity))
				continue;
			if (!best || camera.Depth > bestDepth || (camera.Depth == bestDepth && GetHierarchyPosition(entity) < GetHierarchyPosition(best)))
			{
				best = entity;
				bestDepth = camera.Depth;
			}
		}
		return best;
	}

	std::vector<size_t> Scene::GetHierarchyPosition(Entity entity) const
	{
		// Sibling indices from the root down: compared lexicographically, they give hierarchy order
		// (a parent's position is a prefix of its children's).
		std::vector<size_t> position;
		for (size_t depth = 0; entity && depth <= m_EntityMap.size(); depth++)
		{
			Entity parent = entity.GetParent();
			const std::vector<UUID>& siblings = parent ? parent.GetComponent<RelationshipComponent>().Children : m_RootEntities;
			position.push_back(static_cast<size_t>(std::find(siblings.begin(), siblings.end(), entity.GetUUID()) - siblings.begin()));
			entity = parent;
		}
		std::reverse(position.begin(), position.end());
		return position;
	}

	std::vector<Entity> Scene::GetEntitiesInHierarchyOrder() const
	{
		std::vector<Entity> result;
		result.reserve(m_EntityMap.size());
		std::vector<UUID> stack(m_RootEntities.rbegin(), m_RootEntities.rend());
		while (!stack.empty())
		{
			// More visits than entities means the hierarchy contains a cycle: stop instead of looping.
			if (result.size() > m_EntityMap.size())
			{
				MP_CORE_ERROR("Scene '{}': the hierarchy contains a cycle", m_Name);
				break;
			}
			const UUID uuid = stack.back();
			stack.pop_back();
			Entity entity = GetEntityByUUID(uuid);
			if (!entity)
				continue;
			result.push_back(entity);
			const std::vector<UUID>& children = entity.GetComponent<RelationshipComponent>().Children;
			for (auto it = children.rbegin(); it != children.rend(); ++it)
				stack.push_back(*it);
		}
		return result;
	}

	void Scene::DetachFromParent(Entity entity)
	{
		RelationshipComponent& relationship = entity.GetComponent<RelationshipComponent>();
		const UUID uuid = entity.GetUUID();
		std::vector<UUID>* siblings = &m_RootEntities;
		if (Entity parent = GetEntityByUUID(relationship.Parent))
			siblings = &parent.GetComponent<RelationshipComponent>().Children;
		std::erase(*siblings, uuid);
		relationship.Parent = 0;
	}

	void Scene::AttachToParent(Entity entity, Entity parent, std::optional<size_t> index)
	{
		RelationshipComponent& relationship = entity.GetComponent<RelationshipComponent>();
		std::vector<UUID>* siblings = &m_RootEntities;
		relationship.Parent = 0;
		if (parent)
		{
			relationship.Parent = parent.GetUUID();
			siblings = &parent.GetComponent<RelationshipComponent>().Children;
		}
		const size_t position = index ? std::min(*index, siblings->size()) : siblings->size();
		siblings->insert(siblings->begin() + static_cast<ptrdiff_t>(position), entity.GetUUID());
	}

	Result<void> Scene::SetParent(Entity entity, Entity parent, bool keepWorldTransform)
	{
		if (!IsValid(entity))
			return Error("SetParent: invalid entity");
		if (parent && !IsValid(parent))
			return Error("SetParent: the new parent is not in this scene");
		if (parent == entity)
			return Error("SetParent: '{}' cannot be its own parent", entity.GetName());
		if (parent && IsDescendantOf(parent, entity))
			return Error("SetParent: '{}' is a descendant of '{}'", parent.GetName(), entity.GetName());

		const glm::mat4 world = GetWorldTransform(entity);
		const UUID previousParent = entity.GetComponent<RelationshipComponent>().Parent;
		DetachFromParent(entity);
		AttachToParent(entity, parent);

		if (keepWorldTransform)
		{
			if (Result<void> kept = SetWorldTransform(entity, world); kept.IsError())
				MP_CORE_WARN("SetParent: '{}' keeps its local transform: {}", entity.GetName(), kept.GetError());
		}
		if (entity.GetComponent<RelationshipComponent>().Parent != previousParent)
		{
			m_ParentVersion++;
			for (RunningSystem& system : m_Systems)
				system.System->OnEntityParentChanged(entity);
			// Under an inactive parent the subtree becomes inactive in the hierarchy (and vice versa).
			RefreshActiveStates(entity, true);
		}
		return {};
	}

	Result<void> Scene::SetSiblingIndex(Entity entity, size_t index)
	{
		if (!IsValid(entity))
			return Error("SetSiblingIndex: invalid entity");
		Entity parent = entity.GetParent();
		DetachFromParent(entity);
		AttachToParent(entity, parent, index);
		return {};
	}

	size_t Scene::GetSiblingIndex(Entity entity) const
	{
		const UUID uuid = entity.GetUUID();
		const std::vector<UUID>* siblings = &m_RootEntities;
		if (Entity parent = entity.GetParent())
			siblings = &parent.GetComponent<RelationshipComponent>().Children;
		auto it = std::find(siblings->begin(), siblings->end(), uuid);
		return static_cast<size_t>(std::distance(siblings->begin(), it));
	}

	bool Scene::IsDescendantOf(Entity entity, Entity ancestor) const
	{
		if (!IsValid(entity) || !IsValid(ancestor))
			return false;
		const UUID ancestorUUID = ancestor.GetUUID();
		UUID current = entity.GetComponent<RelationshipComponent>().Parent;
		// The hierarchy is acyclic by construction; the bound guards against corrupted data.
		for (size_t depth = 0; static_cast<uint64_t>(current) != 0 && depth <= m_EntityMap.size(); depth++)
		{
			if (current == ancestorUUID)
				return true;
			Entity parent = GetEntityByUUID(current);
			if (!parent)
				return false;
			current = parent.GetComponent<RelationshipComponent>().Parent;
		}
		return false;
	}

	bool Scene::IsActiveInHierarchy(Entity entity) const
	{
		for (size_t depth = 0; entity && depth <= m_EntityMap.size(); depth++)
		{
			if (!entity.GetComponent<EntityInfoComponent>().Active)
				return false;
			entity = entity.GetParent();
		}
		return true;
	}

	void Scene::SetEntityActive(Entity entity, bool active)
	{
		if (!IsValid(entity))
			return;
		EntityInfoComponent& info = entity.GetComponent<EntityInfoComponent>();
		if (info.Active == active)
			return;
		info.Active = active;
		const ComponentInfo* component = ComponentRegistry::Find<EntityInfoComponent>();
		MP_CORE_ASSERT(component, "EntityInfo is not registered");
		// Reports the field change and refreshes the subtree's active states.
		NotifyComponentChanged(entity, *component);
	}

	void Scene::RefreshActiveStates(Entity root, bool notify)
	{
		if (!IsValid(root))
			return;
		const Entity parent = root.GetParent();
		// Exact, not the parent's cached state: an ancestor written directly may not be reported yet.
		const bool parentActive = !parent || IsActiveInHierarchy(parent);

		std::vector<UUID> changed;
		std::vector<std::pair<entt::entity, bool>> stack = { { root.GetHandle(), parentActive } };
		for (size_t visited = 0; !stack.empty() && visited <= m_EntityMap.size(); visited++)
		{
			const auto [handle, ancestorsActive] = stack.back();
			stack.pop_back();
			const bool active = ancestorsActive && m_Registry.get<EntityInfoComponent>(handle).Active;
			WorldTransformComponent& cached = m_Registry.get<WorldTransformComponent>(handle);
			if (cached.ActiveInHierarchy != active)
			{
				cached.ActiveInHierarchy = active;
				changed.push_back(m_Registry.get<IDComponent>(handle).ID);
			}
			// Parents before children, siblings in order.
			const std::vector<UUID>& children = m_Registry.get<RelationshipComponent>(handle).Children;
			for (auto it = children.rbegin(); it != children.rend(); ++it)
			{
				if (auto child = m_EntityMap.find(*it); child != m_EntityMap.end())
					stack.emplace_back(child->second, active);
			}
		}
		if (notify)
			NotifyActiveChanges(changed);
	}

	void Scene::NotifyActiveChanges(const std::vector<UUID>& changed)
	{
		for (UUID uuid : changed)
		{
			// A system may destroy entities while it is told (immediately in edit mode).
			Entity entity = GetEntityByUUID(uuid);
			if (!entity)
				continue;
			for (RunningSystem& system : m_Systems)
				system.System->OnEntityActiveChanged(entity);
		}
	}

	bool Scene::IsHierarchyOrderCurrent() const
	{
		if (!m_HierarchyOrderReusable || m_HierarchyRoots != m_RootEntities)
			return false;
		const auto* ids = m_Registry.storage<IDComponent>();
		const auto* relationships = m_Registry.storage<RelationshipComponent>();
		if (!ids || !relationships)
			return false;
		// Every node is still the same entity with the same children in the same order (destroyed entities
		// fail valid(); a new entity with an old ID has another handle).
		size_t child = 0;
		for (const HierarchyNode& node : m_HierarchyOrder)
		{
			if (!m_Registry.valid(node.Handle) || !ids->contains(node.Handle) || ids->get(node.Handle).ID != node.ID || !relationships->contains(node.Handle))
				return false;
			const std::vector<UUID>& children = relationships->get(node.Handle).Children;
			if (children.size() != node.ChildCount || !std::equal(children.begin(), children.end(), m_HierarchyChildren.begin() + static_cast<ptrdiff_t>(child)))
				return false;
			child += node.ChildCount;
		}
		return true;
	}

	void Scene::RebuildHierarchyOrder()
	{
		MP_PROFILE_FUNCTION();

		m_HierarchyOrder.clear();
		m_HierarchyChildren.clear();
		m_HierarchyRoots = m_RootEntities;
		m_HierarchyOrderReusable = true;
		std::vector<std::pair<UUID, uint32_t>>& stack = m_HierarchyStack;
		stack.clear();
		for (auto it = m_RootEntities.rbegin(); it != m_RootEntities.rend(); ++it)
			stack.emplace_back(*it, HierarchyNode::NoParent);
		const auto& relationships = m_Registry.storage<RelationshipComponent>();
		size_t visited = 0;
		while (!stack.empty())
		{
			if (++visited > m_EntityMap.size())
			{
				MP_CORE_ERROR("Scene '{}': the hierarchy contains a cycle", m_Name);
				m_HierarchyOrderReusable = false;
				break;
			}
			const auto [id, parent] = stack.back();
			stack.pop_back();
			const auto found = m_EntityMap.find(id);
			if (found == m_EntityMap.end() || !relationships.contains(found->second))
			{
				// A dangling reference: an entity created later with this ID would not change any list.
				m_HierarchyOrderReusable = false;
				continue;
			}
			const std::vector<UUID>& children = relationships.get(found->second).Children;
			const uint32_t node = static_cast<uint32_t>(m_HierarchyOrder.size());
			m_HierarchyOrder.push_back({ found->second, id, parent, static_cast<uint32_t>(children.size()) });
			m_HierarchyChildren.insert(m_HierarchyChildren.end(), children.begin(), children.end());
			for (auto it = children.rbegin(); it != children.rend(); ++it)
				stack.emplace_back(*it, node);
		}
	}

	std::span<const Scene::HierarchyNode> Scene::GetHierarchyOrder()
	{
		if (!IsHierarchyOrderCurrent())
			RebuildHierarchyOrder();
		return m_HierarchyOrder;
	}

	void Scene::UpdateWorldTransforms()
	{
		MP_PROFILE_FUNCTION();

		const std::span<const HierarchyNode> order = GetHierarchyOrder();
		m_TransformStates.resize(order.size());
		// Active states written directly since they were last reported (empty, no allocation, normally).
		std::vector<UUID> activeChanges;
		// The storages, looked up once: registry.get finds a component's storage in a hash map per call.
		auto& transforms = m_Registry.storage<TransformComponent>();
		auto& worlds = m_Registry.storage<WorldTransformComponent>();
		auto& infos = m_Registry.storage<EntityInfoComponent>();
		for (size_t index = 0; index < order.size(); index++)
		{
			const HierarchyNode& node = order[index];
			// Parents come first: their state is final.
			const TransformState* parent = node.Parent == HierarchyNode::NoParent ? nullptr : &m_TransformStates[node.Parent];
			const UUID parentID = parent ? order[node.Parent].ID : UUID(0);
			const TransformComponent& transform = transforms.get(node.Handle);
			WorldTransformComponent& cached = worlds.get(node.Handle);
			// The same local values (exactly) under the same parent, whose matrix was kept too, give the same
			// matrix: static entities cost no matrix work (Docs/Design/Instancing.md §7). NaN never compares
			// equal, so non-finite transforms are recomputed every time, as before.
			const bool changed = (parent && parent->Changed) || !cached.m_Composed || cached.m_Parent != parentID || cached.m_Translation != transform.Translation || cached.m_Rotation != transform.Rotation || cached.m_Scale != transform.Scale;
			if (changed)
			{
				const glm::mat4 local = transform.GetLocalMatrix();
				cached.Matrix = parent ? *parent->World * local : local;
				cached.m_Translation = transform.Translation;
				cached.m_Rotation = transform.Rotation;
				cached.m_Scale = transform.Scale;
				cached.m_Parent = parentID;
				cached.m_Composed = true;
			}
			const bool active = (!parent || parent->Active) && infos.get(node.Handle).Active;
			if (cached.ActiveInHierarchy != active)
			{
				cached.ActiveInHierarchy = active;
				if (!m_Systems.empty())
					activeChanges.push_back(node.ID);
			}
			m_TransformStates[index] = { &cached.Matrix, active, changed };
		}
		// After the traversal: systems may change the hierarchy while they are told.
		NotifyActiveChanges(activeChanges);
	}

	glm::mat4 Scene::GetWorldTransform(Entity entity) const
	{
		glm::mat4 world(1.0f);
		for (size_t depth = 0; entity && depth <= m_EntityMap.size(); depth++)
		{
			world = entity.GetComponent<TransformComponent>().GetLocalMatrix() * world;
			entity = entity.GetParent();
		}
		return world;
	}

	Result<void> Scene::SetWorldTransform(Entity entity, const glm::mat4& world)
	{
		if (!IsValid(entity))
			return Error("SetWorldTransform: invalid entity");

		glm::mat4 local = world;
		if (Entity parent = entity.GetParent())
			local = glm::inverse(GetWorldTransform(parent)) * world;

		glm::vec3 translation, scale;
		glm::quat rotation;
		if (!Math::DecomposeTransform(local, translation, rotation, scale))
			return Error("the transform has a zero scale or is not affine");

		TransformComponent& transform = entity.GetTransform();
		transform.Translation = translation;
		transform.SetRotation(rotation);
		transform.Scale = scale;
		return {};
	}

	void* Scene::AddComponent(Entity entity, const ComponentInfo& component)
	{
		MP_CORE_ASSERT(IsValid(entity), "AddComponent on an invalid entity");
		const bool existed = component.Has(m_Registry, entity.GetHandle());
		void* data = component.Add(m_Registry, entity.GetHandle());
		if (!existed)
			NotifyComponentAdded(entity, component.TypeID);
		return data;
	}

	Result<void> Scene::RemoveComponent(Entity entity, const ComponentInfo& component)
	{
		if (!IsValid(entity))
			return Error("RemoveComponent: invalid entity");
		if (component.HasFlag(ComponentFlags::Required))
			return Error("{} cannot be removed", component.DisplayName);
		if (!component.Has(m_Registry, entity.GetHandle()))
			return Error("'{}' has no {} component", entity.GetName(), component.DisplayName);
		NotifyComponentRemoved(entity, component.TypeID);
		component.Remove(m_Registry, entity.GetHandle());
		return {};
	}

	void Scene::NotifyComponentAdded(Entity entity, entt::id_type type)
	{
		if (m_Systems.empty())
			return;
		if (const ComponentInfo* info = ComponentRegistry::Find(type))
		{
			for (RunningSystem& system : m_Systems)
				system.System->OnComponentAdded(entity, *info);
		}
	}

	void Scene::NotifyComponentRemoved(Entity entity, entt::id_type type)
	{
		if (m_Systems.empty())
			return;
		if (const ComponentInfo* info = ComponentRegistry::Find(type))
		{
			for (RunningSystem& system : m_Systems)
				system.System->OnComponentRemoved(entity, *info);
		}
	}

	Result<void> Scene::SetComponentField(Entity entity, const ComponentInfo& component, const FieldInfo& field, const Value& value)
	{
		if (!IsValid(entity))
			return Error("{}.{}: the entity does not exist", component.Name, field.Name);
		void* data = component.Get(m_Registry, entity.GetHandle());
		if (!data)
			return Error("'{}' has no {} component", entity.GetName(), component.DisplayName);
		if (Result<void> set = field.Set(data, value); set.IsError())
			return set;
		NotifyComponentChanged(entity, component);
		return {};
	}

	void Scene::NotifyComponentChanged(Entity entity, const ComponentInfo& component)
	{
		for (RunningSystem& system : m_Systems)
			system.System->OnComponentChanged(entity, component);
		// EntityInfo holds the active flag: the subtree's active states may have changed with it.
		if (component.TypeID == entt::type_hash<EntityInfoComponent>::value())
			RefreshActiveStates(entity, true);
	}

	void Scene::StartSystems(bool simulation)
	{
		std::vector<const SceneSystemDescriptor*> descriptors;
		for (const SceneSystemDescriptor& descriptor : SceneSystemRegistry::GetAll())
		{
			if (!simulation || descriptor.RunsInSimulation)
				descriptors.push_back(&descriptor);
		}
		std::stable_sort(descriptors.begin(), descriptors.end(), [](const auto* a, const auto* b) { return a->Order < b->Order; });

		for (const SceneSystemDescriptor* descriptor : descriptors)
		{
			Scope<ISceneSystem> system = descriptor->Create(*this);
			if (!system)
			{
				MP_CORE_ERROR("Scene system '{}' failed to start; the scene runs without it", descriptor->Name);
				continue;
			}
			RunningSystem& running = m_Systems.emplace_back(RunningSystem{ descriptor->Name, descriptor->Order, std::move(system), {} });
			// The profiler shows each phase of each system ("Physics.FixedUpdate") in the module's category.
			const ProfileCategory category = SystemProfileCategory(descriptor->Name);
			constexpr std::array<std::string_view, static_cast<size_t>(SystemPhase::Count)> PhaseNames = { "BeginFrame", "FixedUpdate", "Update", "LateUpdate", "PostUpdate" };
			for (size_t phase = 0; phase < PhaseNames.size(); phase++)
				running.ProfileScopes[phase] = Profiler::RegisterScope(fmt::format("{}.{}", descriptor->Name, PhaseNames[phase]), category);
		}
		for (RunningSystem& system : m_Systems)
			system.System->OnRuntimeStart();
	}

	void Scene::StopSystems()
	{
		for (auto it = m_Systems.rbegin(); it != m_Systems.rend(); ++it)
			it->System->OnRuntimeStop();
		// Destroy in reverse creation order: later systems may depend on earlier ones.
		while (!m_Systems.empty())
			m_Systems.pop_back();
	}

	void Scene::OnRuntimeStart()
	{
		MP_PROFILE_FUNCTION();
		if (m_IsRunning || m_IsSimulating)
			return;

		m_IsRunning = true;
		m_IsPaused = false;
		m_StepFrames = 0;
		m_FixedAccumulator = 0.0f;
		m_Time = 0.0;
		m_UnscaledTime = 0.0;
		m_FrameCount = 0;
		UpdateWorldTransforms();
		StartSystems(false);
	}

	void Scene::OnRuntimeStop()
	{
		MP_PROFILE_FUNCTION();
		if (!m_IsRunning)
			return;

		StopSystems();
		m_IsRunning = false;
		ProcessPendingDestroys();
	}

	void Scene::OnSimulationStart()
	{
		if (m_IsRunning || m_IsSimulating)
			return;

		m_IsSimulating = true;
		m_IsPaused = false;
		m_StepFrames = 0;
		m_FixedAccumulator = 0.0f;
		m_Time = 0.0;
		m_UnscaledTime = 0.0;
		m_FrameCount = 0;
		UpdateWorldTransforms();
		StartSystems(true);
	}

	void Scene::OnSimulationStop()
	{
		if (!m_IsSimulating)
			return;

		StopSystems();
		m_IsSimulating = false;
		ProcessPendingDestroys();
	}

	void Scene::OnUpdateRuntime(Timestep timestep)
	{
		if (m_IsRunning)
			Advance(timestep);
	}

	void Scene::OnUpdateSimulation(Timestep timestep)
	{
		if (m_IsSimulating)
			Advance(timestep);
	}

	void Scene::OnUpdateEditor([[maybe_unused]] Timestep timestep)
	{
		UpdateWorldTransforms();
	}

	void Scene::Advance(Timestep timestep)
	{
		MP_PROFILE_FUNCTION();

		float unscaledDeltaTime = std::max(0.0f, timestep.GetSeconds());
		float deltaTime = unscaledDeltaTime * m_TimeScale;
		if (m_IsPaused)
		{
			if (m_StepFrames == 0)
			{
				UpdateWorldTransforms();
				// Entities deleted while paused (for example from the editor) go away right away.
				ProcessPendingDestroys();
				return;
			}
			// A stepped frame advances exactly one fixed step, whatever the time scale.
			m_StepFrames--;
			deltaTime = m_FixedTimestep;
			unscaledDeltaTime = m_FixedTimestep;
		}
		m_LastDeltaTime = deltaTime;
		m_LastUnscaledDeltaTime = unscaledDeltaTime;
		m_Time += deltaTime;
		m_UnscaledTime += unscaledDeltaTime;
		m_FrameCount++;

		UpdateWorldTransforms();
		for (RunningSystem& system : m_Systems)
		{
			const ProfileScope scope(system.ProfileScopes[static_cast<size_t>(SystemPhase::BeginFrame)]);
			system.System->OnBeginFrame(deltaTime);
		}

		m_FixedAccumulator += deltaTime;
		uint32_t steps = 0;
		// A small tolerance absorbs float error so a frame of exactly one fixed step runs one step.
		const float tolerance = m_FixedTimestep * 1e-4f;
		while (m_FixedAccumulator + tolerance >= m_FixedTimestep && steps < m_MaxFixedStepsPerFrame)
		{
			m_InFixedUpdate = true;
			for (RunningSystem& system : m_Systems)
				system.System->OnBeforeFixedUpdate(m_FixedTimestep);
			for (RunningSystem& system : m_Systems)
			{
				const ProfileScope scope(system.ProfileScopes[static_cast<size_t>(SystemPhase::FixedUpdate)]);
				system.System->OnFixedUpdate(m_FixedTimestep);
			}
			m_InFixedUpdate = false;
			m_FixedAccumulator = std::max(0.0f, m_FixedAccumulator - m_FixedTimestep);
			steps++;
		}
		// Frames slower than the step budget drop the backlog instead of spiralling (like Unity's
		// maximum allowed timestep): the simulation slows down rather than freezing the game.
		if (steps == m_MaxFixedStepsPerFrame && m_FixedAccumulator + tolerance >= m_FixedTimestep)
			m_FixedAccumulator = 0.0f;

		for (RunningSystem& system : m_Systems)
			system.System->OnAfterFixedUpdates();
		UpdateWorldTransforms();
		for (RunningSystem& system : m_Systems)
		{
			const ProfileScope scope(system.ProfileScopes[static_cast<size_t>(SystemPhase::Update)]);
			system.System->OnUpdate(deltaTime);
		}
		for (RunningSystem& system : m_Systems)
		{
			const ProfileScope scope(system.ProfileScopes[static_cast<size_t>(SystemPhase::LateUpdate)]);
			system.System->OnLateUpdate(deltaTime);
		}

		UpdateWorldTransforms();
		for (RunningSystem& system : m_Systems)
		{
			const ProfileScope scope(system.ProfileScopes[static_cast<size_t>(SystemPhase::PostUpdate)]);
			system.System->OnPostUpdate(deltaTime);
		}

		ProcessPendingDestroys();
	}

	void Scene::SetPaused(bool paused)
	{
		if (m_IsPaused == paused)
			return;
		m_IsPaused = paused;
		m_StepFrames = 0;
		for (RunningSystem& system : m_Systems)
			system.System->OnPauseChanged(paused);
	}

	void Scene::Step(uint32_t frames)
	{
		if (m_IsPaused)
			m_StepFrames += frames;
	}

	void Scene::SetFixedTimestep(float seconds)
	{
		if (!std::isfinite(seconds) || seconds <= 0.0f)
		{
			MP_CORE_WARN("Ignoring invalid fixed timestep {}", seconds);
			return;
		}
		m_FixedTimestep = seconds;
	}

	void Scene::SetTimeScale(float scale)
	{
		if (!std::isfinite(scale) || scale < 0.0f)
		{
			MP_CORE_WARN("Ignoring invalid time scale {}", scale);
			return;
		}
		m_TimeScale = scale;
	}

	ISceneSystem* Scene::GetSystem(std::string_view name) const
	{
		for (const RunningSystem& system : m_Systems)
		{
			if (system.Name == name)
				return system.System.get();
		}
		return nullptr;
	}

	Entity Entity::GetParent() const
	{
		if (!IsValid())
			return {};
		return m_Scene->GetEntityByUUID(GetComponent<RelationshipComponent>().Parent);
	}

	std::vector<Entity> Entity::GetChildren() const
	{
		std::vector<Entity> children;
		if (!IsValid())
			return children;
		for (UUID child : GetComponent<RelationshipComponent>().Children)
		{
			if (Entity entity = m_Scene->GetEntityByUUID(child))
				children.push_back(entity);
		}
		return children;
	}

	Entity Entity::FindChild(std::string_view path) const
	{
		Entity current = *this;
		while (current)
		{
			const size_t slash = path.find('/');
			const std::string_view name = path.substr(0, slash);
			Entity found;
			for (UUID id : current.GetComponent<RelationshipComponent>().Children)
			{
				const Entity child = m_Scene->GetEntityByUUID(id);
				if (child && child.GetName() == name)
				{
					found = child;
					break;
				}
			}
			current = found;
			if (slash == std::string_view::npos)
				break;
			path.remove_prefix(slash + 1);
		}
		return current;
	}

	Entity Entity::FindDescendant(std::string_view name) const
	{
		if (!IsValid())
			return {};
		std::vector<Entity> level = { *this };
		for (size_t visited = 0; !level.empty() && visited <= m_Scene->GetEntityCount();)
		{
			std::vector<Entity> next;
			for (const Entity& parent : level)
			{
				for (UUID id : parent.GetComponent<RelationshipComponent>().Children)
				{
					const Entity child = m_Scene->GetEntityByUUID(id);
					if (!child)
						continue;
					if (child.GetName() == name)
						return child;
					next.push_back(child);
					visited++;
				}
			}
			level = std::move(next);
		}
		return {};
	}

	void ISceneSystem::OnEntityCreated([[maybe_unused]] Entity entity)
	{
	}

	void ISceneSystem::OnEntityDestroyed([[maybe_unused]] Entity entity)
	{
	}

	void ISceneSystem::OnComponentAdded([[maybe_unused]] Entity entity, [[maybe_unused]] const ComponentInfo& component)
	{
	}

	void ISceneSystem::OnComponentRemoved([[maybe_unused]] Entity entity, [[maybe_unused]] const ComponentInfo& component)
	{
	}

	void ISceneSystem::OnComponentChanged([[maybe_unused]] Entity entity, [[maybe_unused]] const ComponentInfo& component)
	{
	}

	void ISceneSystem::OnEntityActiveChanged([[maybe_unused]] Entity entity)
	{
	}

	void ISceneSystem::OnEntityParentChanged([[maybe_unused]] Entity entity)
	{
	}

	namespace {

		std::vector<SceneSystemDescriptor>& GetSystemDescriptors()
		{
			static std::vector<SceneSystemDescriptor> s_Descriptors;
			return s_Descriptors;
		}

	}

	void SceneSystemRegistry::Register(SceneSystemDescriptor descriptor)
	{
		MP_CORE_ASSERT(descriptor.Create, "Scene system '{}' has no factory", descriptor.Name);
		Unregister(descriptor.Name);
		GetSystemDescriptors().push_back(std::move(descriptor));
	}

	void SceneSystemRegistry::Unregister(std::string_view name)
	{
		std::erase_if(GetSystemDescriptors(), [name](const SceneSystemDescriptor& descriptor) { return descriptor.Name == name; });
	}

	void SceneSystemRegistry::Clear()
	{
		GetSystemDescriptors().clear();
	}

	const std::vector<SceneSystemDescriptor>& SceneSystemRegistry::GetAll()
	{
		return GetSystemDescriptors();
	}

}
