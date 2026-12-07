#include "mppch.h"
#include "JoltScene.h"

#include "Melaphyre/Physics/Jolt/JoltShapeCache.h"
#include "Melaphyre/Physics/Jolt/JoltSystemAccess.h"
#include "Melaphyre/Physics/Jolt/JoltUtils.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/DecoratedShape.h>
#include <Jolt/Physics/Collision/Shape/EmptyShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>

#include <glm/gtc/matrix_transform.hpp>

namespace Melaphyre {

	namespace {

		enum ComponentBit : uint8_t
		{
			BoxBit = BIT(0),
			SphereBit = BIT(1),
			CapsuleBit = BIT(2),
			MeshBit = BIT(3),
			RigidbodyBit = BIT(4),
			CharacterBit = BIT(5),
			ColliderBits = BoxBit | SphereBit | CapsuleBit | MeshBit
		};

		uint8_t GetComponentBits(const entt::registry& registry, entt::entity entity)
		{
			uint8_t bits = 0;
			if (registry.all_of<BoxColliderComponent>(entity))
				bits |= BoxBit;
			if (registry.all_of<SphereColliderComponent>(entity))
				bits |= SphereBit;
			if (registry.all_of<CapsuleColliderComponent>(entity))
				bits |= CapsuleBit;
			if (registry.all_of<MeshColliderComponent>(entity))
				bits |= MeshBit;
			if (registry.all_of<RigidbodyComponent>(entity))
				bits |= RigidbodyBit;
			if (registry.all_of<CharacterControllerComponent>(entity))
				bits |= CharacterBit;
			return bits;
		}

		template<typename Component, auto Handler>
		void ConnectSignals(entt::registry& registry, JoltScene& scene)
		{
			registry.on_construct<Component>().template connect<Handler>(scene);
			registry.on_destroy<Component>().template connect<Handler>(scene);
		}

		template<typename Component>
		void DisconnectSignals(entt::registry& registry, JoltScene& scene)
		{
			registry.on_construct<Component>().disconnect(&scene);
			registry.on_destroy<Component>().disconnect(&scene);
		}

		bool Same(float a, float b)
		{
			return std::memcmp(&a, &b, sizeof(float)) == 0;
		}

		bool Same(const glm::vec3& a, const glm::vec3& b)
		{
			return std::memcmp(&a, &b, sizeof(glm::vec3)) == 0;
		}

		bool SameGeometry(const BoxColliderComponent& a, const BoxColliderComponent& b)
		{
			return Same(a.Size, b.Size) && Same(a.Center, b.Center) && a.IsTrigger == b.IsTrigger;
		}

		bool SameGeometry(const SphereColliderComponent& a, const SphereColliderComponent& b)
		{
			return Same(a.Radius, b.Radius) && Same(a.Center, b.Center) && a.IsTrigger == b.IsTrigger;
		}

		bool SameGeometry(const CapsuleColliderComponent& a, const CapsuleColliderComponent& b)
		{
			return Same(a.Radius, b.Radius) && Same(a.Height, b.Height) && Same(a.Center, b.Center) && a.IsTrigger == b.IsTrigger;
		}

		bool SameGeometry(const MeshColliderComponent& a, const MeshColliderComponent& b)
		{
			return a.Mesh == b.Mesh && a.Convex == b.Convex && a.IsTrigger == b.IsTrigger;
		}

		bool ScaleChanged(const glm::vec3& a, const glm::vec3& b)
		{
			// A rotating body's decomposed scale wobbles in the last bits; only real changes rebuild.
			for (int i = 0; i < 3; i++)
			{
				if (std::signbit(a[i]) != std::signbit(b[i]))
					return true;
				const float tolerance = 1e-5f * std::max({ 1.0f, std::abs(a[i]), std::abs(b[i]) });
				if (!(std::abs(a[i] - b[i]) <= tolerance))
					return true;
			}
			return false;
		}

		const char* GetColliderName(ColliderType type)
		{
			switch (type)
			{
				case ColliderType::Box: return "box collider";
				case ColliderType::Sphere: return "sphere collider";
				case ColliderType::Capsule: return "capsule collider";
				case ColliderType::Mesh: return "mesh collider";
			}
			return "collider";
		}

		ColliderType GetColliderType(const ColliderSnapshot& snapshot)
		{
			return static_cast<ColliderType>(snapshot.index());
		}

		bool IsTriggerSnapshot(const ColliderSnapshot& snapshot)
		{
			return std::visit([](const auto& component) { return component.IsTrigger; }, snapshot);
		}

		AssetHandle ResolveMesh(const entt::registry& registry, entt::entity entity, const MeshColliderComponent& mesh)
		{
			if (static_cast<uint64_t>(mesh.Mesh) != 0)
				return mesh.Mesh;
			if (const auto* renderer = registry.try_get<MeshRendererComponent>(entity))
				return renderer->Mesh;
			return 0;
		}

		template<typename T>
		void ReadMaterial(const T& component, ColliderSlot& slot)
		{
			slot.IsTrigger = component.IsTrigger;
			// Combined values must not be negative (Jolt); restitution beyond 1 adds energy.
			slot.Friction = std::isfinite(component.Friction) ? std::max(component.Friction, 0.0f) : 0.0f;
			slot.Restitution = std::isfinite(component.Restitution) ? std::clamp(component.Restitution, 0.0f, 1.0f) : 0.0f;
		}

		ColliderSlot MakeSlot(const ColliderSource& source)
		{
			ColliderSlot slot;
			slot.ColliderEntity = source.Entity;
			slot.Type = GetColliderType(source.Snapshot);
			std::visit([&slot](const auto& component) { ReadMaterial(component, slot); }, source.Snapshot);
			return slot;
		}

		enum class SourceChange : uint8_t
		{
			None = 0,
			Material, // friction or restitution only: updated in place
			Geometry  // the shape must be rebuilt (or the component is gone)
		};

		// Compares a collider the body was built from with the live component.
		template<typename T>
		SourceChange CompareSource(const entt::registry& registry, const ColliderSource& source, const T& snapshot)
		{
			const T* live = registry.try_get<T>(source.Handle);
			if (live == nullptr || !SameGeometry(*live, snapshot))
				return SourceChange::Geometry;
			if constexpr (std::is_same_v<T, MeshColliderComponent>)
			{
				if (ResolveMesh(registry, source.Handle, *live) != source.Mesh)
					return SourceChange::Geometry;
			}
			if (!Same(live->Friction, snapshot.Friction) || !Same(live->Restitution, snapshot.Restitution))
				return SourceChange::Material;
			return SourceChange::None;
		}

		template<typename T>
		void CopyMaterial(const entt::registry& registry, entt::entity entity, T& snapshot)
		{
			const T& live = registry.get<T>(entity);
			snapshot.Friction = live.Friction;
			snapshot.Restitution = live.Restitution;
		}

		void CollectColliders(const entt::registry& registry, entt::entity entity, UUID id, const glm::mat4& chain, std::vector<ColliderSource>& out)
		{
			auto add = [&](ColliderSnapshot snapshot, AssetHandle mesh) {
				ColliderSource& source = out.emplace_back();
				source.Entity = id;
				source.Handle = entity;
				source.Snapshot = std::move(snapshot);
				source.Mesh = mesh;
				source.Chain = chain;
			};
			if (const auto* box = registry.try_get<BoxColliderComponent>(entity))
				add(*box, 0);
			if (const auto* sphere = registry.try_get<SphereColliderComponent>(entity))
				add(*sphere, 0);
			if (const auto* capsule = registry.try_get<CapsuleColliderComponent>(entity))
				add(*capsule, 0);
			if (const auto* mesh = registry.try_get<MeshColliderComponent>(entity))
				add(*mesh, ResolveMesh(registry, entity, *mesh));
		}

		const JPH::Shape* FindCompound(const JPH::Shape* shape)
		{
			while (shape != nullptr && shape->GetType() == JPH::EShapeType::Decorated)
				shape = static_cast<const JPH::DecoratedShape*>(shape)->GetInnerShape();
			return shape != nullptr && shape->GetType() == JPH::EShapeType::Compound ? shape : nullptr;
		}

		// Manifold reduction merges contacts with similar normals and keeps one sub-shape: events per
		// collider (and per trigger slot) and per-collider materials need every sub-shape contact.
		bool NeedsSubShapeContacts(const std::vector<ColliderSlot>& slots)
		{
			for (const ColliderSlot& slot : slots)
			{
				const ColliderSlot& first = slots.front();
				if (slot.ColliderEntity != first.ColliderEntity || slot.IsTrigger != first.IsTrigger || slot.Friction != first.Friction || slot.Restitution != first.Restitution)
					return true;
			}
			return false;
		}

		struct ChildShape
		{
			JPH::RefConst<JPH::Shape> Shape;
			glm::vec3 Position = glm::vec3(0.0f);
			glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		};

		// One child at the origin becomes the leaf itself, one offset child a RotatedTranslatedShape,
		// more children a StaticCompoundShape with the child index as user data.
		JPH::Shape::ShapeResult CreateCompound(const std::vector<ChildShape>& children, const std::vector<uint32_t>& userData, JPH::TempAllocator& allocator)
		{
			JPH::StaticCompoundShapeSettings settings;
			for (size_t i = 0; i < children.size(); i++)
				settings.AddShape(ToJolt(children[i].Position), ToJolt(children[i].Rotation), children[i].Shape.GetPtr(), userData[i]);
			return settings.Create(allocator);
		}

	}

	JPH::EAllowedDOFs GetAllowedDOFs(const RigidbodyComponent& rigidbody)
	{
		uint32_t dofs = static_cast<uint32_t>(JPH::EAllowedDOFs::All);
		const JPH::EAllowedDOFs translation[3] = { JPH::EAllowedDOFs::TranslationX, JPH::EAllowedDOFs::TranslationY, JPH::EAllowedDOFs::TranslationZ };
		const JPH::EAllowedDOFs rotation[3] = { JPH::EAllowedDOFs::RotationX, JPH::EAllowedDOFs::RotationY, JPH::EAllowedDOFs::RotationZ };
		for (int i = 0; i < 3; i++)
		{
			if (rigidbody.FreezePosition[i])
				dofs &= ~static_cast<uint32_t>(translation[i]);
			if (rigidbody.FreezeRotation[i])
				dofs &= ~static_cast<uint32_t>(rotation[i]);
		}
		return static_cast<JPH::EAllowedDOFs>(dofs);
	}

	JPH::MassProperties ComputeMassProperties(const JPH::Shape& shape, float mass)
	{
		JPH::MassProperties properties = shape.GetMassProperties();
		if (!(properties.mMass > 0.0f) || !std::isfinite(properties.mMass))
		{
			const JPH::Vec3 size = JPH::Vec3::sMax(shape.GetLocalBounds().GetSize(), JPH::Vec3::sReplicate(0.01f));
			properties.SetMassAndInertiaOfSolidBox(size, 1000.0f);
		}
		properties.ScaleToMass(mass);
		return properties;
	}

	void JoltScene::MarkDirty(UUID owner)
	{
		if (owner.IsValid())
			DirtyOwners.insert(owner);
	}

	std::pair<UUID, bool> JoltScene::ResolveOwner(entt::entity entity) const
	{
		const entt::registry& registry = SceneRef.GetRegistry();
		const UUID self = registry.get<IDComponent>(entity).ID;
		UUID owner = 0;
		// Rigidbody and character entities own themselves; colliders search upwards.
		bool searching = !registry.any_of<RigidbodyComponent, CharacterControllerComponent>(entity);
		bool active = true;
		entt::entity current = entity;
		for (size_t depth = 0; depth <= SceneRef.GetEntityCount(); depth++)
		{
			active = active && registry.get<EntityInfoComponent>(current).Active;
			if (searching && current != entity)
			{
				// A character controller owns no colliders: colliders below it are static.
				if (registry.all_of<CharacterControllerComponent>(current))
					searching = false;
				else if (registry.all_of<RigidbodyComponent>(current))
				{
					owner = registry.get<IDComponent>(current).ID;
					searching = false;
				}
			}
			const UUID parent = registry.get<RelationshipComponent>(current).Parent;
			const Entity parentEntity = parent.IsValid() ? SceneRef.GetEntityByUUID(parent) : Entity();
			if (!parentEntity)
				break;
			current = parentEntity.GetHandle();
		}
		return { owner.IsValid() ? owner : self, active };
	}

	void JoltScene::ScanStructure()
	{
		MP_PROFILE_FUNCTION();

		const entt::registry& registry = SceneRef.GetRegistry();
		for (entt::entity entity : registry.view<RigidbodyComponent>())
			RefreshTracking(entity);
		for (entt::entity entity : registry.view<CharacterControllerComponent>())
			RefreshTracking(entity);
		for (entt::entity entity : registry.view<BoxColliderComponent>())
			RefreshTracking(entity);
		for (entt::entity entity : registry.view<SphereColliderComponent>())
			RefreshTracking(entity);
		for (entt::entity entity : registry.view<CapsuleColliderComponent>())
			RefreshTracking(entity);
		for (entt::entity entity : registry.view<MeshColliderComponent>())
			RefreshTracking(entity);
	}

	void JoltScene::ProcessStructureChanges()
	{
		MP_PROFILE_FUNCTION();

		const entt::registry& registry = SceneRef.GetRegistry();
		// Subtrees first: they add their physics entities to the pending set.
		std::vector<entt::entity> subtrees;
		subtrees.swap(PendingSubtrees);
		for (entt::entity root : subtrees)
		{
			if (!registry.valid(root))
				continue;
			EntityScratch.clear();
			EntityScratch.push_back(root);
			for (size_t visited = 0; !EntityScratch.empty() && visited <= SceneRef.GetEntityCount(); visited++)
			{
				const entt::entity entity = EntityScratch.back();
				EntityScratch.pop_back();
				if (GetComponentBits(registry, entity) != 0 || Tracked.contains(entity))
					PendingEntities.insert(entity);
				for (UUID child : registry.get<RelationshipComponent>(entity).Children)
				{
					if (const Entity childEntity = SceneRef.GetEntityByUUID(child))
						EntityScratch.push_back(childEntity.GetHandle());
				}
			}
		}
		// Walking the hierarchy queues nothing: hand the buffer back with its capacity.
		MP_CORE_ASSERT(PendingSubtrees.empty(), "subtrees were queued while they were processed");
		subtrees.clear();
		PendingSubtrees.swap(subtrees);

		// Each entity only marks owners dirty (an ordered set): the order of this loop does not matter.
		LastStructureChecks = static_cast<uint32_t>(PendingEntities.size());
		for (entt::entity entity : PendingEntities)
			RefreshTracking(entity);
		PendingEntities.clear();
	}

	void JoltScene::RefreshTracking(entt::entity entity)
	{
		const entt::registry& registry = SceneRef.GetRegistry();
		auto it = Tracked.find(entity);
		const uint8_t components = registry.valid(entity) ? GetComponentBits(registry, entity) : 0;
		if (components == 0)
		{
			// The entity lost its last physics component (or is gone).
			if (it != Tracked.end())
			{
				MarkDirty(it->second.Owner);
				MarkDirty(it->second.ID);
				Tracked.erase(it);
			}
			return;
		}

		const UUID id = registry.get<IDComponent>(entity).ID;
		const auto [owner, active] = ResolveOwner(entity);
		if (it == Tracked.end())
		{
			it = Tracked.try_emplace(entity).first;
			MarkDirty(owner);
			MarkDirty(id);
		}
		else
		{
			const TrackedEntity& tracked = it->second;
			if (tracked.ID != id || tracked.Owner != owner || tracked.Active != active || tracked.Components != components)
			{
				MarkDirty(tracked.Owner);
				MarkDirty(tracked.ID);
				MarkDirty(owner);
				MarkDirty(id);
			}
		}
		TrackedEntity& tracked = it->second;
		tracked.ID = id;
		tracked.Owner = owner;
		tracked.Components = components;
		tracked.Active = active;
	}

	void JoltScene::QueueEntity(entt::entity entity)
	{
		if (Running)
			PendingEntities.insert(entity);
	}

	void JoltScene::QueueSubtree(entt::entity root)
	{
		if (Running)
			PendingSubtrees.push_back(root);
	}

	void JoltScene::QueueActivityChange(entt::entity entity)
	{
		// Untracked entities have no physics components (new ones are pending through their signals).
		if (Tracked.contains(entity))
			QueueEntity(entity);
	}

	void JoltScene::OnColliderComponentChanged([[maybe_unused]] entt::registry& registry, entt::entity entity)
	{
		QueueEntity(entity);
	}

	void JoltScene::OnOwnerComponentChanged([[maybe_unused]] entt::registry& registry, entt::entity entity)
	{
		// A rigidbody or character controller decides the owner of every collider below it.
		QueueSubtree(entity);
	}

	void JoltScene::ConnectComponentSignals()
	{
		if (SignalsConnected)
			return;
		entt::registry& registry = SceneRef.GetRegistry();
		ConnectSignals<BoxColliderComponent, &JoltScene::OnColliderComponentChanged>(registry, *this);
		ConnectSignals<SphereColliderComponent, &JoltScene::OnColliderComponentChanged>(registry, *this);
		ConnectSignals<CapsuleColliderComponent, &JoltScene::OnColliderComponentChanged>(registry, *this);
		ConnectSignals<MeshColliderComponent, &JoltScene::OnColliderComponentChanged>(registry, *this);
		ConnectSignals<RigidbodyComponent, &JoltScene::OnOwnerComponentChanged>(registry, *this);
		ConnectSignals<CharacterControllerComponent, &JoltScene::OnOwnerComponentChanged>(registry, *this);
		SignalsConnected = true;
	}

	void JoltScene::DisconnectComponentSignals()
	{
		if (!SignalsConnected)
			return;
		entt::registry& registry = SceneRef.GetRegistry();
		DisconnectSignals<BoxColliderComponent>(registry, *this);
		DisconnectSignals<SphereColliderComponent>(registry, *this);
		DisconnectSignals<CapsuleColliderComponent>(registry, *this);
		DisconnectSignals<MeshColliderComponent>(registry, *this);
		DisconnectSignals<RigidbodyComponent>(registry, *this);
		DisconnectSignals<CharacterControllerComponent>(registry, *this);
		SignalsConnected = false;
	}

	void JoltScene::DetectShapeChanges()
	{
		MP_PROFILE_FUNCTION();

		const entt::registry& registry = SceneRef.GetRegistry();
		for (auto& [owner, recordPointer] : Records)
		{
			BodyRecord& record = *recordPointer;
			if (DirtyOwners.contains(owner))
				continue;
			if (!registry.valid(record.OwnerHandle))
			{
				MarkDirty(owner);
				continue;
			}

			glm::vec3 position, scale;
			glm::quat rotation;
			DecomposeColliderTransform(GetWorld(record.OwnerHandle), position, rotation, scale);

			if (record.Type == RecordType::Character)
			{
				const auto* controller = registry.try_get<CharacterControllerComponent>(record.OwnerHandle);
				if (controller == nullptr)
					continue;
				const CharacterControllerComponent& cached = record.CachedCharacter;
				const bool changed = !Same(controller->Height, cached.Height) || !Same(controller->Radius, cached.Radius) || !Same(controller->StepHeight, cached.StepHeight) ||
					!Same(controller->SlopeLimit, cached.SlopeLimit) || !Same(controller->Center, cached.Center);
				if (changed || ScaleChanged(scale, record.CachedScale))
					RebuildCharacterShape(record);
				continue;
			}

			bool rebuild = ScaleChanged(scale, record.CachedScale);
			for (ColliderSource& source : record.Sources)
			{
				if (rebuild)
					break;
				if (!registry.valid(source.Handle))
				{
					rebuild = true;
					break;
				}

				auto compare = [&registry, &source](const auto& snapshot) { return CompareSource(registry, source, snapshot); };
				const SourceChange change = std::visit(compare, source.Snapshot);
				if (change == SourceChange::Geometry)
				{
					rebuild = true;
					break;
				}
				if (change == SourceChange::Material)
				{
					// Material only: the combine functions read the slot at the next step.
					auto copy = [&registry, &source](auto& snapshot) { CopyMaterial(registry, source.Handle, snapshot); };
					std::visit(copy, source.Snapshot);
					JoltBody& body = source.InTriggerBody ? record.Trigger : record.Main;
					if (source.SlotIndex >= 0 && static_cast<size_t>(source.SlotIndex) < body.Slots.size())
					{
						const ColliderSlot material = MakeSlot(source);
						ColliderSlot& slot = body.Slots[static_cast<size_t>(source.SlotIndex)];
						slot.Friction = material.Friction;
						slot.Restitution = material.Restitution;
						GetBodyInterface().SetUseManifoldReduction(body.ID, !NeedsSubShapeContacts(body.Slots));
					}
				}

				if (source.Handle != record.OwnerHandle)
				{
					// The collider moved relative to its rigidbody: its local transforms changed.
					glm::mat4 chain = registry.get<TransformComponent>(source.Handle).GetLocalMatrix();
					UUID parent = registry.get<RelationshipComponent>(source.Handle).Parent;
					for (size_t depth = 0; parent != owner && parent.IsValid() && depth <= SceneRef.GetEntityCount(); depth++)
					{
						const Entity ancestor = SceneRef.GetEntityByUUID(parent);
						if (!ancestor)
							break;
						chain = registry.get<TransformComponent>(ancestor.GetHandle()).GetLocalMatrix() * chain;
						parent = registry.get<RelationshipComponent>(ancestor.GetHandle()).Parent;
					}
					if (!BitEqual(chain, source.Chain))
						rebuild = true;
				}
			}

			// A non-convex mesh cannot simply switch to dynamic: its body is rebuilt with a convex hull.
			if (!rebuild && record.Type == RecordType::Rigidbody && record.HasNonConvexMesh)
			{
				if (const auto* rigidbody = registry.try_get<RigidbodyComponent>(record.OwnerHandle))
					rebuild = GetRigidbodyKind(*rigidbody) != record.Kind;
			}
			if (rebuild)
				MarkDirty(owner);
		}
	}

	void JoltScene::ApplyStructuralChanges()
	{
		MP_PROFILE_FUNCTION();

		if (DirtyOwners.empty())
			return;
		std::set<UUID> owners;
		owners.swap(DirtyOwners);
		for (UUID owner : owners)
			UpdateOwner(owner, Events);
	}

	OwnerPlan JoltScene::PlanOwner(UUID owner)
	{
		OwnerPlan plan;
		const Entity entity = GetEntity(owner);
		if (!entity || !SceneRef.IsActiveInHierarchy(entity))
			return plan;

		const entt::registry& registry = SceneRef.GetRegistry();
		const entt::entity handle = entity.GetHandle();
		if (registry.all_of<CharacterControllerComponent>(handle))
		{
			if (registry.any_of<RigidbodyComponent, BoxColliderComponent, SphereColliderComponent, CapsuleColliderComponent, MeshColliderComponent>(handle))
				WarnOnce(owner, PhysicsWarning::CharacterExtraComponents, "a Character Controller is its own collider; the Rigidbody and colliders of the same entity are ignored");
			plan.Exists = true;
			plan.Type = RecordType::Character;
			return plan;
		}

		if (registry.all_of<RigidbodyComponent>(handle))
		{
			plan.Exists = true;
			plan.Type = RecordType::Rigidbody;
			CollectColliders(registry, handle, owner, glm::mat4(1.0f), plan.Sources);

			// Colliders of active descendants join the body, down to the next rigidbody or character.
			struct Item
			{
				entt::entity Entity;
				glm::mat4 Chain;
			};
			std::vector<Item> stack;
			auto pushChildren = [&](entt::entity parent, const glm::mat4& chain) {
				const std::vector<UUID>& children = registry.get<RelationshipComponent>(parent).Children;
				for (auto it = children.rbegin(); it != children.rend(); ++it)
				{
					if (const Entity child = SceneRef.GetEntityByUUID(*it))
						stack.push_back({ child.GetHandle(), chain * registry.get<TransformComponent>(child.GetHandle()).GetLocalMatrix() });
				}
			};
			pushChildren(handle, glm::mat4(1.0f));
			for (size_t visited = 0; !stack.empty() && visited <= SceneRef.GetEntityCount(); visited++)
			{
				const Item item = stack.back();
				stack.pop_back();
				if (!registry.get<EntityInfoComponent>(item.Entity).Active || registry.any_of<RigidbodyComponent, CharacterControllerComponent>(item.Entity))
					continue;
				CollectColliders(registry, item.Entity, registry.get<IDComponent>(item.Entity).ID, item.Chain, plan.Sources);
				pushChildren(item.Entity, item.Chain);
			}
			return plan;
		}

		// A static entity, unless an ancestor rigidbody holds its colliders.
		if ((GetComponentBits(registry, handle) & ColliderBits) == 0 || ResolveOwner(handle).first != owner)
			return plan;
		plan.Exists = true;
		plan.Type = RecordType::Static;
		CollectColliders(registry, handle, owner, glm::mat4(1.0f), plan.Sources);
		return plan;
	}

	void JoltScene::BuildOwner(UUID owner, const OwnerPlan& plan, std::vector<JPH::BodyID>* staticBatch, std::vector<JPH::BodyID>* activeBatch, const Pose* initialPose)
	{
		MP_PROFILE_FUNCTION();

		const Entity entity = GetEntity(owner);
		if (!entity)
			return;
		const entt::registry& registry = SceneRef.GetRegistry();
		const entt::entity handle = entity.GetHandle();

		Scope<BodyRecord> created = CreateScope<BodyRecord>();
		BodyRecord& record = *created;
		Records[owner] = std::move(created);
		record.Owner = owner;
		record.OwnerHandle = handle;
		record.Type = plan.Type;
		record.Sources = plan.Sources;
		record.Main.Record = &record;
		record.Trigger.Record = &record;
		record.CachedLayer = GetLayer(handle, owner);
		record.LastWorld = GetWorld(handle);

		Pose pose;
		DecomposeColliderTransform(record.LastWorld, pose.Position, pose.Rotation, record.CachedScale);
		pose.Rotation = glm::normalize(pose.Rotation);
		if (initialPose != nullptr)
			pose = *initialPose;
		record.Previous = pose;
		record.Current = pose;

		switch (plan.Type)
		{
			case RecordType::Character:
			{
				record.CachedCharacter = registry.get<CharacterControllerComponent>(handle);
				CreateCharacter(record);
				break;
			}
			case RecordType::Static:
			{
				record.Kind = BodyKind::Static;
				const BuiltShape solid = BuildShape(record, record.Sources, record.CachedScale, BodyKind::Static, SlotFilter::Solid);
				const BuiltShape trigger = BuildShape(record, record.Sources, record.CachedScale, BodyKind::Static, SlotFilter::Trigger);
				if (solid.Shape != nullptr)
					CreateJoltBody(record, record.Main, solid, pose, staticBatch);
				// Triggers of static entities are always-active kinematic sensors, so they keep
				// detecting bodies that fall asleep inside them.
				if (trigger.Shape != nullptr)
					CreateJoltBody(record, record.Trigger, trigger, pose, activeBatch);
				break;
			}
			case RecordType::Rigidbody:
			{
				record.CachedRigidbody = registry.get<RigidbodyComponent>(handle);
				record.Kind = GetRigidbodyKind(record.CachedRigidbody);
				record.AllAxesFrozen = AreAllAxesFrozen(record.CachedRigidbody);
				if (record.AllAxesFrozen && !record.CachedRigidbody.IsKinematic)
					WarnOnce(owner, PhysicsWarning::AllAxesFrozen, "every position and rotation axis is frozen; the rigidbody is simulated as kinematic");
				const BuiltShape built = BuildShape(record, record.Sources, record.CachedScale, record.Kind, SlotFilter::All);
				record.MassShape = built.MassShape;
				record.HasNonConvexMesh = built.HasNonConvexMesh;
				CreateJoltBody(record, record.Main, built, pose, activeBatch);
				break;
			}
		}
		RefreshEventMask(record);
	}

	void JoltScene::UpdateOwner(UUID owner, std::vector<QueuedContactEvent>& exits)
	{
		MP_PROFILE_FUNCTION();

		OwnerPlan plan = PlanOwner(owner);
		auto it = Records.find(owner);
		BodyRecord* record = it != Records.end() ? it->second.get() : nullptr;
		if (!plan.Exists)
		{
			if (record != nullptr)
			{
				DestroyRecord(*record, exits);
				Records.erase(it);
			}
			return;
		}
		if (record == nullptr)
		{
			BuildOwner(owner, plan, nullptr, nullptr);
			return;
		}

		const entt::registry& registry = SceneRef.GetRegistry();
		auto recreate = [&]() {
			// A rigidbody that stays a dynamic rigidbody keeps its simulated pose and velocity.
			const bool keepMotion = record->Type == RecordType::Rigidbody && plan.Type == RecordType::Rigidbody && record->Kind == BodyKind::Dynamic && record->Main.IsValid() &&
				GetRigidbodyKind(registry.get<RigidbodyComponent>(record->OwnerHandle)) == BodyKind::Dynamic;
			JPH::Vec3 linear = JPH::Vec3::sZero(), angular = JPH::Vec3::sZero();
			const Pose pose = record->Current;
			if (keepMotion)
				GetBodyInterface().GetLinearAndAngularVelocity(record->Main.ID, linear, angular);
			// An interpolated transform lags the simulation, so the new body starts at the simulated
			// pose; unless the transform was edited since physics last wrote it (a teleport).
			const bool edited = !BitEqual(GetWorld(record->OwnerHandle), record->LastWorld);
			DestroyRecord(*record, exits);
			Records.erase(it);
			BuildOwner(owner, plan, nullptr, nullptr, keepMotion && !edited ? &pose : nullptr);
			if (BodyRecord* rebuilt = FindRecord(owner); keepMotion && rebuilt != nullptr && rebuilt->Main.IsValid())
				GetBodyInterface().SetLinearAndAngularVelocity(rebuilt->Main.ID, linear, angular);
		};

		if (record->Type != plan.Type)
		{
			recreate();
			return;
		}

		glm::vec3 position, scale;
		glm::quat rotation;
		DecomposeColliderTransform(GetWorld(record->OwnerHandle), position, rotation, scale);
		switch (plan.Type)
		{
			case RecordType::Character:
				RebuildCharacterShape(*record);
				return;
			case RecordType::Static:
			{
				std::vector<ColliderSource> sources = plan.Sources;
				const BuiltShape solid = BuildShape(*record, sources, scale, BodyKind::Static, SlotFilter::Solid);
				const BuiltShape trigger = BuildShape(*record, sources, scale, BodyKind::Static, SlotFilter::Trigger);
				if ((solid.Shape != nullptr) != record->Main.IsValid() || (trigger.Shape != nullptr) != record->Trigger.IsValid())
				{
					recreate();
					return;
				}
				record->Sources = std::move(sources);
				record->CachedScale = scale;
				if (solid.Shape != nullptr)
					ReplaceShape(*record, record->Main, solid);
				if (trigger.Shape != nullptr)
					ReplaceShape(*record, record->Trigger, trigger);
				return;
			}
			case RecordType::Rigidbody:
			{
				const RigidbodyComponent& rigidbody = registry.get<RigidbodyComponent>(record->OwnerHandle);
				const BodyKind kind = GetRigidbodyKind(rigidbody);
				std::vector<ColliderSource> sources = plan.Sources;
				const BuiltShape built = BuildShape(*record, sources, scale, kind, SlotFilter::All);
				// The body's flags depend on its colliders: a different layout needs a new body.
				const bool sameLayout = record->Main.IsValid() && kind == record->Kind && built.IsSensor == record->Main.IsSensor &&
					built.HasMixedTriggers == record->Main.HasMixedTriggers && built.HasNonConvexMesh == record->HasNonConvexMesh;
				if (!sameLayout)
				{
					recreate();
					return;
				}
				record->Sources = std::move(sources);
				record->CachedScale = scale;
				record->MassShape = built.MassShape;
				ReplaceShape(*record, record->Main, built);
				ApplyMassProperties(*record);
				return;
			}
		}
	}

	void JoltScene::DestroyRecord(BodyRecord& record, std::vector<QueuedContactEvent>& exits)
	{
		if (record.Type == RecordType::Character)
		{
			if (record.Main.IsValid())
			{
				RemovePairsOfBody(record.Main, exits);
				DetachJointsOfBody(record.Main.ID);
				Bodies.erase(record.Main.ID.GetIndexAndSequenceNumber());
				record.Main.ID = JPH::BodyID();
			}
			// Removes and destroys the inner body.
			record.Character = nullptr;
			return;
		}
		RemoveJoltBody(record.Main, exits);
		RemoveJoltBody(record.Trigger, exits);
	}

	void JoltScene::RemoveJoltBody(JoltBody& body, std::vector<QueuedContactEvent>& exits)
	{
		if (!body.IsValid())
			return;

		RemovePairsOfBody(body, exits);
		// Jolt constraints hold the body's address: none may outlive it.
		DetachJointsOfBody(body.ID);
		JPH::AABox bounds;
		{
			JPH::BodyLockRead lock(System->GetBodyLockInterface(), body.ID);
			if (lock.Succeeded())
				bounds = lock.GetBody().GetWorldSpaceBounds();
		}
		JPH::BodyInterface& bodies = GetBodyInterface();
		bodies.RemoveBody(body.ID);
		bodies.DestroyBody(body.ID);
		Bodies.erase(body.ID.GetIndexAndSequenceNumber());
		body.ID = JPH::BodyID();
		body.Slots.clear();
		body.RootShape = nullptr;
		body.CompoundShape = nullptr;

		// Jolt does not wake bodies that rested on a removed one.
		if (bounds.IsValid())
		{
			bounds.ExpandBy(JPH::Vec3::sReplicate(0.05f));
			bodies.ActivateBodiesInAABox(bounds, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
		}
	}

	void JoltScene::MarkSlotsDead(UUID owner, UUID collider)
	{
		BodyRecord* record = FindRecord(owner);
		if (record == nullptr)
			return;
		for (JoltBody* body : { &record->Main, &record->Trigger })
		{
			for (ColliderSlot& slot : body->Slots)
			{
				if (slot.ColliderEntity == collider)
				{
					slot.Dead = true;
					body->HasDeadSlots = true;
				}
			}
		}
	}

	BuiltShape JoltScene::BuildShape(const BodyRecord& record, std::vector<ColliderSource>& sources, const glm::vec3& ownerScale, BodyKind kind, SlotFilter filter)
	{
		MP_PROFILE_FUNCTION();

		BuiltShape result;
		std::vector<ChildShape> children;
		std::vector<uint32_t> userData;
		const glm::mat4 ownerScaleMatrix = glm::scale(glm::mat4(1.0f), ownerScale);

		for (ColliderSource& source : sources)
		{
			const bool trigger = IsTriggerSnapshot(source.Snapshot);
			if ((filter == SlotFilter::Solid && trigger) || (filter == SlotFilter::Trigger && !trigger))
				continue;
			source.SlotIndex = -1;
			source.InTriggerBody = filter == SlotFilter::Trigger;

			// The collider relative to the body origin: owner scale, then the local transforms below it.
			glm::vec3 offset, scale;
			glm::quat rotation;
			DecomposeColliderTransform(ownerScaleMatrix * source.Chain, offset, rotation, scale);
			rotation = glm::normalize(rotation);

			const ColliderType type = GetColliderType(source.Snapshot);
			const EffectiveCollider collider = std::visit([&scale](const auto& component) { return ComputeEffectiveCollider(component, scale); }, source.Snapshot);
			if (!collider.Valid)
			{
				WarnOnce(source.Entity, PhysicsWarning::ColliderSkipped, fmt::format("the {} is skipped: {}", GetColliderName(type), collider.Problem));
				continue;
			}
			if (collider.Problem != nullptr)
				WarnOnce(source.Entity, PhysicsWarning::ColliderAdjusted, fmt::format("{}: {}", GetColliderName(type), collider.Problem));

			JPH::Shape::ShapeResult leaf;
			switch (type)
			{
				case ColliderType::Box:
					leaf = JPH::BoxShapeSettings(ToJolt(collider.HalfExtents), collider.ConvexRadius).Create();
					break;
				case ColliderType::Sphere:
					leaf = JPH::SphereShapeSettings(collider.Radius).Create();
					break;
				case ColliderType::Capsule:
					// The settings (not the CapsuleShape constructor) turn a zero cylinder into a sphere.
					leaf = JPH::CapsuleShapeSettings(collider.HalfCylinderHeight, collider.Radius).Create();
					break;
				case ColliderType::Mesh:
				{
					const auto& mesh = std::get<MeshColliderComponent>(source.Snapshot);
					if (static_cast<uint64_t>(source.Mesh) == 0)
					{
						WarnOnce(source.Entity, PhysicsWarning::MeshCollider, "the mesh collider is skipped: it has no mesh and the entity has no Mesh Renderer mesh");
						continue;
					}
					bool convex = mesh.Convex;
					if (!convex && (kind == BodyKind::Dynamic || trigger))
					{
						WarnOnce(source.Entity, PhysicsWarning::NonConvexMesh, "non-convex mesh colliders only work as solid colliders of static and kinematic bodies; its convex hull is used");
						convex = true;
					}
					const CookedMeshCollider& cooked = JoltSystemAccess::GetShapeCache().Get(source.Mesh, convex);
					if (cooked.Shape == nullptr)
					{
						WarnOnce(source.Entity, PhysicsWarning::MeshCollider, fmt::format("the mesh collider is skipped: {}", cooked.Error));
						continue;
					}
					if (!cooked.Warning.empty())
						WarnOnce(source.Entity, PhysicsWarning::MeshCollider, cooked.Warning);
					leaf = cooked.Shape->ScaleShape(ToJolt(collider.Scale));
					if (leaf.IsValid() && !convex)
						result.HasNonConvexMesh = true;
					break;
				}
			}
			if (leaf.HasError() || !leaf.IsValid())
			{
				WarnOnce(source.Entity, PhysicsWarning::ColliderSkipped, fmt::format("the {} is skipped: {}", GetColliderName(type), leaf.HasError() ? leaf.GetError().c_str() : "no shape"));
				continue;
			}

			source.SlotIndex = static_cast<int32_t>(result.Slots.size());
			userData.push_back(static_cast<uint32_t>(result.Slots.size()));
			result.Slots.push_back(MakeSlot(source));
			children.push_back({ leaf.Get(), offset + rotation * collider.Center, rotation });
		}

		const bool rigidbody = record.Type == RecordType::Rigidbody;
		if (children.empty())
		{
			// A rigidbody without colliders still simulates (mass 1 scaled to its Mass, unit inertia).
			if (rigidbody)
			{
				result.Shape = new JPH::EmptyShape();
				result.MassShape = result.Shape;
			}
			return result;
		}

		JPH::Shape::ShapeResult full = CreateCompound(children, userData, *TempAllocator);
		if (full.HasError())
		{
			MP_CORE_ERROR("Physics: '{}': cannot combine its colliders: {}", GetEntity(record.Owner) ? GetEntity(record.Owner).GetName() : "entity", full.GetError().c_str());
			result.Slots.clear();
			for (ColliderSource& source : sources)
				source.SlotIndex = -1;
			if (rigidbody)
			{
				result.Shape = new JPH::EmptyShape();
				result.MassShape = result.Shape;
			}
			return result;
		}
		result.Shape = full.Get();
		result.MassShape = result.Shape;
		if (!rigidbody)
			return result;

		bool anyTrigger = false;
		bool anySolid = false;
		for (const ColliderSlot& slot : result.Slots)
		{
			anyTrigger |= slot.IsTrigger;
			anySolid |= !slot.IsTrigger;
		}
		result.IsSensor = anyTrigger && !anySolid;
		result.HasMixedTriggers = anyTrigger && anySolid;
		if (!result.HasMixedTriggers)
			return result;

		// Triggers must not move the center of mass or change the inertia: the mass comes from the
		// solid colliders, and the body's center of mass is moved onto theirs.
		std::vector<ChildShape> solidChildren;
		std::vector<uint32_t> solidUserData;
		for (size_t i = 0; i < children.size(); i++)
		{
			if (!result.Slots[i].IsTrigger)
			{
				solidChildren.push_back(children[i]);
				solidUserData.push_back(userData[i]);
			}
		}
		JPH::Shape::ShapeResult solid = CreateCompound(solidChildren, solidUserData, *TempAllocator);
		if (solid.HasError())
			return result;
		JPH::OffsetCenterOfMassShapeSettings offset(solid.Get()->GetCenterOfMass() - result.Shape->GetCenterOfMass(), result.Shape.GetPtr());
		JPH::Shape::ShapeResult offsetShape = offset.Create();
		if (offsetShape.HasError())
			return result;
		result.Shape = offsetShape.Get();
		result.MassShape = solid.Get();
		return result;
	}

	bool JoltScene::CreateJoltBody(BodyRecord& record, JoltBody& body, const BuiltShape& shape, const Pose& pose, std::vector<JPH::BodyID>* batch)
	{
		MP_PROFILE_FUNCTION();

		const bool triggerBody = &body == &record.Trigger;
		JPH::EMotionType motion = JPH::EMotionType::Static;
		BodyClass bodyClass = BodyClass::Static;
		if (record.Type == RecordType::Static)
		{
			motion = triggerBody ? JPH::EMotionType::Kinematic : JPH::EMotionType::Static;
			bodyClass = triggerBody ? BodyClass::StaticSensor : BodyClass::Static;
		}
		else
		{
			motion = record.Kind == BodyKind::Kinematic ? JPH::EMotionType::Kinematic : JPH::EMotionType::Dynamic;
			bodyClass = BodyClass::Moving;
		}

		JPH::BodyCreationSettings settings(shape.Shape.GetPtr(), ToJoltR(pose.Position), ToJolt(glm::normalize(pose.Rotation)), motion, MakeObjectLayer(record.CachedLayer, bodyClass));
		settings.mUserData = ToUserData(&body);
		settings.mIsSensor = triggerBody || shape.IsSensor;
		settings.mUseManifoldReduction = !NeedsSubShapeContacts(shape.Slots);
		if (!shape.Slots.empty())
		{
			settings.mFriction = shape.Slots.front().Friction;
			settings.mRestitution = shape.Slots.front().Restitution;
		}
		if (triggerBody)
		{
			// A kinematic body needs a positive mass, which flat triggers (zero volume) do not have.
			settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
			settings.mMassPropertiesOverride = ComputeMassProperties(*shape.Shape, 1.0f);
		}

		if (record.Type == RecordType::Rigidbody)
		{
			const RigidbodyComponent& rigidbody = record.CachedRigidbody;
			const bool hasTriggers = shape.IsSensor || shape.HasMixedTriggers;
			// Kinematic triggers detect static colliders too (Unity); not with a mesh (mesh vs mesh is
			// unsupported in Jolt).
			settings.mCollideKinematicVsNonDynamic = record.Kind == BodyKind::Kinematic && hasTriggers && !shape.HasNonConvexMesh;
			settings.mAllowedDOFs = record.Kind == BodyKind::Dynamic ? GetAllowedDOFs(rigidbody) : JPH::EAllowedDOFs::All;
			// Sensors only support discrete collision detection.
			settings.mMotionQuality = rigidbody.ContinuousCollision && !settings.mIsSensor ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
			settings.mLinearDamping = ClampDamping(rigidbody.LinearDamping, record.Owner);
			settings.mAngularDamping = ClampDamping(rigidbody.AngularDamping, record.Owner);
			settings.mGravityFactor = rigidbody.UseGravity ? 1.0f : 0.0f;
			settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
			settings.mMassPropertiesOverride = ComputeMassProperties(*shape.MassShape, ClampMass(rigidbody.Mass, record.Owner));
		}

		JPH::Body* created = GetBodyInterface().CreateBody(settings);
		if (created == nullptr)
		{
			if (Warned.emplace(record.Owner, PhysicsWarning::BodyLimit).second)
				MP_CORE_ERROR("Physics: '{}' has no body: the scene's limit of {} bodies is reached (PhysicsSceneSpecification::MaxBodies)", GetEntity(record.Owner) ? GetEntity(record.Owner).GetName() : "entity", Specification.MaxBodies);
			return false;
		}

		body.ID = created->GetID();
		body.Slots = shape.Slots;
		body.RootShape = shape.Shape.GetPtr();
		body.CompoundShape = FindCompound(body.RootShape);
		body.IsSensor = settings.mIsSensor;
		body.HasMixedTriggers = shape.HasMixedTriggers;
		body.HasDeadSlots = false;
		Bodies[body.ID.GetIndexAndSequenceNumber()] = &body;

		if (batch != nullptr)
			batch->push_back(body.ID);
		else
			GetBodyInterface().AddBody(body.ID, motion == JPH::EMotionType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
		return true;
	}

	void JoltScene::ReplaceShape(BodyRecord& record, JoltBody& body, const BuiltShape& shape)
	{
		MP_PROFILE_FUNCTION();

		// The old sub-shape IDs mean nothing for the new shape: contacts are found again next step.
		SuspendPairsOfBody(body);
		// Constraints keep points relative to the old centre of mass: they are made again this step.
		DetachJointsOfBody(body.ID);

		JPH::BodyInterface& bodies = GetBodyInterface();
		JPH::AABox bounds;
		{
			JPH::BodyLockRead lock(System->GetBodyLockInterface(), body.ID);
			if (lock.Succeeded())
				bounds = lock.GetBody().GetWorldSpaceBounds();
		}
		// false: keep our mass properties (true would recompute them from the shapes' density).
		bodies.SetShape(body.ID, shape.Shape.GetPtr(), false, JPH::EActivation::Activate);
		bodies.SetUseManifoldReduction(body.ID, !NeedsSubShapeContacts(shape.Slots));
		body.Slots = shape.Slots;
		body.RootShape = shape.Shape.GetPtr();
		body.CompoundShape = FindCompound(body.RootShape);
		body.HasDeadSlots = false;

		if (record.Type == RecordType::Static)
		{
			// Static shape changes do not wake the bodies around them.
			JPH::BodyLockRead lock(System->GetBodyLockInterface(), body.ID);
			if (lock.Succeeded())
				bounds.Encapsulate(lock.GetBody().GetWorldSpaceBounds());
		}
		if (record.Type == RecordType::Static && bounds.IsValid())
		{
			bounds.ExpandBy(JPH::Vec3::sReplicate(0.05f));
			bodies.ActivateBodiesInAABox(bounds, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
		}
		RefreshEventMask(record);
	}

	void JoltScene::ApplyMassProperties(BodyRecord& record)
	{
		if (record.Type != RecordType::Rigidbody || !record.Main.IsValid() || record.MassShape == nullptr)
			return;

		const RigidbodyComponent& rigidbody = record.CachedRigidbody;
		const JPH::MassProperties properties = ComputeMassProperties(*record.MassShape, ClampMass(rigidbody.Mass, record.Owner));
		const JPH::EAllowedDOFs dofs = record.Kind == BodyKind::Dynamic ? GetAllowedDOFs(rigidbody) : JPH::EAllowedDOFs::All;
		{
			JPH::BodyLockWrite lock(System->GetBodyLockInterface(), record.Main.ID);
			if (lock.Succeeded() && !lock.GetBody().IsStatic())
				lock.GetBody().GetMotionProperties()->SetMassProperties(dofs, properties);
		}
		// Setting the velocity again applies the allowed degrees of freedom to it.
		if (record.Kind == BodyKind::Dynamic)
		{
			JPH::Vec3 linear, angular;
			JPH::BodyInterface& bodies = GetBodyInterface();
			bodies.GetLinearAndAngularVelocity(record.Main.ID, linear, angular);
			bodies.SetLinearAndAngularVelocity(record.Main.ID, linear, angular);
		}
	}

	float JoltScene::ClampMass(float mass, UUID owner)
	{
		constexpr float MinMass = 1e-6f;
		constexpr float MaxMass = 1e9f;
		if (mass >= MinMass && mass <= MaxMass)
			return mass;
		const float clamped = std::isfinite(mass) ? std::clamp(mass, MinMass, MaxMass) : 1.0f;
		WarnOnce(owner, PhysicsWarning::MassClamped, fmt::format("the mass {} is out of range [{}, {}]; {} is used", mass, MinMass, MaxMass, clamped));
		return clamped;
	}

	float JoltScene::ClampDamping(float damping, UUID owner)
	{
		if (damping >= 0.0f && std::isfinite(damping))
			return damping;
		WarnOnce(owner, PhysicsWarning::DampingClamped, fmt::format("the damping {} is negative or not finite; 0 is used", damping));
		return 0.0f;
	}

}
