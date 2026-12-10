#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Scene/Entity.h"

namespace Melaphyre {

	// A reusable entity hierarchy (Unity's prefab), stored in a .prefab file and loaded as an asset.
	// The prefab owns a private scene that holds one root entity and its descendants;
	// Scene::Instantiate() copies it into a scene.
	class Prefab : public Asset
	{
	public:
		MP_ASSET_TYPE(Prefab)

		explicit Prefab(Ref<Scene> scene, AssetHandle handle = 0);

		// Copies `root` and its descendants (from any scene) into a new prefab.
		static Ref<Prefab> CreateFromEntity(Entity root, AssetHandle handle = 0);

		Entity GetRootEntity() const;
		const Ref<Scene>& GetScene() const { return m_Scene; }

		// Brings the instances of other prefabs inside this one up to date with those prefabs (it keeps
		// what it was saved with until somebody uses it).
		void UpdateNestedInstances() const;
	private:
		Ref<Scene> m_Scene;
		mutable bool m_UpdatingNested = false; // a prefab that contains itself, through others
	};

}
