#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Reflection/Value.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <vector>

// Every component of the engine (Docs/Architecture.md §4.6). Components are plain data with
// defaults; behaviour lives in systems. The serialized field names are registered in
// Scene/Registration/*.cpp; keep both in sync with the Architecture table.

namespace Melaphyre {

	// --- Always present ------------------------------------------------------------------------

	struct IDComponent
	{
		UUID ID;
	};

	struct EntityInfoComponent
	{
		std::string Name = "Entity";
		std::string Tag = "Untagged";
		uint32_t Layer = 0;  // 0..31: physics collision filtering and camera culling
		bool Active = true;  // activeSelf; IsActiveInHierarchy() also checks the ancestors
	};

	struct RelationshipComponent
	{
		UUID Parent = 0;            // 0: a root entity
		std::vector<UUID> Children; // in sibling order
	};

	// Local transform. Rotation is the authoritative quaternion; the Euler hint remembers the Euler
	// angles that produced it so the inspector and the scene files show what was entered (90, 0, 0
	// rather than an equivalent decomposition) and saving is stable.
	struct TransformComponent
	{
		glm::vec3 Translation = glm::vec3(0.0f);
		glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		glm::vec3 Scale = glm::vec3(1.0f);

		glm::mat4 GetLocalMatrix() const;

		// Euler angles in degrees: the hint when it still describes Rotation, else a decomposition.
		glm::vec3 GetRotationEuler() const;
		void SetRotationEuler(const glm::vec3& degrees);
		void SetRotation(const glm::quat& rotation);
	private:
		glm::vec3 m_RotationEulerHint = glm::vec3(0.0f);
		glm::quat m_RotationHintSource = glm::quat(1.0f, 0.0f, 0.0f, 0.0f); // Rotation the hint describes
	};

	// The cached world matrix (runtime only, recomputed by Scene::UpdateWorldTransforms()) and the
	// active-in-hierarchy state the scene last reported (ISceneSystem::OnEntityActiveChanged).
	struct WorldTransformComponent
	{
		glm::mat4 Matrix = glm::mat4(1.0f);
		bool ActiveInHierarchy = true;

		// Code that writes Matrix itself (the edit-mode animation preview) calls this, so the next
		// UpdateWorldTransforms() recomputes it from the local transform again.
		void Invalidate() { m_Composed = false; }
	private:
		friend class Scene;
		// What Matrix was composed from: UpdateWorldTransforms() keeps the matrices of entities whose local
		// transform and parent are the ones of the last update, under parents whose matrices it kept too.
		glm::vec3 m_Translation = glm::vec3(0.0f);
		glm::quat m_Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		glm::vec3 m_Scale = glm::vec3(1.0f);
		UUID m_Parent = 0;
		bool m_Composed = false;
	};

	// --- Rendering ------------------------------------------------------------------------------

	enum class ProjectionType
	{
		Perspective = 0,
		Orthographic
	};

	enum class CameraClearMode
	{
		Skybox = 0,
		SolidColor
	};

	struct CameraComponent
	{
		bool Primary = true;
		ProjectionType Projection = ProjectionType::Perspective;
		float FieldOfView = 60.0f;     // vertical, degrees
		float OrthographicSize = 5.0f; // half of the view height, world units
		float NearClip = 0.1f;
		float FarClip = 1000.0f;
		CameraClearMode ClearMode = CameraClearMode::Skybox;
		glm::vec4 BackgroundColor = glm::vec4(0.19f, 0.30f, 0.47f, 1.0f);
		int32_t Depth = 0; // among primary cameras the highest depth renders the Game view
	};

	enum class LightType
	{
		Directional = 0,
		Point,
		Spot
	};

	struct LightComponent
	{
		LightType Type = LightType::Directional;
		glm::vec3 Color = glm::vec3(1.0f);
		float Intensity = 1.0f;
		float Range = 10.0f;
		float InnerConeAngle = 25.0f; // degrees
		float OuterConeAngle = 35.0f; // degrees
		bool CastShadows = true;
		float ShadowSoftness = 1.0f; // light size for PCSS
		float ShadowBias = 0.002f;
		float ShadowNormalBias = 0.02f;
	};

	struct MeshRendererComponent
	{
		AssetHandle Mesh = 0;
		std::vector<AssetHandle> Materials; // one per submesh; 0 or a missing slot = default material
		bool CastShadows = true;
		bool ReceiveShadows = true;
	};

	// A mesh deformed by bones (Docs/Design/Animation.md §2.2): the entity of each skeleton joint moves
	// the vertices weighted to it. The renderer skins it every frame, in edit mode too; its own transform
	// cancels out (glTF semantics), so only the bones place it.
	struct SkinnedMeshRendererComponent
	{
		AssetHandle Mesh = 0;               // a mesh with joint weights
		AssetHandle Skeleton = 0;           // the inverse bind matrices, one per joint
		std::vector<AssetHandle> Materials; // one per submesh; 0 or a missing slot = default material
		std::vector<UUID> Bones;            // the entity of each skeleton joint (0 or missing: bind pose)
		bool CastShadows = true;
		bool ReceiveShadows = true;
	};

	// One level of a LOD group (Docs/Design/Instancing.md §5): the renderers it shows, and the group's
	// screen-relative height below which the next level takes over.
	struct LODLevel
	{
		float ScreenRelativeHeight = 0.5f; // 0 to 1: the group's height on screen over the view's height
		// Entities whose MeshRenderer or SkinnedMeshRenderer this level shows, and nested LOD groups, which are
		// culled while this level is hidden.
		std::vector<UUID> Renderers;
	};

	// A process-wide counter for LODGroupComponent::LevelsVersion (never 0).
	uint64_t NextLODLevelsVersion();

	// Shows one level of detail of an object at a time, chosen per view by its size on screen (Unity's
	// LODGroup): level i while the group's screen-relative height (times Graphics.lodBias) is at least
	// Levels[i].ScreenRelativeHeight, nothing below the last level's (culled). Renderers no level lists are
	// not affected. Shadows use the level the view shows.
	struct LODGroupComponent
	{
		static constexpr uint32_t MaxLevels = 8;

		// The most detailed first.
		std::vector<LODLevel> Levels;
		// The object's centre and largest extent in the entity's space (RecalculateBounds sets them).
		glm::vec3 LocalReferencePoint = glm::vec3(0.0f);
		float Size = 1.0f;
		// -1: chosen by size on screen; else always this level (past the last: none).
		int32_t ForceLOD = -1;
		// Changes with Levels (not serialized): the renderer keeps the groups' renderer lists flattened and
		// rebuilds them when it changes. The Levels setter of scripts, commands and files sets it; C++ code that
		// edits Levels in place calls MarkLevelsChanged().
		uint64_t LevelsVersion = NextLODLevelsVersion();

		void MarkLevelsChanged() { LevelsVersion = NextLODLevelsVersion(); }
	};

	// --- Animation ------------------------------------------------------------------------------

	enum class AnimatorRootMotion
	{
		Off = 0, // the root bone keeps its animated motion
		Apply,   // the root bone stays on the entity, whose CharacterController (or transform) moves instead
		Manual   // the root bone stays on the entity; scripts read the motion (GetDeltaPosition/GetDeltaRotation)
	};

	enum class AnimatorUpdateMode
	{
		Normal = 0, // scaled time
		UnscaledTime
	};

	// Plays an animator controller (states, parameters, transitions) on the entity's subtree
	// (Docs/Design/Animation.md §5). Runs while the scene plays.
	struct AnimatorComponent
	{
		AssetHandle Controller = 0;
		float Speed = 1.0f; // multiplies every state's speed
		AnimatorRootMotion RootMotion = AnimatorRootMotion::Off;
		AnimatorUpdateMode UpdateMode = AnimatorUpdateMode::Normal;
	};

	struct SkyLightComponent
	{
		AssetHandle Environment = 0; // an HDR texture; 0 = no image-based lighting
		float Intensity = 1.0f;
		float Rotation = 0.0f; // degrees about +Y
		bool ShowSkybox = true;
		float SkyboxBlur = 0.0f; // 0..1
	};

	// Fog over the whole scene (Docs/Design/SceneRenderer.md §14.4): the first active one in hierarchy order
	// applies. Its entity's place does not matter.
	struct FogComponent
	{
		glm::vec3 Color = glm::vec3(0.62f, 0.7f, 0.78f); // sRGB
		float Intensity = 1.0f;     // multiplies the colour, for skies brighter than white
		float Density = 0.02f;      // per metre, at and below Height
		float Height = 0.0f;        // world Y above which the fog thins out
		float HeightFalloff = 0.1f; // per metre above Height; 0 = as dense everywhere
		float StartDistance = 0.0f; // metres in front of the camera without fog
		float MaxOpacity = 1.0f;    // 0..1
		float SkyOpacity = 1.0f;    // 0..1: how much of the fog covers the skybox
	};

	enum class TonemapperType
	{
		ACES = 0,
		AgX,
		PBRNeutral,
		Reinhard,
		None
	};

	struct PostProcessComponent
	{
		float Exposure = 0.0f; // EV compensation
		bool AutoExposure = false;
		TonemapperType Tonemapper = TonemapperType::ACES;
		bool BloomEnabled = true;
		float BloomIntensity = 0.04f;
		float BloomThreshold = 1.0f;
		bool SSAOEnabled = true;
		float SSAORadius = 0.5f;
		float SSAOIntensity = 1.0f;
		bool FXAAEnabled = true;
		float Gamma = 2.2f;
	};

	enum class SpriteDrawMode
	{
		Simple = 0, // the sprite at its own size (pixels / PixelsPerUnit)
		Sliced      // 9-sliced to Size
	};

	// A 2D image in the entity's local XY plane, facing +Z (Docs/Design/UI.md §4.4). Unlit, blended, drawn
	// after the transparent meshes in SortingLayer, OrderInLayer, then back-to-front order.
	struct SpriteRendererComponent
	{
		AssetHandle Sprite = 0;
		glm::vec4 Color = glm::vec4(1.0f); // tint, sRGB
		bool FlipX = false;                // mirrors the image about the pivot
		bool FlipY = false;
		SpriteDrawMode DrawMode = SpriteDrawMode::Simple;
		glm::vec2 Size = glm::vec2(1.0f); // world units (Sliced)
		int32_t SortingLayer = 0;         // lower layers draw first
		int32_t OrderInLayer = 0;         // within a layer, lower orders draw first
	};

	// --- Physics --------------------------------------------------------------------------------

	struct RigidbodyComponent
	{
		float Mass = 1.0f;
		float LinearDamping = 0.05f;
		float AngularDamping = 0.05f;
		bool UseGravity = true;
		bool IsKinematic = false;
		bool Interpolate = true;
		bool ContinuousCollision = false;
		glm::bvec3 FreezePosition = glm::bvec3(false);
		glm::bvec3 FreezeRotation = glm::bvec3(false);
	};

	struct BoxColliderComponent
	{
		glm::vec3 Size = glm::vec3(1.0f);
		glm::vec3 Center = glm::vec3(0.0f);
		bool IsTrigger = false;
		float Friction = 0.6f;
		float Restitution = 0.0f;
	};

	struct SphereColliderComponent
	{
		float Radius = 0.5f;
		glm::vec3 Center = glm::vec3(0.0f);
		bool IsTrigger = false;
		float Friction = 0.6f;
		float Restitution = 0.0f;
	};

	struct CapsuleColliderComponent
	{
		float Radius = 0.5f;
		float Height = 2.0f; // total height along local Y, including the caps
		glm::vec3 Center = glm::vec3(0.0f);
		bool IsTrigger = false;
		float Friction = 0.6f;
		float Restitution = 0.0f;
	};

	struct MeshColliderComponent
	{
		AssetHandle Mesh = 0; // 0: the MeshRenderer's mesh
		bool Convex = false;  // non-convex meshes only on static or kinematic bodies
		bool IsTrigger = false;
		float Friction = 0.6f;
		float Restitution = 0.0f;
	};

	struct CharacterControllerComponent
	{
		float Height = 2.0f;
		float Radius = 0.5f;
		float StepHeight = 0.3f;
		float SlopeLimit = 45.0f; // degrees
		glm::vec3 Center = glm::vec3(0.0f);
		bool RideMovingGround = true; // Move carries the character along with what it stands on
	};

	// --- Audio ----------------------------------------------------------------------------------

	enum class AudioRolloff
	{
		Logarithmic = 0,
		Linear
	};

	struct AudioSourceComponent
	{
		AssetHandle Clip = 0;
		float Volume = 1.0f;
		float Pitch = 1.0f;
		bool Loop = false;
		bool PlayOnAwake = true;
		bool Spatial = true;
		float MinDistance = 1.0f;
		float MaxDistance = 50.0f;
		AudioRolloff Rolloff = AudioRolloff::Logarithmic;
		float DopplerLevel = 1.0f; // 0 disables the pitch shift from relative motion
		// The mixer bus the source plays on (AudioMixer, the project's Audio settings); "" = Master.
		std::string OutputBus;
	};

	// The first active listener hears the scene; without one the primary camera does.
	struct AudioListenerComponent
	{
		float Volume = 1.0f;
	};

	// --- Scripting ------------------------------------------------------------------------------

	struct ScriptEntry
	{
		AssetHandle Script = 0;
		bool Enabled = true;
		Value Properties = Value::Map(); // overrides of the script's declared properties
	};

	struct ScriptComponent
	{
		std::vector<ScriptEntry> Scripts;
	};

	// --- UI -------------------------------------------------------------------------------------

	enum class TextSpace
	{
		Screen = 0,
		World
	};

	enum class TextAnchor
	{
		TopLeft = 0,
		TopCenter,
		TopRight,
		MiddleLeft,
		Center,
		MiddleRight,
		BottomLeft,
		BottomCenter,
		BottomRight
	};

	enum class TextAlignment
	{
		Left = 0,
		Center,
		Right
	};

	enum class TextVerticalAlignment
	{
		Top = 0,
		Middle,
		Bottom
	};

	// Screen text (Space, Anchor, Offset), world text, or UI text: on an entity with a RectTransform the
	// text is laid out inside the element's rect by its canvas (Docs/Design/UI.md §7.2).
	struct TextRendererComponent
	{
		std::string Text;
		AssetHandle Font = 0; // 0: the built-in Inter font
		float FontSize = 32.0f; // pixels in Screen space; canvas units in UI text; 100 units per world unit in World space
		glm::vec4 Color = glm::vec4(1.0f);
		TextSpace Space = TextSpace::Screen;
		TextAnchor Anchor = TextAnchor::TopLeft;
		glm::vec2 Offset = glm::vec2(0.0f); // pixels from the anchor (Screen space)
		TextAlignment Alignment = TextAlignment::Left;
		// UI text: where the lines sit in the rect, and whether they break at its width.
		TextVerticalAlignment VerticalAlignment = TextVerticalAlignment::Top;
		bool Wrap = true;
	};

	// --- Prefabs --------------------------------------------------------------------------------

	struct PrefabInstanceComponent
	{
		AssetHandle Prefab = 0;
		UUID SourceEntity = 0; // the entity in the prefab this one was instantiated from
		// What this entity has of its own, as the scene file recorded it (PrefabInstance.h; refreshed when
		// the scene is saved, not while it is edited). "*": not recorded, everything.
		std::vector<std::string> Overrides = { "*" };
	};

}
