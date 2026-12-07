#include "mppch.h"
#include "RenderScene.h"

#include "Melaphyre/Asset/ColorSpace.h"
#include "Melaphyre/Asset/Skeleton.h"
#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Renderer/LODSelection.h"
#include "Melaphyre/Renderer/RadixSort.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIComponents.h"

#include <glm/gtc/constants.hpp>

#include <optional>

namespace Melaphyre {

	namespace {

		bool IsFiniteMatrix(const glm::mat4& matrix)
		{
			for (int column = 0; column < 4; column++)
			{
				for (int row = 0; row < 4; row++)
				{
					if (!std::isfinite(matrix[column][row]))
						return false;
				}
			}
			return true;
		}

		bool IsFiniteVector(const glm::vec3& value)
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
		}

		glm::vec3 LinearColor(const glm::vec3& color)
		{
			return glm::vec3(ColorSpace::SrgbToLinear(std::max(color.r, 0.0f)), ColorSpace::SrgbToLinear(std::max(color.g, 0.0f)), ColorSpace::SrgbToLinear(std::max(color.b, 0.0f)));
		}

		float Luminance(const glm::vec3& color)
		{
			return glm::dot(color, glm::vec3(0.2126f, 0.7152f, 0.0722f));
		}

		glm::vec3 ForwardOf(const glm::mat4& world)
		{
			const glm::vec3 forward = -glm::vec3(world[2]);
			const float length = glm::length(forward);
			return length > 1e-8f && std::isfinite(length) ? forward / length : glm::vec3(0.0f, 0.0f, -1.0f);
		}

		float SanitizeAngle(float degrees, float fallback)
		{
			return std::isfinite(degrees) ? degrees : fallback;
		}

		// A component through its storage, looked up once per extraction: registry.try_get finds the storage
		// in a hash map on every call, which dominated extracting tens of thousands of entities.
		template<typename Storage>
		auto TryGet(const Storage* storage, entt::entity entity) -> decltype(&storage->get(entity))
		{
			return storage && storage->contains(entity) ? &storage->get(entity) : nullptr;
		}

		// The rows of an affine matrix, as the skinning shader reads them.
		Interop::SkinMatrix ToSkinMatrix(const glm::mat4& matrix)
		{
			Interop::SkinMatrix result;
			result.Row0 = glm::vec4(matrix[0][0], matrix[1][0], matrix[2][0], matrix[3][0]);
			result.Row1 = glm::vec4(matrix[0][1], matrix[1][1], matrix[2][1], matrix[3][1]);
			result.Row2 = glm::vec4(matrix[0][2], matrix[1][2], matrix[2][2], matrix[3][2]);
			return result;
		}

	}

	Interop::LightData PackLight(const LightComponent& light, const glm::mat4& world)
	{
		Interop::LightData data = {};
		data.Position = glm::vec3(world[3]);
		data.Direction = ForwardOf(world);
		const float intensity = std::isfinite(light.Intensity) ? std::max(light.Intensity, 0.0f) : 0.0f;
		data.Color = glm::pi<float>() * LinearColor(light.Color) * intensity;
		data.Range = std::isfinite(light.Range) ? std::max(light.Range, 1e-3f) : 10.0f;

		uint32_t type = Interop::LightTypeDirectional;
		if (light.Type == LightType::Point)
			type = Interop::LightTypePoint;
		else if (light.Type == LightType::Spot)
			type = Interop::LightTypeSpot;
		data.TypeAndShadow = type;

		if (light.Type == LightType::Spot)
		{
			const float outer = std::clamp(SanitizeAngle(light.OuterConeAngle, 35.0f), 0.2f, 89.0f);
			const float inner = std::clamp(SanitizeAngle(light.InnerConeAngle, 25.0f), 0.0f, outer - 0.1f);
			const float cosOuter = std::cos(glm::radians(outer));
			const float cosInner = std::cos(glm::radians(inner));
			data.SpotScale = 1.0f / std::max(1e-3f, cosInner - cosOuter);
			data.SpotOffset = -cosOuter * data.SpotScale;
		}
		data.ShadowSoftness = std::isfinite(light.ShadowSoftness) ? std::max(light.ShadowSoftness, 0.0f) : 1.0f;
		data.ShadowBias = std::isfinite(light.ShadowBias) ? std::max(light.ShadowBias, 0.0f) : 0.002f;
		data.ShadowNormalBias = std::isfinite(light.ShadowNormalBias) ? std::max(light.ShadowNormalBias, 0.0f) : 0.02f;
		return data;
	}

	float ComputeLightScore(const LightComponent& light, const glm::mat4& world, const glm::vec3& cameraPosition)
	{
		const float intensity = std::isfinite(light.Intensity) ? std::max(light.Intensity, 0.0f) : 0.0f;
		const float brightness = Luminance(LinearColor(light.Color)) * intensity;
		if (light.Type == LightType::Directional)
			return std::numeric_limits<float>::max();
		const glm::vec3 offset = glm::vec3(world[3]) - cameraPosition;
		return brightness / std::max(glm::dot(offset, offset), 1.0f);
	}

	void RenderScene::Clear()
	{
		m_DrawItems.clear();
		m_OpaqueFrontToBack.clear();
		m_Transparent.clear();
		m_ShadowCasters.clear();
		m_ShadowCasterBounds = AABB();
		m_LightCandidates.clear();
		m_Lights.clear();
		m_ShadowedDirectionalLight = Interop::NoShadowedLight;
		m_LocalShadows.clear();
		m_ShadowData.clear();
		m_TextItems.clear();
		m_SpriteItems.clear();
		m_ParticleItems.clear();
		m_IconItems.clear();
		m_CameraItems.clear();
		m_PickTable.clear();
		m_SkinMatrices.clear();
		m_SkinningJobs.clear();
		m_HasSkyLight = false;
		m_HasPostProcess = false;
		m_LastMesh = {};
		m_LastMaterial = {};
		m_Stats = {};
	}

	const GpuMesh* RenderScene::LookUpMesh(AssetHandle handle, IRenderResourceProvider& resources)
	{
		if (!m_LastMesh.Valid || m_LastMesh.Handle != handle)
			m_LastMesh = { handle, resources.GetMesh(handle), true };
		return m_LastMesh.Mesh;
	}

	const GpuMaterial* RenderScene::LookUpMaterial(AssetHandle handle, IRenderResourceProvider& resources)
	{
		if (!m_LastMaterial.Valid || m_LastMaterial.Handle != handle)
			m_LastMaterial = { handle, resources.GetMaterial(handle), true };
		return m_LastMaterial.Material;
	}

	uint32_t RenderScene::AddPickEntry(UUID uuid)
	{
		m_PickTable.push_back(uuid);
		return static_cast<uint32_t>(m_PickTable.size());
	}

	void RenderScene::Extract(Scene& scene, const RenderCamera& camera, IRenderResourceProvider& resources, const RenderSceneSettings& settings, ISkinnedMeshProvider* skinning)
	{
		MP_PROFILE_FUNCTION();

		Clear();
		m_Frustum = camera.GetCullingFrustum();
		SelectLODs(scene, camera, settings);
		const entt::registry& registry = scene.GetRegistry();
		const auto* infos = registry.storage<EntityInfoComponent>();
		const auto* skyLights = registry.storage<SkyLightComponent>();
		const auto* postProcesses = registry.storage<PostProcessComponent>();
		const auto* transforms = registry.storage<WorldTransformComponent>();
		const auto* meshRenderers = registry.storage<MeshRendererComponent>();
		const auto* skinnedRenderers = registry.storage<SkinnedMeshRendererComponent>();
		const auto* lights = registry.storage<LightComponent>();
		const auto* texts = registry.storage<TextRendererComponent>();
		const auto* sprites = registry.storage<SpriteRendererComponent>();
		const auto* particleSystems = registry.storage<ParticleSystemComponent>();
		const auto* cameras = registry.storage<CameraComponent>();
		const auto* audioSources = registry.storage<AudioSourceComponent>();
		const auto* rectTransforms = registry.storage<RectTransformComponent>();

		// Hierarchy order (parents first, siblings in order); an inactive entity hides its subtree.
		const std::span<const Scene::HierarchyNode> hierarchy = scene.GetHierarchyOrder();
		m_ActiveNodes.resize(hierarchy.size());
		uint32_t order = 0;
		for (size_t index = 0; index < hierarchy.size(); index++)
		{
			const Scene::HierarchyNode& node = hierarchy[index];
			const entt::entity handle = node.Handle;
			const UUID uuid = node.ID;
			const EntityInfoComponent* info = TryGet(infos, handle);
			const bool parentActive = node.Parent == Scene::HierarchyNode::NoParent || m_ActiveNodes[node.Parent] != 0;
			m_ActiveNodes[index] = parentActive && info && info->Active ? 1 : 0;
			if (m_ActiveNodes[index] == 0)
				continue;

			if (const SkyLightComponent* skyLight = TryGet(skyLights, handle); skyLight && !m_HasSkyLight)
			{
				m_SkyLight = *skyLight;
				m_HasSkyLight = true;
			}
			if (const PostProcessComponent* postProcess = TryGet(postProcesses, handle); postProcess && !m_HasPostProcess)
			{
				m_PostProcess = *postProcess;
				m_HasPostProcess = true;
			}

			const WorldTransformComponent* transform = TryGet(transforms, handle);
			if (!transform)
				continue;
			const glm::mat4& world = transform->Matrix;
			const uint32_t entityOrder = order++;
			const MeshRendererComponent* meshRenderer = TryGet(meshRenderers, handle);
			const SkinnedMeshRendererComponent* skinnedRenderer = TryGet(skinnedRenderers, handle);
			const LightComponent* light = TryGet(lights, handle);
			const TextRendererComponent* text = TryGet(texts, handle);
			const SpriteRendererComponent* sprite = TryGet(sprites, handle);
			const bool particles = particleSystems && particleSystems->contains(handle);
			const bool hasCamera = cameras && cameras->contains(handle);
			const bool editorItems = settings.CollectEditorItems;
			const bool hasIcon = editorItems && (light || particles || hasCamera || (audioSources && audioSources->contains(handle)));
			if (!meshRenderer && !skinnedRenderer && !light && !text && !sprite && !particles && !hasIcon)
				continue;

			if (!IsFiniteMatrix(world))
			{
				m_Stats.SkippedRenderers++;
				if (m_WarnedEntities.insert(uuid).second)
					MP_CORE_WARN("Entity '{}' ({}) has a non-finite world transform and is not rendered", info->Name, uuid);
				continue;
			}

			uint32_t pickID = 0;
			const size_t before = m_DrawItems.size();
			// A LOD group may hide this entity's renderers or tell the level they show.
			const uint32_t entityIndex = static_cast<uint32_t>(entt::to_entity(handle));
			const uint8_t lod = entityIndex < m_LODMarks.size() ? m_LODMarks[entityIndex] : 0;
			const bool hasMesh = (meshRenderer && static_cast<uint64_t>(meshRenderer->Mesh) != 0) || (skinnedRenderer && static_cast<uint64_t>(skinnedRenderer->Mesh) != 0);
			if (lod == LODHiddenMark)
			{
				if (hasMesh)
					m_Stats.LODHidden++;
				if (skinning && skinnedRenderer)
					skinning->KeepInstance(uuid);
			}
			else
			{
				if (meshRenderer && static_cast<uint64_t>(meshRenderer->Mesh) != 0)
					AddMeshRenderer(handle, *meshRenderer, world, entityOrder, resources);
				if (skinnedRenderer && static_cast<uint64_t>(skinnedRenderer->Mesh) != 0)
					AddSkinnedMeshRenderer(scene, handle, uuid, *skinnedRenderer, world, entityOrder, resources, skinning);
			}
			if (m_DrawItems.size() > before)
			{
				pickID = AddPickEntry(uuid);
				for (size_t i = before; i < m_DrawItems.size(); i++)
				{
					m_DrawItems[i].PickID = pickID;
					m_DrawItems[i].LODLevel = lod;
				}
			}

			if (light)
			{
				LightCandidate candidate;
				candidate.Data = PackLight(*light, world);
				candidate.Type = light->Type;
				candidate.Order = entityOrder;
				candidate.Score = ComputeLightScore(*light, world, camera.Position);
				candidate.Brightness = Luminance(candidate.Data.Color);
				candidate.CastShadows = light->CastShadows;
				candidate.OuterCone = std::clamp(SanitizeAngle(light->OuterConeAngle, 35.0f), 0.2f, 89.0f);
				const bool local = light->Type != LightType::Directional;
				if (candidate.Brightness > 0.0f && (!local || m_Frustum.IntersectsSphere(candidate.Data.Position, candidate.Data.Range)))
					m_LightCandidates.push_back(candidate);
			}

			// A TextRenderer with a RectTransform is UI text: its canvas draws it (Renderer2D).
			if (text && !text->Text.empty() && !(rectTransforms && rectTransforms->contains(handle)))
			{
				TextItem item;
				item.Entity = handle;
				item.World = world;
				item.EntityOrder = entityOrder;
				item.ViewDepth = glm::dot(glm::vec3(world[3]) - camera.Position, camera.Forward);
				m_TextItems.push_back(item);
			}

			if (sprite && static_cast<uint64_t>(sprite->Sprite) != 0)
				m_SpriteItems.push_back({ handle, world, entityOrder, glm::dot(glm::vec3(world[3]) - camera.Position, camera.Forward) });
			if (particles)
				m_ParticleItems.push_back({ handle, world, entityOrder });

			if (hasIcon)
			{
				if (pickID == 0)
					pickID = AddPickEntry(uuid);
				IconItem icon;
				icon.Position = glm::vec3(world[3]);
				icon.PickID = pickID;
				icon.Entity = handle;
				if (light)
				{
					icon.Icon = EditorIcon::Light;
					icon.Color = glm::vec4(glm::clamp(light->Color, glm::vec3(0.0f), glm::vec3(1.0f)), 1.0f);
				}
				else if (hasCamera)
				{
					icon.Icon = EditorIcon::Camera;
					icon.Color = glm::vec4(0.9f, 0.9f, 0.9f, 1.0f);
				}
				else if (particles)
				{
					icon.Icon = EditorIcon::Particles;
					icon.Color = glm::vec4(1.0f, 0.72f, 0.35f, 1.0f);
				}
				else
				{
					icon.Icon = EditorIcon::Audio;
					icon.Color = glm::vec4(0.55f, 0.8f, 1.0f, 1.0f);
				}
				m_IconItems.push_back(icon);
				if (hasCamera)
					m_CameraItems.push_back({ world, handle });
			}
		}

		BuildDrawOrders(camera);
		SelectLights(settings);
	}

	std::span<const entt::entity> RenderScene::ResolveLODRenderers(Scene& scene, const entt::storage<IDComponent>& ids, entt::entity group, const LODGroupComponent& component)
	{
		const size_t groupIndex = static_cast<size_t>(entt::to_entity(group));
		if (groupIndex >= m_LODHandles.size())
			m_LODHandles.resize(groupIndex + 1);
		LODGroupHandles& cache = m_LODHandles[groupIndex];
		// The same group with the same renderer IDs keeps its handles while they are valid.
		bool same = cache.Group == group;
		size_t position = 0;
		for (const LODLevel& level : component.Levels)
		{
			for (UUID renderer : level.Renderers)
			{
				same = same && position < cache.Renderers.size() && cache.Renderers[position] == renderer;
				position++;
			}
		}
		same = same && position == cache.Renderers.size();
		if (!same)
		{
			cache.Group = group;
			cache.Renderers.clear();
			cache.Handles.clear();
			for (const LODLevel& level : component.Levels)
			{
				for (UUID renderer : level.Renderers)
				{
					cache.Renderers.push_back(renderer);
					cache.Handles.push_back(entt::null);
				}
			}
		}
		// A cached handle is still the renderer when it carries the renderer's ID (destroyed entities lose
		// their components; another scene, such as Play mode's copy, has other entities at those handles).
		for (size_t i = 0; i < cache.Handles.size(); i++)
		{
			const entt::entity cached = cache.Handles[i];
			if (cached == entt::null || !ids.contains(cached) || ids.get(cached).ID != cache.Renderers[i])
			{
				const Entity entity = scene.GetEntityByUUID(cache.Renderers[i]);
				cache.Handles[i] = entity ? entity.GetHandle() : entt::entity(entt::null);
			}
		}
		return cache.Handles;
	}

	void RenderScene::MarkLOD(entt::entity renderer, uint8_t mark)
	{
		if (renderer == entt::null)
			return;
		const uint32_t index = static_cast<uint32_t>(entt::to_entity(renderer));
		if (index >= m_LODMarks.size())
			m_LODMarks.resize(static_cast<size_t>(index) + 1, 0);
		uint8_t& current = m_LODMarks[index];
		if (current == 0)
		{
			m_LODMarked.push_back(index);
			current = mark;
		}
		else if (mark != LODHiddenMark)
		{
			// Shown wins over hidden whatever the order of the groups; of two shown levels, the more detailed.
			current = current == LODHiddenMark ? mark : std::min(current, mark);
		}
	}

	void RenderScene::SelectLODs(Scene& scene, const RenderCamera& camera, const RenderSceneSettings& settings)
	{
		MP_PROFILE_FUNCTION();

		// Marks of the last frame go first (entity indices are reused).
		for (uint32_t index : m_LODMarked)
			m_LODMarks[index] = 0;
		m_LODMarked.clear();
		const entt::registry& registry = scene.GetRegistry();
		const auto* groups = registry.storage<LODGroupComponent>();
		const auto* worlds = registry.storage<WorldTransformComponent>();
		const auto* ids = registry.storage<IDComponent>();
		if (!groups || !worlds || !ids)
			return;
		RenderSettings quality;
		quality.LODBias = settings.LODBias;
		quality.MaximumLODLevel = settings.MaximumLODLevel;
		// A renderer a group shows draws even when another group (or another level) hides it, so the result
		// does not depend on the order of the groups.
		for (const entt::entity handle : static_cast<const entt::sparse_set&>(*groups))
		{
			const WorldTransformComponent* world = TryGet(worlds, handle);
			if (!world || !world->ActiveInHierarchy)
				continue;
			const LODGroupComponent& group = groups->get(handle);
			m_Stats.LODGroups++;
			const uint32_t selected = LODSelection::SelectLevel(group, world->Matrix, camera, quality);
			// The selected level's renderers are shown, every other listed renderer hidden; shown wins whatever
			// the order, so a renderer in several levels shows when one of them does.
			const std::span<const entt::entity> handles = ResolveLODRenderers(scene, *ids, handle, group);
			size_t position = 0;
			for (uint32_t index = 0; index < group.Levels.size(); index++)
			{
				const uint8_t mark = index == selected ? static_cast<uint8_t>(index + 1) : LODHiddenMark;
				for (size_t i = 0; i < group.Levels[index].Renderers.size(); i++)
					MarkLOD(handles[position++], mark);
			}
		}
	}

	void RenderScene::AddMeshRenderer(entt::entity entity, const MeshRendererComponent& renderer, const glm::mat4& world, uint32_t order, IRenderResourceProvider& resources)
	{
		const GpuMesh* mesh = LookUpMesh(renderer.Mesh, resources);
		if (!mesh)
		{
			m_Stats.SkippedRenderers++;
			return;
		}
		AddSubmeshes(entity, *mesh, renderer.Materials, world, order, renderer.CastShadows, renderer.ReceiveShadows, resources);
	}

	void RenderScene::AddSkinnedMeshRenderer(Scene& scene, entt::entity entity, UUID uuid, const SkinnedMeshRendererComponent& renderer, const glm::mat4& world, uint32_t order, IRenderResourceProvider& resources, ISkinnedMeshProvider* skinning)
	{
		const GpuMesh* mesh = LookUpMesh(renderer.Mesh, resources);
		if (!mesh)
		{
			m_Stats.SkippedRenderers++;
			return;
		}
		// A mesh without joint weights draws like a MeshRenderer's; a collapsed transform draws nothing.
		const float determinant = glm::determinant(glm::mat3(world));
		if (!mesh->IsSkinned() || !(std::abs(determinant) > 1e-18f))
		{
			AddSubmeshes(entity, *mesh, renderer.Materials, world, order, renderer.CastShadows, renderer.ReceiveShadows, resources);
			return;
		}

		const Ref<Skeleton> skeleton = resources.GetSkeleton(renderer.Skeleton);
		const uint32_t skeletonJoints = skeleton ? skeleton->GetJointCount() : 0;
		if (skeletonJoints < mesh->JointCount && m_WarnedSkins.insert(uuid).second)
		{
			const std::string& name = scene.GetRegistry().get<EntityInfoComponent>(entity).Name;
			if (!skeleton)
				MP_CORE_WARN("SkinnedMeshRenderer on '{}' has no skeleton (or it failed to load); the mesh keeps its bind pose", name);
			else
				MP_CORE_WARN("SkinnedMeshRenderer on '{}': the mesh uses {} joints, its skeleton has {}; the other vertices keep their bind pose", name, mesh->JointCount, skeletonJoints);
		}

		// skin_j = boneWorld_j * inverseBind_j places joint j's vertices in the world; the shader works in
		// the renderer's space, so the renderer's own transform cancels out (glTF ignores it too).
		const glm::mat4 inverseWorld = glm::inverse(world);
		const uint32_t jointCount = std::max(mesh->JointCount, 1u);
		const uint32_t jointOffset = static_cast<uint32_t>(m_SkinMatrices.size());
		const entt::registry& registry = scene.GetRegistry();
		AABB posedBounds;
		// The winding follows det(world) * det(skin): the first joint placed by a bone decides whether the
		// skin mirrors (a mirrored armature, or a mirrored renderer whose bones are not).
		std::optional<bool> skinMirrored;
		for (uint32_t joint = 0; joint < jointCount; joint++)
		{
			glm::mat4 skinWorld = world; // the bind pose, without a bone
			bool fromBone = false;
			if (joint < skeletonJoints && joint < renderer.Bones.size())
			{
				const Entity bone = scene.GetEntityByUUID(renderer.Bones[joint]);
				const WorldTransformComponent* boneWorld = bone ? registry.try_get<WorldTransformComponent>(bone.GetHandle()) : nullptr;
				if (boneWorld && IsFiniteMatrix(boneWorld->Matrix))
				{
					skinWorld = boneWorld->Matrix * skeleton->GetJoints()[joint].InverseBindMatrix;
					fromBone = true;
				}
			}
			glm::mat4 skin = inverseWorld * skinWorld;
			if (!IsFiniteMatrix(skin))
			{
				skin = glm::mat4(1.0f);
				skinWorld = world;
				fromBone = false;
			}
			if (fromBone && !skinMirrored)
				skinMirrored = glm::determinant(glm::mat3(skin)) < 0.0f;
			m_SkinMatrices.push_back(ToSkinMatrix(skin));
			if (joint < mesh->JointBounds.size() && mesh->JointBounds[joint].IsValid())
				posedBounds.Expand(mesh->JointBounds[joint].Transformed(skinWorld));
		}

		const GpuMesh* instance = skinning ? skinning->GetInstance(uuid, *mesh) : nullptr;
		m_Stats.SkinnedRenderers++;
		if (!instance)
		{
			// Without GPU skinning the bind pose is drawn: its matrices are not needed.
			m_SkinMatrices.resize(jointOffset);
			AddSubmeshes(entity, *mesh, renderer.Materials, world, order, renderer.CastShadows, renderer.ReceiveShadows, resources);
			return;
		}
		m_SkinningJobs.push_back({ uuid, mesh, instance, jointOffset, jointCount });
		const AABB bounds = posedBounds.IsValid() ? posedBounds : mesh->Bounds.Transformed(world);
		AddSubmeshes(entity, *instance, renderer.Materials, world, order, renderer.CastShadows, renderer.ReceiveShadows, resources, &bounds, skinMirrored.value_or(false));
	}

	void RenderScene::AddSubmeshes(entt::entity entity, const GpuMesh& gpuMesh, std::span<const AssetHandle> materials, const glm::mat4& world, uint32_t order, bool castShadows, bool receiveShadows, IRenderResourceProvider& resources, const AABB* worldBounds, bool skinMirrored)
	{
		const GpuMesh* mesh = &gpuMesh;
		const bool mirrored = glm::determinant(glm::mat3(world)) < 0.0f;
		const bool frontFaceMirrored = mirrored != skinMirrored;
		for (uint32_t index = 0; index < mesh->Submeshes.size(); index++)
		{
			const GpuSubmesh& submesh = mesh->Submeshes[index];
			if (submesh.IndexCount == 0)
				continue;
			const AssetHandle materialHandle = index < materials.size() ? materials[index] : AssetHandle(0);
			const GpuMaterial* material = LookUpMaterial(materialHandle, resources);
			if (!material)
				continue;

			DrawItem item;
			item.Mesh = mesh;
			item.Material = material;
			item.Submesh = index;
			item.World = world;
			if (worldBounds)
				item.WorldBounds = *worldBounds;
			else
				item.WorldBounds = submesh.Bounds.IsValid() ? submesh.Bounds.Transformed(world) : mesh->Bounds.Transformed(world);
			// Finite but enormous transforms overflow the bounds; NaN sort keys would break the sorts.
			if (!IsFiniteVector(item.WorldBounds.Min) || !IsFiniteVector(item.WorldBounds.Max))
			{
				m_Stats.SkippedRenderers++;
				continue;
			}
			item.EntityOrder = order;
			item.Entity = entity;
			item.Mirrored = mirrored;
			item.FrontFaceMirrored = frontFaceMirrored;
			item.CastShadows = castShadows;
			item.ReceiveShadows = receiveShadows;
			m_DrawItems.push_back(item);
			m_Stats.Renderables++;
		}
	}

	void RenderScene::SelectLights(const RenderSceneSettings& settings)
	{
		const uint32_t maxLights = std::max(settings.MaxLights, 1u);
		m_LightOrder.clear();
		for (uint32_t i = 0; i < m_LightCandidates.size(); i++)
			m_LightOrder.push_back(i);

		if (m_LightOrder.size() > maxLights)
		{
			// Keep the highest scores (ties: hierarchy order), then restore the hierarchy order.
			std::sort(m_LightOrder.begin(), m_LightOrder.end(), [this](uint32_t a, uint32_t b) {
				if (m_LightCandidates[a].Score != m_LightCandidates[b].Score)
					return m_LightCandidates[a].Score > m_LightCandidates[b].Score;
				return a < b;
			});
			m_Stats.DroppedLights = static_cast<uint32_t>(m_LightOrder.size() - maxLights);
			if (!m_WarnedLightLimit)
				MP_CORE_WARN("{} lights are visible, more than the limit of {}; the weakest are not rendered", m_LightOrder.size(), maxLights);
			m_WarnedLightLimit = true;
			m_LightOrder.resize(maxLights);
			std::sort(m_LightOrder.begin(), m_LightOrder.end());
		}

		for (uint32_t candidate : m_LightOrder)
			m_Lights.push_back(m_LightCandidates[candidate].Data);
		m_Stats.Lights = static_cast<uint32_t>(m_Lights.size());
		// Without casters there is nothing to shadow; the shared shadow maps would still hold old casters.
		if (!settings.Shadows || m_ShadowCasters.empty())
			return;

		// Cascaded shadows: the brightest shadow-casting directional light (first on ties).
		float bestBrightness = -1.0f;
		for (uint32_t index = 0; index < m_LightOrder.size(); index++)
		{
			const LightCandidate& candidate = m_LightCandidates[m_LightOrder[index]];
			if (candidate.Type == LightType::Directional && candidate.CastShadows && candidate.Brightness > bestBrightness)
			{
				bestBrightness = candidate.Brightness;
				m_ShadowedDirectionalLight = index;
			}
		}

		// Local shadows: the highest scores get the slots (ties: hierarchy order).
		m_SortKeys.clear();
		for (uint32_t index = 0; index < m_LightOrder.size(); index++)
		{
			const LightCandidate& candidate = m_LightCandidates[m_LightOrder[index]];
			if (candidate.Type != LightType::Directional && candidate.CastShadows)
				m_SortKeys.emplace_back(0, index);
		}
		std::sort(m_SortKeys.begin(), m_SortKeys.end(), [this](const auto& a, const auto& b) {
			const float scoreA = m_LightCandidates[m_LightOrder[a.second]].Score;
			const float scoreB = m_LightCandidates[m_LightOrder[b.second]].Score;
			if (scoreA != scoreB)
				return scoreA > scoreB;
			return a.second < b.second;
		});

		uint32_t spotSlots = 0;
		uint32_t pointSlots = 0;
		const float spotResolution = static_cast<float>(std::max(settings.SpotShadowResolution, 1u));
		const float pointResolution = static_cast<float>(std::max(settings.PointShadowResolution, 1u));
		for (const auto& [unused, index] : m_SortKeys)
		{
			const LightCandidate& candidate = m_LightCandidates[m_LightOrder[index]];
			Interop::LightData& light = m_Lights[index];
			LocalShadow shadow;
			shadow.LightIndex = index;
			shadow.Type = candidate.Type;
			shadow.Position = light.Position;
			shadow.Range = light.Range;

			Interop::ShadowData data = {};
			data.FarPlane = std::max(light.Range, 0.1f);
			data.NearPlane = std::min(ShadowMath::GetLocalShadowNearPlane(data.FarPlane), data.FarPlane * 0.5f);
			if (candidate.Type == LightType::Spot)
			{
				if (spotSlots >= settings.MaxSpotShadows)
					continue;
				shadow.Slot = spotSlots++;
				float fov = 0.0f;
				data.ViewProjection = ShadowMath::MakeSpotShadowMatrix(light.Position, light.Direction, candidate.OuterCone, light.Range, &fov);
				const float column = static_cast<float>(shadow.Slot % 4);
				const float row = static_cast<float>(shadow.Slot / 4);
				data.AtlasScaleOffset = glm::vec4(0.25f, 0.25f, column * 0.25f, row * 0.25f);
				data.TexelSizeAtUnitDepth = 2.0f * std::tan(fov * 0.5f) / spotResolution;
			}
			else
			{
				if (pointSlots >= settings.MaxPointShadows)
					continue;
				shadow.Slot = pointSlots++;
				data.TexelSizeAtUnitDepth = 2.0f / pointResolution;
			}
			data.Layer = shadow.Slot;
			shadow.ShadowIndex = static_cast<uint32_t>(m_ShadowData.size());
			m_ShadowData.push_back(data);
			light.TypeAndShadow = (light.TypeAndShadow & 0xFFu) | ((shadow.ShadowIndex + 1) << 8);
			m_LocalShadows.push_back(shadow);
		}
	}

	void RenderScene::BuildDrawOrders(const RenderCamera& camera)
	{
		for (uint32_t index = 0; index < m_DrawItems.size(); index++)
		{
			DrawItem& item = m_DrawItems[index];
			item.ViewDepth = glm::dot(item.WorldBounds.GetCenter() - camera.Position, camera.Forward);
			item.Visible = m_Frustum.Intersects(item.WorldBounds);
			if (item.CastShadows)
			{
				m_ShadowCasters.push_back(index);
				m_ShadowCasterBounds.Expand(item.WorldBounds);
			}
			if (!item.Visible)
				continue;
			m_Stats.Visible++;
			if (item.Material->AlphaMode == MaterialAlphaMode::Blend)
				m_Transparent.push_back(index);
			else
				m_OpaqueFrontToBack.push_back(index);
		}
		m_Stats.Transparent = static_cast<uint32_t>(m_Transparent.size());

		// Front to back (early depth rejection in the prepass); equal depths keep the hierarchy order. The
		// passes batch these items by state, material and mesh (InstanceBatcher).
		m_DepthKeys.resize(m_OpaqueFrontToBack.size());
		for (size_t i = 0; i < m_OpaqueFrontToBack.size(); i++)
			m_DepthKeys[i] = SortableFloatBits(m_DrawItems[m_OpaqueFrontToBack[i]].ViewDepth);
		RadixSortByKey(m_DepthKeys, m_OpaqueFrontToBack, m_KeyScratch, m_IndexScratch);

		// Transparent: back to front; ties keep the hierarchy order.
		std::sort(m_Transparent.begin(), m_Transparent.end(), [this](uint32_t a, uint32_t b) {
			const DrawItem& first = m_DrawItems[a];
			const DrawItem& second = m_DrawItems[b];
			if (first.ViewDepth != second.ViewDepth)
				return first.ViewDepth > second.ViewDepth;
			if (first.EntityOrder != second.EntityOrder)
				return first.EntityOrder < second.EntityOrder;
			return a < b;
		});
	}

}
