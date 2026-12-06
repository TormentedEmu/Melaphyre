#pragma once

#include "Melaphyre/Asset/AnimationClip.h"
#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// One state contributing to the pose: its index, its time and its blend weight. State -1 is the
	// frozen snapshot of the pose an interrupted crossfade had reached.
	struct AnimatorActiveState
	{
		static constexpr int32_t Snapshot = -1;

		int32_t State = Snapshot;
		// Seconds since the state started (not wrapped; a double stays exact enough for weeks of play).
		double Time = 0.0;
		double PreviousTime = 0.0; // Time at the previous update (root motion measures between the two)
		float Weight = 1.0f;
	};

	// The logic of an Animator (Docs/Design/Animation.md §5.5): parameters, states, transitions with
	// conditions, exit time and crossfades, independent of scenes and clips. Clip lengths come from the
	// caller (states without a clip, or with one shorter than AnimationClip::MinDuration, last one
	// second).
	class AnimatorStateMachine
	{
	public:
		// A Float parameter used as a state's speed multiplier is clamped to [0, this].
		static constexpr double MaxSpeedMultiplier = 100.0;

		// Starts over in the controller's entry state with default parameter values.
		void Reset(const AnimatorControllerData& data, std::span<const float> clipDurations);
		// Adopts a changed controller: parameters keep their values (by name, when the type is the same),
		// the current state its time (by name); a running crossfade ends.
		void Rebuild(const AnimatorControllerData& data, std::span<const float> clipDurations);
		// New clip lengths (a clip was re-imported); the states keep their times.
		void SetClipDurations(std::span<const float> clipDurations);

		// Advances the states by `deltaTime` seconds (each at its own speed), finishes a crossfade that
		// has run its duration, then fires at most one transition whose conditions and exit time pass.
		void Update(float deltaTime);

		Result<void> Play(std::string_view state, float normalizedTime = 0.0f);
		Result<void> CrossFade(std::string_view state, float duration, float normalizedTime = 0.0f);

		Result<void> SetFloat(std::string_view name, double value);
		Result<double> GetFloat(std::string_view name) const;
		Result<void> SetInteger(std::string_view name, int64_t value);
		Result<int64_t> GetInteger(std::string_view name) const;
		Result<void> SetBool(std::string_view name, bool value);
		Result<bool> GetBool(std::string_view name) const;
		Result<void> SetTrigger(std::string_view name);
		Result<void> ResetTrigger(std::string_view name);

		bool HasStates() const { return !m_States.empty(); }
		uint32_t GetStateCount() const { return static_cast<uint32_t>(m_States.size()); }
		const std::string& GetStateName(int32_t state) const;
		int32_t FindState(std::string_view name) const;
		// The state transitions start from: the crossfade's source (its destination when the source is a
		// snapshot), or the playing state. -1 without states.
		int32_t GetCurrentState() const;
		// The crossfade's destination, or -1.
		int32_t GetNextState() const { return m_InTransition ? m_Target.State : -1; }
		bool IsInTransition() const { return m_InTransition; }
		// The current state's time divided by its clip's length (not wrapped: 1.5 = halfway through the
		// second loop).
		double GetNormalizedTime() const;
		// The states that make up the pose: one, or two during a crossfade (source first; weights sum
		// to 1).
		std::span<const AnimatorActiveState> GetActiveStates() const;
		// True once after a crossfade was interrupted: the caller then freezes the pose it evaluated last
		// as the snapshot the new crossfade starts from.
		bool ConsumeSnapshotRequest();
		bool GetLoop(int32_t state) const;

		struct ParameterInfo
		{
			std::string Name;
			AnimatorParameterType Type = AnimatorParameterType::Float;
			double Value = 0.0;
		};
		std::span<const ParameterInfo> GetParameters() const { return m_Parameters; }
	private:
		struct StateInfo
		{
			std::string Name;
			float Speed = 1.0f;
			bool Loop = true;
			int32_t SpeedParameter = -1;
			float Duration = 1.0f;
		};

		struct ConditionInfo
		{
			int32_t Parameter = -1;
			AnimatorConditionMode Mode = AnimatorConditionMode::If;
			double Threshold = 0.0;
		};

		struct TransitionInfo
		{
			bool AnyState = false;
			int32_t From = -1;
			int32_t To = -1;
			float Duration = 0.0f;
			bool HasExitTime = false;
			float ExitTime = 1.0f;
			float Offset = 0.0f;
			std::vector<ConditionInfo> Conditions;
		};

		struct Slot
		{
			int32_t State = AnimatorActiveState::Snapshot;
			double Time = 0.0;
			double PreviousTime = 0.0;
		};

		void Compile(const AnimatorControllerData& data, std::span<const float> clipDurations);
		Result<int32_t> FindParameter(std::string_view name, AnimatorParameterType type, std::string_view operation) const;
		float GetStateSpeed(int32_t state) const;
		bool ConditionsPass(const TransitionInfo& transition) const;
		bool ExitTimeReached(const TransitionInfo& transition, const Slot& slot) const;
		void Fire(const TransitionInfo& transition);
		void StartCrossFade(int32_t state, float duration, float normalizedTime);
		const Slot& GetCurrentSlot() const;
	private:
		std::vector<StateInfo> m_States;
		std::vector<TransitionInfo> m_Transitions;
		std::vector<ParameterInfo> m_Parameters;
		int32_t m_EntryState = -1;

		Slot m_Source;
		Slot m_Target;
		bool m_InTransition = false;
		float m_TransitionElapsed = 0.0f;
		float m_TransitionDuration = 0.0f;
		bool m_SnapshotRequested = false;
		mutable std::vector<AnimatorActiveState> m_Active;
	};

}
