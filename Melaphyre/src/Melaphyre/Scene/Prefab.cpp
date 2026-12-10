#include "mppch.h"
#include "Prefab.h"

#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/PrefabInstance.h"

namespace Melaphyre {

	Prefab::Prefab(Ref<Scene> scene, AssetHandle handle)
		: m_Scene(std::move(scene))
	{
		MP_CORE_ASSERT(m_Scene, "A prefab needs a scene");
		SetHandle(handle);
	}

	Ref<Prefab> Prefab::CreateFromEntity(Entity root, AssetHandle handle)
	{
		if (!root.IsValid())
			return nullptr;

		Ref<Scene> scene = CreateRef<Scene>(root.GetName());
		Entity copy = scene->CopyEntityFrom(*root.GetScene(), root);
		if (!copy)
			return nullptr;

		// The prefab root is placed at the origin of its own scene; instances get their position from
		// Instantiate() or keep the authored local transform.
		scene->UpdateWorldTransforms();
		return CreateRef<Prefab>(std::move(scene), handle);
	}

	Entity Prefab::GetRootEntity() const
	{
		const std::vector<UUID>& roots = m_Scene->GetRootEntities();
		return roots.empty() ? Entity() : m_Scene->GetEntityByUUID(roots.front());
	}

	void Prefab::UpdateNestedInstances() const
	{
		if (m_UpdatingNested || m_Scene->GetRegistry().view<PrefabInstanceComponent>().empty())
			return;
		m_UpdatingNested = true;
		static_cast<void>(PrefabInstance::UpdateAll(*m_Scene));
		m_UpdatingNested = false;
	}

}
