#pragma once

#include "Melaphyre/Animation/AnimationPose.h"
#include "Melaphyre/Animation/AnimatorStateMachine.h"
#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/SceneSystem.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	class AnimationClip;
	class AnimatorController;
	class AssetManagerBase;

	// Plays the Animator components of a running scene (Docs/Design/Animation.md §5): binds the
	// controller's clips to the bone entities by name path, advances the state machine, samples and
	// blends the clips, writes the bones' local transforms and applies root motion. Runs in OnUpdate
	// after the scripts (Unity's order: Update, then the Animator, then LateUpdate). One per running
	// scene (not in Simulate mode). Main thread only.
	class AnimationSystem : public ISceneSystem
	{
	public:
		static constexpr std::string_view Name = "Animation";
		// After the scripts' and plugins' OnUpdate, before physics interpolation and audio.
		static constexpr int32_t Order = 200;

		// Registers the system with SceneSystemRegistry (Engine::Initialize).
		static void Register();
		static void Unregister();

		explicit AnimationSystem(Scene& scene);
		~AnimationSystem() override;

		AnimationSystem(const AnimationSystem&) = delete;
		AnimationSystem& operator=(const AnimationSystem&) = delete;

		void OnRuntimeStop() override;
		void OnUpdate(Timestep timestep) override;
		void OnEntityDestroyed(Entity entity) override;
		void OnComponentRemoved(Entity entity, const ComponentInfo& component) override;
		void OnComponentChanged(Entity entity, const ComponentInfo& component) override;
		void OnEntityParentChanged(Entity entity) override;

		// --- Animator (the entity must have an AnimatorComponent with a loadable controller) ---------
		Result<void> Play(Entity entity, std::string_view state, float normalizedTime);
		Result<void> CrossFade(Entity entity, std::string_view state, float duration, float normalizedTime);
		Result<void> SetFloat(Entity entity, std::string_view name, double value);
		Result<double> GetFloat(Entity entity, std::string_view name);
		Result<void> SetInteger(Entity entity, std::string_view name, int64_t value);
		Result<int64_t> GetInteger(Entity entity, std::string_view name);
		Result<void> SetBool(Entity entity, std::string_view name, bool value);
		Result<bool> GetBool(Entity entity, std::string_view name);
		Result<void> SetTrigger(Entity entity, std::string_view name);
		Result<void> ResetTrigger(Entity entity, std::string_view name);
		Result<std::string> GetCurrentState(Entity entity);
		Result<std::string> GetNextState(Entity entity);
		Result<bool> IsInTransition(Entity entity);
		Result<double> GetNormalizedTime(Entity entity);
		Result<bool> HasState(Entity entity, std::string_view state);
		// The root motion of the last update (zero with RootMotion Off): world-space displacement and the
		// rotation about the entity's up axis.
		glm::vec3 GetDeltaPosition(Entity entity) const;
		glm::quat GetDeltaRotation(Entity entity) const;
		// The state machine of an Animator (null before its first update or without a controller).
		const AnimatorStateMachine* GetStateMachine(Entity entity) const;

		// The first entity named `bone` in the subtree of `animator` (breadth first), or an invalid entity.
		static Entity FindBone(Entity animator, std::string_view bone);
	private:
		enum PropertyBits : uint8_t
		{
			AnimatesTranslation = 1 << 0,
			AnimatesRotation = 1 << 1,
			AnimatesScale = 1 << 2
		};

		// One bound entity.
		struct Slot
		{
			entt::entity Entity = entt::null;
			UUID ID = 0;
			TransformPose Rest;
		};

		// A state's clip and where its channels write.
		struct ClipBinding
		{
			AssetHandle Clip = 0;
			uint64_t Version = 0;
			Ref<AnimationClip> Asset;
			std::vector<int32_t> ChannelSlots; // per channel, a slot index or -1 (unresolved)
			int32_t RootSlot = -1;             // the root-motion node's slot
		};

		struct Instance
		{
			AssetHandle Controller = 0;
			uint64_t ControllerVersion = 0;
			Ref<AnimatorController> ControllerAsset;
			// The asset manager and its generation when the controller and clips were last checked: until
			// either changes, nothing is looked up again.
			const AssetManagerBase* Assets = nullptr;
			uint64_t AssetGeneration = 0;
			std::vector<float> Durations; // per state, reused
			AnimatorStateMachine Machine;
			bool MachineReady = false;
			bool NeedsRebind = true;
			std::vector<ClipBinding> Clips; // per state
			std::vector<Slot> Slots;
			// The bound entities and their ancestors below the Animator: renaming or moving one of these
			// (or any entity now below the Animator) rebinds.
			std::unordered_set<entt::entity> BoundPath;
			std::unordered_map<UUID, TransformPose> RestPoses; // first-seen local pose of every bound entity
			std::vector<uint8_t> Animated;                     // per slot: PropertyBits the active states animate
			std::vector<uint8_t> WrittenLastFrame;             // per slot: PropertyBits written last frame
			std::vector<TransformPose> Pose;                   // the evaluated pose (per slot)
			std::vector<TransformPose> StatePose;              // scratch: one state's pose
			std::vector<TransformPose> Snapshot;               // the frozen source of an interrupted crossfade
			glm::vec3 DeltaPosition = glm::vec3(0.0f);
			glm::quat DeltaRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			// Problems are reported once per instance.
			bool WarnedController = false;
			std::unordered_set<AssetHandle> WarnedClips;
			std::unordered_set<std::string> WarnedPaths;
		};

		Instance* FindInstance(Entity entity);
		const Instance* FindInstance(Entity entity) const;
		// The instance of an entity with an Animator, prepared (controller loaded, bound); errors explain
		// why it cannot be used.
		Result<Instance*> Prepare(Entity entity, std::string_view operation);
		bool PrepareController(Entity entity, Instance& instance);
		void Bind(Entity entity, Instance& instance);
		void UpdateAnimator(Entity entity, Instance& instance, float deltaTime);
		void EvaluateState(const Instance& instance, const AnimatorActiveState& state, std::vector<TransformPose>& pose, std::vector<uint8_t>& animated) const;
		void ApplyRootMotion(Entity entity, Instance& instance, std::span<const AnimatorActiveState> states, float deltaTime);
	private:
		Scene& m_Scene;
		std::unordered_map<entt::entity, Instance> m_Instances;
		std::vector<entt::entity> m_Animators; // reused by OnUpdate
	};

}
