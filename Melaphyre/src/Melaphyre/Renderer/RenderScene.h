#pragma once

#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Renderer/CascadedShadows.h"
#include "Melaphyre/Renderer/RenderCamera.h"
#include "Melaphyre/Renderer/RenderSettings.h"
#include "Melaphyre/Scene/Components.h"

#include "ShaderInterop/LightData.h"
#include "ShaderInterop/SkinningConstants.h"
#include "ShaderInterop/ViewConstants.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	class IRenderResourceProvider;
	class Scene;
	struct GpuMaterial;
	struct GpuMesh;

	// Where extraction gets the vertex buffers a skinned renderer is skinned into (the SceneRenderer's
	// SkinnedMeshCache; Docs/Design/Animation.md §8).
	class ISkinnedMeshProvider
	{
	public:
		virtual ~ISkinnedMeshProvider() = default;

		// The mesh the entity's skinned vertices are written to this frame, or null (the renderer then
		// draws the bind pose).
		virtual const GpuMesh* GetInstance(UUID entity, const GpuMesh& source) = 0;
		// Keeps the entity's instance this frame without skinning into it (a LOD group hides the renderer
		// now; rebuilding its buffers each time the level shows again would allocate at every switch).
		virtual void KeepInstance(UUID entity) = 0;
	};

	// One skinning dispatch: the bind-pose mesh, the instance it is skinned into, and the range of the
	// frame's joint matrices it uses.
	struct SkinningJob
	{
		UUID Entity = 0;
		const GpuMesh* Source = nullptr;
		const GpuMesh* Target = nullptr;
		uint32_t JointOffset = 0;
		uint32_t JointCount = 0;
	};

	// A material drawn in place of a renderer's own in one view (the editor's preview while a material is
	// dragged over an object): in one slot, or in every submesh's. Render-only: the scene and its components
	// are not touched. The slots it replaces are the ones material.assign would set (every submesh's for
	// AllSlots).
	struct MaterialOverride
	{
		static constexpr uint32_t AllSlots = 0xFFFFFFFFu;

		UUID Entity = 0; // the MeshRenderer's or SkinnedMeshRenderer's entity
		AssetHandle Material = 0;
		uint32_t Slot = AllSlots;
	};

	struct RenderSceneSettings
	{
		uint32_t MaxLights = 256;
		uint32_t MaxSpotShadows = 16;
		uint32_t MaxPointShadows = 4;
		uint32_t SpotShadowResolution = 512; // tile size in the atlas
		uint32_t PointShadowResolution = 512;
		bool Shadows = true;
		// Collect icons (lights, cameras, audio sources) and camera frustums (editor overlays).
		bool CollectEditorItems = false;
		// LOD selection (RenderSettings): the multiplier of every group's screen-relative height and the most
		// detailed level drawn.
		float LODBias = 1.0f;
		uint32_t MaximumLODLevel = 0;
		// Materials drawn in place of renderers' own this frame (at most a few: each renderer looks them up).
		std::span<const MaterialOverride> MaterialOverrides;
	};

	// One submesh of one MeshRenderer.
	struct DrawItem
	{
		const GpuMesh* Mesh = nullptr;
		const GpuMaterial* Material = nullptr;
		// The renderer's own material when a material override (the editor's drag preview) replaced it: the
		// editor's picking keeps the faces of both (SceneRenderer::OverridePickPass).
		const GpuMaterial* OwnMaterial = nullptr;
		uint32_t Submesh = 0;
		glm::mat4 World = glm::mat4(1.0f);
		AABB WorldBounds;
		float ViewDepth = 0.0f;  // of the bounds centre along the camera's forward
		uint32_t PickID = 0;     // index + 1 into the pick table (one entry per draw item: entity and submesh)
		uint32_t EntityOrder = 0; // hierarchy order
		uint32_t LODLevel = 0;   // the LOD level + 1 its LOD group shows (0: not in a LOD group)
		entt::entity Entity = entt::null;
		bool Mirrored = false; // the world transform mirrors (normals and tangents follow it)
		// The triangles' winding is mirrored on screen (culling): unlike Mirrored, it includes the
		// mirroring of a skinned mesh's bones.
		bool FrontFaceMirrored = false;
		bool CastShadows = true;
		bool ReceiveShadows = true;
		bool Visible = false; // inside the camera frustum
	};

	// A spot or point light that got a shadow slot.
	struct LocalShadow
	{
		uint32_t LightIndex = 0;  // into the light buffer
		uint32_t ShadowIndex = 0; // into the shadow buffer
		LightType Type = LightType::Spot;
		uint32_t Slot = 0;        // atlas tile (spot) or cube (point)
		glm::vec3 Position = glm::vec3(0.0f);
		float Range = 0.0f;
	};

	struct TextItem
	{
		entt::entity Entity = entt::null;
		glm::mat4 World = glm::mat4(1.0f);
		uint32_t EntityOrder = 0;
		float ViewDepth = 0.0f;
	};

	// An active SpriteRenderer (Renderer2D culls, sorts and batches them).
	struct SpriteItem
	{
		entt::entity Entity = entt::null;
		glm::mat4 World = glm::mat4(1.0f);
		uint32_t EntityOrder = 0;
		float ViewDepth = 0.0f;
	};

	// An active ParticleSystem (ParticleRenderer culls, sorts and draws its simulation).
	struct ParticleItem
	{
		entt::entity Entity = entt::null;
		glm::mat4 World = glm::mat4(1.0f);
		uint32_t EntityOrder = 0;
	};

	enum class EditorIcon : uint8_t
	{
		Light = 0,
		Camera,
		Audio,
		Particles
	};

	struct IconItem
	{
		glm::vec3 Position = glm::vec3(0.0f);
		glm::vec4 Color = glm::vec4(1.0f); // sRGB
		EditorIcon Icon = EditorIcon::Light;
		uint32_t PickID = 0;
		entt::entity Entity = entt::null;
	};

	struct CameraItem
	{
		glm::mat4 World = glm::mat4(1.0f);
		entt::entity Entity = entt::null;
	};

	struct RenderSceneStats
	{
		uint32_t Renderables = 0;   // submeshes of active MeshRenderers with a mesh
		uint32_t Visible = 0;       // after frustum culling
		uint32_t Transparent = 0;
		uint32_t Lights = 0;        // in the light buffer
		uint32_t DroppedLights = 0; // over MaxLights
		uint32_t SkippedRenderers = 0; // invalid transform or missing mesh
		uint32_t SkinnedRenderers = 0; // skinned mesh renderers drawn
		uint32_t LODGroups = 0;        // active LOD groups
		uint32_t LODHidden = 0;        // renderers (MeshRenderer, SkinnedMeshRenderer) LOD groups hid: other levels, culled groups
	};

	// Converts a light to its GPU form (Docs/Design/SceneRenderer.md §3.6, §12.2): colour =
	// pi * linear(Color) * Intensity, direction = the entity's forward (-Z), spot cones as half angles
	// (inner clamped to outer - 0.1 degrees, outer to 89 degrees). The shadow slot is not set.
	Interop::LightData PackLight(const LightComponent& light, const glm::mat4& world);
	// Light priority: luminance(linear colour x intensity) / max(distance^2, 1); directional lights rank first.
	float ComputeLightScore(const LightComponent& light, const glm::mat4& world, const glm::vec3& cameraPosition);

	// Per-frame extraction of a scene for one view (§10): renderables with resolved GPU meshes and
	// materials, frustum culling, draw orders, the light buffer with shadow assignment, and the pick
	// table. Containers keep their capacity between frames. Reads cached world transforms
	// (WorldTransformComponent): update them before extracting. Skinned renderers get their joint matrices
	// (from the bones' world transforms) and posed bounds here; with a `skinning` provider they draw the
	// instance it returns, else their bind pose.
	class RenderScene
	{
	public:
		void Extract(Scene& scene, const RenderCamera& camera, IRenderResourceProvider& resources, const RenderSceneSettings& settings, ISkinnedMeshProvider* skinning = nullptr);
		void Clear();

		std::span<const DrawItem> GetDrawItems() const { return m_DrawItems; }
		// The joint matrices of every skinned renderer this frame and the dispatches that read them.
		std::span<const Interop::SkinMatrix> GetSkinMatrices() const { return m_SkinMatrices; }
		std::span<const SkinningJob> GetSkinningJobs() const { return m_SkinningJobs; }
		// Visible opaque and alpha-masked items, front to back; equal depths keep the hierarchy order (the
		// depth and forward passes batch them, InstanceBatcher).
		std::span<const uint32_t> GetOpaqueFrontToBack() const { return m_OpaqueFrontToBack; }
		// Visible blended items, back to front; ties keep the hierarchy order.
		std::span<const uint32_t> GetTransparentBackToFront() const { return m_Transparent; }
		// Every shadow-casting item (visible or not).
		std::span<const uint32_t> GetShadowCasters() const { return m_ShadowCasters; }
		const AABB& GetShadowCasterBounds() const { return m_ShadowCasterBounds; }

		std::span<const Interop::LightData> GetLights() const { return m_Lights; }
		// Index into GetLights() of the directional light with cascaded shadows, or NoShadowedLight.
		uint32_t GetShadowedDirectionalLight() const { return m_ShadowedDirectionalLight; }
		std::span<const LocalShadow> GetLocalShadows() const { return m_LocalShadows; }
		std::span<const Interop::ShadowData> GetShadowData() const { return m_ShadowData; }

		std::span<const TextItem> GetTextItems() const { return m_TextItems; }
		std::span<const SpriteItem> GetSpriteItems() const { return m_SpriteItems; }
		std::span<const ParticleItem> GetParticleItems() const { return m_ParticleItems; }
		std::span<const IconItem> GetIconItems() const { return m_IconItems; }
		std::span<const CameraItem> GetCameraItems() const { return m_CameraItems; }
		// UUID of PickID i + 1.
		std::span<const UUID> GetPickTable() const { return m_PickTable; }
		// The submesh (material slot) of PickID i + 1; NoPickSubmesh for icons.
		std::span<const uint32_t> GetPickSubmeshes() const { return m_PickSubmeshes; }
		static constexpr uint32_t NoPickSubmesh = 0xFFFFFFFFu;
		// The draw items drawn with a material override this frame.
		std::span<const uint32_t> GetOverriddenItems() const { return m_OverriddenItems; }
		// The first active sky light, post-process settings and fog in hierarchy order (null: none).
		const SkyLightComponent* GetSkyLight() const { return m_HasSkyLight ? &m_SkyLight : nullptr; }
		const PostProcessComponent* GetPostProcess() const { return m_HasPostProcess ? &m_PostProcess : nullptr; }
		const FogComponent* GetFog() const { return m_HasFog ? &m_Fog : nullptr; }

		const RenderSceneStats& GetStats() const { return m_Stats; }
		// How often the LOD groups were flattened (tests check that unrelated changes keep them).
		uint32_t GetLODCacheBuilds() const { return m_LODCacheBuilds; }
	private:
		struct LightCandidate
		{
			Interop::LightData Data;
			float Score = 0.0f;
			float Brightness = 0.0f; // for the shadowed directional light
			uint32_t Order = 0;
			LightType Type = LightType::Directional;
			bool CastShadows = false;
			float OuterCone = 0.0f;
		};

		uint32_t AddPickEntry(UUID uuid, uint32_t submesh);
		// The provider's mesh and material, remembered for the next renderer: repeated objects use the same
		// ones, and the lookups are hash-map searches (pointers stay valid for the frame).
		const GpuMesh* LookUpMesh(AssetHandle handle, IRenderResourceProvider& resources);
		const GpuMaterial* LookUpMaterial(AssetHandle handle, IRenderResourceProvider& resources);
		// The renderers' submeshes, with `materialOverride` (or null) in place of their materials.
		void AddMeshRenderer(entt::entity entity, const MeshRendererComponent& renderer, const glm::mat4& world, uint32_t order, IRenderResourceProvider& resources, const MaterialOverride* materialOverride);
		void AddSkinnedMeshRenderer(Scene& scene, entt::entity entity, UUID uuid, const SkinnedMeshRendererComponent& renderer, const glm::mat4& world, uint32_t order, IRenderResourceProvider& resources, ISkinnedMeshProvider* skinning, const MaterialOverride* materialOverride);
		// One draw item per submesh; `worldBounds` (posed skinned meshes) replaces the submeshes' bounds.
		// `skinMirrored`: the vertices were mirrored before `world` applies (pre-skinned by bones whose
		// skin matrices mirror), which flips the winding but not the normals' transform.
		void AddSubmeshes(entt::entity entity, const GpuMesh& mesh, std::span<const AssetHandle> materials, const glm::mat4& world, uint32_t order, bool castShadows, bool receiveShadows, IRenderResourceProvider& resources, const MaterialOverride* materialOverride, const AABB* worldBounds = nullptr, bool skinMirrored = false);
		void SelectLights(const RenderSceneSettings& settings);
		// Chooses the level of every active LOD group for the camera (nested groups culled while an enclosing
		// group hides them) and marks the renderers each group hides and the level of those it shows
		// (m_LODMarks): a renderer draws only when every group that lists it shows it.
		void SelectLODs(Scene& scene, const RenderCamera& camera, const RenderSceneSettings& settings);
		// Flattens the scene's LOD groups (m_LODGroups, in the LODGroup storage's order): every level's
		// threshold and renderer handles, the nested groups and the order to cull them in.
		void BuildLODCache(Scene& scene);
		// Whether the flattened groups still describe `scene`: the same scene, LOD groups and parents, and no
		// entity created or destroyed since that the cache refers to (listed renderers, groups, IDs listed but
		// missing). Reads the scene's change log since the last call.
		bool IsLODCacheCurrent(const Scene& scene);
		// Marks one group's renderers for its selected level (no renderer listed twice): shown or hidden.
		void MarkLODLevels(uint32_t group, uint32_t selected);
		// The walk's selection of a group whose renderers are all its descendants (m_LODInline): with its
		// world matrix at hand, right before its renderers are visited; culled when an enclosing group hid it.
		void SelectLODInline(Scene& scene, uint32_t group, const LODGroupComponent& component, const glm::mat4& world, bool enclosingHidden, const RenderCamera& camera);
		void ShowLOD(entt::entity renderer, uint8_t mark, uint32_t group);
		// Returns whether the renderer became hidden now (each hidden renderer is counted once).
		bool HideLOD(entt::entity renderer, uint32_t group);
		void BuildDrawOrders(const RenderCamera& camera);
	private:
		std::vector<DrawItem> m_DrawItems;
		std::vector<uint32_t> m_OpaqueFrontToBack;
		std::vector<uint32_t> m_Transparent;
		std::vector<uint32_t> m_ShadowCasters;
		AABB m_ShadowCasterBounds;

		std::vector<LightCandidate> m_LightCandidates;
		std::vector<uint32_t> m_LightOrder;
		std::vector<Interop::LightData> m_Lights;
		uint32_t m_ShadowedDirectionalLight = 0xFFFFFFFFu;
		std::vector<LocalShadow> m_LocalShadows;
		std::vector<Interop::ShadowData> m_ShadowData;

		std::vector<TextItem> m_TextItems;
		std::vector<SpriteItem> m_SpriteItems;
		std::vector<ParticleItem> m_ParticleItems;
		std::vector<IconItem> m_IconItems;
		std::vector<CameraItem> m_CameraItems;
		std::vector<UUID> m_PickTable;
		std::vector<uint32_t> m_PickSubmeshes;
		std::vector<uint32_t> m_OverriddenItems;
		std::vector<Interop::SkinMatrix> m_SkinMatrices;
		std::vector<SkinningJob> m_SkinningJobs;
		SkyLightComponent m_SkyLight;
		PostProcessComponent m_PostProcess;
		FogComponent m_Fog;
		bool m_HasSkyLight = false;
		bool m_HasPostProcess = false;
		bool m_HasFog = false;

		std::vector<uint8_t> m_ActiveNodes; // per hierarchy node: active in the hierarchy
		// Per entity index (entt::to_entity): the selection's stamp in the high 24 bits and the mark in the low 8:
		// LODHiddenMark hidden by a group, else the level + 1 it shows, with the group that showed it last
		// (m_LODShownBy). A mark with another stamp is from an earlier selection (none): nothing is reset.
		static constexpr uint8_t LODHiddenMark = 0xFF;
		std::vector<uint32_t> m_LODMarks;
		std::vector<uint32_t> m_LODShownBy;
		uint32_t m_LODStamp = 0;

		uint8_t GetLODMark(uint32_t entityIndex) const
		{
			const uint32_t value = entityIndex < m_LODMarks.size() ? m_LODMarks[entityIndex] : 0;
			return (value >> 8) == m_LODStamp ? static_cast<uint8_t>(value & 0xFF) : 0;
		}
		uint32_t& LODMarkSlot(uint32_t entityIndex);
		// The LOD groups flattened (Docs/Design/Instancing.md §5.3): resolving every renderer's ID and reading
		// every level's vectors each frame cost more than the selection itself in fields of thousands of
		// groups. Rebuilt only when a change touches what it refers to (IsLODCacheCurrent) or a group's
		// LevelsVersion changes; components are looked up by handle each frame, so an unrelated entity's
		// destruction (which moves components in their storages) keeps it.
		struct LODGroupEntry
		{
			entt::entity Handle = entt::null;
			uint64_t LevelsVersion = 0;
			uint32_t FirstLevel = 0;
			uint32_t LevelCount = 0;
		};
		struct LODLevelEntry
		{
			uint32_t FirstRenderer = 0;
			uint32_t RendererCount = 0;
		};
		static constexpr uint32_t NoLODGroup = UINT32_MAX;
		static constexpr uint32_t LODInactive = UINT32_MAX - 1; // m_LODSelected: the group is inactive (LODSelection::Culled is UINT32_MAX)
		const Scene* m_LODScene = nullptr;
		uint64_t m_LODSceneID = 0;
		uint64_t m_LODGroupVersion = 0;
		uint64_t m_LODParentVersion = 0;
		uint64_t m_LODSequence = 0;                   // the scene's change log read up to here
		bool m_LODStale = true;                       // a group's levels changed during the walk: rebuild next time
		uint32_t m_LODCacheBuilds = 0;
		std::vector<uint8_t> m_LODReferenced;         // per entity index: a listed entity or a group
		std::vector<UUID> m_LODUnresolved;            // listed IDs with no entity, sorted
		// Scratch of BuildLODCache, kept so a rebuild allocates nothing once grown.
		std::vector<uint32_t> m_LODListedBy;
		std::vector<uint32_t> m_LODParentCounts;
		std::vector<uint8_t> m_LODInvolved;
		std::vector<uint8_t> m_LODPlaced;
		std::vector<LODGroupEntry> m_LODGroups;
		std::vector<LODLevelEntry> m_LODLevels;
		std::vector<float> m_LODThresholds;           // per level
		std::vector<entt::entity> m_LODRenderers;     // per level, its renderers (null: not in the scene)
		std::vector<uint32_t> m_LODRendererGroups;    // per renderer: the group it is (nested), or NoLODGroup
		std::vector<uint8_t> m_LODRendererCounts;     // per renderer: 1 when it has a MeshRenderer or SkinnedMeshRenderer
		bool m_LODShared = false;                     // an entity is listed twice (by one group or two)
		// Every group lists only its own descendants and none twice: the walk selects each group when it reaches
		// it (no separate pass over the groups' transforms); m_LODInlineFrame is this extraction's choice.
		bool m_LODInline = false;
		bool m_LODInlineFrame = false;
		std::vector<uint32_t> m_LODGroupOf;           // per entity index: its group, or NoLODGroup
		// Per entity index: the extraction's stamp when the entity has a component extracted besides its
		// renderers (a light, text, sprite, particles, an icon), so a hidden renderer is checked with one read.
		std::vector<uint32_t> m_ExtractsMore;
		uint32_t m_ExtractStamp = 0;
		RenderSettings m_LODQuality;
		size_t m_LODMarkSize = 0;                     // the highest listed entity index + 1
		std::vector<uint32_t> m_LODNestingOrder;      // groups in nesting relations, enclosing groups first
		std::vector<uint32_t> m_LODSelected;          // per group: this frame's level, Culled, or LODInactive
		std::unordered_set<UUID> m_WarnedLODRenderers;
		std::vector<std::pair<uint64_t, uint32_t>> m_SortKeys;
		std::vector<uint64_t> m_DepthKeys;
		std::vector<uint64_t> m_KeyScratch;
		std::vector<uint32_t> m_IndexScratch;
		struct MeshLookup
		{
			AssetHandle Handle = 0;
			const GpuMesh* Mesh = nullptr;
			bool Valid = false;
		};
		struct MaterialLookup
		{
			AssetHandle Handle = 0;
			const GpuMaterial* Material = nullptr;
			bool Valid = false;
		};
		MeshLookup m_LastMesh;
		MaterialLookup m_LastMaterial;
		std::unordered_set<UUID> m_WarnedEntities;
		std::unordered_set<UUID> m_WarnedSkins;
		bool m_WarnedLightLimit = false;
		Frustum m_Frustum;
		RenderSceneStats m_Stats;
	};

}
