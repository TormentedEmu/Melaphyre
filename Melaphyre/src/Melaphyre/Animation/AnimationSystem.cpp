#include "mppch.h"
#include "AnimationSystem.h"

#include "Melaphyre/Animation/AnimationSampler.h"
#include "Melaphyre/Asset/AnimationClip.h"
#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/gtc/constants.hpp>

namespace Melaphyre {

	namespace {

		constexpr glm::vec3 Up = glm::vec3(0.0f, 1.0f, 0.0f);

		Scope<ISceneSystem> CreateAnimationSystem(Scene& scene)
		{
			return CreateScope<AnimationSystem>(scene);
		}

		TransformPose PoseOf(const TransformComponent& transform)
		{
			return { transform.Translation, transform.Rotation, transform.Scale };
		}

		uint8_t PropertyBit(AnimationProperty property)
		{
			return static_cast<uint8_t>(1u << static_cast<uint32_t>(property));
		}

		// The child of `parent` named `name` (the first in sibling order), or an invalid entity.
		Entity FindChild(Scene& scene, Entity parent, std::string_view name)
		{
			for (UUID child : parent.GetComponent<RelationshipComponent>().Children)
			{
				Entity entity = scene.GetEntityByUUID(child);
				if (entity && entity.GetName() == name)
					return entity;
			}
			return {};
		}

		// The rotation of an affine matrix's upper 3x3 (scale removed); identity when degenerate.
		glm::quat RotationOf(const glm::mat3& matrix)
		{
			glm::mat3 axes = matrix;
			for (int i = 0; i < 3; i++)
			{
				const float length = glm::length(axes[i]);
				if (!(length > 1e-12f) || !std::isfinite(length))
					return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
				axes[i] /= length;
			}
			if (glm::determinant(axes) < 0.0f)
				axes[0] = -axes[0];
			return glm::normalize(glm::quat_cast(axes));
		}

		// An asset's reference text for messages, or its handle when the manager does not know it.
		std::string DescribeAsset(AssetHandle handle)
		{
			const std::string reference = AssetManager::GetActive().GetReferenceText(handle);
			return reference.empty() ? fmt::format("{}", static_cast<uint64_t>(handle)) : reference;
		}

		float WrapAngle(float radians)
		{
			while (radians > glm::pi<float>())
				radians -= glm::two_pi<float>();
			while (radians < -glm::pi<float>())
				radians += glm::two_pi<float>();
			return radians;
		}

		// The root-motion node's parent space relative to the Animator's entity (Docs/Design/Animation.md
		// §6): motion is measured and pinned in the Animator's space.
		struct RootSpace
		{
			glm::mat3 ToAnimator = glm::mat3(1.0f);
			glm::mat3 FromAnimator = glm::mat3(1.0f);
			glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		};

		RootSpace ComputeRootSpace(Scene& scene, Entity animator, Entity root)
		{
			RootSpace space;
			const Entity parent = root ? root.GetParent() : Entity();
			if (!parent || parent == animator)
				return space;
			const glm::mat4 relative = glm::inverse(scene.GetWorldTransform(animator)) * scene.GetWorldTransform(parent);
			const glm::mat3 linear(relative);
			if (std::abs(glm::determinant(linear)) < 1e-12f || !std::isfinite(glm::determinant(linear)))
				return space;
			space.ToAnimator = linear;
			space.FromAnimator = glm::inverse(linear);
			space.Rotation = RotationOf(linear);
			return space;
		}

		glm::vec3 Horizontal(const glm::vec3& vector)
		{
			return glm::vec3(vector.x, 0.0f, vector.z);
		}

		// The motion of a channel's vector between two state times (seconds, not wrapped), across loops.
		glm::vec3 Displacement(const AnimationChannel& channel, float previous, float current, float duration, bool loop)
		{
			if (!(duration > 0.0f))
				return glm::vec3(0.0f);
			if (!loop)
				return AnimationSampler::SampleVector(channel, std::clamp(current, 0.0f, duration)) - AnimationSampler::SampleVector(channel, std::clamp(previous, 0.0f, duration));
			const float wraps = std::floor(current / duration) - std::floor(previous / duration);
			const glm::vec3 cycle = AnimationSampler::SampleVector(channel, duration) - AnimationSampler::SampleVector(channel, 0.0f);
			return AnimationSampler::SampleVector(channel, AnimationSampler::ClipTime(current, duration, true)) - AnimationSampler::SampleVector(channel, AnimationSampler::ClipTime(previous, duration, true)) + cycle * wraps;
		}

		float YawIn(const RootSpace& space, const AnimationChannel& channel, float time)
		{
			return AnimationMath::YawAngle(space.Rotation * AnimationSampler::SampleRotation(channel, time));
		}

		// The rotation about the Animator's up axis between two state times, across loops.
		float YawChange(const RootSpace& space, const AnimationChannel& channel, float previous, float current, float duration, bool loop)
		{
			if (!(duration > 0.0f))
				return 0.0f;
			if (!loop)
				return WrapAngle(YawIn(space, channel, std::clamp(current, 0.0f, duration)) - YawIn(space, channel, std::clamp(previous, 0.0f, duration)));
			const float wraps = std::floor(current / duration) - std::floor(previous / duration);
			const float cycle = WrapAngle(YawIn(space, channel, duration) - YawIn(space, channel, 0.0f));
			const float within = WrapAngle(YawIn(space, channel, AnimationSampler::ClipTime(current, duration, true)) - YawIn(space, channel, AnimationSampler::ClipTime(previous, duration, true)));
			return within + cycle * wraps;
		}

	}

	void AnimationSystem::Register()
	{
		SceneSystemDescriptor descriptor;
		descriptor.Name = std::string(Name);
		descriptor.Order = Order;
		descriptor.RunsInSimulation = false;
		descriptor.Create = CreateAnimationSystem;
		SceneSystemRegistry::Register(std::move(descriptor));
	}

	void AnimationSystem::Unregister()
	{
		SceneSystemRegistry::Unregister(Name);
	}

	AnimationSystem::AnimationSystem(Scene& scene)
		: m_Scene(scene)
	{
	}

	AnimationSystem::~AnimationSystem() = default;

	void AnimationSystem::OnRuntimeStop()
	{
		m_Instances.clear();
	}

	void AnimationSystem::OnEntityDestroyed(Entity entity)
	{
		m_Instances.erase(entity.GetHandle());
	}

	void AnimationSystem::OnComponentRemoved(Entity entity, const ComponentInfo& component)
	{
		if (component.TypeID == entt::type_hash<AnimatorComponent>::value())
			m_Instances.erase(entity.GetHandle());
	}

	void AnimationSystem::OnComponentChanged(Entity entity, const ComponentInfo& component)
	{
		// A new controller is picked up by PrepareController (it compares handles); renamed bones change
		// the bindings of every Animator above them.
		if (component.TypeID == entt::type_hash<EntityInfoComponent>::value())
			OnEntityParentChanged(entity);
	}

	void AnimationSystem::OnEntityParentChanged([[maybe_unused]] Entity entity)
	{
		for (auto& [handle, instance] : m_Instances)
			instance.NeedsRebind = true;
	}

	AnimationSystem::Instance* AnimationSystem::FindInstance(Entity entity)
	{
		const auto found = m_Instances.find(entity.GetHandle());
		return found != m_Instances.end() ? &found->second : nullptr;
	}

	const AnimationSystem::Instance* AnimationSystem::FindInstance(Entity entity) const
	{
		const auto found = m_Instances.find(entity.GetHandle());
		return found != m_Instances.end() ? &found->second : nullptr;
	}

	bool AnimationSystem::PrepareController(Entity entity, Instance& instance)
	{
		const AnimatorComponent& component = entity.GetComponent<AnimatorComponent>();
		const AssetHandle handle = component.Controller;
		if (static_cast<uint64_t>(handle) == 0)
		{
			if (instance.MachineReady)
				instance = Instance();
			return false;
		}

		AssetManagerBase& assets = AssetManager::GetActive();
		Ref<AnimatorController> controller = AssetManager::GetAsset<AnimatorController>(handle);
		if (!controller)
		{
			if (!instance.WarnedController)
				MP_CORE_WARN("Animator on '{}': the controller '{}' is missing or failed to load; the entity is not animated", entity.GetName(), DescribeAsset(handle));
			instance.WarnedController = true;
			return false;
		}
		// The version after loading: the first lookup imports the asset, which sets its version.
		const uint64_t version = assets.GetAssetVersion(handle);
		const bool controllerChanged = !instance.MachineReady || handle != instance.Controller || version != instance.ControllerVersion;
		const std::vector<AnimatorState>& states = controller->GetData().States;
		bool clipsChanged = controllerChanged;
		if (controllerChanged)
			instance.Clips.assign(states.size(), ClipBinding());

		std::vector<float> durations(states.size(), 0.0f);
		for (size_t i = 0; i < states.size(); i++)
		{
			ClipBinding& binding = instance.Clips[i];
			const AssetHandle clipHandle = states[i].Clip;
			Ref<AnimationClip> clip = static_cast<uint64_t>(clipHandle) != 0 ? AssetManager::GetAsset<AnimationClip>(clipHandle) : nullptr;
			const uint64_t clipVersion = clip ? assets.GetAssetVersion(clipHandle) : 0;
			if (binding.Clip != clipHandle || binding.Version != clipVersion || binding.Asset != clip)
			{
				binding.Clip = clipHandle;
				binding.Version = clipVersion;
				binding.Asset = clip;
				binding.ChannelSlots.clear();
				binding.RootSlot = -1;
				clipsChanged = true;
				if (!clip && static_cast<uint64_t>(clipHandle) != 0 && instance.WarnedClips.insert(clipHandle).second)
					MP_CORE_WARN("Animator on '{}': state '{}' plays the clip '{}', which is missing or failed to load", entity.GetName(), states[i].Name, DescribeAsset(clipHandle));
			}
			durations[i] = clip ? clip->GetDuration() : 0.0f;
		}

		if (controllerChanged)
		{
			if (instance.MachineReady && instance.Controller == handle)
				instance.Machine.Rebuild(controller->GetData(), durations);
			else
				instance.Machine.Reset(controller->GetData(), durations);
			instance.Controller = handle;
			instance.ControllerVersion = version;
			instance.ControllerAsset = controller;
			instance.MachineReady = true;
		}
		else if (clipsChanged)
			instance.Machine.SetClipDurations(durations);
		if (clipsChanged)
			instance.NeedsRebind = true;
		return instance.Machine.HasStates();
	}

	void AnimationSystem::Bind(Entity entity, Instance& instance)
	{
		MP_PROFILE_FUNCTION();

		// What the slots carry from frame to frame (the last pose, an interrupted crossfade's snapshot,
		// the properties written last frame) follows the entities to their new slots.
		struct Carried
		{
			TransformPose Pose;
			std::optional<TransformPose> Snapshot;
			uint8_t Written = 0;
		};
		std::unordered_map<UUID, Carried> carried;
		const bool hasSnapshot = !instance.Snapshot.empty() && instance.Snapshot.size() == instance.Slots.size();
		for (size_t i = 0; i < instance.Slots.size() && i < instance.Pose.size(); i++)
		{
			Carried& entry = carried[instance.Slots[i].ID];
			entry.Pose = instance.Pose[i];
			entry.Written = i < instance.WrittenLastFrame.size() ? instance.WrittenLastFrame[i] : 0;
			if (hasSnapshot)
				entry.Snapshot = instance.Snapshot[i];
		}

		instance.Slots.clear();
		std::unordered_map<entt::entity, int32_t> slotOf;
		// Names of the Animator's descendants, for paths that do not resolve from the Animator (clips of
		// another file of the same rig): a unique name is enough.
		std::unordered_map<std::string, entt::entity> byName;
		std::unordered_set<std::string> ambiguous;
		bool namesCollected = false;
		const auto collectNames = [&]() {
			namesCollected = true;
			std::vector<UUID> queue = entity.GetComponent<RelationshipComponent>().Children;
			for (size_t head = 0; head < queue.size() && head <= m_Scene.GetEntityCount(); head++)
			{
				Entity descendant = m_Scene.GetEntityByUUID(queue[head]);
				if (!descendant)
					continue;
				if (!byName.try_emplace(descendant.GetName(), descendant.GetHandle()).second)
					ambiguous.insert(descendant.GetName());
				const std::vector<UUID>& children = descendant.GetComponent<RelationshipComponent>().Children;
				queue.insert(queue.end(), children.begin(), children.end());
			}
		};
		const auto resolve = [&](const std::vector<std::string>& path) -> Entity {
			if (path.empty())
				return {};
			Entity current = entity;
			for (const std::string& name : path)
			{
				current = FindChild(m_Scene, current, name);
				if (!current)
					break;
			}
			if (current)
				return current;
			if (!namesCollected)
				collectNames();
			const auto found = byName.find(path.back());
			if (found != byName.end() && !ambiguous.contains(path.back()))
				return Entity(found->second, &m_Scene);
			return {};
		};
		const auto slotFor = [&](Entity target) -> int32_t {
			const auto [it, inserted] = slotOf.try_emplace(target.GetHandle(), static_cast<int32_t>(instance.Slots.size()));
			if (inserted)
			{
				Slot slot;
				slot.Entity = target.GetHandle();
				slot.ID = target.GetUUID();
				// The pose a bound entity had when first bound stays its rest pose across rebinds.
				slot.Rest = instance.RestPoses.try_emplace(slot.ID, PoseOf(target.GetComponent<TransformComponent>())).first->second;
				instance.Slots.push_back(slot);
			}
			return it->second;
		};

		for (ClipBinding& binding : instance.Clips)
		{
			binding.ChannelSlots.clear();
			binding.RootSlot = -1;
			if (!binding.Asset)
				continue;
			const std::vector<AnimationChannel>& channels = binding.Asset->GetChannels();
			binding.ChannelSlots.resize(channels.size(), -1);
			size_t unresolved = 0;
			std::string firstUnresolved;
			for (size_t c = 0; c < channels.size(); c++)
			{
				Entity target = resolve(channels[c].TargetPath);
				if (target)
					binding.ChannelSlots[c] = slotFor(target);
				else if (unresolved++ == 0)
					firstUnresolved = fmt::format("{}", fmt::join(channels[c].TargetPath, "/"));
			}
			if (unresolved > 0 && instance.WarnedPaths.insert(binding.Asset->GetName()).second)
				MP_CORE_WARN("Animator on '{}': {} channels of clip '{}' target nodes that are not under it (first: '{}'); they are skipped", entity.GetName(), unresolved, binding.Asset->GetName(), firstUnresolved);
			if (Entity root = resolve(binding.Asset->GetRootMotionPath()))
				binding.RootSlot = slotFor(root);
		}

		const size_t slots = instance.Slots.size();
		instance.Pose.resize(slots);
		instance.Animated.assign(slots, 0);
		instance.WrittenLastFrame.assign(slots, 0);
		std::vector<TransformPose> snapshot(hasSnapshot ? slots : 0);
		for (size_t i = 0; i < slots; i++)
		{
			const Slot& slot = instance.Slots[i];
			const auto previous = carried.find(slot.ID);
			instance.Pose[i] = previous != carried.end() ? previous->second.Pose : slot.Rest;
			instance.WrittenLastFrame[i] = previous != carried.end() ? previous->second.Written : 0;
			if (hasSnapshot)
				snapshot[i] = previous != carried.end() && previous->second.Snapshot ? *previous->second.Snapshot : slot.Rest;
		}
		instance.Snapshot = std::move(snapshot);
		instance.NeedsRebind = false;
	}

	void AnimationSystem::OnUpdate(Timestep timestep)
	{
		MP_PROFILE_FUNCTION();

		// Copied first: root motion moves character controllers, which may report scene changes.
		m_Animators.clear();
		for (entt::entity entity : m_Scene.GetRegistry().view<AnimatorComponent>())
			m_Animators.push_back(entity);
		for (entt::entity handle : m_Animators)
		{
			Entity entity(handle, &m_Scene);
			if (!m_Scene.IsValid(entity) || m_Scene.IsPendingDestroy(entity) || !entity.HasComponent<AnimatorComponent>() || !entity.IsActiveInHierarchy())
				continue;
			const AnimatorComponent& animator = entity.GetComponent<AnimatorComponent>();
			const float frameTime = animator.UpdateMode == AnimatorUpdateMode::UnscaledTime ? m_Scene.GetLastUnscaledDeltaTime() : timestep.GetSeconds();
			const float speed = std::isfinite(animator.Speed) ? std::max(animator.Speed, 0.0f) : 1.0f;
			UpdateAnimator(entity, m_Instances[handle], frameTime * speed);
		}
	}

	void AnimationSystem::UpdateAnimator(Entity entity, Instance& instance, float deltaTime)
	{
		instance.DeltaPosition = glm::vec3(0.0f);
		instance.DeltaRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		if (!PrepareController(entity, instance))
			return;
		if (instance.NeedsRebind)
			Bind(entity, instance);

		instance.Machine.Update(deltaTime);
		const std::span<const AnimatorActiveState> states = instance.Machine.GetActiveStates();
		if (states.empty())
			return;
		// An interrupted crossfade starts from the pose evaluated last.
		if (instance.Machine.ConsumeSnapshotRequest())
			instance.Snapshot = instance.Pose;

		const size_t slots = instance.Slots.size();
		std::vector<uint8_t>& animated = instance.Animated;
		animated.assign(slots, 0);
		EvaluateState(instance, states[0], instance.Pose, animated);
		if (states.size() > 1)
		{
			EvaluateState(instance, states[1], instance.StatePose, animated);
			for (size_t i = 0; i < slots; i++)
				instance.Pose[i] = AnimationMath::Blend(instance.Pose[i], instance.StatePose[i], states[1].Weight);
		}

		// Root motion measures and pins in the Animator's space before the bones are written.
		if (entity.GetComponent<AnimatorComponent>().RootMotion != AnimatorRootMotion::Off)
			ApplyRootMotion(entity, instance, states, deltaTime);

		// Properties an earlier state animated but the active ones do not return to their rest pose (the
		// evaluated pose holds rest values there), so nothing freezes mid-blend when a crossfade ends.
		entt::registry& registry = m_Scene.GetRegistry();
		instance.WrittenLastFrame.resize(slots, 0);
		for (size_t i = 0; i < slots; i++)
		{
			const uint8_t written = animated[i] | instance.WrittenLastFrame[i];
			instance.WrittenLastFrame[i] = animated[i];
			if (written == 0)
				continue;
			const Slot& slot = instance.Slots[i];
			if (!registry.valid(slot.Entity) || !registry.all_of<TransformComponent>(slot.Entity))
			{
				instance.NeedsRebind = true;
				continue;
			}
			TransformComponent& transform = registry.get<TransformComponent>(slot.Entity);
			const TransformPose& pose = instance.Pose[i];
			if (written & AnimatesTranslation)
				transform.Translation = pose.Translation;
			if (written & AnimatesRotation)
				transform.SetRotation(pose.Rotation);
			if (written & AnimatesScale)
				transform.Scale = pose.Scale;
		}
	}

	void AnimationSystem::EvaluateState(const Instance& instance, const AnimatorActiveState& state, std::vector<TransformPose>& pose, std::vector<uint8_t>& animated) const
	{
		const size_t slots = instance.Slots.size();
		pose.resize(slots);
		if (state.State == AnimatorActiveState::Snapshot && instance.Snapshot.size() == slots)
		{
			pose = instance.Snapshot;
			// The snapshot holds the bones the interrupted crossfade animated; they keep being written.
			for (size_t i = 0; i < slots; i++)
			{
				const TransformPose& rest = instance.Slots[i].Rest;
				if (pose[i].Translation != rest.Translation || pose[i].Rotation != rest.Rotation || pose[i].Scale != rest.Scale)
					animated[i] |= AnimatesTranslation | AnimatesRotation | AnimatesScale;
			}
			return;
		}
		for (size_t i = 0; i < slots; i++)
			pose[i] = instance.Slots[i].Rest;
		if (state.State < 0 || static_cast<size_t>(state.State) >= instance.Clips.size())
			return;
		const ClipBinding& binding = instance.Clips[static_cast<size_t>(state.State)];
		if (!binding.Asset || binding.ChannelSlots.size() != binding.Asset->GetChannels().size())
			return;
		const std::vector<AnimationChannel>& channels = binding.Asset->GetChannels();
		const float clipTime = AnimationSampler::ClipTime(state.Time, binding.Asset->GetDuration(), instance.Machine.GetLoop(state.State));
		for (size_t c = 0; c < channels.size(); c++)
		{
			const int32_t slot = binding.ChannelSlots[c];
			if (slot < 0)
				continue;
			AnimationSampler::Apply(channels[c], clipTime, pose[static_cast<size_t>(slot)]);
			animated[static_cast<size_t>(slot)] |= PropertyBit(channels[c].Property);
		}
	}

	void AnimationSystem::ApplyRootMotion(Entity entity, Instance& instance, std::span<const AnimatorActiveState> states, float deltaTime)
	{
		glm::vec3 motion(0.0f); // Animator space, horizontal
		float yaw = 0.0f;
		for (size_t s = 0; s < states.size(); s++)
		{
			const AnimatorActiveState& state = states[s];
			if (state.State < 0 || static_cast<size_t>(state.State) >= instance.Clips.size())
				continue;
			const ClipBinding& binding = instance.Clips[static_cast<size_t>(state.State)];
			if (!binding.Asset || binding.RootSlot < 0)
				continue;
			const AnimationClip& clip = *binding.Asset;
			const int32_t translationChannel = clip.GetRootTranslationChannel();
			const int32_t rotationChannel = clip.GetRootRotationChannel();
			if (translationChannel < 0 && rotationChannel < 0)
				continue;
			const Slot& slot = instance.Slots[static_cast<size_t>(binding.RootSlot)];
			const RootSpace space = ComputeRootSpace(m_Scene, entity, Entity(slot.Entity, &m_Scene));
			const float duration = clip.GetDuration();
			const bool loop = instance.Machine.GetLoop(state.State);
			const float clipTime = AnimationSampler::ClipTime(state.Time, duration, loop);

			// The pose of the root node is pinned to the clip's first frame (horizontally, and in yaw), so
			// the character stays on the entity; only the blended contribution of this state moves.
			TransformPose& pose = instance.Pose[static_cast<size_t>(binding.RootSlot)];
			if (translationChannel >= 0)
			{
				const AnimationChannel& channel = clip.GetChannels()[static_cast<size_t>(translationChannel)];
				const glm::vec3 offset = Horizontal(space.ToAnimator * (AnimationSampler::SampleVector(channel, clipTime) - AnimationSampler::SampleVector(channel, 0.0f)));
				pose.Translation -= state.Weight * (space.FromAnimator * offset);
				motion += state.Weight * Horizontal(space.ToAnimator * Displacement(channel, state.PreviousTime, state.Time, duration, loop));
			}
			if (rotationChannel >= 0)
			{
				const AnimationChannel& channel = clip.GetChannels()[static_cast<size_t>(rotationChannel)];
				const float turn = WrapAngle(YawIn(space, channel, clipTime) - YawIn(space, channel, 0.0f));
				const glm::quat unturn = glm::angleAxis(-state.Weight * turn, Up);
				pose.Rotation = glm::normalize(glm::inverse(space.Rotation) * unturn * space.Rotation * pose.Rotation);
				yaw += state.Weight * YawChange(space, channel, state.PreviousTime, state.Time, duration, loop);
			}
		}

		const glm::mat4 world = m_Scene.GetWorldTransform(entity);
		const glm::vec3 worldMotion = glm::mat3(world) * motion;
		if (!std::isfinite(worldMotion.x) || !std::isfinite(worldMotion.y) || !std::isfinite(worldMotion.z) || !std::isfinite(yaw))
			return;
		instance.DeltaPosition = worldMotion;
		instance.DeltaRotation = glm::angleAxis(yaw, Up);
		if (entity.GetComponent<AnimatorComponent>().RootMotion != AnimatorRootMotion::Apply)
			return;

		PhysicsScene* physics = PhysicsScene::Get(m_Scene);
		if (physics && entity.HasComponent<CharacterControllerComponent>())
		{
			if (worldMotion != glm::vec3(0.0f) && deltaTime > 0.0f)
				physics->MoveCharacter(entity, worldMotion, deltaTime);
		}
		else
		{
			TransformComponent& transform = entity.GetComponent<TransformComponent>();
			const Entity parent = entity.GetParent();
			const glm::mat3 parentLinear = parent ? glm::mat3(m_Scene.GetWorldTransform(parent)) : glm::mat3(1.0f);
			if (std::abs(glm::determinant(parentLinear)) > 1e-12f)
				transform.Translation += glm::inverse(parentLinear) * worldMotion;
		}
		if (yaw != 0.0f)
		{
			TransformComponent& transform = entity.GetComponent<TransformComponent>();
			transform.SetRotation(glm::normalize(transform.Rotation * instance.DeltaRotation));
		}
	}

	Result<AnimationSystem::Instance*> AnimationSystem::Prepare(Entity entity, std::string_view operation)
	{
		if (!m_Scene.IsValid(entity) || !entity.HasComponent<AnimatorComponent>())
			return Error("Animator.{}: the entity has no Animator", operation);
		Instance& instance = m_Instances[entity.GetHandle()];
		if (static_cast<uint64_t>(entity.GetComponent<AnimatorComponent>().Controller) == 0)
			return Error("Animator.{}: '{}' has no animator controller", operation, entity.GetName());
		if (!PrepareController(entity, instance))
		{
			if (!instance.MachineReady)
				return Error("Animator.{}: the animator controller of '{}' could not be loaded", operation, entity.GetName());
			return Error("Animator.{}: the animator controller of '{}' has no states", operation, entity.GetName());
		}
		return &instance;
	}

	Result<void> AnimationSystem::Play(Entity entity, std::string_view state, float normalizedTime)
	{
		Result<Instance*> instance = Prepare(entity, "Play");
		if (instance.IsError())
			return Error(instance.GetError());
		if (Result<void> played = (*instance)->Machine.Play(state, normalizedTime); played.IsError())
			return Error("Animator.Play: {}", played.GetError());
		return {};
	}

	Result<void> AnimationSystem::CrossFade(Entity entity, std::string_view state, float duration, float normalizedTime)
	{
		Result<Instance*> instance = Prepare(entity, "CrossFade");
		if (instance.IsError())
			return Error(instance.GetError());
		if (Result<void> faded = (*instance)->Machine.CrossFade(state, duration, normalizedTime); faded.IsError())
			return Error("Animator.CrossFade: {}", faded.GetError());
		return {};
	}

	Result<void> AnimationSystem::SetFloat(Entity entity, std::string_view name, double value)
	{
		Result<Instance*> instance = Prepare(entity, "SetFloat");
		if (instance.IsError())
			return Error(instance.GetError());
		if (Result<void> set = (*instance)->Machine.SetFloat(name, value); set.IsError())
			return Error("Animator.{}", set.GetError());
		return {};
	}

	Result<double> AnimationSystem::GetFloat(Entity entity, std::string_view name)
	{
		Result<Instance*> instance = Prepare(entity, "GetFloat");
		if (instance.IsError())
			return Error(instance.GetError());
		Result<double> value = (*instance)->Machine.GetFloat(name);
		if (value.IsError())
			return Error("Animator.{}", value.GetError());
		return *value;
	}

	Result<void> AnimationSystem::SetInteger(Entity entity, std::string_view name, int64_t value)
	{
		Result<Instance*> instance = Prepare(entity, "SetInteger");
		if (instance.IsError())
			return Error(instance.GetError());
		if (Result<void> set = (*instance)->Machine.SetInteger(name, value); set.IsError())
			return Error("Animator.{}", set.GetError());
		return {};
	}

	Result<int64_t> AnimationSystem::GetInteger(Entity entity, std::string_view name)
	{
		Result<Instance*> instance = Prepare(entity, "GetInteger");
		if (instance.IsError())
			return Error(instance.GetError());
		Result<int64_t> value = (*instance)->Machine.GetInteger(name);
		if (value.IsError())
			return Error("Animator.{}", value.GetError());
		return *value;
	}

	Result<void> AnimationSystem::SetBool(Entity entity, std::string_view name, bool value)
	{
		Result<Instance*> instance = Prepare(entity, "SetBool");
		if (instance.IsError())
			return Error(instance.GetError());
		if (Result<void> set = (*instance)->Machine.SetBool(name, value); set.IsError())
			return Error("Animator.{}", set.GetError());
		return {};
	}

	Result<bool> AnimationSystem::GetBool(Entity entity, std::string_view name)
	{
		Result<Instance*> instance = Prepare(entity, "GetBool");
		if (instance.IsError())
			return Error(instance.GetError());
		Result<bool> value = (*instance)->Machine.GetBool(name);
		if (value.IsError())
			return Error("Animator.{}", value.GetError());
		return *value;
	}

	Result<void> AnimationSystem::SetTrigger(Entity entity, std::string_view name)
	{
		Result<Instance*> instance = Prepare(entity, "SetTrigger");
		if (instance.IsError())
			return Error(instance.GetError());
		if (Result<void> set = (*instance)->Machine.SetTrigger(name); set.IsError())
			return Error("Animator.{}", set.GetError());
		return {};
	}

	Result<void> AnimationSystem::ResetTrigger(Entity entity, std::string_view name)
	{
		Result<Instance*> instance = Prepare(entity, "ResetTrigger");
		if (instance.IsError())
			return Error(instance.GetError());
		if (Result<void> reset = (*instance)->Machine.ResetTrigger(name); reset.IsError())
			return Error("Animator.{}", reset.GetError());
		return {};
	}

	Result<std::string> AnimationSystem::GetCurrentState(Entity entity)
	{
		Result<Instance*> instance = Prepare(entity, "GetCurrentState");
		if (instance.IsError())
			return Error(instance.GetError());
		const AnimatorStateMachine& machine = (*instance)->Machine;
		return machine.GetStateName(machine.GetCurrentState());
	}

	Result<std::string> AnimationSystem::GetNextState(Entity entity)
	{
		Result<Instance*> instance = Prepare(entity, "GetNextState");
		if (instance.IsError())
			return Error(instance.GetError());
		const AnimatorStateMachine& machine = (*instance)->Machine;
		return machine.GetStateName(machine.GetNextState());
	}

	Result<bool> AnimationSystem::IsInTransition(Entity entity)
	{
		Result<Instance*> instance = Prepare(entity, "IsInTransition");
		if (instance.IsError())
			return Error(instance.GetError());
		return (*instance)->Machine.IsInTransition();
	}

	Result<float> AnimationSystem::GetNormalizedTime(Entity entity)
	{
		Result<Instance*> instance = Prepare(entity, "GetNormalizedTime");
		if (instance.IsError())
			return Error(instance.GetError());
		return (*instance)->Machine.GetNormalizedTime();
	}

	Result<bool> AnimationSystem::HasState(Entity entity, std::string_view state)
	{
		Result<Instance*> instance = Prepare(entity, "HasState");
		if (instance.IsError())
			return Error(instance.GetError());
		return (*instance)->Machine.FindState(state) >= 0;
	}

	glm::vec3 AnimationSystem::GetDeltaPosition(Entity entity) const
	{
		const Instance* instance = FindInstance(entity);
		return instance ? instance->DeltaPosition : glm::vec3(0.0f);
	}

	glm::quat AnimationSystem::GetDeltaRotation(Entity entity) const
	{
		const Instance* instance = FindInstance(entity);
		return instance ? instance->DeltaRotation : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
	}

	const AnimatorStateMachine* AnimationSystem::GetStateMachine(Entity entity) const
	{
		const Instance* instance = FindInstance(entity);
		return instance && instance->MachineReady ? &instance->Machine : nullptr;
	}

	Entity AnimationSystem::FindBone(Entity animator, std::string_view bone)
	{
		if (!animator)
			return {};
		Scene& scene = *animator.GetScene();
		std::vector<UUID> queue = animator.GetComponent<RelationshipComponent>().Children;
		for (size_t head = 0; head < queue.size() && head <= scene.GetEntityCount(); head++)
		{
			Entity entity = scene.GetEntityByUUID(queue[head]);
			if (!entity)
				continue;
			if (entity.GetName() == bone)
				return entity;
			const std::vector<UUID>& children = entity.GetComponent<RelationshipComponent>().Children;
			queue.insert(queue.end(), children.begin(), children.end());
		}
		return {};
	}

}
