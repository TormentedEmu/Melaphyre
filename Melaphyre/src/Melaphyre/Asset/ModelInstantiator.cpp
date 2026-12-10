#include "mppch.h"
#include "ModelInstantiator.h"

#include "Melaphyre/Asset/LODGroupSetup.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

namespace Melaphyre {

	namespace {

		// A node whose mesh has generated levels of detail: a child per level ("<name>_LOD0", ...) takes over
		// its renderer, which makes the node a LOD group (LODGroupSetup::AddFromChildNames). Files that
		// name levels of their own keep those.
		void AddGeneratedLevels(Scene& scene, Entity entity, const ModelNode& node)
		{
			if (node.LODMeshes.empty() || LODGroupSetup::ParseLODSuffix(node.Name) >= 0)
				return;
			for (const Entity& child : entity.GetChildren())
			{
				if (LODGroupSetup::ParseLODSuffix(child.GetName()) >= 0)
					return;
			}
			const bool skinned = entity.HasComponent<SkinnedMeshRendererComponent>();
			if (!skinned && !entity.HasComponent<MeshRendererComponent>())
				return;

			std::vector<AssetHandle> meshes = { node.Mesh };
			meshes.insert(meshes.end(), node.LODMeshes.begin(), node.LODMeshes.end());
			for (size_t level = 0; level < meshes.size(); level++)
			{
				Entity child = scene.CreateEntity(fmt::format("{}_LOD{}", node.Name, level), entity);
				if (skinned)
				{
					SkinnedMeshRendererComponent renderer = entity.GetComponent<SkinnedMeshRendererComponent>();
					renderer.Mesh = meshes[level];
					child.AddComponent<SkinnedMeshRendererComponent>(std::move(renderer));
				}
				else
				{
					MeshRendererComponent renderer = entity.GetComponent<MeshRendererComponent>();
					renderer.Mesh = meshes[level];
					child.AddComponent<MeshRendererComponent>(std::move(renderer));
				}
			}
			if (skinned)
				entity.RemoveComponent<SkinnedMeshRendererComponent>();
			else
				entity.RemoveComponent<MeshRendererComponent>();
		}

	}

	Entity ModelInstantiator::Instantiate(Scene& scene, const Model& model)
	{
		return Instantiate(scene, model, Entity());
	}

	Entity ModelInstantiator::Instantiate(Scene& scene, const Model& model, Entity parent)
	{
		MP_PROFILE_FUNCTION();

		Entity root = parent ? scene.CreateEntity(model.GetName(), parent) : scene.CreateEntity(model.GetName());
		if (!root)
			return root;

		const ModelDescription& description = model.GetDescription();
		std::vector<Entity> entities(description.Nodes.size());
		// Nodes are stored parents first, so every parent exists when its children are created.
		for (size_t i = 0; i < description.Nodes.size(); i++)
		{
			const ModelNode& node = description.Nodes[i];
			const Entity nodeParent = node.Parent >= 0 && static_cast<size_t>(node.Parent) < i ? entities[static_cast<size_t>(node.Parent)] : root;
			Entity entity = scene.CreateEntity(node.Name, nodeParent);
			entities[i] = entity;

			TransformComponent& transform = entity.GetTransform();
			transform.Translation = node.Translation;
			transform.SetRotation(node.Rotation);
			transform.Scale = node.Scale;

			const bool skinned = node.Skin >= 0 && static_cast<size_t>(node.Skin) < description.Skins.size();
			if (static_cast<uint64_t>(node.Mesh) != 0 && !skinned)
			{
				MeshRendererComponent& renderer = entity.AddComponent<MeshRendererComponent>();
				renderer.Mesh = node.Mesh;
				renderer.Materials = node.Materials;
			}
			if (node.Camera)
			{
				CameraComponent& camera = entity.AddComponent<CameraComponent>();
				// An imported camera never takes over the scene's main camera.
				camera.Primary = false;
				camera.Projection = node.Camera->Projection == ModelCameraProjection::Orthographic ? ProjectionType::Orthographic : ProjectionType::Perspective;
				camera.FieldOfView = node.Camera->FieldOfView;
				camera.OrthographicSize = node.Camera->OrthographicSize;
				camera.NearClip = node.Camera->NearClip;
				camera.FarClip = node.Camera->FarClip;
			}
			if (node.Light)
			{
				LightComponent& light = entity.AddComponent<LightComponent>();
				light.Type = node.Light->Type == ModelLightType::Directional ? LightType::Directional : node.Light->Type == ModelLightType::Spot ? LightType::Spot
																																				 : LightType::Point;
				light.Color = node.Light->Color;
				light.Intensity = node.Light->Intensity;
				light.Range = node.Light->Range;
				light.InnerConeAngle = node.Light->InnerConeAngle;
				light.OuterConeAngle = node.Light->OuterConeAngle;
			}
		}

		// Skinned meshes once every joint's entity exists (joints may follow the mesh's node).
		for (size_t i = 0; i < description.Nodes.size(); i++)
		{
			const ModelNode& node = description.Nodes[i];
			if (static_cast<uint64_t>(node.Mesh) == 0 || node.Skin < 0 || static_cast<size_t>(node.Skin) >= description.Skins.size())
				continue;
			const ModelSkin& skin = description.Skins[static_cast<size_t>(node.Skin)];
			SkinnedMeshRendererComponent& renderer = entities[i].AddComponent<SkinnedMeshRendererComponent>();
			renderer.Mesh = node.Mesh;
			renderer.Skeleton = skin.Skeleton;
			renderer.Materials = node.Materials;
			renderer.Bones.reserve(skin.JointNodes.size());
			for (int32_t joint : skin.JointNodes)
			{
				const bool valid = joint >= 0 && static_cast<size_t>(joint) < entities.size();
				renderer.Bones.push_back(valid ? entities[static_cast<size_t>(joint)].GetUUID() : UUID(0));
			}
		}
		for (size_t i = 0; i < description.Nodes.size(); i++)
			AddGeneratedLevels(scene, entities[i], description.Nodes[i]);
		// A model with skins or clips gets an Animator to assign a controller to.
		if (!description.Skins.empty() || !description.Animations.empty())
			root.AddComponent<AnimatorComponent>();
		// Children named "<name>_LOD0", "_LOD1", ... make their parent a LOD group (Unity's convention).
		LODGroupSetup::AddFromChildNames(scene, root);
		for (const Entity& entity : entities)
			LODGroupSetup::AddFromChildNames(scene, entity);

		scene.UpdateWorldTransforms();
		return root;
	}

}
