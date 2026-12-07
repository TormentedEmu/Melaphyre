#include "mppch.h"
#include "ScriptMaterials.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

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

	size_t ScriptMaterials::CountSlots(const MeshRendererComponent& renderer)
	{
		size_t count = std::max<size_t>(renderer.Materials.size(), 1);
		AssetManagerBase& manager = AssetManager::GetActive();
		if (manager.GetAssetType(renderer.Mesh) == AssetType::StaticMesh)
		{
			if (Ref<StaticMesh> mesh = manager.GetAsset<StaticMesh>(renderer.Mesh))
				count = std::max(count, mesh->GetSubmeshes().size());
		}
		return count;
	}

	AssetHandle ScriptMaterials::GetInstance(Entity entity, size_t slot)
	{
		auto& renderer = entity.GetComponent<MeshRendererComponent>();
		const AssetHandle current = slot < renderer.Materials.size() ? renderer.Materials[slot] : AssetHandle(0);
		AssetManagerBase& manager = AssetManager::GetActive();
		const bool isMaterial = current.IsValid() && manager.GetAssetType(current) == AssetType::Material;

		// The instance this renderer slot already made (copies of the entity get their own).
		const InstanceOwner owner{ entity.GetUUID(), slot };
		if (isMaterial && FindInstanceOwner(current) == owner && manager.GetAsset<Material>(current))
			return current;

		// A copy of what the slot shows: its material, else the default material.
		Ref<Material> source = isMaterial ? manager.GetAsset<Material>(current) : nullptr;
		if (!source)
			source = manager.GetAsset<Material>(BuiltinAssets::DefaultMaterial);
		const MaterialProperties properties = source ? source->GetProperties() : MaterialProperties();
		const std::string name = fmt::format("{} (Instance)", source && !source->GetName().empty() ? source->GetName() : std::string("Material"));
		const AssetHandle instance = Create(properties, name, owner);
		if (renderer.Materials.size() <= slot)
			renderer.Materials.resize(slot + 1, AssetHandle(0));
		renderer.Materials[slot] = instance;
		if (const ComponentInfo* info = ComponentRegistry::Find(entt::type_hash<MeshRendererComponent>::value()))
			entity.GetScene()->NotifyComponentChanged(entity, *info);
		return instance;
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
