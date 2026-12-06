#include "mppch.h"
#include "AnimatorStateMachine.h"

namespace Melaphyre {

	namespace {

		// Longer steps are clamped: a hitch never skips through several transitions' worth of time.
		constexpr float MaxDeltaTime = 1.0f;
		// Integers beyond this lose precision in the double that stores every parameter.
		constexpr int64_t MaxExactInteger = int64_t(1) << 53;

		const std::string s_NoState;

		// A state's length: its clip's, or one second without a (long enough) clip.
		float StateDuration(float clipDuration)
		{
			return clipDuration >= AnimationClip::MinDuration && std::isfinite(clipDuration) ? clipDuration : 1.0f;
		}

	}

	void AnimatorStateMachine::Compile(const AnimatorControllerData& data, std::span<const float> clipDurations)
	{
		m_States.clear();
		m_Transitions.clear();
		std::vector<ParameterInfo> parameters;
		for (const AnimatorParameter& parameter : data.Parameters)
			parameters.push_back({ parameter.Name, parameter.Type, parameter.Type == AnimatorParameterType::Trigger ? 0.0 : parameter.Default });
		m_Parameters = std::move(parameters);

		const auto parameterIndex = [&](std::string_view name) -> int32_t {
			for (size_t i = 0; i < m_Parameters.size(); i++)
			{
				if (m_Parameters[i].Name == name)
					return static_cast<int32_t>(i);
			}
			return -1;
		};
		const auto stateIndex = [&](std::string_view name) -> int32_t {
			for (size_t i = 0; i < data.States.size(); i++)
			{
				if (data.States[i].Name == name)
					return static_cast<int32_t>(i);
			}
			return -1;
		};

		for (size_t i = 0; i < data.States.size(); i++)
		{
			const AnimatorState& state = data.States[i];
			StateInfo info;
			info.Name = state.Name;
			info.Speed = std::isfinite(state.Speed) ? std::max(state.Speed, 0.0f) : 1.0f;
			info.Loop = state.Loop;
			const int32_t speedParameter = parameterIndex(state.SpeedParameter);
			info.SpeedParameter = speedParameter >= 0 && m_Parameters[static_cast<size_t>(speedParameter)].Type == AnimatorParameterType::Float ? speedParameter : -1;
			info.Duration = StateDuration(i < clipDurations.size() ? clipDurations[i] : 0.0f);
			m_States.push_back(std::move(info));
		}

		for (const AnimatorTransition& transition : data.Transitions)
		{
			TransitionInfo info;
			info.AnyState = transition.AnyState;
			info.From = transition.AnyState ? -1 : stateIndex(transition.From);
			info.To = stateIndex(transition.To);
			if (info.To < 0 || (!info.AnyState && info.From < 0))
				continue;
			info.Duration = std::isfinite(transition.Duration) ? std::max(transition.Duration, 0.0f) : 0.0f;
			info.HasExitTime = transition.HasExitTime;
			info.ExitTime = std::isfinite(transition.ExitTime) ? std::max(transition.ExitTime, 0.0f) : 1.0f;
			info.Offset = std::isfinite(transition.Offset) ? std::clamp(transition.Offset, 0.0f, 1.0f) : 0.0f;
			bool valid = true;
			for (const AnimatorCondition& condition : transition.Conditions)
			{
				const int32_t parameter = parameterIndex(condition.Parameter);
				if (parameter < 0 || !IsConditionModeValid(m_Parameters[static_cast<size_t>(parameter)].Type, condition.Mode))
				{
					valid = false;
					break;
				}
				info.Conditions.push_back({ parameter, condition.Mode, condition.Threshold });
			}
			if (valid && (info.HasExitTime || !info.Conditions.empty()))
				m_Transitions.push_back(std::move(info));
		}

		const AnimatorState* entry = data.GetEntryState();
		m_EntryState = entry ? stateIndex(entry->Name) : -1;
	}

	void AnimatorStateMachine::Reset(const AnimatorControllerData& data, std::span<const float> clipDurations)
	{
		Compile(data, clipDurations);
		m_Source = { m_EntryState, 0.0, 0.0 };
		m_Target = {};
		m_InTransition = false;
		m_TransitionElapsed = 0.0f;
		m_TransitionDuration = 0.0f;
		m_SnapshotRequested = false;
	}

	void AnimatorStateMachine::Rebuild(const AnimatorControllerData& data, std::span<const float> clipDurations)
	{
		const std::vector<ParameterInfo> previousParameters = m_Parameters;
		const int32_t previousCurrent = GetCurrentState();
		const std::string previousName = previousCurrent >= 0 ? m_States[static_cast<size_t>(previousCurrent)].Name : std::string();
		const double previousTime = previousCurrent >= 0 ? GetCurrentSlot().Time : 0.0;

		Reset(data, clipDurations);
		for (ParameterInfo& parameter : m_Parameters)
		{
			for (const ParameterInfo& previous : previousParameters)
			{
				if (previous.Name == parameter.Name && previous.Type == parameter.Type)
					parameter.Value = previous.Value;
			}
		}
		if (const int32_t state = FindState(previousName); state >= 0)
			m_Source = { state, previousTime, previousTime };
	}

	void AnimatorStateMachine::SetClipDurations(std::span<const float> clipDurations)
	{
		for (size_t i = 0; i < m_States.size(); i++)
			m_States[i].Duration = StateDuration(i < clipDurations.size() ? clipDurations[i] : 0.0f);
	}

	float AnimatorStateMachine::GetStateSpeed(int32_t state) const
	{
		if (state < 0 || static_cast<size_t>(state) >= m_States.size())
			return 0.0f;
		const StateInfo& info = m_States[static_cast<size_t>(state)];
		float speed = info.Speed;
		if (info.SpeedParameter >= 0)
		{
			const double multiplier = m_Parameters[static_cast<size_t>(info.SpeedParameter)].Value;
			speed *= std::isfinite(multiplier) ? static_cast<float>(std::clamp(multiplier, 0.0, MaxSpeedMultiplier)) : 0.0f;
		}
		return speed;
	}

	void AnimatorStateMachine::Update(float deltaTime)
	{
		if (m_States.empty())
			return;
		const float step = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, MaxDeltaTime) : 0.0f;

		// 1. Advance.
		m_Source.PreviousTime = m_Source.Time;
		if (m_Source.State >= 0)
			m_Source.Time += static_cast<double>(step * GetStateSpeed(m_Source.State));
		if (m_InTransition)
		{
			m_Target.PreviousTime = m_Target.Time;
			m_Target.Time += static_cast<double>(step * GetStateSpeed(m_Target.State));
			m_TransitionElapsed += step;
			if (m_TransitionElapsed >= m_TransitionDuration)
			{
				m_Source = m_Target;
				m_InTransition = false;
			}
		}

		// 2. Any-state transitions (also during crossfades, never towards the current destination), then
		// the current state's own transitions when no crossfade runs.
		const int32_t destination = m_InTransition ? m_Target.State : m_Source.State;
		for (const TransitionInfo& transition : m_Transitions)
		{
			if (!transition.AnyState || transition.To == destination)
				continue;
			if (ConditionsPass(transition) && (!transition.HasExitTime || ExitTimeReached(transition, GetCurrentSlot())))
			{
				Fire(transition);
				return;
			}
		}
		if (m_InTransition)
			return;
		for (const TransitionInfo& transition : m_Transitions)
		{
			if (transition.AnyState || transition.From != m_Source.State)
				continue;
			if (ConditionsPass(transition) && (!transition.HasExitTime || ExitTimeReached(transition, m_Source)))
			{
				Fire(transition);
				return;
			}
		}
	}

	bool AnimatorStateMachine::ConditionsPass(const TransitionInfo& transition) const
	{
		for (const ConditionInfo& condition : transition.Conditions)
		{
			const ParameterInfo& parameter = m_Parameters[static_cast<size_t>(condition.Parameter)];
			const double value = parameter.Value;
			bool passes = false;
			switch (condition.Mode)
			{
				case AnimatorConditionMode::If: passes = value != 0.0; break;
				case AnimatorConditionMode::IfNot: passes = value == 0.0; break;
				case AnimatorConditionMode::Greater: passes = value > condition.Threshold; break;
				case AnimatorConditionMode::Less: passes = value < condition.Threshold; break;
				case AnimatorConditionMode::Equals: passes = value == std::round(condition.Threshold); break;
				case AnimatorConditionMode::NotEqual: passes = value != std::round(condition.Threshold); break;
			}
			if (!passes)
				return false;
		}
		return true;
	}

	bool AnimatorStateMachine::ExitTimeReached(const TransitionInfo& transition, const Slot& slot) const
	{
		if (slot.State < 0)
			return false;
		const StateInfo& state = m_States[static_cast<size_t>(slot.State)];
		const double previous = slot.PreviousTime / state.Duration;
		const double current = slot.Time / state.Duration;
		const double exit = transition.ExitTime;
		if (state.Loop && exit < 1.0)
		{
			// Some loop's exit point exit + k (k >= 0) lies in [previous, current).
			if (current <= previous)
				return false;
			const double first = std::max(0.0, std::ceil(previous - exit));
			return exit + first < current;
		}
		return current >= exit;
	}

	void AnimatorStateMachine::Fire(const TransitionInfo& transition)
	{
		for (const ConditionInfo& condition : transition.Conditions)
		{
			ParameterInfo& parameter = m_Parameters[static_cast<size_t>(condition.Parameter)];
			if (parameter.Type == AnimatorParameterType::Trigger)
				parameter.Value = 0.0;
		}
		if (transition.Duration <= 0.0f)
		{
			const double start = static_cast<double>(transition.Offset) * m_States[static_cast<size_t>(transition.To)].Duration;
			m_Source = { transition.To, start, start };
			m_InTransition = false;
			return;
		}
		StartCrossFade(transition.To, transition.Duration, transition.Offset);
	}

	void AnimatorStateMachine::StartCrossFade(int32_t state, float duration, float normalizedTime)
	{
		// From a frozen snapshot when a crossfade runs (or the state crossfades into itself).
		if (m_InTransition || m_Source.State == state)
		{
			m_Source = { AnimatorActiveState::Snapshot, 0.0, 0.0 };
			m_SnapshotRequested = true;
		}
		const double start = static_cast<double>(normalizedTime) * m_States[static_cast<size_t>(state)].Duration;
		m_Target = { state, start, start };
		m_InTransition = true;
		m_TransitionElapsed = 0.0f;
		m_TransitionDuration = duration;
	}

	Result<void> AnimatorStateMachine::Play(std::string_view state, float normalizedTime)
	{
		const int32_t index = FindState(state);
		if (index < 0)
			return Error("the controller has no state '{}'", state);
		if (!std::isfinite(normalizedTime) || normalizedTime < 0.0f)
			return Error("the normalized time must be a finite number >= 0 (got {})", normalizedTime);
		const double start = static_cast<double>(normalizedTime) * m_States[static_cast<size_t>(index)].Duration;
		m_Source = { index, start, start };
		m_InTransition = false;
		return {};
	}

	Result<void> AnimatorStateMachine::CrossFade(std::string_view state, float duration, float normalizedTime)
	{
		const int32_t index = FindState(state);
		if (index < 0)
			return Error("the controller has no state '{}'", state);
		if (!std::isfinite(duration) || duration < 0.0f)
			return Error("the crossfade duration must be a finite number >= 0 (got {})", duration);
		if (!std::isfinite(normalizedTime) || normalizedTime < 0.0f)
			return Error("the normalized time must be a finite number >= 0 (got {})", normalizedTime);
		if (duration == 0.0f)
			return Play(state, normalizedTime);
		StartCrossFade(index, duration, normalizedTime);
		return {};
	}

	Result<int32_t> AnimatorStateMachine::FindParameter(std::string_view name, AnimatorParameterType type, std::string_view operation) const
	{
		for (size_t i = 0; i < m_Parameters.size(); i++)
		{
			if (m_Parameters[i].Name != name)
				continue;
			if (m_Parameters[i].Type != type)
				return Error("{}: parameter '{}' is a {}, not a {}", operation, name, AnimatorParameterTypeToString(m_Parameters[i].Type), AnimatorParameterTypeToString(type));
			return static_cast<int32_t>(i);
		}
		return Error("{}: the controller has no parameter '{}'", operation, name);
	}

	Result<void> AnimatorStateMachine::SetFloat(std::string_view name, double value)
	{
		Result<int32_t> index = FindParameter(name, AnimatorParameterType::Float, "SetFloat");
		if (index.IsError())
			return Error(index.GetError());
		if (!std::isfinite(value))
			return Error("SetFloat: '{}' needs a finite number (got {})", name, value);
		m_Parameters[static_cast<size_t>(*index)].Value = value;
		return {};
	}

	Result<double> AnimatorStateMachine::GetFloat(std::string_view name) const
	{
		Result<int32_t> index = FindParameter(name, AnimatorParameterType::Float, "GetFloat");
		if (index.IsError())
			return Error(index.GetError());
		return m_Parameters[static_cast<size_t>(*index)].Value;
	}

	Result<void> AnimatorStateMachine::SetInteger(std::string_view name, int64_t value)
	{
		Result<int32_t> index = FindParameter(name, AnimatorParameterType::Int, "SetInteger");
		if (index.IsError())
			return Error(index.GetError());
		if (value > MaxExactInteger || value < -MaxExactInteger)
			return Error("SetInteger: {} is outside the supported range (+-2^53)", value);
		m_Parameters[static_cast<size_t>(*index)].Value = static_cast<double>(value);
		return {};
	}

	Result<int64_t> AnimatorStateMachine::GetInteger(std::string_view name) const
	{
		Result<int32_t> index = FindParameter(name, AnimatorParameterType::Int, "GetInteger");
		if (index.IsError())
			return Error(index.GetError());
		return static_cast<int64_t>(m_Parameters[static_cast<size_t>(*index)].Value);
	}

	Result<void> AnimatorStateMachine::SetBool(std::string_view name, bool value)
	{
		Result<int32_t> index = FindParameter(name, AnimatorParameterType::Bool, "SetBool");
		if (index.IsError())
			return Error(index.GetError());
		m_Parameters[static_cast<size_t>(*index)].Value = value ? 1.0 : 0.0;
		return {};
	}

	Result<bool> AnimatorStateMachine::GetBool(std::string_view name) const
	{
		Result<int32_t> index = FindParameter(name, AnimatorParameterType::Bool, "GetBool");
		if (index.IsError())
			return Error(index.GetError());
		return m_Parameters[static_cast<size_t>(*index)].Value != 0.0;
	}

	Result<void> AnimatorStateMachine::SetTrigger(std::string_view name)
	{
		Result<int32_t> index = FindParameter(name, AnimatorParameterType::Trigger, "SetTrigger");
		if (index.IsError())
			return Error(index.GetError());
		m_Parameters[static_cast<size_t>(*index)].Value = 1.0;
		return {};
	}

	Result<void> AnimatorStateMachine::ResetTrigger(std::string_view name)
	{
		Result<int32_t> index = FindParameter(name, AnimatorParameterType::Trigger, "ResetTrigger");
		if (index.IsError())
			return Error(index.GetError());
		m_Parameters[static_cast<size_t>(*index)].Value = 0.0;
		return {};
	}

	const std::string& AnimatorStateMachine::GetStateName(int32_t state) const
	{
		return state >= 0 && static_cast<size_t>(state) < m_States.size() ? m_States[static_cast<size_t>(state)].Name : s_NoState;
	}

	int32_t AnimatorStateMachine::FindState(std::string_view name) const
	{
		for (size_t i = 0; i < m_States.size(); i++)
		{
			if (m_States[i].Name == name)
				return static_cast<int32_t>(i);
		}
		return -1;
	}

	const AnimatorStateMachine::Slot& AnimatorStateMachine::GetCurrentSlot() const
	{
		return m_Source.State >= 0 || !m_InTransition ? m_Source : m_Target;
	}

	int32_t AnimatorStateMachine::GetCurrentState() const
	{
		return GetCurrentSlot().State;
	}

	double AnimatorStateMachine::GetNormalizedTime() const
	{
		const Slot& slot = GetCurrentSlot();
		if (slot.State < 0)
			return 0.0;
		return slot.Time / m_States[static_cast<size_t>(slot.State)].Duration;
	}

	bool AnimatorStateMachine::GetLoop(int32_t state) const
	{
		return state >= 0 && static_cast<size_t>(state) < m_States.size() && m_States[static_cast<size_t>(state)].Loop;
	}

	std::span<const AnimatorActiveState> AnimatorStateMachine::GetActiveStates() const
	{
		m_Active.clear();
		if (m_States.empty())
			return m_Active;
		if (!m_InTransition)
		{
			m_Active.push_back({ m_Source.State, m_Source.Time, m_Source.PreviousTime, 1.0f });
			return m_Active;
		}
		const float weight = m_TransitionDuration > 0.0f ? std::clamp(m_TransitionElapsed / m_TransitionDuration, 0.0f, 1.0f) : 1.0f;
		m_Active.push_back({ m_Source.State, m_Source.Time, m_Source.PreviousTime, 1.0f - weight });
		m_Active.push_back({ m_Target.State, m_Target.Time, m_Target.PreviousTime, weight });
		return m_Active;
	}

	bool AnimatorStateMachine::ConsumeSnapshotRequest()
	{
		const bool requested = m_SnapshotRequested;
		m_SnapshotRequested = false;
		return requested;
	}

}
