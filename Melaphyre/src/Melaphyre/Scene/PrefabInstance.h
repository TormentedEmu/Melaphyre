#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Scene/Entity.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Melaphyre {

	class Prefab;
	class Scene;

	// What a prefab instance has of its own (Docs/Design/Prefabs.md §2); everything else follows the prefab.
	struct PrefabOverrides
	{
		// Values by prefab entity, as paths: "SphereCollider/Radius", "Script/Scripts/0/Properties/speed"
		// (JSON Pointer tokens, the syntax of component.setField). "+Light" is a component the instance
		// added, "-Light" one it removed, "Relationship/Parent" another parent inside the instance.
		std::unordered_map<UUID, std::vector<std::string>> Paths;
		std::unordered_set<UUID> Removed; // prefab entities the instance deleted
		std::unordered_set<UUID> Own;     // scene entities with a link to the prefab that are none of its entities

		bool IsEmpty() const { return Paths.empty() && Removed.empty(); }
	};

	struct PrefabUpdate
	{
		bool Changed = false;
		std::vector<Entity> Created; // roots of the entities made in the scene
	};

	// One instance of a prefab in a scene: its root, and which of its entities stands for which of the
	// prefab's. Entities pair up by PrefabInstanceComponent::SourceEntity; an instance whose links name
	// other entities (the prefab was replaced, or written before applying kept entity IDs) pairs up by
	// name. Made for one operation: entities created or destroyed by anything else invalidate it.
	class PrefabInstance
	{
	public:
		// How PrefabInstanceComponent::Overrides says "not recorded": the instance keeps all its values.
		static constexpr std::string_view NotRecorded = "*";

		using Pair = std::pair<Entity, Entity>; // the instance's entity, the prefab's

		PrefabInstance(Entity root, Ref<Prefab> prefab);

		Entity GetRoot() const { return m_Root; }
		// Parents before children; the root first.
		const std::vector<Pair>& GetPairs() const { return m_Pairs; }
		// Entities below the root that are none of the prefab's own: added to the instance, or the roots of
		// other instances inside it.
		const std::vector<Entity>& GetOthers() const { return m_Others; }
		// The links name this prefab's entities (they did not have to be paired by name).
		bool IsLinked() const { return m_Linked; }

		// What differs from the prefab. The root's name, position and rotation (and RectTransform) are
		// always its own and never listed.
		PrefabOverrides CollectOverrides() const;
		// The overrides the scene file recorded; nullopt when it recorded none (older files).
		std::optional<PrefabOverrides> ReadOverrides() const;
		// Writes the links, and CollectOverrides, to the instance's components: what a scene file keeps.
		void Record();
		// Brings the instance to the prefab's state except for `overrides`: values, components, entities.
		PrefabUpdate Update(const PrefabOverrides& overrides);
		// Update without overrides, and without the entities added to the instance. The entities keep
		// their IDs; the instances of other prefabs inside it are made again.
		PrefabUpdate Revert();

		// --- Scenes -----------------------------------------------------------------------------
		// Loads prefabs for the functions below (the engine installs the asset manager's).
		using PrefabProvider = std::function<Ref<Prefab>(AssetHandle)>;
		static void SetPrefabProvider(PrefabProvider provider);

		// The root of the instance an entity belongs to; invalid when it belongs to none.
		static Entity FindRoot(Entity entity);
		// The roots of every instance in the scene (of one prefab), parents before children.
		static std::vector<Entity> FindRoots(const Scene& scene, AssetHandle prefab = 0);
		// Records every instance's overrides: before a scene is saved.
		static void RecordAll(Scene& scene);
		// Updates every instance whose overrides are recorded: after a scene was loaded. Returns how many
		// changed (their prefab was changed since the scene was saved).
		static size_t UpdateAll(Scene& scene);
	private:
		void PairByLinks();
		void PairByNames();
		Entity FindPartner(UUID source) const;
		// The prefab entity IDs of the instance's own, for references between its entities.
		std::unordered_map<UUID, UUID> MakeEntityMap() const;
		Entity AddEntity(Entity source, Entity parent);
		bool UpdateComponents(Entity target, Entity source, const std::vector<std::string>& paths, const std::unordered_map<UUID, UUID>& entities);
		void AddNested(Entity source, Entity parent, PrefabUpdate& update);
		void WriteLinks();
	private:
		Entity m_Root;
		Ref<Prefab> m_Prefab;
		bool m_Linked = false;
		std::vector<Entity> m_Sources; // the prefab's own entities (not those of prefabs inside it)
		std::vector<Pair> m_Pairs;
		std::unordered_map<UUID, Entity> m_Partners; // by prefab entity
		std::vector<Entity> m_Unpaired; // entities with a link to the prefab that pair with none of its
		std::vector<Entity> m_Others;
	};

}
