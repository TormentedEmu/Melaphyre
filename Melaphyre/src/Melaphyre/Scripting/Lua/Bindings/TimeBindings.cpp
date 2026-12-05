#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

// Time: the clock of the running scene. Values come from the engine's timestep, never the wall
// clock, so runs with the same inputs are reproducible.

namespace Melaphyre {

	namespace {

		const ScriptTime& RequireTime(lua_State* L, std::string_view what)
		{
			LuaContext::RequireScene(L, what);
			ScriptSystem* system = LuaContext::From(L).GetScriptSystem();
			if (!system)
				ScriptRaise(L, "{} requires a running scene", what);
			return system->GetTime();
		}

		double DeltaTime(sol::this_state state)
		{
			const ScriptTime& time = RequireTime(state, "Time.deltaTime");
			return time.InFixedUpdate ? time.FixedDeltaTime : time.DeltaTime;
		}

		double FixedDeltaTime(sol::this_state state)
		{
			return RequireTime(state, "Time.fixedDeltaTime").FixedDeltaTime;
		}

		double CurrentTime(sol::this_state state)
		{
			return RequireTime(state, "Time.time").Time;
		}

		double UnscaledTime(sol::this_state state)
		{
			return RequireTime(state, "Time.unscaledTime").UnscaledTime;
		}

		double UnscaledDeltaTime(sol::this_state state)
		{
			return RequireTime(state, "Time.unscaledDeltaTime").UnscaledDeltaTime;
		}

		bool InFixedTimeStep(sol::this_state state)
		{
			return LuaContext::RequireScene(state, "Time.inFixedTimeStep").IsInFixedUpdate();
		}

		int64_t FrameCount(sol::this_state state)
		{
			return static_cast<int64_t>(RequireTime(state, "Time.frameCount").FrameCount);
		}

		double GetTimeScale(sol::this_state state)
		{
			return LuaContext::RequireScene(state, "Time.timeScale").GetTimeScale();
		}

		void SetTimeScale(sol::this_state state, double scale)
		{
			Scene& scene = LuaContext::RequireScene(state, "Time.timeScale");
			if (!std::isfinite(scale) || scale < 0.0 || scale > 100.0)
				ScriptRaise(state, "Time.timeScale must be between 0 and 100 (got {})", scale);
			scene.SetTimeScale(static_cast<float>(scale));
		}

	}

	void RegisterTimeBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Time", "Frame timing of the running scene (seconds).")
			.Property("deltaTime", "number", "Scaled seconds since the last frame; the fixed step inside OnFixedUpdate.", &DeltaTime)
			.Property("fixedDeltaTime", "number", "The fixed timestep of OnFixedUpdate and physics.", &FixedDeltaTime)
			.Property("inFixedTimeStep", "boolean", "True while OnFixedUpdate callbacks run (CharacterController:Move without deltaTime then covers one fixed step).", &InFixedTimeStep)
			.Property("time", "number", "Scaled seconds since the scene started playing.", &CurrentTime)
			.Property("unscaledTime", "number", "Seconds since the scene started, ignoring timeScale (keeps running while timeScale is 0, for pause menus).", &UnscaledTime)
			.Property("unscaledDeltaTime", "number", "This frame's seconds ignoring timeScale (also while timeScale is 0).", &UnscaledDeltaTime)
			.Property("frameCount", "integer", "Frames run since the scene started (the first frame is 1).", &FrameCount)
			.Property("timeScale", "number", "Multiplier of game time: 0 pauses gameplay, 0.5 is slow motion (0 to 100).", &GetTimeScale, &SetTimeScale);
	}

}
