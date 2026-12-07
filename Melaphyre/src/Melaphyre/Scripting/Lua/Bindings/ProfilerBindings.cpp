#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

// Profiler: markers scripts put around their own code (Profiler.BeginSample / EndSample / Sample), recorded
// as scopes of the script's callback (Docs/Design/Profiler.md §10), whether recording is on, and the last
// frame's CPU and GPU times. Samples pair inside one callback: the engine ends the ones a callback leaves
// open (with a warning), and EndSample without an open sample is an error, whether the profiler records
// or not.

namespace Melaphyre {

	namespace {

		constexpr size_t MaxSampleNameLength = 256;
		// Distinct names: sample names built from changing data (a frame number) would grow the profiler's
		// tables without end.
		constexpr size_t MaxSampleNames = 10000;

		struct NameHash
		{
			using is_transparent = void;
			size_t operator()(std::string_view text) const { return std::hash<std::string_view>()(text); }
		};

		// Sample names to scopes; Lua runs on the main thread only.
		std::unordered_map<std::string, ProfileScopeId, NameHash, std::equal_to<>>& SampleScopes()
		{
			static std::unordered_map<std::string, ProfileScopeId, NameHash, std::equal_to<>> s_Scopes;
			return s_Scopes;
		}

		ProfileScopeId SampleScope(std::string_view name, std::string_view function, lua_State* L)
		{
			if (name.empty() || name.size() > MaxSampleNameLength)
				ScriptRaise(L, "{}: the sample name must have 1 to {} characters (got {})", function, MaxSampleNameLength, name.size());
			auto& scopes = SampleScopes();
			if (const auto it = scopes.find(name); it != scopes.end())
				return it->second;
			if (scopes.size() >= MaxSampleNames)
				ScriptRaise(L, "{}: more than {} different sample names; name samples after the code they measure, not after changing data", function, MaxSampleNames);
			const ProfileScopeId scope = Profiler::RegisterScope(name, ProfileCategory::Scripts, ProfileScopeKind::UserMarker);
			scopes.emplace(std::string(name), scope);
			return scope;
		}

		void RaiseResult(lua_State* L, ProfileUserSampleResult result, std::string_view function, std::string_view name)
		{
			switch (result)
			{
				case ProfileUserSampleResult::Ok: return;
				case ProfileUserSampleResult::NotOpen: ScriptRaise(L, "{}: no sample is open in this callback (BeginSample and EndSample pair inside one callback)", function);
				case ProfileUserSampleResult::NameMismatch:
				{
					const std::optional<ProfileScopeId> open = Profiler::GetInnermostUserSample();
					ScriptRaise(L, "{}('{}'): the innermost open sample is '{}'", function, name, open ? Profiler::GetScopeInfo(*open).Name : std::string());
				}
				case ProfileUserSampleResult::TooDeep: ScriptRaise(L, "{}: more than {} samples are open", function, Profiler::MaxUserSampleDepth);
			}
		}

		void BeginSample(std::string_view name, sol::this_state state)
		{
			RaiseResult(state, Profiler::BeginUserSample(SampleScope(name, "Profiler.BeginSample", state)), "Profiler.BeginSample", name);
		}

		void EndSample(sol::optional<std::string_view> name, sol::this_state state)
		{
			const std::optional<ProfileScopeId> expected = name ? std::optional<ProfileScopeId>(SampleScope(*name, "Profiler.EndSample", state)) : std::nullopt;
			RaiseResult(state, Profiler::EndUserSample(expected), "Profiler.EndSample", name ? *name : std::string_view());
		}

		// Profiler.Sample(name, fn, ...): fn(...) inside a sample, its results returned; the sample ends
		// even when fn raises an error (which is raised again).
		int SampleCFunction(lua_State* L)
		{
			size_t length = 0;
			const char* text = lua_type(L, 1) == LUA_TSTRING ? lua_tolstring(L, 1, &length) : nullptr;
			if (!text)
				ScriptRaise(L, "Profiler.Sample: argument 1 (name) must be a string (got {})", luaL_typename(L, 1));
			if (lua_type(L, 2) != LUA_TFUNCTION)
				ScriptRaise(L, "Profiler.Sample: argument 2 (fn) must be a function (got {})", luaL_typename(L, 2));
			const std::string_view name(text, length);
			const ProfileScopeId scope = SampleScope(name, "Profiler.Sample", L);
			const uint32_t depth = Profiler::GetUserSampleDepth();
			RaiseResult(L, Profiler::BeginUserSample(scope), "Profiler.Sample", name);
			const int arguments = lua_gettop(L) - 2;
			const int status = lua_pcall(L, arguments, LUA_MULTRET, 0);
			// Ends this sample and whatever fn left open inside it.
			Profiler::CloseUserSamples(depth);
			if (status != LUA_OK)
				return lua_error(L);
			return lua_gettop(L) - 1;
		}

		bool IsEnabled()
		{
			return Profiler::IsEnabled();
		}

		void SetEnabled(bool enabled)
		{
			Profiler::SetEnabled(enabled);
		}

		std::optional<double> LastCpuFrameTime()
		{
			return Profiler::GetLastCpuFrameTime();
		}

		std::optional<double> LastGpuFrameTime()
		{
			return Profiler::GetLastGpuFrameTime();
		}

	}

	void RegisterProfilerBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Profiler", "Markers around your own code in the engine's profiler (the editor's Profiler window, profiler.* commands, Melaphyre-Runtime --profile), and the last frame's times. Samples nest and must end in the callback that began them.")
			.Function("BeginSample", "(name: string)", "Starts a sample named `name` (1 to 256 characters) inside the current callback; it shows in the profiler under the callback. Costs next to nothing while the profiler does not record.", &BeginSample)
			.Function("EndSample", "(name?: string)", "Ends the innermost open sample; with a name, raises an error unless that is the innermost one. Raises an error when the callback has no open sample.", &EndSample)
			.RawFunction("Sample", "(name: string, fn: function, ...: any): any", "Calls fn(...) inside a sample and returns its results; the sample ends even when fn raises an error. fn must not yield.", &SampleCFunction)
			.Property("enabled", "boolean", "Whether the profiler records frames; set it to start or stop recording (like the Profiler window's record button).", &IsEnabled, &SetEnabled)
			.Property("lastCpuFrameTime", "number|nil", "Milliseconds of the main thread's last recorded frame; nil while nothing was recorded.", &LastCpuFrameTime)
			.Property("lastGpuFrameTime", "number|nil", "Milliseconds of the GPU's passes in the last frame whose timings are in (a few frames late); nil without GPU timings.", &LastGpuFrameTime);
	}

}
