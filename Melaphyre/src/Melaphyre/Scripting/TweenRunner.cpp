#include "mppch.h"
#include "TweenRunner.h"

#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaValue.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

namespace Melaphyre {

	namespace {

		void Unref(lua_State* L, int& reference)
		{
			if (reference != LUA_NOREF && reference != LUA_REFNIL)
				luaL_unref(L, LUA_REGISTRYINDEX, reference);
			reference = LUA_NOREF;
		}

		int RefAt(lua_State* L, int index)
		{
			if (index == 0)
				return LUA_NOREF;
			lua_pushvalue(L, index);
			return luaL_ref(L, LUA_REGISTRYINDEX);
		}

	}

	TweenRunner::TweenRunner(LuaContext& context)
		: m_Context(context)
	{
	}

	TweenRunner::~TweenRunner()
	{
		Clear();
	}

	void TweenRunner::Clear()
	{
		for (Tween& tween : m_Tweens)
			Release(tween);
		m_Tweens.clear();
	}

	std::optional<Value> TweenRunner::ToTweenable(const Value& value)
	{
		switch (value.GetType())
		{
			case ValueType::Int: return Value::Float(static_cast<double>(value.GetInt()));
			case ValueType::Float:
			case ValueType::Vec2:
			case ValueType::Vec3:
			case ValueType::Vec4:
			case ValueType::Color3:
			case ValueType::Color4:
			case ValueType::Quat: return value;
			default: return std::nullopt;
		}
	}

	Value TweenRunner::Interpolate(const Value& from, const Value& to, float t)
	{
		switch (to.GetType())
		{
			case ValueType::Float: return Value::Float(from.GetFloat() + (to.GetFloat() - from.GetFloat()) * static_cast<double>(t));
			case ValueType::Vec2: return Value::Vec2(glm::mix(from.GetVec2(), to.GetVec2(), t));
			case ValueType::Vec3: return Value::Vec3(glm::mix(from.GetVec3(), to.GetVec3(), t));
			case ValueType::Vec4: return Value::Vec4(glm::mix(from.GetVec4(), to.GetVec4(), t));
			case ValueType::Color3: return Value::Color3(glm::mix(from.GetVec3(), to.GetVec3(), t));
			case ValueType::Color4: return Value::Color4(glm::mix(from.GetVec4(), to.GetVec4(), t));
			case ValueType::Quat:
			{
				// The shorter arc; t beyond [0, 1] (Back, Elastic) extrapolates along it.
				const glm::quat a = from.GetQuat();
				glm::quat b = to.GetQuat();
				if (glm::dot(a, b) < 0.0f)
					b = -b;
				if (t >= 0.0f && t <= 1.0f)
					return Value::Quat(glm::normalize(glm::slerp(a, b, t)));
				return Value::Quat(glm::normalize(a * (1.0f - t) + b * t));
			}
			default: return to;
		}
	}

	uint32_t TweenRunner::AddFieldTween(lua_State* L, int targetIndex, std::string key, Value from, Value to, float duration, const TweenSettings& settings, int completeIndex)
	{
		Tween tween;
		tween.Id = m_NextId++;
		tween.TargetRef = RefAt(L, targetIndex);
		tween.CompleteRef = RefAt(L, completeIndex);
		tween.Key = std::move(key);
		tween.From = std::move(from);
		tween.To = std::move(to);
		tween.Duration = duration;
		tween.Settings = settings;
		tween.Started = settings.Delay <= 0.0f;
		m_Tweens.push_back(std::move(tween));
		return m_Tweens.back().Id;
	}

	uint32_t TweenRunner::AddValueTween(lua_State* L, Value from, Value to, float duration, int callbackIndex, const TweenSettings& settings, int completeIndex)
	{
		Tween tween;
		tween.Id = m_NextId++;
		tween.CallbackRef = RefAt(L, callbackIndex);
		tween.CompleteRef = RefAt(L, completeIndex);
		tween.From = std::move(from);
		tween.To = std::move(to);
		tween.Duration = duration;
		tween.Settings = settings;
		tween.Started = true;
		m_Tweens.push_back(std::move(tween));
		return m_Tweens.back().Id;
	}

	void TweenRunner::Update(const ScriptTime& time)
	{
		MP_PROFILE_FUNCTION();

		// Tweens started by callbacks wait for the next frame (count is fixed); nothing is removed while
		// the loop runs, so the indexes below stay valid even when Lua code adds tweens.
		const DepthScope depth(*this);
		const size_t count = m_Tweens.size();
		for (size_t index = 0; index < count; index++)
		{
			const Tween& tween = m_Tweens[index];
			if (tween.Status != State::Playing || tween.Paused)
				continue;
			const float step = tween.Settings.Unscaled ? time.UnscaledDeltaTime : time.DeltaTime;
			Advance(tween.Id, std::isfinite(step) ? std::max(step, 0.0f) : 0.0f);
		}
	}

	void TweenRunner::Advance(uint32_t id, float deltaTime)
	{
		lua_State* L = m_Context.GetState();
		size_t index = IndexOf(id);
		if (index == NoIndex)
			return;
		float step = deltaTime;
		if (!m_Tweens[index].Started)
		{
			Tween& waiting = m_Tweens[index];
			waiting.Settings.Delay -= step;
			if (waiting.Settings.Delay > 0.0f)
				return;
			step = -waiting.Settings.Delay;
			waiting.Settings.Delay = 0.0f;
			if (!ReadStart(L, id))
				return;
			index = IndexOf(id);
			if (index == NoIndex)
				return;
			m_Tweens[index].Started = true;
		}

		Tween& tween = m_Tweens[index];
		tween.Elapsed += step;
		bool finished = !(tween.Duration > 0.0f);
		if (!finished && tween.Elapsed >= tween.Duration)
		{
			// Whole plays that passed this frame (a long frame may span several).
			const float plays = std::floor(tween.Elapsed / tween.Duration);
			const int64_t remaining = tween.Settings.Loops < 0 ? std::numeric_limits<int64_t>::max() : static_cast<int64_t>(tween.Settings.Loops) - tween.LoopsDone;
			if (static_cast<double>(plays) > static_cast<double>(remaining))
			{
				tween.LoopsDone = tween.Settings.Loops < 0 ? tween.LoopsDone : tween.Settings.Loops;
				tween.Elapsed = tween.Duration;
				finished = true;
			}
			else
			{
				// Only the parity of the plays matters for yoyo; keep the counter small for endless tweens.
				const int64_t passed = static_cast<int64_t>(plays);
				tween.LoopsDone = tween.Settings.Loops < 0 ? static_cast<int32_t>((tween.LoopsDone + passed) % 2) : static_cast<int32_t>(tween.LoopsDone + passed);
				tween.Elapsed -= static_cast<float>(passed) * tween.Duration;
			}
		}
		const float progress = finished ? 1.0f : std::clamp(tween.Elapsed / tween.Duration, 0.0f, 1.0f);
		if (!Apply(L, id, progress))
			return;
		if (finished)
			Finish(L, id, true);
	}

	bool TweenRunner::ReadStart(lua_State* L, uint32_t id)
	{
		const size_t index = IndexOf(id);
		if (index == NoIndex)
			return false;
		const int targetRef = m_Tweens[index].TargetRef;
		const std::string key = m_Tweens[index].Key;
		std::optional<Value> start;
		ScriptError error;
		const bool read = m_Context.ProtectedInvokeOn(L, [&](lua_State* state) -> int {
			lua_rawgeti(state, LUA_REGISTRYINDEX, targetRef);
			lua_getfield(state, -1, key.c_str());
			Result<Value> value = LuaValue::ToValue(state, -1);
			if (value.IsOk())
				start = ToTweenable(*value);
			lua_pop(state, 2);
			return 0;
		}, error);
		// The __index that ran may have stopped or completed this tween.
		Tween* tween = Find(id);
		if (!tween)
			return false;
		if (!read || !start || start->GetType() != tween->To.GetType())
		{
			MP_CORE_WARN("Tween of '{}' stopped: {}", key, read ? "the value changed its type during the delay" : error.ToString());
			Finish(L, id, false);
			return false;
		}
		tween->From = std::move(*start);
		return true;
	}

	bool TweenRunner::Apply(lua_State* L, uint32_t id, float t)
	{
		const Tween* tween = Find(id);
		if (!tween)
			return false;
		const bool backward = tween->Settings.Yoyo && (tween->LoopsDone % 2) != 0;
		const float eased = Easing::Evaluate(tween->Settings.Easing, backward ? 1.0f - t : t);
		const Value value = Interpolate(tween->From, tween->To, eased);
		const int targetRef = tween->TargetRef;
		const int callbackRef = tween->CallbackRef;
		const std::string key = tween->Key;
		Find(id)->Applying = true;

		ScriptError error;
		const bool applied = m_Context.ProtectedInvokeOn(L, [&](lua_State* state) -> int {
			if (targetRef != LUA_NOREF)
			{
				lua_rawgeti(state, LUA_REGISTRYINDEX, targetRef);
				LuaValue::Push(state, value);
				lua_setfield(state, -2, key.c_str());
				lua_pop(state, 1);
			}
			else
			{
				lua_rawgeti(state, LUA_REGISTRYINDEX, callbackRef);
				LuaValue::Push(state, value);
				lua_call(state, 1, 0);
			}
			return 0;
		}, error);
		Tween* after = Find(id); // the Lua code may have stopped or completed this tween
		if (after)
			after->Applying = false;
		if (applied)
			return after != nullptr;
		// A failed write means the target went away (a destroyed entity); a failed callback is a bug.
		if (targetRef != LUA_NOREF)
			MP_CORE_WARN("Tween of '{}' stopped: {}", key, error.ToString());
		else
		{
			error.Context = "Tween onUpdate";
			MP_CORE_ERROR("{}{}{}", error.ToString(), error.Traceback.empty() ? "" : "\n", error.Traceback);
		}
		Finish(L, id, false);
		return false;
	}

	void TweenRunner::Finish(lua_State* L, uint32_t id, bool runCallback)
	{
		Tween* tween = Find(id);
		if (!tween)
			return;
		tween->Status = runCallback ? State::Finished : State::Stopped;
		int completeRef = tween->CompleteRef;
		tween->CompleteRef = LUA_NOREF;
		Unref(L, tween->TargetRef);
		Unref(L, tween->CallbackRef);
		if (completeRef == LUA_NOREF)
			return;
		if (runCallback)
		{
			// The tween is not touched after this call: onComplete may start or end any tween.
			ScriptError error;
			const bool called = m_Context.ProtectedInvokeOn(L, [completeRef](lua_State* state) -> int {
				lua_rawgeti(state, LUA_REGISTRYINDEX, completeRef);
				lua_call(state, 0, 0);
				return 0;
			}, error);
			if (!called)
			{
				error.Context = "Tween onComplete";
				MP_CORE_ERROR("{}{}{}", error.ToString(), error.Traceback.empty() ? "" : "\n", error.Traceback);
			}
		}
		Unref(L, completeRef);
	}

	void TweenRunner::Release(Tween& tween)
	{
		lua_State* L = m_Context.GetState();
		Unref(L, tween.TargetRef);
		Unref(L, tween.CallbackRef);
		Unref(L, tween.CompleteRef);
	}

	void TweenRunner::Compact()
	{
		if (m_Depth == 0)
			std::erase_if(m_Tweens, [](const Tween& tween) { return tween.Status != State::Playing; });
	}

	size_t TweenRunner::IndexOf(uint32_t id) const
	{
		for (size_t index = 0; index < m_Tweens.size(); index++)
		{
			if (m_Tweens[index].Id == id)
				return m_Tweens[index].Status == State::Playing ? index : NoIndex;
		}
		return NoIndex;
	}

	TweenRunner::Tween* TweenRunner::Find(uint32_t id)
	{
		const size_t index = IndexOf(id);
		return index != NoIndex ? &m_Tweens[index] : nullptr;
	}

	const TweenRunner::Tween* TweenRunner::Find(uint32_t id) const
	{
		const size_t index = IndexOf(id);
		return index != NoIndex ? &m_Tweens[index] : nullptr;
	}

	bool TweenRunner::Stop(lua_State* L, uint32_t id)
	{
		if (!Find(id))
			return false;
		Finish(L, id, false);
		Compact();
		return true;
	}

	bool TweenRunner::Complete(lua_State* L, uint32_t id)
	{
		Tween* tween = Find(id);
		if (!tween)
			return false;
		const DepthScope depth(*this);
		if (tween->Applying)
			Finish(L, id, true); // from its own onUpdate: writing again would call it again
		else
		{
			if (!tween->Started)
				tween->From = tween->To; // never read: the end value is the target value
			if (Apply(L, id, 1.0f))
				Finish(L, id, true);
		}
		return true;
	}

	bool TweenRunner::SetPaused(uint32_t id, bool paused)
	{
		Tween* tween = Find(id);
		if (!tween)
			return false;
		tween->Paused = paused;
		return true;
	}

	bool TweenRunner::IsPlaying(uint32_t id) const
	{
		const Tween* tween = Find(id);
		return tween && !tween->Paused;
	}

	bool TweenRunner::IsPaused(uint32_t id) const
	{
		const Tween* tween = Find(id);
		return tween && tween->Paused;
	}

	float TweenRunner::GetProgress(uint32_t id) const
	{
		const auto found = std::find_if(m_Tweens.begin(), m_Tweens.end(), [id](const Tween& tween) { return tween.Id == id; });
		if (found == m_Tweens.end())
			return id != 0 && id < m_NextId ? 1.0f : 0.0f;
		if (found->Status == State::Finished)
			return 1.0f;
		return found->Duration > 0.0f ? std::clamp(found->Elapsed / found->Duration, 0.0f, 1.0f) : 0.0f;
	}

	size_t TweenRunner::StopAll(lua_State* L, int targetIndex)
	{
		const int target = targetIndex != 0 ? lua_absindex(L, targetIndex) : 0;
		std::vector<uint32_t> stopped;
		// By index, with removals held back: an __eq metamethod runs Lua code, which may start, stop or
		// complete tweens, or fail (the error unwinds through here; DepthScope still removes them).
		const DepthScope depth(*this);
		for (size_t index = 0; index < m_Tweens.size(); index++)
		{
			const uint32_t id = m_Tweens[index].Id;
			const int targetRef = m_Tweens[index].TargetRef;
			if (m_Tweens[index].Status != State::Playing)
				continue;
			if (target != 0)
			{
				if (targetRef == LUA_NOREF)
					continue;
				lua_rawgeti(L, LUA_REGISTRYINDEX, targetRef);
				const bool same = lua_compare(L, -1, target, LUA_OPEQ) != 0;
				lua_pop(L, 1);
				if (!same)
					continue;
			}
			stopped.push_back(id);
		}
		size_t count = 0;
		for (uint32_t id : stopped)
			count += Stop(L, id) ? 1 : 0;
		return count;
	}

	TweenRunner::DepthScope::DepthScope(TweenRunner& runner)
		: m_Runner(runner)
	{
		m_Runner.m_Depth++;
	}

	TweenRunner::DepthScope::~DepthScope()
	{
		m_Runner.m_Depth--;
		m_Runner.Compact();
	}

	size_t TweenRunner::GetActiveCount() const
	{
		return static_cast<size_t>(std::count_if(m_Tweens.begin(), m_Tweens.end(), [](const Tween& tween) { return tween.Status == State::Playing; }));
	}

}
