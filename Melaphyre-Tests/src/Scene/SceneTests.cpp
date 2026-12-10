#include <doctest/doctest.h>

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scene/SceneSerializer.h"

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <limits>
#include <span>
#include <vector>

using namespace Melaphyre;

namespace {

	bool NearMatrix(const glm::mat4& a, const glm::mat4& b, float epsilon = 1e-4f)
	{
		for (int column = 0; column < 4; column++)
		{
			for (int row = 0; row < 4; row++)
			{
				if (std::abs(a[column][row] - b[column][row]) > epsilon)
					return false;
			}
		}
		return true;
	}

	// Records every callback it receives, in order.
	class RecordingSystem : public ISceneSystem
	{
	public:
		RecordingSystem(std::string name, std::vector<std::string>& log)
			: m_Name(std::move(name)), m_Log(log)
		{
		}

		void OnRuntimeStart() override { m_Log.push_back(m_Name + ":start"); }
		void OnRuntimeStop() override { m_Log.push_back(m_Name + ":stop"); }
		void OnBeginFrame(Timestep) override { m_Log.push_back(m_Name + ":begin"); }
		void OnBeforeFixedUpdate(Timestep) override { m_Log.push_back(m_Name + ":beforeFixed"); }
		void OnFixedUpdate(Timestep step) override { m_Log.push_back(fmt::format("{}:fixed({:.4f})", m_Name, step.GetSeconds())); }
		void OnAfterFixedUpdates() override { m_Log.push_back(m_Name + ":afterFixed"); }
		void OnUpdate(Timestep) override { m_Log.push_back(m_Name + ":update"); }
		void OnLateUpdate(Timestep) override { m_Log.push_back(m_Name + ":late"); }
		void OnPostUpdate(Timestep) override { m_Log.push_back(m_Name + ":post"); }
		void OnEntityDestroyed(Entity entity) override { m_Log.push_back(m_Name + ":destroyed " + entity.GetName()); }
		void OnComponentAdded(Entity entity, const ComponentInfo& component) override { m_Log.push_back(m_Name + ":added " + component.Name + " " + entity.GetName()); }
		void OnComponentRemoved(Entity entity, const ComponentInfo& component) override { m_Log.push_back(m_Name + ":removed " + component.Name + " " + entity.GetName()); }
		void OnComponentChanged(Entity entity, const ComponentInfo& component) override { m_Log.push_back(m_Name + ":changed " + component.Name + " " + entity.GetName()); }
		void OnEntityActiveChanged(Entity entity) override { m_Log.push_back(fmt::format("{}:active {} {}", m_Name, entity.GetName(), entity.IsActiveInHierarchy())); }
		void OnEntityParentChanged(Entity entity) override { m_Log.push_back(m_Name + ":parent " + entity.GetName()); }
	private:
		std::string m_Name;
		std::vector<std::string>& m_Log;
	};

	// Registers recording systems for the duration of a test.
	class ScopedRecordingSystems
	{
	public:
		explicit ScopedRecordingSystems(std::vector<std::string>& log, bool secondRunsInSimulation = false)
		{
			SceneSystemRegistry::Register({ "TestB", 20, secondRunsInSimulation, [&log](Scene&) { return CreateScope<RecordingSystem>("B", log); } });
			SceneSystemRegistry::Register({ "TestA", 10, false, [&log](Scene&) { return CreateScope<RecordingSystem>("A", log); } });
		}

		~ScopedRecordingSystems()
		{
			SceneSystemRegistry::Unregister("TestA");
			SceneSystemRegistry::Unregister("TestB");
		}
	};

	bool IsActivationEntry(const std::string& entry)
	{
		return entry.find(":active ") != std::string::npos;
	}

	size_t Count(const std::vector<std::string>& log, const std::string& entry)
	{
		return static_cast<size_t>(std::count(log.begin(), log.end(), entry));
	}

}

TEST_SUITE("Scene")
{
	TEST_CASE("Scene: entities are created with the required components")
	{
		Scene scene("Test");
		Entity entity = scene.CreateEntity("Player");
		REQUIRE(entity);
		CHECK(entity.GetName() == "Player");
		CHECK(entity.HasComponent<IDComponent>());
		CHECK(entity.HasComponent<EntityInfoComponent>());
		CHECK(entity.HasComponent<RelationshipComponent>());
		CHECK(entity.HasComponent<TransformComponent>());
		CHECK(entity.HasComponent<WorldTransformComponent>());
		CHECK(static_cast<uint64_t>(entity.GetUUID()) != 0);
		CHECK(scene.GetEntityByUUID(entity.GetUUID()) == entity);
		CHECK(scene.GetEntityCount() == 1);
		CHECK(scene.GetRootEntities().size() == 1);
	}

	TEST_CASE("Scene: duplicate and zero UUIDs are rejected")
	{
		Scene scene;
		CHECK(scene.CreateEntityWithUUID(UUID(42), "A"));
		CHECK_FALSE(scene.CreateEntityWithUUID(UUID(42), "B"));
		CHECK_FALSE(scene.CreateEntityWithUUID(UUID(0), "C"));
		CHECK(scene.GetEntityCount() == 1);
	}

	TEST_CASE("Scene: find by name, tag and UUID")
	{
		Scene scene;
		Entity a = scene.CreateEntity("Alpha");
		Entity b = scene.CreateEntity("Beta", a);
		b.GetComponent<EntityInfoComponent>().Tag = "Enemy";
		Entity c = scene.CreateEntity("Gamma");
		c.GetComponent<EntityInfoComponent>().Tag = "Enemy";

		CHECK(scene.FindEntityByName("Beta") == b);
		CHECK_FALSE(scene.FindEntityByName("Delta"));
		const std::vector<Entity> enemies = scene.FindEntitiesWithTag("Enemy");
		REQUIRE(enemies.size() == 2);
		CHECK(enemies[0] == b); // hierarchy order: Alpha, Beta, Gamma
		CHECK(enemies[1] == c);
		CHECK_FALSE(scene.GetEntityByUUID(UUID(123)));
	}

	TEST_CASE("Scene: hierarchy order, parenting and cycle rejection")
	{
		Scene scene;
		Entity root = scene.CreateEntity("Root");
		Entity child1 = scene.CreateEntity("Child1", root);
		Entity child2 = scene.CreateEntity("Child2", root);
		Entity grandchild = scene.CreateEntity("Grandchild", child1);
		Entity other = scene.CreateEntity("Other");

		std::vector<std::string> names;
		for (Entity entity : scene.GetEntitiesInHierarchyOrder())
			names.push_back(entity.GetName());
		CHECK(names == std::vector<std::string>{ "Root", "Child1", "Grandchild", "Child2", "Other" });

		CHECK(grandchild.GetParent() == child1);
		CHECK(scene.IsDescendantOf(grandchild, root));
		CHECK_FALSE(scene.IsDescendantOf(root, grandchild));
		CHECK(scene.SetParent(root, grandchild).IsError());
		CHECK(scene.SetParent(root, root).IsError());

		REQUIRE(scene.SetParent(grandchild, other).IsOk());
		CHECK(grandchild.GetParent() == other);
		CHECK(child1.GetChildren().empty());
		REQUIRE(scene.SetParent(grandchild, Entity()).IsOk());
		CHECK_FALSE(grandchild.GetParent());
		CHECK(scene.GetRootEntities().size() == 3);

		REQUIRE(scene.SetSiblingIndex(child2, 0).IsOk());
		CHECK(root.GetChildren().front() == child2);
		CHECK(scene.GetSiblingIndex(child1) == 1);
	}

	TEST_CASE("Scene: world transforms with nested rotation and non-uniform scale")
	{
		Scene scene;
		Entity parent = scene.CreateEntity("Parent");
		Entity child = scene.CreateEntity("Child", parent);

		TransformComponent& parentTransform = parent.GetTransform();
		parentTransform.Translation = { 10, 0, 0 };
		parentTransform.SetRotationEuler({ 0, 90, 0 });
		parentTransform.Scale = { 2, 1, 1 };
		TransformComponent& childTransform = child.GetTransform();
		childTransform.Translation = { 0, 0, -1 };
		childTransform.SetRotationEuler({ 45, 0, 0 });

		const glm::mat4 expectedParent = glm::translate(glm::mat4(1.0f), glm::vec3(10, 0, 0)) * glm::mat4_cast(glm::quat(glm::radians(glm::vec3(0, 90, 0)))) * glm::scale(glm::mat4(1.0f), glm::vec3(2, 1, 1));
		const glm::mat4 expectedChild = expectedParent * glm::translate(glm::mat4(1.0f), glm::vec3(0, 0, -1)) * glm::mat4_cast(glm::quat(glm::radians(glm::vec3(45, 0, 0))));

		CHECK(NearMatrix(scene.GetWorldTransform(child), expectedChild));
		scene.UpdateWorldTransforms();
		CHECK(NearMatrix(child.GetComponent<WorldTransformComponent>().Matrix, expectedChild));
		CHECK(NearMatrix(parent.GetComponent<WorldTransformComponent>().Matrix, expectedParent));
	}

	TEST_CASE("Scene: the cached hierarchy order follows every change of the hierarchy")
	{
		Scene scene;
		const auto names = [&scene]() {
			std::vector<std::string> result;
			for (const Scene::HierarchyNode& node : scene.GetHierarchyOrder())
				result.push_back(scene.GetEntityByUUID(node.ID).GetName());
			return result;
		};
		// The order matches GetEntitiesInHierarchyOrder and every parent position is right.
		const auto consistent = [&scene]() {
			const std::span<const Scene::HierarchyNode> order = scene.GetHierarchyOrder();
			const std::vector<Entity> expected = scene.GetEntitiesInHierarchyOrder();
			bool same = order.size() == expected.size();
			for (size_t i = 0; same && i < order.size(); i++)
			{
				const Entity parent = expected[i].GetParent();
				const bool parentRight = parent ? order[i].Parent != Scene::HierarchyNode::NoParent && order[order[i].Parent].ID == parent.GetUUID() : order[i].Parent == Scene::HierarchyNode::NoParent;
				same = order[i].ID == expected[i].GetUUID() && order[i].Handle == expected[i].GetHandle() && parentRight;
			}
			return same;
		};

		Entity root = scene.CreateEntity("Root");
		Entity a = scene.CreateEntity("A", root);
		Entity b = scene.CreateEntity("B", root);
		Entity leaf = scene.CreateEntity("Leaf", a);
		CHECK(names() == std::vector<std::string>{ "Root", "A", "Leaf", "B" });
		CHECK(consistent());

		REQUIRE(scene.SetSiblingIndex(b, 0).IsOk());
		CHECK(names() == std::vector<std::string>{ "Root", "B", "A", "Leaf" });
		REQUIRE(scene.SetParent(leaf, b).IsOk());
		CHECK(names() == std::vector<std::string>{ "Root", "B", "Leaf", "A" });
		Entity late = scene.CreateEntity("Late");
		CHECK(names() == std::vector<std::string>{ "Root", "B", "Leaf", "A", "Late" });
		CHECK(consistent());

		// A destroyed entity and a new one with its ID in its place (undo recreates entities like this).
		const UUID leafID = leaf.GetUUID();
		scene.DestroyEntity(leaf);
		CHECK(names() == std::vector<std::string>{ "Root", "B", "A", "Late" });
		Entity again = scene.CreateEntityWithUUID(leafID, "Again", b);
		REQUIRE(again);
		CHECK(names() == std::vector<std::string>{ "Root", "B", "Again", "A", "Late" });
		CHECK(scene.GetHierarchyOrder()[2].Handle == again.GetHandle());
		CHECK(consistent());

		// Children written directly (as the serializer and reflection do) are noticed too.
		std::vector<UUID>& children = root.GetComponent<RelationshipComponent>().Children;
		std::swap(children[0], children[1]);
		CHECK(names() == std::vector<std::string>{ "Root", "A", "B", "Again", "Late" });
		CHECK(consistent());
		scene.DestroyEntity(late);
		CHECK(names() == std::vector<std::string>{ "Root", "A", "B", "Again" });
	}

	TEST_CASE("Scene: world transforms are kept for unchanged entities and follow every change")
	{
		Scene scene;
		Entity parent = scene.CreateEntity("Parent");
		Entity child = scene.CreateEntity("Child", parent);
		Entity other = scene.CreateEntity("Other");
		parent.GetTransform().Translation = { 1, 0, 0 };
		child.GetTransform().Translation = { 0, 2, 0 };
		other.GetTransform().Translation = { 0, 0, 5 };
		const auto world = [](Entity entity) { return entity.GetComponent<WorldTransformComponent>().Matrix; };
		scene.UpdateWorldTransforms();
		CHECK(NearMatrix(world(child), glm::translate(glm::mat4(1.0f), glm::vec3(1, 2, 0))));

		// A parent's change reaches its children; an unchanged entity keeps its matrix.
		parent.GetTransform().Translation = { 3, 0, 0 };
		scene.UpdateWorldTransforms();
		CHECK(NearMatrix(world(child), glm::translate(glm::mat4(1.0f), glm::vec3(3, 2, 0))));
		CHECK(NearMatrix(world(other), glm::translate(glm::mat4(1.0f), glm::vec3(0, 0, 5))));

		// Reparenting without keeping the world transform: the same local values under another parent.
		REQUIRE(scene.SetParent(child, other, false).IsOk());
		scene.UpdateWorldTransforms();
		CHECK(NearMatrix(world(child), glm::translate(glm::mat4(1.0f), glm::vec3(0, 2, 5))));

		// A matrix written directly (the animation preview) stays while nothing it depends on changes (the
		// cache is used), and is recomputed once invalidated.
		WorldTransformComponent& cached = child.GetComponent<WorldTransformComponent>();
		cached.Matrix = glm::scale(glm::mat4(1.0f), glm::vec3(9.0f));
		scene.UpdateWorldTransforms();
		CHECK(NearMatrix(world(child), glm::scale(glm::mat4(1.0f), glm::vec3(9.0f))));
		cached.Invalidate();
		scene.UpdateWorldTransforms();
		CHECK(NearMatrix(world(child), glm::translate(glm::mat4(1.0f), glm::vec3(0, 2, 5))));

		// Rotation and scale changes, and a non-finite value that comes back to the same finite one.
		child.GetTransform().Scale = { 2, 2, 2 };
		scene.UpdateWorldTransforms();
		CHECK(NearMatrix(world(child), glm::translate(glm::mat4(1.0f), glm::vec3(0, 2, 5)) * glm::scale(glm::mat4(1.0f), glm::vec3(2.0f))));
		child.GetTransform().Translation.x = std::numeric_limits<float>::quiet_NaN();
		scene.UpdateWorldTransforms();
		CHECK(std::isnan(world(child)[3][0]));
		child.GetTransform().Translation.x = 0.0f;
		scene.UpdateWorldTransforms();
		CHECK(NearMatrix(world(child), glm::translate(glm::mat4(1.0f), glm::vec3(0, 2, 5)) * glm::scale(glm::mat4(1.0f), glm::vec3(2.0f))));

		// The composed local matrix is the one of translate * rotate * scale.
		const glm::quat rotation = glm::angleAxis(0.7f, glm::normalize(glm::vec3(1, 2, 3)));
		const glm::mat4 expected = glm::translate(glm::mat4(1.0f), glm::vec3(1, -2, 3)) * glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), glm::vec3(2, -1, 0.5f));
		CHECK(NearMatrix(Math::ComposeTransform(glm::vec3(1, -2, 3), rotation, glm::vec3(2, -1, 0.5f)), expected, 1e-6f));
	}

	TEST_CASE("Scene: the change log lists created and destroyed entities in order, as far back as it keeps")
	{
		Scene scene;
		const uint64_t start = scene.GetStructureSequence();
		Entity a = scene.CreateEntity("A");
		Entity b = scene.CreateEntity("B", a);
		const UUID aID = a.GetUUID();
		const UUID bID = b.GetUUID();
		scene.DestroyEntity(a); // and its child
		REQUIRE(scene.GetStructureSequence() == start + 4);
		const Scene::StructureChange* created = scene.GetStructureChange(start);
		REQUIRE(created);
		CHECK(created->Created);
		CHECK(created->ID == aID);
		CHECK(scene.GetStructureChange(start + 1)->ID == bID);
		std::vector<UUID> destroyed;
		for (uint64_t sequence = start + 2; sequence < start + 4; sequence++)
		{
			CHECK_FALSE(scene.GetStructureChange(sequence)->Created);
			destroyed.push_back(scene.GetStructureChange(sequence)->ID);
		}
		std::sort(destroyed.begin(), destroyed.end());
		std::vector<UUID> expected = { aID, bID };
		std::sort(expected.begin(), expected.end());
		CHECK(destroyed == expected);
		CHECK(scene.GetStructureChange(start + 4) == nullptr);

		// Only the last StructureLogCapacity changes are kept.
		for (uint64_t i = 0; i < Scene::StructureLogCapacity; i++)
			scene.CreateEntity("More");
		CHECK(scene.GetStructureChange(start) == nullptr);
		CHECK(scene.GetStructureChange(scene.GetStructureSequence() - 1) != nullptr);

		// Reparenting and LOD groups have their own versions; another scene has another instance.
		const uint64_t parents = scene.GetParentVersion();
		Entity c = scene.CreateEntity("C");
		Entity d = scene.CreateEntity("D");
		CHECK(scene.GetParentVersion() == parents);
		REQUIRE(scene.SetParent(d, c).IsOk());
		CHECK(scene.GetParentVersion() != parents);
		const uint64_t groups = scene.GetLODGroupVersion();
		c.AddComponent<LODGroupComponent>();
		CHECK(scene.GetLODGroupVersion() != groups);
		Scene other;
		CHECK(other.GetInstanceID() != scene.GetInstanceID());
	}

	TEST_CASE("Scene: SetParent keeps the world transform")
	{
		Scene scene;
		Entity a = scene.CreateEntity("A");
		a.GetTransform().Translation = { 5, 0, 0 };
		a.GetTransform().SetRotationEuler({ 0, 45, 0 });
		a.GetTransform().Scale = { 2, 2, 2 };
		Entity b = scene.CreateEntity("B");
		b.GetTransform().Translation = { 1, 2, 3 };
		b.GetTransform().SetRotationEuler({ 10, 20, 30 });

		const glm::mat4 before = scene.GetWorldTransform(b);
		REQUIRE(scene.SetParent(b, a, true).IsOk());
		CHECK(NearMatrix(scene.GetWorldTransform(b), before));
		REQUIRE(scene.SetParent(b, Entity(), true).IsOk());
		CHECK(NearMatrix(scene.GetWorldTransform(b), before));

		REQUIRE(scene.SetParent(b, a, false).IsOk());
		CHECK_FALSE(NearMatrix(scene.GetWorldTransform(b), before));
	}

	TEST_CASE("Scene: active state follows the hierarchy")
	{
		Scene scene;
		Entity parent = scene.CreateEntity("Parent");
		Entity child = scene.CreateEntity("Child", parent);
		CHECK(child.IsActiveInHierarchy());
		parent.GetComponent<EntityInfoComponent>().Active = false;
		CHECK(child.IsActive());
		CHECK_FALSE(child.IsActiveInHierarchy());
	}

	TEST_CASE("Scene: primary camera picks the highest depth among active cameras")
	{
		Scene scene;
		CHECK_FALSE(scene.GetPrimaryCameraEntity());
		Entity a = scene.CreateEntity("A");
		a.AddComponent<CameraComponent>().Depth = 1;
		Entity b = scene.CreateEntity("B");
		b.AddComponent<CameraComponent>().Depth = 5;
		Entity c = scene.CreateEntity("C");
		c.AddComponent<CameraComponent>().Primary = false;
		CHECK(scene.GetPrimaryCameraEntity() == b);
		b.GetComponent<EntityInfoComponent>().Active = false;
		CHECK(scene.GetPrimaryCameraEntity() == a);

		// Equal depths: the first in hierarchy order, whatever order the cameras were made in.
		Scene tie;
		Entity first = tie.CreateEntity("First");
		Entity second = tie.CreateEntity("Second");
		Entity nested = tie.CreateEntity("Nested", second);
		nested.AddComponent<CameraComponent>();
		Entity late = tie.CreateEntity("Late", first);
		late.AddComponent<CameraComponent>();
		CHECK(tie.GetPrimaryCameraEntity() == late);
		REQUIRE(tie.SetParent(late, second).IsOk());
		CHECK(tie.GetPrimaryCameraEntity() == nested);
		CHECK(tie.GetHierarchyPosition(first) == std::vector<size_t>{ 0 });
		CHECK(tie.GetHierarchyPosition(late) == std::vector<size_t>{ 1, 1 });
		CHECK(tie.GetHierarchyPosition(nested) < tie.GetHierarchyPosition(late));
		// An inactive parent hides its camera.
		second.SetActive(false);
		CHECK_FALSE(tie.GetPrimaryCameraEntity());
	}

	TEST_CASE("Scene: finding the primary camera does not walk every entity")
	{
		// HUD scripts ask for it every frame (Camera.WorldToScreenPoint, Camera.main): a scene of many
		// entities must not make each question cost a walk over all of them. Generous bound: a thousand
		// questions take about a millisecond; walking 10000 entities each time took seconds.
		Scene scene;
		Entity camera = scene.CreateEntity("Camera");
		camera.AddComponent<CameraComponent>();
		for (int i = 0; i < 10000; i++)
			scene.CreateEntity("Prop");
		const auto start = std::chrono::steady_clock::now();
		for (int i = 0; i < 1000; i++)
			REQUIRE(scene.GetPrimaryCameraEntity() == camera);
		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		CHECK(seconds < 0.5);
	}

	TEST_CASE("Scene: destroying an entity destroys its subtree and unlinks it")
	{
		Scene scene;
		Entity root = scene.CreateEntity("Root");
		Entity child = scene.CreateEntity("Child", root);
		scene.CreateEntity("Grandchild", child);
		Entity keep = scene.CreateEntity("Keep", root);

		scene.DestroyEntity(child);
		CHECK(scene.GetEntityCount() == 2);
		CHECK_FALSE(child.IsValid());
		REQUIRE(root.GetChildren().size() == 1);
		CHECK(root.GetChildren()[0] == keep);
		CHECK_FALSE(scene.FindEntityByName("Grandchild"));
	}

	TEST_CASE("Scene: duplicate copies the subtree and remaps internal references")
	{
		Scene scene;
		Entity root = scene.CreateEntity("Turret");
		root.AddComponent<LightComponent>().Intensity = 7.0f;
		Entity barrel = scene.CreateEntity("Barrel", root);
		ScriptEntry script;
		script.Script = UUID(555);
		script.Properties.Set("target", Value::Entity(barrel.GetUUID()));
		script.Properties.Set("outside", Value::Entity(UUID(999)));
		root.AddComponent<ScriptComponent>().Scripts.push_back(script);
		Entity sibling = scene.CreateEntity("After");

		Entity copy = scene.DuplicateEntity(root);
		REQUIRE(copy);
		CHECK(copy != root);
		CHECK(copy.GetName() == "Turret");
		CHECK(copy.GetUUID() != root.GetUUID());
		CHECK(copy.GetComponent<LightComponent>().Intensity == 7.0f);
		REQUIRE(copy.GetChildren().size() == 1);
		Entity copiedBarrel = copy.GetChildren()[0];
		CHECK(copiedBarrel.GetUUID() != barrel.GetUUID());

		const Value& properties = copy.GetComponent<ScriptComponent>().Scripts[0].Properties;
		CHECK(properties.Find("target")->GetEntity() == copiedBarrel.GetUUID());
		CHECK(properties.Find("outside")->GetEntity() == UUID(999));

		// Placed right after the original.
		CHECK(scene.GetRootEntities()[1] == copy.GetUUID());
		CHECK(scene.GetRootEntities()[2] == sibling.GetUUID());
	}

	TEST_CASE("Scene: Copy produces an identical scene")
	{
		Scene scene("Original");
		Entity root = scene.CreateEntity("Root");
		root.AddComponent<CameraComponent>().FieldOfView = 75.0f;
		Entity child = scene.CreateEntity("Child", root);
		child.AddComponent<RigidbodyComponent>().Mass = 3.0f;
		child.GetTransform().Translation = { 1, 2, 3 };

		Ref<Scene> copy = Scene::Copy(scene);
		CHECK(copy->GetName() == "Original");
		CHECK(SceneSerializer::Serialize(*copy) == SceneSerializer::Serialize(scene));

		// The copy is independent.
		copy->GetEntityByUUID(child.GetUUID()).GetComponent<RigidbodyComponent>().Mass = 10.0f;
		CHECK(child.GetComponent<RigidbodyComponent>().Mass == 3.0f);
	}

	TEST_CASE("Scene: prefab instantiation creates fresh, linked entities")
	{
		Scene source;
		Entity root = source.CreateEntity("Crate");
		root.AddComponent<BoxColliderComponent>();
		Entity lid = source.CreateEntity("Lid", root);
		ScriptEntry script;
		script.Properties.Set("lid", Value::Entity(lid.GetUUID()));
		root.AddComponent<ScriptComponent>().Scripts.push_back(script);

		Ref<Prefab> prefab = Prefab::CreateFromEntity(root, UUID(777));
		REQUIRE(prefab);
		CHECK(prefab->GetRootEntity().GetName() == "Crate");

		Scene scene;
		Entity parent = scene.CreateEntity("Parent");
		Entity first = scene.Instantiate(*prefab, glm::vec3(5, 0, 0), std::nullopt, parent);
		Entity second = scene.Instantiate(*prefab);
		REQUIRE(first);
		REQUIRE(second);
		CHECK(first.GetUUID() != second.GetUUID());
		CHECK(first.GetParent() == parent);
		CHECK(first.GetTransform().Translation == glm::vec3(5, 0, 0));
		CHECK(first.HasComponent<BoxColliderComponent>());

		const PrefabInstanceComponent& instance = first.GetComponent<PrefabInstanceComponent>();
		CHECK(instance.Prefab == UUID(777));
		CHECK(instance.SourceEntity == prefab->GetRootEntity().GetUUID());
		REQUIRE(first.GetChildren().size() == 1);
		Entity firstLid = first.GetChildren()[0];
		CHECK(firstLid.HasComponent<PrefabInstanceComponent>());
		CHECK(first.GetComponent<ScriptComponent>().Scripts[0].Properties.Find("lid")->GetEntity() == firstLid.GetUUID());
		CHECK(scene.GetEntityCount() == 5);
	}

	TEST_CASE("Scene: reflection add/remove respects required components")
	{
		Scene scene;
		Entity entity = scene.CreateEntity("E");
		const ComponentInfo* light = ComponentRegistry::Find("Light");
		const ComponentInfo* transform = ComponentRegistry::Find("Transform");
		REQUIRE(scene.AddComponent(entity, *light) != nullptr);
		CHECK(entity.HasComponent<LightComponent>());
		CHECK(scene.RemoveComponent(entity, *light).IsOk());
		CHECK_FALSE(entity.HasComponent<LightComponent>());
		CHECK(scene.RemoveComponent(entity, *light).IsError());
		CHECK(scene.RemoveComponent(entity, *transform).IsError());
	}

	TEST_CASE("Scene: systems run in order and stop in reverse")
	{
		std::vector<std::string> log;
		ScopedRecordingSystems systems(log);
		Scene scene;
		scene.SetFixedTimestep(0.02f);
		scene.OnRuntimeStart();
		CHECK(scene.IsRunning());
		CHECK(scene.GetSystem("TestA") != nullptr);
		CHECK(scene.GetSystem<RecordingSystem>() != nullptr);
		scene.OnUpdateRuntime(0.02f);
		scene.OnRuntimeStop();

		const std::vector<std::string> expected = {
			"A:start",
			"B:start",
			"A:begin",
			"B:begin",
			"A:beforeFixed",
			"B:beforeFixed",
			"A:fixed(0.0200)",
			"B:fixed(0.0200)",
			"A:afterFixed",
			"B:afterFixed",
			"A:update",
			"B:update",
			"A:late",
			"B:late",
			"A:post",
			"B:post",
			"B:stop",
			"A:stop",
		};
		CHECK(log == expected);
		CHECK_FALSE(scene.IsRunning());
		CHECK(scene.GetSystem("TestA") == nullptr);
	}

	TEST_CASE("Scene: the fixed-step accumulator is deterministic and bounded")
	{
		std::vector<std::string> log;
		ScopedRecordingSystems systems(log);
		Scene scene;
		scene.SetFixedTimestep(0.01f);
		scene.SetMaxFixedStepsPerFrame(4);
		scene.OnRuntimeStart();

		const std::string fixed = "A:fixed(0.0100)";
		scene.OnUpdateRuntime(0.025f); // 2 steps, 0.005 carried over
		CHECK(Count(log, fixed) == 2);
		scene.OnUpdateRuntime(0.005f); // carry completes a third step
		CHECK(Count(log, fixed) == 3);
		scene.OnUpdateRuntime(1.0f); // capped at 4 steps, backlog dropped
		CHECK(Count(log, fixed) == 7);
		CHECK(scene.GetFixedStepAlpha() < 1.0f);
		scene.OnUpdateRuntime(0.0f);
		CHECK(Count(log, fixed) == 7);

		scene.SetTimeScale(0.0f);
		scene.OnUpdateRuntime(1.0f);
		CHECK(Count(log, fixed) == 7);
		scene.OnRuntimeStop();
		CHECK(scene.GetFrameCount() == 5);
	}

	TEST_CASE("Scene: pause and step advance exactly one fixed step per frame")
	{
		std::vector<std::string> log;
		ScopedRecordingSystems systems(log);
		Scene scene;
		scene.SetFixedTimestep(0.02f);
		scene.OnRuntimeStart();
		scene.SetPaused(true);
		scene.OnUpdateRuntime(0.5f);
		CHECK(Count(log, "A:fixed(0.0200)") == 0);
		scene.Step(2);
		scene.OnUpdateRuntime(0.5f);
		scene.OnUpdateRuntime(0.5f);
		scene.OnUpdateRuntime(0.5f);
		CHECK(Count(log, "A:fixed(0.0200)") == 2);
		CHECK(scene.GetTime() == doctest::Approx(0.04));
		scene.OnRuntimeStop();
	}

	TEST_CASE("Scene: destruction while running is deferred to the end of the frame")
	{
		std::vector<std::string> log;
		ScopedRecordingSystems systems(log);
		Scene scene;
		Entity entity = scene.CreateEntity("Doomed");
		scene.CreateEntity("Child", entity);
		scene.OnRuntimeStart();

		scene.DestroyEntity(entity);
		CHECK(entity.IsValid());
		CHECK(scene.IsPendingDestroy(entity));
		scene.DestroyEntity(entity); // queued once
		scene.OnUpdateRuntime(1.0f / 60.0f);
		CHECK_FALSE(entity.IsValid());
		CHECK(Count(log, "A:destroyed Child") == 1);
		CHECK(Count(log, "A:destroyed Doomed") == 1);
		const auto child = std::find(log.begin(), log.end(), "A:destroyed Child");
		const auto parent = std::find(log.begin(), log.end(), "A:destroyed Doomed");
		CHECK(child < parent);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Scene: running systems hear about component changes")
	{
		std::vector<std::string> log;
		ScopedRecordingSystems systems(log);
		Scene scene;
		Entity entity = scene.CreateEntity("E");
		entity.AddComponent<LightComponent>(); // not running: no notification
		scene.OnRuntimeStart();
		entity.AddComponent<RigidbodyComponent>();
		entity.RemoveComponent<LightComponent>();
		Entity copy = scene.DuplicateEntity(entity);
		CHECK(Count(log, "A:added Rigidbody E") == 2); // the original and the duplicate
		CHECK(Count(log, "A:removed Light E") == 1);
		CHECK(Count(log, "A:added Light E") == 0);
		CHECK(copy.HasComponent<RigidbodyComponent>());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Scene: JSON field patches notify the running systems (regression)")
	{
		// C# plugins patch components through SceneSerializer::ApplyComponentJson, which used to change the
		// fields without telling the systems.
		std::vector<std::string> log;
		ScopedRecordingSystems systems(log);
		Scene scene;
		Entity entity = scene.CreateEntity("Lamp");
		entity.AddComponent<LightComponent>();
		const ComponentInfo& light = *ComponentRegistry::Find("Light");
		REQUIRE(SceneSerializer::ApplyComponentJson(entity, light, nlohmann::json{ { "Intensity", 2.0 } }).IsOk());
		CHECK(log.empty()); // not running: no systems

		scene.OnRuntimeStart();
		REQUIRE(SceneSerializer::ApplyComponentJson(entity, light, nlohmann::json{ { "Intensity", 3.0 } }).IsOk());
		CHECK(entity.GetComponent<LightComponent>().Intensity == 3.0f);
		CHECK(Count(log, "A:changed Light Lamp") == 1);
		CHECK(Count(log, "B:changed Light Lamp") == 1);
		// A failed or empty patch changes nothing and notifies nobody.
		CHECK(SceneSerializer::ApplyComponentJson(entity, light, nlohmann::json{ { "Intensity", "bright" } }).IsError());
		REQUIRE(SceneSerializer::ApplyComponentJson(entity, light, nlohmann::json::object()).IsOk());
		CHECK(Count(log, "A:changed Light Lamp") == 1);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Scene: systems hear about activation changes at once, parents first")
	{
		std::vector<std::string> log;
		ScopedRecordingSystems systems(log);
		Scene scene;
		Entity root = scene.CreateEntity("Root");
		Entity child = scene.CreateEntity("Child", root);
		Entity sleeper = scene.CreateEntity("Sleeper", root);
		sleeper.GetComponent<EntityInfoComponent>().Active = false;
		scene.CreateEntity("Grandchild", child);
		scene.OnRuntimeStart();
		log.clear();

		root.SetActive(false);
		const std::vector<std::string> deactivated = { "A:changed EntityInfo Root", "B:changed EntityInfo Root", "A:active Root false", "B:active Root false",
			"A:active Child false", "B:active Child false", "A:active Grandchild false", "B:active Grandchild false" };
		CHECK(log == deactivated); // Sleeper was inactive already
		log.clear();
		root.SetActive(false); // no change, no notification
		CHECK(log.empty());

		// Through the reflected field, as the editor and remote control write it.
		const ComponentInfo& info = *ComponentRegistry::Find("EntityInfo");
		REQUIRE(scene.SetComponentField(root, info, *info.FindField("Active"), Value::Bool(true)).IsOk());
		CHECK(Count(log, "A:active Child true") == 1);
		CHECK(Count(log, "A:active Grandchild true") == 1);
		CHECK(Count(log, "A:active Sleeper true") == 0);
		log.clear();

		// A direct write is reported by the next transform update (every frame starts with one).
		child.GetComponent<EntityInfoComponent>().Active = false;
		CHECK(log.empty());
		scene.OnUpdateRuntime(1.0f / 60.0f);
		CHECK(Count(log, "A:active Child false") == 1);
		CHECK(Count(log, "A:active Grandchild false") == 1);
		const auto begin = std::find(log.begin(), log.end(), "A:begin");
		CHECK(std::find(log.begin(), log.end(), "A:active Child false") < begin);
		log.clear();
		scene.OnUpdateRuntime(1.0f / 60.0f);
		CHECK(Count(log, "A:active Child false") == 0); // reported once
		scene.OnRuntimeStop();
	}

	TEST_CASE("Scene: reparenting reports the move and the activation it causes")
	{
		std::vector<std::string> log;
		ScopedRecordingSystems systems(log);
		Scene scene;
		Entity off = scene.CreateEntity("Off");
		off.GetComponent<EntityInfoComponent>().Active = false;
		Entity on = scene.CreateEntity("On");
		Entity mover = scene.CreateEntity("Mover");
		scene.CreateEntity("Rider", mover);
		scene.OnRuntimeStart();
		log.clear();

		REQUIRE(scene.SetParent(mover, off).IsOk());
		const std::vector<std::string> moved = { "A:parent Mover", "B:parent Mover", "A:active Mover false", "B:active Mover false", "A:active Rider false", "B:active Rider false" };
		CHECK(log == moved);
		log.clear();
		REQUIRE(scene.SetParent(mover, on).IsOk());
		CHECK(Count(log, "A:parent Mover") == 1);
		CHECK(Count(log, "A:active Rider true") == 1);
		log.clear();
		// The same parent again only reorders: nothing to report.
		REQUIRE(scene.SetParent(mover, on).IsOk());
		CHECK(log.empty());

		// New entities and copies start with their state: no activation change is reported for them.
		Entity late = scene.CreateEntity("Late", off);
		CHECK_FALSE(late.IsActiveInHierarchy());
		Entity copy = scene.DuplicateEntity(mover);
		REQUIRE(scene.SetParent(copy, off, false).IsOk());
		log.clear();
		scene.OnUpdateRuntime(1.0f / 60.0f);
		CHECK(std::none_of(log.begin(), log.end(), IsActivationEntry));
		scene.OnRuntimeStop();
	}

	TEST_CASE("Scene: IsInFixedUpdate is true only while the fixed steps run")
	{
		struct Probe final : ISceneSystem
		{
			Scene* Owner = nullptr;
			std::vector<std::string>* Log = nullptr;

			void Record(const char* callback) { Log->push_back(fmt::format("{}:{}", callback, Owner->IsInFixedUpdate())); }
			void OnBeginFrame(Timestep) override { Record("begin"); }
			void OnFixedUpdate(Timestep) override { Record("fixed"); }
			void OnUpdate(Timestep) override { Record("update"); }
			void OnLateUpdate(Timestep) override { Record("late"); }
			void OnPostUpdate(Timestep) override { Record("post"); }
		};

		std::vector<std::string> log;
		SceneSystemDescriptor descriptor;
		descriptor.Name = "FixedProbe";
		descriptor.Create = [&log](Scene& owner) {
			Scope<Probe> probe = CreateScope<Probe>();
			probe->Owner = &owner;
			probe->Log = &log;
			return probe;
		};
		SceneSystemRegistry::Register(std::move(descriptor));
		Scene scene;
		scene.SetFixedTimestep(0.01f);
		CHECK_FALSE(scene.IsInFixedUpdate());
		scene.OnRuntimeStart();
		scene.OnUpdateRuntime(0.02f); // two fixed steps
		CHECK_FALSE(scene.IsInFixedUpdate());
		scene.OnRuntimeStop();
		SceneSystemRegistry::Unregister("FixedProbe");

		const std::vector<std::string> expected = { "begin:false", "fixed:true", "fixed:true", "update:false", "late:false", "post:false" };
		CHECK(log == expected);
	}

	TEST_CASE("Scene: simulation mode only creates systems that run in simulation")
	{
		std::vector<std::string> log;
		ScopedRecordingSystems systems(log, true);
		Scene scene;
		scene.OnSimulationStart();
		CHECK(scene.IsSimulating());
		CHECK(scene.GetSystem("TestA") == nullptr);
		CHECK(scene.GetSystem("TestB") != nullptr);
		scene.OnUpdateSimulation(1.0f / 60.0f);
		scene.OnSimulationStop();
		CHECK(Count(log, "B:update") == 1);
		CHECK(Count(log, "A:update") == 0);
	}

	TEST_CASE("Scene: invalid timestep and time scale values are ignored")
	{
		Scene scene;
		scene.SetFixedTimestep(0.0f);
		scene.SetFixedTimestep(std::numeric_limits<float>::quiet_NaN());
		CHECK(scene.GetFixedTimestep() == doctest::Approx(1.0f / 60.0f));
		scene.SetTimeScale(-1.0f);
		CHECK(scene.GetTimeScale() == 1.0f);
	}
}
