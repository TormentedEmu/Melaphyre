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
		m_PickSubmeshes.clear();
		m_OverriddenItems.clear();
		m_SkinMatrices.clear();
		m_SkinningJobs.clear();
		m_HasSkyLight = false;
		m_HasPostProcess = false;
		m_HasFog = false;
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

	uint32_t RenderScene::AddPickEntry(UUID uuid, uint32_t submesh)
	{
		m_PickTable.push_back(uuid);
		m_PickSubmeshes.push_back(submesh);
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
		const auto* fogs = registry.storage<FogComponent>();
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
		const auto* lodGroups = registry.storage<LODGroupComponent>();

		// With LOD groups, the entities that have more to extract than renderers are stamped first (their
		// storages are small), so a hidden renderer leaves the walk after one read. EVERY COMPONENT TYPE THE WALK
		// BELOW READS, other than EntityInfo, WorldTransform and the mesh renderers, MUST BE STAMPED HERE: an
		// unstamped one is silently skipped on entities in hidden LOD levels (AGENTS.md).
		const bool lodMarks = m_LODGroups.size() > 0 && m_LODScene == &scene;
		if (lodMarks)
		{
			m_ExtractStamp++;
			if (m_ExtractStamp == 0)
			{
				std::fill(m_ExtractsMore.begin(), m_ExtractsMore.end(), 0u);
				m_ExtractStamp = 1;
			}
			const auto stamp = [&](const auto* storage) {
				if (!storage)
					return;
				for (const entt::entity entity : static_cast<const entt::sparse_set&>(*storage))
				{
					const size_t entityIndex = static_cast<size_t>(entt::to_entity(entity));
					if (entityIndex >= m_ExtractsMore.size())
						m_ExtractsMore.resize(entityIndex + 1, 0);
					m_ExtractsMore[entityIndex] = m_ExtractStamp;
				}
			};
			stamp(skyLights);
			stamp(postProcesses);
			stamp(fogs);
			stamp(lights);
			stamp(texts);
			stamp(sprites);
			stamp(particleSystems);
			if (settings.CollectEditorItems)
			{
				stamp(cameras);
				stamp(audioSources);
			}
		}

		// Hierarchy order (parents first, siblings in order); an inactive entity hides its subtree.
		const std::span<const Scene::HierarchyNode> hierarchy = scene.GetHierarchyOrder();
		m_ActiveNodes.resize(hierarchy.size());
		uint32_t order = 0;
		for (size_t index = 0; index < hierarchy.size(); index++)
		{
			const Scene::HierarchyNode& node = hierarchy[index];
			const entt::entity handle = node.Handle;
			const UUID uuid = node.ID;
			if (node.Parent != Scene::HierarchyNode::NoParent && m_ActiveNodes[node.Parent] == 0)
			{
				m_ActiveNodes[index] = 0;
				continue;
			}

			// A renderer a LOD group hides leaves here, before its info, transform or renderers are looked at,
			// unless something else on it is extracted (a light, text, particles, an icon); its children need
			// its active state, so only a leaf skips its info.
			const uint32_t entityIndex = static_cast<uint32_t>(entt::to_entity(handle));
			const uint8_t lod = GetLODMark(entityIndex);
			const auto has = [handle](const auto* storage) { return storage && storage->contains(handle); };
			const bool hiddenAlone = lod == LODHiddenMark && lodMarks && !(entityIndex < m_ExtractsMore.size() && m_ExtractsMore[entityIndex] == m_ExtractStamp);
			const uint32_t lodGroup = m_LODInlineFrame && entityIndex < m_LODGroupOf.size() ? m_LODGroupOf[entityIndex] : NoLODGroup;
			if (hiddenAlone && node.ChildCount == 0 && lodGroup == NoLODGroup)
			{
				m_ActiveNodes[index] = 0;
				if (skinning && has(skinnedRenderers))
					skinning->KeepInstance(uuid);
				continue;
			}
			const EntityInfoComponent* info = TryGet(infos, handle);
			m_ActiveNodes[index] = info && info->Active ? 1 : 0;
			if (m_ActiveNodes[index] == 0)
				continue;
			// A group selects its level before its descendants (its renderers) are visited; hidden by an
			// enclosing group, it is culled.
			const WorldTransformComponent* transform = TryGet(transforms, handle);
			if (lodGroup != NoLODGroup)
			{
				const LODGroupComponent* group = TryGet(lodGroups, handle);
				if (transform && group)
					SelectLODInline(scene, lodGroup, *group, transform->Matrix, lod == LODHiddenMark, camera);
			}
			if (hiddenAlone)
			{
				if (skinning && has(skinnedRenderers))
					skinning->KeepInstance(uuid);
				continue;
			}

			// Every component read from here on (besides the renderers and the transform) must be stamped in
			// m_ExtractsMore above, or hidden LOD renderers skip it.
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
			if (const FogComponent* fog = TryGet(fogs, handle); fog && !m_HasFog)
			{
				m_Fog = *fog;
				m_HasFog = true;
			}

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

			const size_t before = m_DrawItems.size();
			// A LOD group may hide this entity's renderers (when it has more to extract; SelectLODs counted them)
			// or tell the level they show.
			if (lod == LODHiddenMark)
			{
				if (skinning && skinnedRenderer)
					skinning->KeepInstance(uuid);
			}
			else
			{
				// A material drawn in place of the renderer's own this frame (the editor's drag preview).
				const MaterialOverride* materialOverride = nullptr;
				for (const MaterialOverride& candidate : settings.MaterialOverrides)
				{
					if (candidate.Entity == uuid)
						materialOverride = &candidate;
				}
				if (meshRenderer && static_cast<uint64_t>(meshRenderer->Mesh) != 0)
					AddMeshRenderer(handle, *meshRenderer, world, entityOrder, resources, materialOverride);
				if (skinnedRenderer && static_cast<uint64_t>(skinnedRenderer->Mesh) != 0)
					AddSkinnedMeshRenderer(scene, handle, uuid, *skinnedRenderer, world, entityOrder, resources, skinning, materialOverride);
			}
			// Every submesh is picked on its own: the pick names the material slot under the cursor too.
			for (size_t i = before; i < m_DrawItems.size(); i++)
			{
				m_DrawItems[i].PickID = AddPickEntry(uuid, m_DrawItems[i].Submesh);
				m_DrawItems[i].LODLevel = lod;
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
				const uint32_t pickID = AddPickEntry(uuid, NoPickSubmesh);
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

	void RenderScene::BuildLODCache(Scene& scene)
	{
		MP_PROFILE_FUNCTION();

		m_LODCacheBuilds++;
		m_LODScene = &scene;
		m_LODSceneID = scene.GetInstanceID();
		m_LODGroupVersion = scene.GetLODGroupVersion();
		m_LODParentVersion = scene.GetParentVersion();
		m_LODSequence = scene.GetStructureSequence();
		m_LODStale = false;
		m_LODUnresolved.clear();
		std::fill(m_LODReferenced.begin(), m_LODReferenced.end(), uint8_t(0));
		m_LODGroups.clear();
		m_LODLevels.clear();
		m_LODThresholds.clear();
		m_LODRenderers.clear();
		m_LODRendererGroups.clear();
		m_LODRendererCounts.clear();
		m_LODNestingOrder.clear();
		m_LODShared = false;
		m_LODMarkSize = 0;
		const entt::registry& registry = scene.GetRegistry();
		const auto* groups = registry.storage<LODGroupComponent>();
		if (!groups)
			return;
		const auto reference = [this](entt::entity entity) {
			const size_t entityIndex = static_cast<size_t>(entt::to_entity(entity));
			if (entityIndex >= m_LODReferenced.size())
				m_LODReferenced.resize(entityIndex + 1, 0);
			m_LODReferenced[entityIndex] = 1;
		};

		// Every group in the storage's order (SelectLODs walks the storage alongside), its levels' thresholds and
		// renderer handles in flat arrays.
		for (const auto [entity, group] : groups->each())
		{
			LODGroupEntry& entry = m_LODGroups.emplace_back();
			entry.Handle = entity;
			entry.LevelsVersion = group.LevelsVersion;
			reference(entity);
			entry.FirstLevel = static_cast<uint32_t>(m_LODLevels.size());
			entry.LevelCount = static_cast<uint32_t>(group.Levels.size());
			for (const LODLevel& level : group.Levels)
			{
				m_LODThresholds.push_back(level.ScreenRelativeHeight);
				LODLevelEntry& levelEntry = m_LODLevels.emplace_back();
				levelEntry.FirstRenderer = static_cast<uint32_t>(m_LODRenderers.size());
				levelEntry.RendererCount = static_cast<uint32_t>(level.Renderers.size());
				for (UUID renderer : level.Renderers)
				{
					const Entity found = scene.GetEntityByUUID(renderer);
					m_LODRenderers.push_back(found ? found.GetHandle() : entt::entity(entt::null));
					if (found)
						reference(found.GetHandle());
					else if (static_cast<uint64_t>(renderer) != 0)
						m_LODUnresolved.push_back(renderer);
					m_LODRendererCounts.push_back(found && (found.HasComponent<MeshRendererComponent>() || found.HasComponent<SkinnedMeshRendererComponent>()) ? 1 : 0);
					if (found)
						m_LODMarkSize = std::max<size_t>(m_LODMarkSize, static_cast<size_t>(entt::to_entity(found.GetHandle())) + 1);
				}
			}
		}

		std::sort(m_LODUnresolved.begin(), m_LODUnresolved.end());

		// Listed entities that are groups themselves (nested groups), and entities two groups list.
		std::vector<uint32_t>& groupOf = m_LODGroupOf;
		groupOf.clear();
		for (uint32_t index = 0; index < m_LODGroups.size(); index++)
		{
			const size_t entityIndex = static_cast<size_t>(entt::to_entity(m_LODGroups[index].Handle));
			if (entityIndex >= groupOf.size())
				groupOf.resize(entityIndex + 1, NoLODGroup);
			groupOf[entityIndex] = index;
		}
		std::vector<uint32_t>& listedBy = m_LODListedBy;
		listedBy.clear();
		m_LODRendererGroups.assign(m_LODRenderers.size(), NoLODGroup);
		std::vector<uint32_t>& parents = m_LODParentCounts;
		parents.assign(m_LODGroups.size(), 0);
		std::vector<uint8_t>& involved = m_LODInvolved;
		involved.assign(m_LODGroups.size(), 0);
		bool nested = false;
		for (uint32_t index = 0; index < m_LODGroups.size(); index++)
		{
			const LODGroupEntry& entry = m_LODGroups[index];
			const uint32_t begin = entry.LevelCount > 0 ? m_LODLevels[entry.FirstLevel].FirstRenderer : 0;
			const uint32_t end = entry.LevelCount > 0 ? m_LODLevels[entry.FirstLevel + entry.LevelCount - 1].FirstRenderer + m_LODLevels[entry.FirstLevel + entry.LevelCount - 1].RendererCount : 0;
			for (uint32_t slot = begin; slot < end; slot++)
			{
				const entt::entity renderer = m_LODRenderers[slot];
				if (renderer == entt::null)
					continue;
				const size_t rendererIndex = static_cast<size_t>(entt::to_entity(renderer));
				if (rendererIndex < groupOf.size() && groupOf[rendererIndex] != NoLODGroup && groupOf[rendererIndex] != index)
				{
					m_LODRendererGroups[slot] = groupOf[rendererIndex];
					parents[groupOf[rendererIndex]]++;
					involved[index] = 1;
					involved[groupOf[rendererIndex]] = 1;
					nested = true;
				}
				if (rendererIndex >= listedBy.size())
					listedBy.resize(rendererIndex + 1, NoLODGroup);
				if (listedBy[rendererIndex] == NoLODGroup)
					listedBy[rendererIndex] = index;
				else
					m_LODShared = true;
				if (listedBy[rendererIndex] != index)
				{
					const UUID id = registry.get<IDComponent>(renderer).ID;
					if (m_WarnedLODRenderers.insert(id).second)
					{
						MP_CORE_WARN("'{}' is listed by the LOD groups of '{}' and '{}': it draws only while both show it (list it in one group, or nest the groups)", registry.get<EntityInfoComponent>(renderer).Name,
							registry.get<EntityInfoComponent>(m_LODGroups[listedBy[rendererIndex]].Handle).Name, registry.get<EntityInfoComponent>(entry.Handle).Name);
					}
				}
			}
		}
		// The walk can select every group in passing when each lists only its own descendants, once.
		m_LODInline = !m_LODShared;
		for (uint32_t index = 0; index < m_LODGroups.size() && m_LODInline; index++)
		{
			const LODGroupEntry& entry = m_LODGroups[index];
			for (uint32_t level = entry.FirstLevel; level < entry.FirstLevel + entry.LevelCount && m_LODInline; level++)
			{
				for (uint32_t slot = m_LODLevels[level].FirstRenderer; slot < m_LODLevels[level].FirstRenderer + m_LODLevels[level].RendererCount; slot++)
				{
					if (m_LODRenderers[slot] == entt::null)
						continue;
					bool descendant = false;
					uint32_t depth = 0;
					for (Entity parent = Entity(m_LODRenderers[slot], &scene).GetParent(); parent && depth < 4096; parent = parent.GetParent(), depth++)
					{
						if (parent.GetHandle() == entry.Handle)
						{
							descendant = true;
							break;
						}
					}
					if (!descendant)
					{
						m_LODInline = false;
						break;
					}
				}
			}
		}
		if (!nested)
			return;

		// Enclosing groups before the groups they list (Kahn's order); groups in a cycle of listings follow in
		// storage order.
		std::vector<uint8_t>& placed = m_LODPlaced;
		placed.assign(m_LODGroups.size(), 0);
		for (uint32_t index = 0; index < m_LODGroups.size(); index++)
		{
			if (involved[index] && parents[index] == 0)
			{
				m_LODNestingOrder.push_back(index);
				placed[index] = 1;
			}
		}
		for (size_t next = 0;; next++)
		{
			if (next == m_LODNestingOrder.size())
			{
				// What is left is in cycles: take the first such group in storage order.
				uint32_t cyclic = NoLODGroup;
				for (uint32_t index = 0; index < m_LODGroups.size() && cyclic == NoLODGroup; index++)
				{
					if (involved[index] && !placed[index])
						cyclic = index;
				}
				if (cyclic == NoLODGroup)
					break;
				m_LODNestingOrder.push_back(cyclic);
				placed[cyclic] = 1;
			}
			const LODGroupEntry& entry = m_LODGroups[m_LODNestingOrder[next]];
			for (uint32_t level = entry.FirstLevel; level < entry.FirstLevel + entry.LevelCount; level++)
			{
				for (uint32_t slot = m_LODLevels[level].FirstRenderer; slot < m_LODLevels[level].FirstRenderer + m_LODLevels[level].RendererCount; slot++)
				{
					const uint32_t child = m_LODRendererGroups[slot];
					if (child != NoLODGroup && !placed[child] && --parents[child] == 0)
					{
						m_LODNestingOrder.push_back(child);
						placed[child] = 1;
					}
				}
			}
		}
	}

	bool RenderScene::IsLODCacheCurrent(const Scene& scene)
	{
		if (m_LODStale || m_LODScene != &scene || m_LODSceneID != scene.GetInstanceID() || m_LODGroupVersion != scene.GetLODGroupVersion() || m_LODParentVersion != scene.GetParentVersion())
			return false;
		// Created and destroyed entities since the last look: only those the cache refers to matter.
		const uint64_t end = scene.GetStructureSequence();
		for (uint64_t sequence = m_LODSequence; sequence < end; sequence++)
		{
			const Scene::StructureChange* change = scene.GetStructureChange(sequence);
			if (!change)
				return false; // further behind than the log holds
			if (change->Created)
			{
				if (!m_LODUnresolved.empty() && std::binary_search(m_LODUnresolved.begin(), m_LODUnresolved.end(), change->ID))
					return false;
			}
			else
			{
				const size_t entityIndex = static_cast<size_t>(entt::to_entity(change->Handle));
				if (entityIndex < m_LODReferenced.size() && m_LODReferenced[entityIndex])
					return false;
			}
		}
		m_LODSequence = end;
		return true;
	}

	void RenderScene::MarkLODLevels(uint32_t group, uint32_t selected)
	{
		const LODGroupEntry& entry = m_LODGroups[group];
		const uint32_t stamp = m_LODStamp << 8;
		for (uint32_t level = 0; level < entry.LevelCount; level++)
		{
			const LODLevelEntry& levelEntry = m_LODLevels[entry.FirstLevel + level];
			const uint8_t mark = level == selected ? static_cast<uint8_t>(level + 1) : LODHiddenMark;
			for (uint32_t slot = levelEntry.FirstRenderer; slot < levelEntry.FirstRenderer + levelEntry.RendererCount; slot++)
			{
				const entt::entity renderer = m_LODRenderers[slot];
				if (renderer == entt::null)
					continue;
				m_LODMarks[static_cast<uint32_t>(entt::to_entity(renderer))] = stamp | mark;
				if (mark == LODHiddenMark)
					m_Stats.LODHidden += m_LODRendererCounts[slot];
			}
		}
	}

	void RenderScene::SelectLODInline(Scene& scene, uint32_t group, const LODGroupComponent& component, const glm::mat4& world, bool enclosingHidden, const RenderCamera& camera)
	{
		const LODGroupEntry& entry = m_LODGroups[group];
		m_Stats.LODGroups++;
		if (component.LevelsVersion != entry.LevelsVersion)
		{
			// Levels changed since the cache was built: this group straight from its component, the cache is
			// rebuilt at the next selection.
			m_LODStale = true;
			const uint32_t selected = enclosingHidden ? LODSelection::Culled : LODSelection::SelectLevel(component, world, camera, m_LODQuality);
			for (uint32_t level = 0; level < component.Levels.size(); level++)
			{
				for (UUID id : component.Levels[level].Renderers)
				{
					const Entity renderer = scene.GetEntityByUUID(id);
					if (!renderer)
						continue;
					const uint8_t mark = level == selected ? static_cast<uint8_t>(level + 1) : LODHiddenMark;
					LODMarkSlot(static_cast<uint32_t>(entt::to_entity(renderer.GetHandle()))) = (m_LODStamp << 8) | mark;
					if (mark == LODHiddenMark && (renderer.HasComponent<MeshRendererComponent>() || renderer.HasComponent<SkinnedMeshRendererComponent>()))
						m_Stats.LODHidden++;
				}
			}
			return;
		}
		uint32_t selected = LODSelection::Culled;
		if (!enclosingHidden)
		{
			const float height = component.ForceLOD >= 0 ? 0.0f : LODSelection::ScreenRelativeHeight(component.Size, component.LocalReferencePoint, world, camera) * m_LODQuality.LODBias;
			selected = LODSelection::ChooseLevel(height, std::span<const float>(m_LODThresholds.data() + entry.FirstLevel, entry.LevelCount), component.ForceLOD, m_LODQuality);
		}
		MarkLODLevels(group, selected);
	}

	void RenderScene::ShowLOD(entt::entity renderer, uint8_t mark, uint32_t group)
	{
		if (renderer == entt::null)
			return;
		const uint32_t index = static_cast<uint32_t>(entt::to_entity(renderer));
		const uint8_t current = GetLODMark(index);
		if (current == LODHiddenMark)
			return; // another group hides it: every group that lists a renderer must show it
		LODMarkSlot(index) = (m_LODStamp << 8) | (current == 0 ? mark : std::min(current, mark));
		m_LODShownBy[index] = group;
	}

	uint32_t& RenderScene::LODMarkSlot(uint32_t entityIndex)
	{
		if (entityIndex >= m_LODMarks.size())
		{
			m_LODMarks.resize(static_cast<size_t>(entityIndex) + 1, 0);
			m_LODShownBy.resize(static_cast<size_t>(entityIndex) + 1, 0);
		}
		return m_LODMarks[entityIndex];
	}

	bool RenderScene::HideLOD(entt::entity renderer, uint32_t group)
	{
		if (renderer == entt::null)
			return false;
		const uint32_t index = static_cast<uint32_t>(entt::to_entity(renderer));
		const uint8_t current = GetLODMark(index);
		// Shown by another group, it is hidden; the same group showing it in its selected level keeps it (a
		// renderer listed in several levels of one group).
		if (current == 0 || (current != LODHiddenMark && m_LODShownBy[index] != group))
		{
			LODMarkSlot(index) = (m_LODStamp << 8) | LODHiddenMark;
			return true;
		}
		return false;
	}

	void RenderScene::SelectLODs(Scene& scene, const RenderCamera& camera, const RenderSceneSettings& settings)
	{
		MP_PROFILE_FUNCTION();

		// A new stamp makes every earlier mark void (entity indices are reused); after 2^24 selections the
		// stamps start over on cleared marks.
		m_LODStamp = (m_LODStamp + 1) & 0xFFFFFFu;
		if (m_LODStamp == 0)
		{
			std::fill(m_LODMarks.begin(), m_LODMarks.end(), 0u);
			m_LODStamp = 1;
		}
		m_LODInlineFrame = false;
		const entt::registry& registry = scene.GetRegistry();
		const auto* groups = registry.storage<LODGroupComponent>();
		if (!groups || groups->empty())
			return;
		RenderSettings quality;
		quality.LODBias = settings.LODBias;
		quality.MaximumLODLevel = settings.MaximumLODLevel;
		m_LODQuality = quality;

		// Each group's own level. The flat cache follows the storage; a changed scene, structure or group's
		// levels rebuild it first.
		const auto* worlds = registry.storage<WorldTransformComponent>();
		bool current = IsLODCacheCurrent(scene) && m_LODGroups.size() == groups->size();
		if (!current)
			BuildLODCache(scene);
		if (m_LODMarks.size() < m_LODMarkSize)
		{
			m_LODMarks.resize(m_LODMarkSize, 0);
			m_LODShownBy.resize(m_LODMarkSize, 0);
		}
		if (m_LODInline && m_LODGroups.size() == groups->size())
		{
			// The walk selects each group as it reaches it (SelectLODInline).
			m_LODInlineFrame = true;
			return;
		}
		current = m_LODGroups.size() == groups->size();
		for (int attempt = 0; attempt < 2; attempt++)
		{
			if (!current)
				BuildLODCache(scene);
			m_LODSelected.resize(m_LODGroups.size());
			current = m_LODGroups.size() == groups->size();
			uint32_t index = 0;
			for (const auto [entity, group] : groups->each())
			{
				if (!current)
					break;
				const LODGroupEntry& entry = m_LODGroups[index];
				if (entry.Handle != entity || entry.LevelsVersion != group.LevelsVersion)
				{
					current = false;
					break;
				}
				const WorldTransformComponent* world = TryGet(worlds, entity);
				if (!world || !world->ActiveInHierarchy)
				{
					// An inactive group controls nothing.
					m_LODSelected[index++] = LODInactive;
					continue;
				}
				const float height = group.ForceLOD >= 0 ? 0.0f : LODSelection::ScreenRelativeHeight(group.Size, group.LocalReferencePoint, world->Matrix, camera) * quality.LODBias;
				m_LODSelected[index++] = LODSelection::ChooseLevel(height, std::span<const float>(m_LODThresholds.data() + entry.FirstLevel, entry.LevelCount), group.ForceLOD, quality);
			}
			if (current)
				break;
		}
		if (!current)
			return;

		// Nested groups: a group listed in a level its enclosing group does not show is culled, enclosing groups
		// first so a culled group culls what it lists in turn.
		for (uint32_t index : m_LODNestingOrder)
		{
			const uint32_t selected = m_LODSelected[index];
			if (selected == LODInactive)
				continue;
			const LODGroupEntry& entry = m_LODGroups[index];
			for (uint32_t level = 0; level < entry.LevelCount; level++)
			{
				if (level == selected)
					continue;
				const LODLevelEntry& levelEntry = m_LODLevels[entry.FirstLevel + level];
				for (uint32_t slot = levelEntry.FirstRenderer; slot < levelEntry.FirstRenderer + levelEntry.RendererCount; slot++)
				{
					const uint32_t child = m_LODRendererGroups[slot];
					if (child != NoLODGroup && m_LODSelected[child] != LODInactive)
						m_LODSelected[child] = LODSelection::Culled;
				}
			}
		}

		// The marks. Without renderers listed twice each is marked once: shown with its level or hidden.
		if (!m_LODShared)
		{
			for (uint32_t index = 0; index < m_LODGroups.size(); index++)
			{
				const uint32_t selected = m_LODSelected[index];
				if (selected == LODInactive)
					continue;
				m_Stats.LODGroups++;
				MarkLODLevels(index, selected);
			}
			return;
		}
		// Per group its selected level's renderers shown, then every other level's hidden.
		for (uint32_t index = 0; index < m_LODGroups.size(); index++)
		{
			const uint32_t selected = m_LODSelected[index];
			if (selected == LODInactive)
				continue;
			m_Stats.LODGroups++;
			const LODGroupEntry& entry = m_LODGroups[index];
			if (selected < entry.LevelCount)
			{
				const LODLevelEntry& shown = m_LODLevels[entry.FirstLevel + selected];
				for (uint32_t slot = shown.FirstRenderer; slot < shown.FirstRenderer + shown.RendererCount; slot++)
					ShowLOD(m_LODRenderers[slot], static_cast<uint8_t>(selected + 1), index);
			}
			for (uint32_t level = 0; level < entry.LevelCount; level++)
			{
				if (level == selected)
					continue;
				const LODLevelEntry& hidden = m_LODLevels[entry.FirstLevel + level];
				for (uint32_t slot = hidden.FirstRenderer; slot < hidden.FirstRenderer + hidden.RendererCount; slot++)
				{
					if (HideLOD(m_LODRenderers[slot], index))
						m_Stats.LODHidden += m_LODRendererCounts[slot];
				}
			}
		}
	}

	void RenderScene::AddMeshRenderer(entt::entity entity, const MeshRendererComponent& renderer, const glm::mat4& world, uint32_t order, IRenderResourceProvider& resources, const MaterialOverride* materialOverride)
	{
		const GpuMesh* mesh = LookUpMesh(renderer.Mesh, resources);
		if (!mesh)
		{
			m_Stats.SkippedRenderers++;
			return;
		}
		AddSubmeshes(entity, *mesh, renderer.Materials, world, order, renderer.CastShadows, renderer.ReceiveShadows, resources, materialOverride);
	}

	void RenderScene::AddSkinnedMeshRenderer(Scene& scene, entt::entity entity, UUID uuid, const SkinnedMeshRendererComponent& renderer, const glm::mat4& world, uint32_t order, IRenderResourceProvider& resources, ISkinnedMeshProvider* skinning, const MaterialOverride* materialOverride)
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
			AddSubmeshes(entity, *mesh, renderer.Materials, world, order, renderer.CastShadows, renderer.ReceiveShadows, resources, materialOverride);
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
			AddSubmeshes(entity, *mesh, renderer.Materials, world, order, renderer.CastShadows, renderer.ReceiveShadows, resources, materialOverride);
			return;
		}
		m_SkinningJobs.push_back({ uuid, mesh, instance, jointOffset, jointCount });
		const AABB bounds = posedBounds.IsValid() ? posedBounds : mesh->Bounds.Transformed(world);
		AddSubmeshes(entity, *instance, renderer.Materials, world, order, renderer.CastShadows, renderer.ReceiveShadows, resources, materialOverride, &bounds, skinMirrored.value_or(false));
	}

	void RenderScene::AddSubmeshes(entt::entity entity, const GpuMesh& gpuMesh, std::span<const AssetHandle> materials, const glm::mat4& world, uint32_t order, bool castShadows, bool receiveShadows, IRenderResourceProvider& resources, const MaterialOverride* materialOverride, const AABB* worldBounds, bool skinMirrored)
	{
		const GpuMesh* mesh = &gpuMesh;
		const bool mirrored = glm::determinant(glm::mat3(world)) < 0.0f;
		const bool frontFaceMirrored = mirrored != skinMirrored;
		for (uint32_t index = 0; index < mesh->Submeshes.size(); index++)
		{
			const GpuSubmesh& submesh = mesh->Submeshes[index];
			if (submesh.IndexCount == 0)
				continue;
			const AssetHandle ownHandle = index < materials.size() ? materials[index] : AssetHandle(0);
			const bool overridden = materialOverride && (materialOverride->Slot == MaterialOverride::AllSlots || materialOverride->Slot == index);
			const GpuMaterial* material = LookUpMaterial(overridden ? materialOverride->Material : ownHandle, resources);
			if (!material)
				continue;

			DrawItem item;
			item.Mesh = mesh;
			item.Material = material;
			if (overridden)
				item.OwnMaterial = LookUpMaterial(ownHandle, resources);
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
			if (overridden)
				m_OverriddenItems.push_back(static_cast<uint32_t>(m_DrawItems.size()));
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
