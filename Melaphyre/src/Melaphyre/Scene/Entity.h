#pragma once

#include "Melaphyre/Core/Assert.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

#include <entt/entt.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Melaphyre {

	// A lightweight handle to an entity in a Scene (Hazel-style): copying it copies the handle.
	// A default-constructed Entity is invalid. Handles become invalid when the entity is destroyed
	// or the scene is deleted; check IsValid() when holding them across frames.
	class Entity
	{
	public:
		Entity() = default;
		Entity(entt::entity handle, Scene* scene)
			: m_EntityHandle(handle), m_Scene(scene)
		{
		}

		template<typename T, typename... Args>
		T& AddComponent(Args&&... args)
		{
			MP_CORE_ASSERT(IsValid(), "AddComponent on an invalid entity");
			MP_CORE_ASSERT(!HasComponent<T>(), "Entity already has the component");
			T& component = m_Scene->m_Registry.emplace<T>(m_EntityHandle, std::forward<Args>(args)...);
			m_Scene->NotifyComponentAdded(*this, entt::type_hash<T>::value());
			return component;
		}

		template<typename T, typename... Args>
		T& AddOrReplaceComponent(Args&&... args)
		{
			MP_CORE_ASSERT(IsValid(), "AddOrReplaceComponent on an invalid entity");
			const bool existed = HasComponent<T>();
			T& component = m_Scene->m_Registry.emplace_or_replace<T>(m_EntityHandle, std::forward<Args>(args)...);
			if (!existed)
				m_Scene->NotifyComponentAdded(*this, entt::type_hash<T>::value());
			return component;
		}

		template<typename T>
		T& GetComponent()
		{
			MP_CORE_ASSERT(HasComponent<T>(), "Entity does not have the component");
			return m_Scene->m_Registry.get<T>(m_EntityHandle);
		}

		template<typename T>
		const T& GetComponent() const
		{
			MP_CORE_ASSERT(HasComponent<T>(), "Entity does not have the component");
			return m_Scene->m_Registry.get<T>(m_EntityHandle);
		}

		template<typename T>
		T* TryGetComponent()
		{
			return IsValid() ? m_Scene->m_Registry.try_get<T>(m_EntityHandle) : nullptr;
		}

		template<typename T>
		const T* TryGetComponent() const
		{
			return IsValid() ? m_Scene->m_Registry.try_get<T>(m_EntityHandle) : nullptr;
		}

		template<typename T>
		bool HasComponent() const
		{
			return IsValid() && m_Scene->m_Registry.all_of<T>(m_EntityHandle);
		}

		template<typename T>
		void RemoveComponent()
		{
			MP_CORE_ASSERT(HasComponent<T>(), "Entity does not have the component");
			m_Scene->NotifyComponentRemoved(*this, entt::type_hash<T>::value());
			m_Scene->m_Registry.remove<T>(m_EntityHandle);
		}

		bool IsValid() const { return m_Scene && m_Scene->IsValid(*this); }
		explicit operator bool() const { return IsValid(); }

		UUID GetUUID() const { return GetComponent<IDComponent>().ID; }
		const std::string& GetName() const { return GetComponent<EntityInfoComponent>().Name; }
		void SetName(std::string name) { GetComponent<EntityInfoComponent>().Name = std::move(name); }
		TransformComponent& GetTransform() { return GetComponent<TransformComponent>(); }
		const TransformComponent& GetTransform() const { return GetComponent<TransformComponent>(); }

		Entity GetParent() const;
		std::vector<Entity> GetChildren() const;
		// The first child with the name, in sibling order; a path ("Model/Armature") names a child of a child.
		Entity FindChild(std::string_view path) const;
		// The nearest descendant with the name, level by level.
		Entity FindDescendant(std::string_view name) const;
		bool IsActive() const { return GetComponent<EntityInfoComponent>().Active; }
		// Scene::SetEntityActive: the running systems hear about it at once.
		void SetActive(bool active) { m_Scene->SetEntityActive(*this, active); }
		bool IsActiveInHierarchy() const { return m_Scene->IsActiveInHierarchy(*this); }

		entt::entity GetHandle() const { return m_EntityHandle; }
		Scene* GetScene() const { return m_Scene; }

		bool operator==(const Entity& other) const { return m_EntityHandle == other.m_EntityHandle && m_Scene == other.m_Scene; }
		bool operator!=(const Entity& other) const { return !(*this == other); }
	private:
		entt::entity m_EntityHandle = entt::null;
		Scene* m_Scene = nullptr;
	};

}
