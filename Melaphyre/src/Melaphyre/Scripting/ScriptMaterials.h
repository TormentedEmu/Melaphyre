#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/UUID.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class AssetManagerBase;
	class Entity;
	struct MaterialProperties;
	struct MeshRendererComponent;

	// The materials a running scene's scripts created (Assets.CreateMaterial,
	// renderer:GetMaterialInstance): memory assets of the asset manager that was active when they
	// were made, owned by the scene's scripting system and removed when it stops. The renderer sees
	// them like any material (by handle and version); they are never saved.
	class ScriptMaterials
	{
	public:
		// The renderer slot a material instance was made for (Unity's renderer.material).
		struct InstanceOwner
		{
			UUID Entity = 0;
			size_t Slot = 0; // 0-based

			bool operator==(const InstanceOwner&) const = default;
		};

		ScriptMaterials() = default;
		~ScriptMaterials();

		ScriptMaterials(const ScriptMaterials&) = delete;
		ScriptMaterials& operator=(const ScriptMaterials&) = delete;

		// Adds a memory material with a copy of `properties` to the active asset manager. `owner`
		// marks an instance made for one renderer slot.
		AssetHandle Create(const MaterialProperties& properties, std::string name, std::optional<InstanceOwner> owner = std::nullopt);
		// A renderer's material slots: one per submesh of its mesh, or more when more materials are
		// assigned (at least one).
		static size_t CountSlots(const MeshRendererComponent& renderer);
		// The material instance of an entity's MeshRenderer slot (0-based): the one made for it earlier, else
		// a new copy of what the slot shows (its material, else the default material) assigned to the slot.
		// The entity must have a MeshRenderer.
		AssetHandle GetInstance(Entity entity, size_t slot);
		// The slot a material instance belongs to; nullopt for every other handle.
		std::optional<InstanceOwner> FindInstanceOwner(AssetHandle handle) const;
		bool Owns(AssetHandle handle) const { return m_Materials.contains(handle); }
		size_t GetCount() const { return m_Materials.size(); }

		// Removes every material from its asset manager, in creation order.
		void RemoveAll();
	private:
		struct Entry
		{
			std::weak_ptr<AssetManagerBase> Manager;
			std::optional<InstanceOwner> Owner;
		};

		std::unordered_map<AssetHandle, Entry> m_Materials;
		std::vector<AssetHandle> m_CreationOrder;
	};

}
