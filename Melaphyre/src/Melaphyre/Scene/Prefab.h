#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Scene/Entity.h"

namespace Melaphyre {

	// A reusable entity hierarchy (Unity's prefab). The prefab owns a private scene that holds one
	// root entity and its descendants; Scene::Instantiate() copies it into a scene.
	class Prefab
	{
	public:
		explicit Prefab(Ref<Scene> scene, AssetHandle handle = 0);

		// Copies `root` and its descendants (from any scene) into a new prefab.
		static Ref<Prefab> CreateFromEntity(Entity root, AssetHandle handle = 0);

		Entity GetRootEntity() const;
		const Ref<Scene>& GetScene() const { return m_Scene; }
		AssetHandle GetHandle() const { return m_Handle; }
		void SetHandle(AssetHandle handle) { m_Handle = handle; }
	private:
		Ref<Scene> m_Scene;
		AssetHandle m_Handle = 0;
	};

}
