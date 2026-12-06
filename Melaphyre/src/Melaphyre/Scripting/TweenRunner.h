#pragma once

#include "Melaphyre/Math/Easing.h"
#include "Melaphyre/Reflection/Value.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct lua_State;

namespace Melaphyre {

	class LuaContext;
	struct ScriptTime;

	// How a tween plays (the options table of Tween.To / Tween.Value).
	struct TweenSettings
	{
		Ease Easing = Ease::OutQuad;
		float Delay = 0.0f;  // seconds before it starts (the start value is read then)
		int32_t Loops = 0;   // repetitions after the first play; -1 = forever
		bool Yoyo = false;   // every other repetition plays backwards
		bool Unscaled = false; // unscaled time: keeps playing while the time scale is 0
	};

	// Lua tweens (Docs/Design/Animation.md §10.2): eased interpolation of numbers, Vec2/Vec3/Vec4,
	// colours and rotations, written each frame to target[key] (component fields, behaviour
	// properties, tables) or passed to a callback. One per running scene's ScriptSystem, updated after
	// OnUpdate and the coroutines. Writes go through the target's own __newindex, so component writes
	// notify the scene's systems. A write that fails (a destroyed entity) stops the tween with a
	// warning; an error in a callback is a script error. Main thread only.
	class TweenRunner
	{
	public:
		explicit TweenRunner(LuaContext& context);
		~TweenRunner();

		TweenRunner(const TweenRunner&) = delete;
		TweenRunner& operator=(const TweenRunner&) = delete;

		// Inside a Lua call: the target is at `targetIndex` of L's stack, `from` the current value of
		// target[key] (checked by the caller), `completeIndex` an optional onComplete function (0: none).
		uint32_t AddFieldTween(lua_State* L, int targetIndex, std::string key, Value from, Value to, float duration, const TweenSettings& settings, int completeIndex);
		// Inside a Lua call: `callbackIndex` is the onUpdate function.
		uint32_t AddValueTween(lua_State* L, Value from, Value to, float duration, int callbackIndex, const TweenSettings& settings, int completeIndex);

		void Update(const ScriptTime& time);

		// Stops where it is (no onComplete). False for unknown or finished tweens. `L` is the calling
		// thread (bindings may run on coroutines).
		bool Stop(lua_State* L, uint32_t id);
		// Jumps to the end value (the start value after an odd number of yoyo plays) and runs onComplete.
		bool Complete(lua_State* L, uint32_t id);
		bool SetPaused(uint32_t id, bool paused);
		bool IsPlaying(uint32_t id) const;
		bool IsPaused(uint32_t id) const;
		// Progress of the current play, 0..1 (1 once finished; 0 for unknown tweens).
		float GetProgress(uint32_t id) const;
		// Stops every tween (of the target at `targetIndex`, or all with 0); returns how many.
		size_t StopAll(lua_State* L, int targetIndex);
		size_t GetActiveCount() const;
		// Releases every tween's references (before the Lua state closes).
		void Clear();

		// The value between `from` and `to` at eased progress `t` (rotations slerp along the shorter
		// arc); `from` and `to` have the same type: Float, Vec2, Vec3, Vec4, Color3, Color4 or Quat.
		static Value Interpolate(const Value& from, const Value& to, float t);
		// Brings a value into the form tweens interpolate (integers become floats); nullopt for types
		// that cannot be tweened.
		static std::optional<Value> ToTweenable(const Value& value);
	private:
		enum class State : uint8_t
		{
			Playing = 0,
			Finished,
			Stopped
		};

		struct Tween
		{
			uint32_t Id = 0;
			int TargetRef = -2;   // LUA_NOREF: a value tween
			int CallbackRef = -2;
			int CompleteRef = -2;
			std::string Key;
			Value From;
			Value To;
			float Duration = 0.0f;
			float Elapsed = 0.0f;
			int32_t LoopsDone = 0;
			TweenSettings Settings;
			State Status = State::Playing;
			bool Paused = false;
			bool Started = false; // the delay has passed and the start value is known
		};

		// Playing tweens only. Lua calls may add tweens and reallocate the vector: the members below take
		// indexes and never keep a reference across a call.
		Tween* Find(uint32_t id);
		const Tween* Find(uint32_t id) const;
		void Advance(size_t index, float deltaTime);
		// Reads target[key] into the tween's start value; false (and a warning) when that fails.
		bool ReadStart(lua_State* L, size_t index);
		// Writes the value for progress `t` of the current play; false when the tween had to stop.
		bool Apply(lua_State* L, size_t index, float t);
		// Ends the tween (finished or stopped), releases its references and runs onComplete.
		void Finish(lua_State* L, size_t index, bool runCallback);
		void Release(Tween& tween);
	private:
		LuaContext& m_Context;
		std::vector<Tween> m_Tweens;
		uint32_t m_NextId = 1;
		bool m_Updating = false;
	};

}
