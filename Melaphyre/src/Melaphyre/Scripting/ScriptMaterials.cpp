#include "mppch.h"
#include "ScriptMaterials.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/Material.h"

namespace Melaphyre {

	ScriptMaterials::~ScriptMaterials()
	{
		RemoveAll();
	}

	AssetHandle ScriptMaterials::Create(const MaterialProperties& properties, std::string name, std::optional<InstanceOwner> owner)
	{
		const Ref<AssetManagerBase>& manager = AssetManager::GetActiveRef();
		const AssetHandle handle = manager->AddMemoryAsset(CreateRef<Material>(properties, std::move(name)));
		m_Materials[handle] = Entry{ manager, owner };
		m_CreationOrder.push_back(handle);
		return handle;
	}

	std::optional<ScriptMaterials::InstanceOwner> ScriptMaterials::FindInstanceOwner(AssetHandle handle) const
	{
		const auto it = m_Materials.find(handle);
		return it != m_Materials.end() ? it->second.Owner : std::nullopt;
	}

	void ScriptMaterials::RemoveAll()
	{
		for (AssetHandle handle : m_CreationOrder)
		{
			const auto it = m_Materials.find(handle);
			if (it == m_Materials.end())
				continue;
			// A manager replaced meanwhile (another project opened) took its memory assets with it.
			if (Ref<AssetManagerBase> manager = it->second.Manager.lock())
				manager->RemoveMemoryAsset(handle);
		}
		m_Materials.clear();
		m_CreationOrder.clear();
	}

}
