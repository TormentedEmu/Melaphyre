#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/LODGroupSetup.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/ModelInstantiator.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Renderer/LODSelection.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/RenderScene.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scene/SceneSerializer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// Level of detail (Docs/Design/Instancing.md §5): the selection math, extraction with LOD groups, the quality
// settings, groups from "<name>_LOD<n>" nodes of glTF and FBX models, and bounds from meshes.

namespace {

	// A camera at `position` looking down -Z.
	RenderCamera CameraAt(const glm::vec3& position, float fieldOfViewDegrees = 60.0f)
	{
		return RenderCamera::Perspective(glm::lookAtRH(position, position + glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, 1.0f, 0.0f)), glm::radians(fieldOfViewDegrees), 1.5f, 0.1f, 1000.0f);
	}

	LODGroupComponent ThreeLevels()
	{
		LODGroupComponent group;
		group.Levels = { { 0.5f, {} }, { 0.25f, {} }, { 0.1f, {} } };
		group.Size = 2.0f;
		return group;
	}

	// The group at `distance` in front of a 60 degree camera has the screen-relative height 2 / (2 d tan 30°).
	float DistanceFor(float relativeHeight)
	{
		return 2.0f / (2.0f * relativeHeight * std::tan(glm::radians(30.0f)));
	}

	// One unit cube mesh and one material for every renderer, without a GPU.
	class CubeResources final : public IRenderResourceProvider
	{
	public:
		CubeResources()
		{
			m_Mesh.Bounds = AABB(glm::vec3(-0.5f), glm::vec3(0.5f));
			m_Mesh.Generation = 1;
			GpuSubmesh& submesh = m_Mesh.Submeshes.emplace_back();
			submesh.IndexCount = 36;
			submesh.Bounds = m_Mesh.Bounds;
			m_Material.Generation = 2;
		}

		const GpuMesh* GetMesh(AssetHandle) override { return &m_Mesh; }
		const GpuMaterial* GetMaterial(AssetHandle) override { return &m_Material; }
	private:
		GpuMesh m_Mesh;
		GpuMaterial m_Material;
	};

	Entity AddCube(Scene& scene, const std::string& name, Entity parent, const glm::vec3& position = glm::vec3(0.0f))
	{
		Entity entity = scene.CreateEntity(name, parent);
		entity.GetTransform().Translation = position;
		entity.AddComponent<MeshRendererComponent>().Mesh = BuiltinAssets::Cube;
		return entity;
	}

	// The entities of the extracted draw items.
	std::vector<std::string> DrawnNames(Scene& scene, const RenderScene& renderScene)
	{
		std::vector<std::string> names;
		for (const DrawItem& item : renderScene.GetDrawItems())
			names.push_back(Entity(item.Entity, &scene).GetName());
		return names;
	}

	std::vector<UUID> RenderersOf(const LODLevel& level)
	{
		return level.Renderers;
	}

	// Records which entities' skinned instances extraction asked for or kept.
	class RecordingSkinning final : public ISkinnedMeshProvider
	{
	public:
		const GpuMesh* GetInstance(UUID entity, const GpuMesh&) override
		{
			Requested.push_back(entity);
			return nullptr;
		}
		void KeepInstance(UUID entity) override { Kept.push_back(entity); }

		std::vector<UUID> Requested;
		std::vector<UUID> Kept;
	};

}

TEST_SUITE("Renderer")
{
	TEST_CASE("LOD: the screen-relative height at known distances, fields of view and scales")
	{
		LODGroupComponent group = ThreeLevels();
		const glm::mat4 origin(1.0f);
		// 2 / (2 * 10 * tan 30°) = 0.1732.
		CHECK(LODSelection::ScreenRelativeHeight(group, origin, CameraAt(glm::vec3(0.0f, 0.0f, 10.0f))) == doctest::Approx(0.173205f).epsilon(1e-4));
		// 90 degrees at 5 m: 2 / (2 * 5 * 1) = 0.2; the aspect ratio does not matter.
		CHECK(LODSelection::ScreenRelativeHeight(group, origin, CameraAt(glm::vec3(0.0f, 0.0f, 5.0f), 90.0f)) == doctest::Approx(0.2f).epsilon(1e-4));
		// The largest axis scale scales the size; the reference point moves with the entity.
		const glm::mat4 scaled = glm::scale(glm::mat4(1.0f), glm::vec3(1.0f, 3.0f, 0.5f));
		CHECK(LODSelection::ScreenRelativeHeight(group, scaled, CameraAt(glm::vec3(0.0f, 0.0f, 10.0f))) == doctest::Approx(0.519615f).epsilon(1e-4));
		group.LocalReferencePoint = glm::vec3(0.0f, 0.0f, 5.0f);
		CHECK(LODSelection::ScreenRelativeHeight(group, origin, CameraAt(glm::vec3(0.0f, 0.0f, 10.0f))) == doctest::Approx(0.34641f).epsilon(1e-4));
		// Orthographic views: the size over the view height, at any distance.
		const glm::mat4 view = glm::lookAtRH(glm::vec3(0.0f, 0.0f, 50.0f), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		CHECK(LODSelection::ScreenRelativeHeight(group, origin, RenderCamera::MakeOrthographic(view, 5.0f, 1.0f, 0.1f, 100.0f)) == doctest::Approx(0.2f));
		// At the reference point the group fills any view.
		CHECK(std::isinf(LODSelection::ScreenRelativeHeight(group, origin, CameraAt(glm::vec3(0.0f, 0.0f, 5.0f)))));
		// A size that is not a positive finite number has no height.
		group.Size = std::numeric_limits<float>::quiet_NaN();
		CHECK(LODSelection::ScreenRelativeHeight(group, origin, CameraAt(glm::vec3(0.0f, 0.0f, 10.0f))) == 0.0f);
	}

	TEST_CASE("LOD: levels by height, the culled level, the bias, the most detailed level and ForceLOD")
	{
		LODGroupComponent group = ThreeLevels();
		const glm::mat4 origin(1.0f);
		const auto select = [&](float relativeHeight, const RenderSettings& settings = RenderSettings()) {
			return LODSelection::SelectLevel(group, origin, CameraAt(glm::vec3(0.0f, 0.0f, DistanceFor(relativeHeight))), settings);
		};
		CHECK(select(0.6f) == 0);
		CHECK(select(0.3f) == 1);
		CHECK(select(0.15f) == 2);
		CHECK(select(0.05f) == LODSelection::Culled);

		RenderSettings biased;
		biased.LODBias = 2.0f;
		CHECK(select(0.15f, biased) == 1);
		CHECK(select(0.06f, biased) == 2);
		biased.LODBias = 0.5f;
		CHECK(select(0.6f, biased) == 1);

		RenderSettings coarse;
		coarse.MaximumLODLevel = 1;
		CHECK(select(0.6f, coarse) == 1);
		CHECK(select(0.15f, coarse) == 2);
		CHECK(select(0.05f, coarse) == LODSelection::Culled);
		coarse.MaximumLODLevel = 5; // more than the group has: its last level
		CHECK(select(0.6f, coarse) == 2);

		group.ForceLOD = 2;
		CHECK(select(0.6f) == 2);
		CHECK(select(0.01f) == 2);
		group.ForceLOD = 3; // past the last level: nothing
		CHECK(select(0.6f) == LODSelection::Culled);
		group.ForceLOD = -1;

		// A threshold that is not a number is never reached; no levels: nothing.
		group.Levels[0].ScreenRelativeHeight = std::numeric_limits<float>::quiet_NaN();
		CHECK(select(0.6f) == 1);
		group.Levels.clear();
		CHECK(select(0.6f) == LODSelection::Culled);
	}

	TEST_CASE("LOD: Renderer::SetRenderSettings keeps the quality settings in range")
	{
		const RenderSettings saved = Renderer::GetRenderSettings();
		RenderSettings settings;
		settings.LODBias = 1000.0f;
		settings.MaximumLODLevel = 20;
		Renderer::SetRenderSettings(settings);
		CHECK(Renderer::GetRenderSettings().LODBias == RenderSettings::MaxLODBias);
		CHECK(Renderer::GetRenderSettings().MaximumLODLevel == RenderSettings::MaxLODLevels - 1);
		settings.LODBias = 0.0f;
		Renderer::SetRenderSettings(settings);
		CHECK(Renderer::GetRenderSettings().LODBias == RenderSettings::MinLODBias);
		settings.LODBias = std::numeric_limits<float>::quiet_NaN();
		Renderer::SetRenderSettings(settings);
		CHECK(Renderer::GetRenderSettings().LODBias == RenderSettings::MinLODBias);
		Renderer::SetRenderSettings(saved);
	}

	TEST_CASE("LOD: extraction draws the level its camera sees, and nothing of a culled group")
	{
		Scene scene("LOD Extraction");
		Entity tree = scene.CreateEntity("Tree");
		Entity near = AddCube(scene, "Near", tree);
		Entity far = AddCube(scene, "Far", tree);
		AddCube(scene, "Unlisted", tree, glm::vec3(3.0f, 0.0f, 0.0f));
		LODGroupComponent& group = tree.AddComponent<LODGroupComponent>();
		group.Levels = { { 0.5f, { near.GetUUID() } }, { 0.1f, { far.GetUUID() } } };
		group.Size = 2.0f;
		scene.UpdateWorldTransforms();

		CubeResources resources;
		RenderScene renderScene;
		RenderSceneSettings settings;
		const auto extract = [&](float relativeHeight) {
			renderScene.Extract(scene, CameraAt(glm::vec3(0.0f, 0.0f, DistanceFor(relativeHeight))), resources, settings);
			return DrawnNames(scene, renderScene);
		};
		CHECK(extract(0.7f) == std::vector<std::string>{ "Near", "Unlisted" });
		CHECK(renderScene.GetStats().LODGroups == 1);
		CHECK(renderScene.GetStats().LODHidden == 1);
		CHECK(renderScene.GetDrawItems()[0].LODLevel == 1); // level 0 + 1
		CHECK(renderScene.GetDrawItems()[1].LODLevel == 0); // not in a group
		// Shadows use the same level: the hidden renderer casts none.
		CHECK(renderScene.GetShadowCasters().size() == 2);

		CHECK(extract(0.2f) == std::vector<std::string>{ "Far", "Unlisted" });
		CHECK(renderScene.GetDrawItems()[0].LODLevel == 2);
		CHECK(extract(0.05f) == std::vector<std::string>{ "Unlisted" });
		CHECK(renderScene.GetStats().LODHidden == 2);

		// The bias and the most detailed level come from the settings.
		settings.LODBias = 4.0f;
		CHECK(extract(0.05f) == std::vector<std::string>{ "Far", "Unlisted" });
		settings.LODBias = 1.0f;
		settings.MaximumLODLevel = 1;
		CHECK(extract(0.7f) == std::vector<std::string>{ "Far", "Unlisted" });
		settings.MaximumLODLevel = 0;

		// A renderer listed in two levels of a group shows in both. In-place edits of Levels tell the renderer.
		group.Levels[1].Renderers.push_back(near.GetUUID());
		group.MarkLevelsChanged();
		CHECK(extract(0.2f) == std::vector<std::string>{ "Near", "Far", "Unlisted" });
		CHECK(extract(0.7f) == std::vector<std::string>{ "Near", "Unlisted" });
		group.Levels[1].Renderers.pop_back();
		group.MarkLevelsChanged();
		CHECK(extract(0.2f) == std::vector<std::string>{ "Far", "Unlisted" });

		// An inactive group controls nothing (its renderers here are inactive with it); another group's
		// renderers elsewhere draw normally.
		Entity other = scene.CreateEntity("Other Group");
		LODGroupComponent& outside = other.AddComponent<LODGroupComponent>();
		outside.Levels = { { 0.9f, { far.GetUUID() } } };
		other.GetComponent<EntityInfoComponent>().Active = false;
		scene.UpdateWorldTransforms();
		CHECK(extract(0.7f) == std::vector<std::string>{ "Near", "Unlisted" });
		other.GetComponent<EntityInfoComponent>().Active = true;
		scene.UpdateWorldTransforms();
		// Two groups that are not nested list Far: it draws only while both show it, whatever their order. The
		// other group (half the size: culled here) hides it although the tree shows it.
		CHECK(extract(0.2f) == std::vector<std::string>{ "Unlisted" });
		CHECK(renderScene.GetStats().LODGroups == 2);
		CHECK(renderScene.GetStats().LODHidden == 2); // Near, Far
		outside.ForceLOD = 0;
		CHECK(extract(0.2f) == std::vector<std::string>{ "Far", "Unlisted" });
		outside.ForceLOD = -1;

		// Marks of a destroyed renderer's entity index do not leak to a new entity.
		scene.DestroyEntity(other);
		scene.DestroyEntity(far);
		AddCube(scene, "Late", Entity());
		scene.UpdateWorldTransforms();
		CHECK(extract(0.05f) == std::vector<std::string>{ "Unlisted", "Late" });
	}

	TEST_CASE("LOD: one renderer extracts two scenes whose entities share IDs but not handles")
	{
		// Play mode's copy of a scene has the same IDs; here the second scene creates them in another order,
		// so the handles the first extraction resolved belong to other entities there.
		const UUID treeID(1001), nearID(1002), farID(1003);
		Scene first("LOD First");
		Entity tree = first.CreateEntityWithUUID(treeID, "Tree");
		Entity near = first.CreateEntityWithUUID(nearID, "Near", tree);
		Entity far = first.CreateEntityWithUUID(farID, "Far", tree);
		Scene second("LOD Second");
		Entity secondTree = second.CreateEntityWithUUID(treeID, "Tree");
		Entity secondFar = second.CreateEntityWithUUID(farID, "Far", secondTree);
		Entity secondNear = second.CreateEntityWithUUID(nearID, "Near", secondTree);
		for (Entity entity : { near, far, secondNear, secondFar })
			entity.AddComponent<MeshRendererComponent>().Mesh = BuiltinAssets::Cube;
		for (Entity group : { tree, secondTree })
		{
			LODGroupComponent& component = group.AddComponent<LODGroupComponent>();
			component.Levels = { { 0.5f, { nearID } }, { 0.1f, { farID } } };
			component.Size = 2.0f;
		}
		first.UpdateWorldTransforms();
		second.UpdateWorldTransforms();

		CubeResources resources;
		RenderScene renderScene;
		const RenderCamera camera = CameraAt(glm::vec3(0.0f, 0.0f, DistanceFor(0.7f)));
		renderScene.Extract(first, camera, resources, RenderSceneSettings());
		CHECK(DrawnNames(first, renderScene) == std::vector<std::string>{ "Near" });
		renderScene.Extract(second, camera, resources, RenderSceneSettings());
		CHECK(DrawnNames(second, renderScene) == std::vector<std::string>{ "Near" });
		renderScene.Extract(first, camera, resources, RenderSceneSettings());
		CHECK(DrawnNames(first, renderScene) == std::vector<std::string>{ "Near" });

		// A renderer destroyed and made again with its ID (undo) is found again.
		first.DestroyEntity(near);
		Entity again = first.CreateEntityWithUUID(nearID, "Near Again", tree);
		again.AddComponent<MeshRendererComponent>().Mesh = BuiltinAssets::Cube;
		first.UpdateWorldTransforms();
		renderScene.Extract(first, camera, resources, RenderSceneSettings());
		CHECK(DrawnNames(first, renderScene) == std::vector<std::string>{ "Near Again" });
	}

	TEST_CASE("LOD: an enclosing group's hidden level culls the groups it lists, whichever group is set up first")
	{
		// House { House_LOD0 { Walls, Window { Window_LOD0, Window_LOD1 } }, House_LOD1 }: the house is 4 units,
		// the window 1, both with thresholds 0.5 and 0.01.
		for (const bool windowFirst : { false, true })
		{
			INFO("window first: " << windowFirst);
			Scene scene("LOD Nested");
			Entity house = scene.CreateEntity("House");
			Entity houseNear = scene.CreateEntity("House_LOD0", house);
			Entity walls = AddCube(scene, "Walls", houseNear);
			Entity window = scene.CreateEntity("Window", houseNear);
			Entity windowNear = AddCube(scene, "Window_LOD0", window);
			Entity windowFar = AddCube(scene, "Window_LOD1", window);
			Entity houseFar = AddCube(scene, "House_LOD1", house);
			scene.UpdateWorldTransforms();
			if (windowFirst)
				REQUIRE(LODGroupSetup::AddFromChildNames(scene, window));
			REQUIRE(LODGroupSetup::AddFromChildNames(scene, house));
			if (!windowFirst)
				REQUIRE(LODGroupSetup::AddFromChildNames(scene, window));

			// The house lists the window as a nested group, not the window's levels.
			LODGroupComponent& houseGroup = house.GetComponent<LODGroupComponent>();
			CHECK(RenderersOf(houseGroup.Levels[0]) == std::vector<UUID>{ walls.GetUUID(), window.GetUUID() });
			CHECK(RenderersOf(houseGroup.Levels[1]) == std::vector<UUID>{ houseFar.GetUUID() });
			LODGroupComponent& windowGroup = window.GetComponent<LODGroupComponent>();
			CHECK(RenderersOf(windowGroup.Levels[0]) == std::vector<UUID>{ windowNear.GetUUID() });
			CHECK(RenderersOf(windowGroup.Levels[1]) == std::vector<UUID>{ windowFar.GetUUID() });
			houseGroup.Size = 4.0f;
			houseGroup.LocalReferencePoint = glm::vec3(0.0f);
			windowGroup.Size = 1.0f;
			windowGroup.LocalReferencePoint = glm::vec3(0.0f);

			CubeResources resources;
			RenderScene renderScene;
			const auto extract = [&](float distance) {
				renderScene.Extract(scene, CameraAt(glm::vec3(0.0f, 0.0f, distance)), resources, RenderSceneSettings());
				return DrawnNames(scene, renderScene);
			};
			const auto level = [&](Entity group, float distance) { return LODSelection::EffectiveLevel(scene, group, CameraAt(glm::vec3(0.0f, 0.0f, distance)), RenderSettings()); };
			// Close: the house's walls and the window's detailed level, never both window levels.
			CHECK(extract(1.5f) == std::vector<std::string>{ "Walls", "Window_LOD0" });
			CHECK(level(window, 1.5f) == 0);
			// Middle: the house still detailed, the window coarse.
			CHECK(extract(4.0f) == std::vector<std::string>{ "Walls", "Window_LOD1" });
			CHECK(level(window, 4.0f) == 1);
			// Far: the house's coarse level hides the window group, whose own choice (level 1) does not draw.
			CHECK(extract(10.0f) == std::vector<std::string>{ "House_LOD1" });
			CHECK(renderScene.GetStats().LODHidden == 3); // Walls, Window_LOD0, Window_LOD1
			CHECK(level(house, 10.0f) == 1);
			CHECK(level(window, 10.0f) == LODSelection::Culled);
			// A culled enclosing group culls the window too.
			houseGroup.ForceLOD = 5;
			CHECK(extract(1.5f).empty());
			CHECK(level(window, 1.5f) == LODSelection::Culled);
		}
	}

	TEST_CASE("LOD: selecting groups during the walk and in a separate pass gives the same levels")
	{
		// Groups that list only their own descendants are selected as the walk reaches them; one group listing
		// an entity elsewhere makes the renderer select every group in a pass first. Both give the same draws.
		Scene scene("LOD Modes");
		std::vector<Entity> houses;
		for (int i = 0; i < 6; i++)
		{
			Entity house = scene.CreateEntity("House" + std::to_string(i));
			house.GetTransform().Translation = glm::vec3(static_cast<float>(i) * 3.0f, 0.0f, -static_cast<float>(i) * 7.0f);
			Entity near = scene.CreateEntity("House" + std::to_string(i) + "_LOD0", house);
			AddCube(scene, "Walls" + std::to_string(i), near);
			Entity window = scene.CreateEntity("Window" + std::to_string(i), near);
			AddCube(scene, "Window" + std::to_string(i) + "_LOD0", window);
			AddCube(scene, "Window" + std::to_string(i) + "_LOD1", window);
			AddCube(scene, "House" + std::to_string(i) + "_LOD1", house);
			scene.UpdateWorldTransforms();
			REQUIRE(LODGroupSetup::AddFromChildNames(scene, house));
			REQUIRE(LODGroupSetup::AddFromChildNames(scene, window));
			house.GetComponent<LODGroupComponent>().Size = 4.0f;
			window.GetComponent<LODGroupComponent>().Size = 1.0f;
			houses.push_back(house);
		}
		scene.UpdateWorldTransforms();
		CubeResources resources;
		RenderScene renderScene;
		const auto extractAll = [&]() {
			std::vector<std::vector<std::string>> frames;
			for (float distance = 1.0f; distance < 200.0f; distance *= 1.3f)
			{
				renderScene.Extract(scene, CameraAt(glm::vec3(0.0f, 0.5f, distance)), resources, RenderSceneSettings());
				std::vector<std::string> drawn = DrawnNames(scene, renderScene);
				std::erase(drawn, std::string("Elsewhere"));
				frames.push_back(std::move(drawn));
			}
			return frames;
		};
		const std::vector<std::vector<std::string>> inWalk = extractAll();
		Entity remote = scene.CreateEntity("Remote");
		Entity elsewhere = AddCube(scene, "Elsewhere", Entity());
		remote.AddComponent<LODGroupComponent>().Levels = { { 0.0f, { elsewhere.GetUUID() } } };
		scene.UpdateWorldTransforms();
		CHECK(extractAll() == inWalk);
		// And at least one frame shows a window's coarse level next to the walls (the nesting is exercised).
		bool coarseWindow = false;
		for (const std::vector<std::string>& drawn : inWalk)
			coarseWindow = coarseWindow || std::find(drawn.begin(), drawn.end(), "Window0_LOD1") != drawn.end();
		CHECK(coarseWindow);
	}

	TEST_CASE("LOD: lod groups made from names list nested groups, not their levels")
	{
		// A forest whose detailed level holds two trees that are groups already (prefab instances) and a rock.
		Scene scene("LOD Forest");
		Entity forest = scene.CreateEntity("Forest");
		Entity near = scene.CreateEntity("Forest_LOD0", forest);
		std::vector<Entity> trees;
		for (const char* name : { "Oak", "Pine" })
		{
			Entity tree = scene.CreateEntity(name, near);
			Entity detailed = AddCube(scene, std::string(name) + "_LOD0", tree);
			Entity coarse = AddCube(scene, std::string(name) + "_LOD1", tree);
			tree.AddComponent<LODGroupComponent>().Levels = { { 0.5f, { detailed.GetUUID() } }, { 0.01f, { coarse.GetUUID() } } };
			trees.push_back(tree);
		}
		Entity rock = AddCube(scene, "Rock", near);
		Entity far = AddCube(scene, "Forest_LOD1", forest);
		const std::optional<LODGroupComponent> group = LODGroupSetup::BuildFromChildNames(forest);
		REQUIRE(group);
		CHECK(RenderersOf(group->Levels[0]) == std::vector<UUID>{ trees[0].GetUUID(), trees[1].GetUUID(), rock.GetUUID() });
		CHECK(RenderersOf(group->Levels[1]) == std::vector<UUID>{ far.GetUUID() });
	}

	TEST_CASE("LOD: the renderer's flattened groups follow changes to levels, groups and entities")
	{
		Scene scene("LOD Cache");
		Entity tree = scene.CreateEntity("Tree");
		Entity near = AddCube(scene, "Near", tree);
		Entity far = AddCube(scene, "Far", tree);
		LODGroupComponent& group = tree.AddComponent<LODGroupComponent>();
		group.Levels = { { 0.5f, { near.GetUUID() } }, { 0.1f, { far.GetUUID() } } };
		group.Size = 2.0f;
		scene.UpdateWorldTransforms();

		CubeResources resources;
		RenderScene renderScene;
		const auto extract = [&]() {
			renderScene.Extract(scene, CameraAt(glm::vec3(0.0f, 0.0f, DistanceFor(0.7f))), resources, RenderSceneSettings());
			return DrawnNames(scene, renderScene);
		};
		CHECK(extract() == std::vector<std::string>{ "Near" });

		// Levels set like scripts, commands and files set them (the reflected field).
		const ComponentInfo* info = ComponentRegistry::Find("LODGroup");
		REQUIRE(info);
		const FieldInfo* levels = info->FindField("Levels");
		REQUIRE(levels);
		const Value swapped = Value::Array({ Value::Map({ { "ScreenRelativeHeight", Value::Float(0.5) }, { "Renderers", Value::Array({ Value::Entity(far.GetUUID()) }) } }),
			Value::Map({ { "ScreenRelativeHeight", Value::Float(0.1) }, { "Renderers", Value::Array({ Value::Entity(near.GetUUID()) }) } }) });
		REQUIRE(levels->Set(&group, swapped).IsOk());
		CHECK(extract() == std::vector<std::string>{ "Far" });

		// A group added, then removed.
		Entity other = scene.CreateEntity("Other");
		other.AddComponent<LODGroupComponent>().Levels = { { 0.99f, { far.GetUUID() } } };
		scene.UpdateWorldTransforms();
		CHECK(extract().empty());
		other.RemoveComponent<LODGroupComponent>();
		CHECK(extract() == std::vector<std::string>{ "Far" });

		// A renderer destroyed, and an entity made with its ID again.
		const UUID farID = far.GetUUID();
		scene.DestroyEntity(far);
		CHECK(extract().empty());
		Entity again = scene.CreateEntityWithUUID(farID, "Far Again", tree);
		again.AddComponent<MeshRendererComponent>().Mesh = BuiltinAssets::Cube;
		scene.UpdateWorldTransforms();
		CHECK(extract() == std::vector<std::string>{ "Far Again" });
		// The group replaced as a whole (undo, lod.setup).
		LODGroupComponent replacement = group;
		replacement.Levels = { { 0.5f, { near.GetUUID() } } };
		tree.AddOrReplaceComponent<LODGroupComponent>(replacement);
		CHECK(extract() == std::vector<std::string>{ "Near", "Far Again" });
	}

	TEST_CASE("LOD: a hidden renderer's light, text, sprite, particles, sky, fog, post-processing and icons are still extracted")
	{
		// Every component type the extraction walk stamps (m_ExtractsMore) on an entity of a culled level, next
		// to a mesh renderer the level hides. A type read by the walk but not stamped would fail here.
		Scene scene("LOD Lamp");
		Entity lamp = scene.CreateEntity("Lamp");
		std::vector<UUID> listed;
		const auto add = [&](const char* name) {
			Entity entity = AddCube(scene, name, lamp);
			listed.push_back(entity.GetUUID());
			return entity;
		};
		add("Light").AddComponent<LightComponent>().Type = LightType::Point;
		add("Text").AddComponent<TextRendererComponent>().Text = "Hidden";
		add("Sprite").AddComponent<SpriteRendererComponent>().Sprite = AssetHandle(4242);
		add("Particles").AddComponent<ParticleSystemComponent>();
		add("Sky").AddComponent<SkyLightComponent>();
		add("Fog").AddComponent<FogComponent>();
		add("Post").AddComponent<PostProcessComponent>();
		add("Camera").AddComponent<CameraComponent>().Primary = false;
		add("Audio").AddComponent<AudioSourceComponent>();
		add("Plain");
		lamp.AddComponent<LODGroupComponent>().Levels = { { 0.5f, listed } };
		scene.UpdateWorldTransforms();

		CubeResources resources;
		RenderScene renderScene;
		RenderSceneSettings settings;
		settings.CollectEditorItems = true;
		// Far: the level is culled, every mesh hidden; everything else on the entities is still extracted.
		renderScene.Extract(scene, CameraAt(glm::vec3(0.0f, 0.0f, 100.0f)), resources, settings);
		CHECK(renderScene.GetDrawItems().empty());
		CHECK(renderScene.GetStats().LODHidden == listed.size());
		CHECK(renderScene.GetLights().size() == 1);
		CHECK(renderScene.GetTextItems().size() == 1);
		CHECK(renderScene.GetSpriteItems().size() == 1);
		CHECK(renderScene.GetParticleItems().size() == 1);
		CHECK(renderScene.GetSkyLight() != nullptr);
		CHECK(renderScene.GetFog() != nullptr);
		CHECK(renderScene.GetPostProcess() != nullptr);
		CHECK(renderScene.GetCameraItems().size() == 1);
		// Icons: the light, the particles, the camera and the audio source.
		CHECK(renderScene.GetIconItems().size() == 4);
	}

	TEST_CASE("LOD: unrelated entities created and destroyed keep the flattened groups")
	{
		Scene scene("LOD Churn");
		// Destroying an entity created first moves the last ones' components in their storages.
		Entity early = scene.CreateEntity("Early");
		Entity tree = scene.CreateEntity("Tree");
		Entity near = AddCube(scene, "Near", tree);
		Entity far = AddCube(scene, "Far", tree);
		LODGroupComponent& group = tree.AddComponent<LODGroupComponent>();
		group.Levels = { { 0.5f, { near.GetUUID() } }, { 0.1f, { far.GetUUID() } } };
		group.Size = 2.0f;
		// A group whose renderer is elsewhere (not its child), culled at these distances.
		Entity remote = scene.CreateEntity("Remote");
		Entity elsewhere = AddCube(scene, "Elsewhere", Entity());
		remote.AddComponent<LODGroupComponent>().Levels = { { 0.99f, { elsewhere.GetUUID() } } };
		scene.UpdateWorldTransforms();

		CubeResources resources;
		RenderScene renderScene;
		const auto extract = [&]() {
			scene.UpdateWorldTransforms();
			renderScene.Extract(scene, CameraAt(glm::vec3(0.0f, 0.0f, DistanceFor(0.2f))), resources, RenderSceneSettings());
			return DrawnNames(scene, renderScene);
		};
		CHECK(extract() == std::vector<std::string>{ "Far" });
		const uint32_t builds = renderScene.GetLODCacheBuilds();
		scene.DestroyEntity(early);
		CHECK(extract() == std::vector<std::string>{ "Far" });

		// Spawned and destroyed effects elsewhere, frame after frame: the groups are not flattened again.
		for (int frame = 0; frame < 5; frame++)
		{
			Entity spark = scene.CreateEntity("Spark");
			AddCube(scene, "Debris", spark);
			CHECK(extract() == std::vector<std::string>{ "Far", "Debris" });
			scene.DestroyEntity(spark);
		}
		CHECK(extract() == std::vector<std::string>{ "Far" });
		CHECK(renderScene.GetLODCacheBuilds() == builds);

		// More changes than the scene's log keeps: flattened again, still right.
		for (uint64_t i = 0; i < Scene::StructureLogCapacity; i++)
			scene.DestroyEntity(scene.CreateEntity("Churn"));
		CHECK(extract() == std::vector<std::string>{ "Far" });
		CHECK(renderScene.GetLODCacheBuilds() == builds + 1);

		// A listed renderer destroyed: the level shows nothing.
		const UUID farID = far.GetUUID();
		scene.DestroyEntity(far);
		CHECK(extract().empty());
		CHECK(renderScene.GetLODCacheBuilds() == builds + 2);
		// An entity created with the missing ID: the group shows it again.
		Entity again = scene.CreateEntityWithUUID(farID, "Far Again", tree);
		again.AddComponent<MeshRendererComponent>().Mesh = BuiltinAssets::Cube;
		CHECK(extract() == std::vector<std::string>{ "Far Again" });
		CHECK(renderScene.GetLODCacheBuilds() == builds + 3);
		// Unrelated creations do not look the missing IDs up again once they are found.
		scene.DestroyEntity(scene.CreateEntity("Spark"));
		CHECK(extract() == std::vector<std::string>{ "Far Again" });
		CHECK(renderScene.GetLODCacheBuilds() == builds + 3);

		// A group destroyed: the renderer it hid draws.
		scene.DestroyEntity(remote);
		CHECK(extract() == std::vector<std::string>{ "Far Again", "Elsewhere" });
		CHECK(renderScene.GetLODCacheBuilds() == builds + 4);

		// A listed renderer moved out of its group: the renderer selects in a separate pass now, still right.
		REQUIRE(scene.SetParent(near, Entity(), false).IsOk());
		CHECK(extract() == std::vector<std::string>{ "Far Again", "Elsewhere" });
		CHECK(renderScene.GetLODCacheBuilds() == builds + 5);
	}

	TEST_CASE("LOD: a skinned renderer a group hides keeps its skinned instance")
	{
		Scene scene("LOD Skinned");
		Entity group = scene.CreateEntity("Character");
		Entity detailed = scene.CreateEntity("Detailed", group);
		detailed.AddComponent<SkinnedMeshRendererComponent>().Mesh = BuiltinAssets::Cube;
		Entity coarse = AddCube(scene, "Coarse", group);
		LODGroupComponent& component = group.AddComponent<LODGroupComponent>();
		component.Levels = { { 0.5f, { detailed.GetUUID() } }, { 0.01f, { coarse.GetUUID() } } };
		component.Size = 2.0f;
		scene.UpdateWorldTransforms();

		CubeResources resources;
		RenderScene renderScene;
		RecordingSkinning skinning;
		// Far: the skinned level is hidden, its instance kept (not rebuilt when it shows again).
		renderScene.Extract(scene, CameraAt(glm::vec3(0.0f, 0.0f, DistanceFor(0.1f))), resources, RenderSceneSettings(), &skinning);
		CHECK(skinning.Kept == std::vector<UUID>{ detailed.GetUUID() });
		CHECK(skinning.Requested.empty());
		CHECK(DrawnNames(scene, renderScene) == std::vector<std::string>{ "Coarse" });
	}

	TEST_CASE("LOD: models with more than eight _LOD<n> nodes put the rest in the last level")
	{
		Scene scene("LOD Many");
		Entity parent = scene.CreateEntity("Tower");
		std::vector<UUID> renderers;
		for (int level = 0; level < 10; level++)
			renderers.push_back(AddCube(scene, "Tower_LOD" + std::to_string(level), parent).GetUUID());
		const std::optional<LODGroupComponent> group = LODGroupSetup::BuildFromChildNames(parent);
		REQUIRE(group);
		REQUIRE(group->Levels.size() == LODGroupComponent::MaxLevels);
		CHECK(RenderersOf(group->Levels[6]) == std::vector<UUID>{ renderers[6] });
		// No node is left out (it would draw at every distance).
		CHECK(RenderersOf(group->Levels[7]) == std::vector<UUID>{ renderers[7], renderers[8], renderers[9] });
	}

	TEST_CASE("LOD: names that end in _LOD<n> are levels")
	{
		CHECK(LODGroupSetup::ParseLODSuffix("Tree_LOD0") == 0);
		CHECK(LODGroupSetup::ParseLODSuffix("tree_lod12") == 12);
		CHECK(LODGroupSetup::ParseLODSuffix("_LOD3") == 3);
		CHECK(LODGroupSetup::ParseLODSuffix("My_Tree_Lod1") == 1);
		CHECK(LODGroupSetup::ParseLODSuffix("Tree_LOD") == -1);
		CHECK(LODGroupSetup::ParseLODSuffix("Tree_LODx") == -1);
		CHECK(LODGroupSetup::ParseLODSuffix("TreeLOD1") == -1);
		CHECK(LODGroupSetup::ParseLODSuffix("Tree_LOD1a") == -1);
		CHECK(LODGroupSetup::ParseLODSuffix("Tree_LOD123") == -1);
		CHECK(LODGroupSetup::ParseLODSuffix("Tree_LOD-1") == -1);
		CHECK(LODGroupSetup::ParseLODSuffix("") == -1);
		CHECK(LODGroupSetup::DefaultScreenRelativeHeight(0, 3) == 0.5f);
		CHECK(LODGroupSetup::DefaultScreenRelativeHeight(1, 3) == 0.25f);
		CHECK(LODGroupSetup::DefaultScreenRelativeHeight(2, 3) == 0.01f);
		CHECK(LODGroupSetup::DefaultScreenRelativeHeight(0, 1) == 0.01f);
	}

	TEST_CASE("LOD: groups get their size and reference point from their renderers' meshes")
	{
		Scene scene("LOD Bounds");
		Entity group = scene.CreateEntity("Group");
		group.GetTransform().Translation = glm::vec3(10.0f, 0.0f, 0.0f);
		group.GetTransform().Scale = glm::vec3(2.0f);
		Entity left = AddCube(scene, "Left", group, glm::vec3(-1.0f, 0.0f, 0.0f));
		Entity right = AddCube(scene, "Right", group, glm::vec3(1.0f, 2.0f, 0.0f));
		LODGroupComponent& component = group.AddComponent<LODGroupComponent>();
		component.Levels = { { 0.5f, { left.GetUUID() } }, { 0.1f, { right.GetUUID() } } };
		REQUIRE(LODGroupSetup::RecalculateBounds(scene, group));
		// In the group's space: x from -1.5 to 1.5, y from -0.5 to 2.5.
		CHECK(component.Size == doctest::Approx(3.0f));
		CHECK(glm::all(glm::epsilonEqual(component.LocalReferencePoint, glm::vec3(0.0f, 1.0f, 0.0f), 1e-5f)));

		// No renderer with a mesh: unchanged.
		component.Levels = { { 0.5f, { UUID(12345) } } };
		CHECK_FALSE(LODGroupSetup::RecalculateBounds(scene, group));
		CHECK(component.Size == doctest::Approx(3.0f));
		CHECK_FALSE(LODGroupSetup::RecalculateBounds(scene, left)); // no LODGroup
	}

	TEST_CASE("LOD: a copied group shows its own copies of the renderers")
	{
		Scene scene("LOD Copies");
		Entity group = scene.CreateEntity("Group");
		Entity near = AddCube(scene, "Near", group);
		Entity far = AddCube(scene, "Far", group);
		Entity outside = AddCube(scene, "Outside", Entity());
		group.AddComponent<LODGroupComponent>().Levels = { { 0.5f, { near.GetUUID() } }, { 0.1f, { far.GetUUID(), outside.GetUUID() } } };

		Entity copy = scene.DuplicateEntity(group);
		REQUIRE(copy);
		const LODGroupComponent& copied = copy.GetComponent<LODGroupComponent>();
		REQUIRE(copied.Levels.size() == 2);
		const std::vector<Entity> children = copy.GetChildren();
		REQUIRE(children.size() == 2);
		CHECK(RenderersOf(copied.Levels[0]) == std::vector<UUID>{ children[0].GetUUID() });
		// References outside the copied subtree stay as they are.
		CHECK(RenderersOf(copied.Levels[1]) == std::vector<UUID>{ children[1].GetUUID(), outside.GetUUID() });
		CHECK(copied.Levels[1].ScreenRelativeHeight == 0.1f);
	}

	TEST_CASE("LOD: glTF nodes named _LOD<n> make their parent a LOD group when instantiated")
	{
		DirectImport import(GetSyntheticGltf("lod_levels.gltf"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);
		Scene scene("glTF LOD");
		Entity root = ModelInstantiator::Instantiate(scene, *model);
		REQUIRE(root);

		const Entity tree = scene.FindEntityByName("Tree");
		REQUIRE(tree.HasComponent<LODGroupComponent>());
		const LODGroupComponent& group = tree.GetComponent<LODGroupComponent>();
		REQUIRE(group.Levels.size() == 3);
		CHECK(RenderersOf(group.Levels[0]) == std::vector<UUID>{ scene.FindEntityByName("Tree_LOD0").GetUUID() });
		CHECK(RenderersOf(group.Levels[1]) == std::vector<UUID>{ scene.FindEntityByName("Tree_lod1").GetUUID() });
		CHECK(RenderersOf(group.Levels[2]) == std::vector<UUID>{ scene.FindEntityByName("Leaves").GetUUID() });
		CHECK(group.Levels[0].ScreenRelativeHeight == 0.5f);
		CHECK(group.Levels[1].ScreenRelativeHeight == 0.25f);
		CHECK(group.Levels[2].ScreenRelativeHeight == 0.01f);

		// The scene's roots Rock_LOD0 and Rock_LOD1 make the model's root a group; Rock_LODx is no level.
		REQUIRE(root.HasComponent<LODGroupComponent>());
		const LODGroupComponent& rocks = root.GetComponent<LODGroupComponent>();
		REQUIRE(rocks.Levels.size() == 2);
		CHECK(RenderersOf(rocks.Levels[0]) == std::vector<UUID>{ scene.FindEntityByName("Rock_LOD0").GetUUID() });
		CHECK(RenderersOf(rocks.Levels[1]) == std::vector<UUID>{ scene.FindEntityByName("Rock_LOD1").GetUUID() });
		CHECK_FALSE(scene.FindEntityByName("Tree_LOD2").HasComponent<LODGroupComponent>());

		// The groups save and load with their entity references.
		Result<Ref<Scene>> loaded = SceneSerializer::Deserialize(SceneSerializer::Serialize(scene));
		REQUIRE(loaded.IsOk());
		const Entity loadedTree = (*loaded)->FindEntityByName("Tree");
		REQUIRE(loadedTree.HasComponent<LODGroupComponent>());
		CHECK(loadedTree.GetComponent<LODGroupComponent>().Levels[2].Renderers == group.Levels[2].Renderers);

		// Instantiating again adds no second group to an entity that has one.
		CHECK_FALSE(LODGroupSetup::AddFromChildNames(scene, tree));
	}

	TEST_CASE("LOD: a model's nested _LOD<n> nodes make nested groups that never draw two levels at once")
	{
		DirectImport import(GetSyntheticGltf("nested_lod.gltf"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);
		Scene scene("glTF Nested LOD");
		REQUIRE(ModelInstantiator::Instantiate(scene, *model));

		const Entity house = scene.FindEntityByName("House");
		const Entity window = scene.FindEntityByName("Window");
		REQUIRE(house.HasComponent<LODGroupComponent>());
		REQUIRE(window.HasComponent<LODGroupComponent>());
		const LODGroupComponent& houseGroup = house.GetComponent<LODGroupComponent>();
		REQUIRE(houseGroup.Levels.size() == 2);
		CHECK(RenderersOf(houseGroup.Levels[0]) == std::vector<UUID>{ scene.FindEntityByName("Walls").GetUUID(), window.GetUUID() });
		CHECK(RenderersOf(houseGroup.Levels[1]) == std::vector<UUID>{ scene.FindEntityByName("House_LOD1").GetUUID() });
		const LODGroupComponent& windowGroup = window.GetComponent<LODGroupComponent>();
		CHECK(RenderersOf(windowGroup.Levels[0]) == std::vector<UUID>{ scene.FindEntityByName("Window_LOD0").GetUUID() });
		CHECK(RenderersOf(windowGroup.Levels[1]) == std::vector<UUID>{ scene.FindEntityByName("Window_LOD1").GetUUID() });

		// At every distance at most one window level draws, and none once the house is coarse.
		scene.UpdateWorldTransforms();
		CubeResources resources;
		RenderScene renderScene;
		for (float distance = 0.5f; distance < 400.0f; distance *= 1.5f)
		{
			INFO("distance " << distance);
			renderScene.Extract(scene, CameraAt(glm::vec3(0.0f, 0.5f, distance)), resources, RenderSceneSettings());
			const std::vector<std::string> drawn = DrawnNames(scene, renderScene);
			const auto has = [&](const char* name) { return std::find(drawn.begin(), drawn.end(), name) != drawn.end(); };
			CHECK_FALSE((has("Window_LOD0") && has("Window_LOD1")));
			if (has("House_LOD1"))
			{
				CHECK_FALSE(has("Walls"));
				CHECK_FALSE(has("Window_LOD0"));
				CHECK_FALSE(has("Window_LOD1"));
			}
			if (has("Walls"))
				CHECK((has("Window_LOD0") || has("Window_LOD1")));
		}
	}

	TEST_CASE("LOD: FBX nodes named _LOD<n> make their parent a LOD group when instantiated")
	{
		DirectImport import(GetTestAssetsDirectory() / "Synthetic" / "FBX" / "lod_levels.fbx");
		REQUIRE(import.UpdateSubAssets().IsOk());
		Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);
		Scene scene("FBX LOD");
		REQUIRE(ModelInstantiator::Instantiate(scene, *model));
		const Entity crate = scene.FindEntityByName("Crate");
		REQUIRE(crate.HasComponent<LODGroupComponent>());
		const LODGroupComponent& group = crate.GetComponent<LODGroupComponent>();
		REQUIRE(group.Levels.size() == 2);
		CHECK(RenderersOf(group.Levels[0]) == std::vector<UUID>{ scene.FindEntityByName("Crate_LOD0").GetUUID() });
		CHECK(RenderersOf(group.Levels[1]) == std::vector<UUID>{ scene.FindEntityByName("Crate_LOD1").GetUUID() });
		CHECK(group.Levels[1].ScreenRelativeHeight == 0.01f);
	}

	TEST_CASE("LOD: a project's model gets its groups' bounds from the imported meshes")
	{
		TestProject project;
		project.Copy(GetSyntheticGltf("lod_levels.gltf"), "Assets/Models/Trees.gltf");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		AssetManager::SetActive(manager);
		const Ref<Model> model = manager->GetAsset<Model>(*manager->ResolveReference("Assets/Models/Trees.gltf"));
		REQUIRE(model);
		Scene scene("Project LOD");
		REQUIRE(ModelInstantiator::Instantiate(scene, *model));
		const LODGroupComponent& group = scene.FindEntityByName("Tree").GetComponent<LODGroupComponent>();
		// A unit quad and two 2 m quads, one 3 m up: x from -1 to 1, y from -1 to 4, z 0.
		CHECK(group.Size == doctest::Approx(5.0f));
		CHECK(glm::all(glm::epsilonEqual(group.LocalReferencePoint, glm::vec3(0.0f, 1.5f, 0.0f), 1e-5f)));
		AssetManager::SetActive(nullptr);
	}
}
