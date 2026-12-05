#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Core/Version.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/Scripting/ScriptPrefs.h"

// Application (the host) and Prefs (persistent key/value storage per project).

namespace Melaphyre {

	namespace {

		constexpr int64_t MaxTargetFrameRate = 1000;

		bool IsEditor()
		{
			return ScriptEngine::IsEditor();
		}

		std::string Platform()
		{
#if defined(MP_PLATFORM_WINDOWS)
			return "Windows";
#elif defined(MP_PLATFORM_MACOS)
			return "macOS";
#else
			return "Linux";
#endif
		}

		bool IsPlaying(sol::this_state state)
		{
			Scene* scene = LuaContext::From(state).GetScene();
			return scene && scene->IsRunning();
		}

		void Quit(sol::stack_object exitCode, sol::this_state state)
		{
			LuaContext::RequireScene(state, "Application.Quit");
			int64_t code = 0;
			if (exitCode.valid() && exitCode.get_type() != sol::type::lua_nil)
			{
				if (exitCode.get_type() != sol::type::number || !lua_isinteger(state, exitCode.stack_index()))
					ScriptRaise(state, "Application.Quit: exitCode must be an integer (got {})", luaL_typename(state, exitCode.stack_index()));
				code = lua_tointeger(state, exitCode.stack_index());
				if (code < 0 || code > MaxQuitExitCode)
					ScriptRaise(state, "Application.Quit: exitCode must be between 0 and {} (got {})", MaxQuitExitCode, code);
			}
			ScriptEngine::RequestQuit(static_cast<int32_t>(code));
		}

		std::string Version()
		{
			const Ref<Project>& project = Project::GetActive();
			return project ? project->GetSettings().Version : std::string(DefaultProjectVersion);
		}

		std::string_view EngineVersion()
		{
			return VersionString;
		}

		int64_t GetTargetFrameRate()
		{
			return ScriptEngine::GetTargetFrameRate();
		}

		void SetTargetFrameRate(int64_t framesPerSecond, sol::this_state state)
		{
			LuaContext::RequireScene(state, "Application.targetFrameRate");
			if (framesPerSecond != UncappedFrameRate && (framesPerSecond < 1 || framesPerSecond > MaxTargetFrameRate))
				ScriptRaise(state, "Application.targetFrameRate must be -1 (no cap) or between 1 and {} (got {})", MaxTargetFrameRate, framesPerSecond);
			ScriptEngine::SetTargetFrameRate(static_cast<int32_t>(framesPerSecond));
		}

		void Check(lua_State* L, const Result<void>& result, std::string_view what)
		{
			if (result.IsError())
				ScriptRaise(L, "{}: {}", what, result.GetError());
		}

		sol::optional<std::string> GetString(std::string_view key, sol::optional<std::string> fallback)
		{
			if (std::optional<std::string> value = ScriptEngine::GetPrefs().GetString(key))
				return *value;
			return fallback;
		}

		void SetString(sol::this_state state, std::string_view key, std::string_view value)
		{
			Check(state, ScriptEngine::GetPrefs().SetString(key, value), "Prefs.SetString");
		}

		sol::optional<double> GetNumber(std::string_view key, sol::optional<double> fallback)
		{
			if (std::optional<double> value = ScriptEngine::GetPrefs().GetNumber(key))
				return *value;
			return fallback;
		}

		void SetNumber(sol::this_state state, std::string_view key, double value)
		{
			Check(state, ScriptEngine::GetPrefs().SetNumber(key, value), "Prefs.SetNumber");
		}

		sol::optional<bool> GetBool(std::string_view key, sol::optional<bool> fallback)
		{
			if (std::optional<bool> value = ScriptEngine::GetPrefs().GetBool(key))
				return *value;
			return fallback;
		}

		void SetBool(sol::this_state state, std::string_view key, bool value)
		{
			Check(state, ScriptEngine::GetPrefs().SetBool(key, value), "Prefs.SetBool");
		}

		bool HasKey(std::string_view key)
		{
			return ScriptEngine::GetPrefs().HasKey(key);
		}

		void DeleteKey(std::string_view key)
		{
			ScriptEngine::GetPrefs().DeleteKey(key);
		}

		void DeleteAll()
		{
			ScriptEngine::GetPrefs().DeleteAll();
		}

		void Save(sol::this_state state)
		{
			Check(state, ScriptEngine::GetPrefs().Save(), "Prefs.Save");
		}

	}

	void RegisterApplicationBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Application", "The application running the scene.")
			.Property("isEditor", "boolean", "True inside the editor (Play mode), false in an exported game.", &IsEditor)
			.Property("platform", "\"Windows\"|\"Linux\"|\"macOS\"", "The operating system.", &Platform)
			.Property("isPlaying", "boolean", "True while the scene is playing.", &IsPlaying)
			.Property("version", "string", "The game's version from the project settings (Project.Version, \"1.0\" when none is set).", &Version)
			.Property("engineVersion", "string", "The version of the Melaphyre engine running the game (\"major.minor.patch\").", &EngineVersion)
			.Property("targetFrameRate", "integer", "Frames per second the game asks the host to cap to: -1 (the default) for no cap beyond VSync, else 1 to 1000. It is not reset when the scene changes.", &GetTargetFrameRate, &SetTargetFrameRate)
			.Function("Quit", "(exitCode?: integer)", "Asks the host to quit after the current frame: an exported game closes and exits with exitCode (0 to 255, default 0; automated test runs report their failure count with it), the editor leaves Play mode.", &Quit);

		binder.Namespace("Prefs", "Strings, numbers and booleans that persist between runs, per project (Unity's PlayerPrefs). Saved by Save(), when Play stops and when the application exits.")
			.Function("GetString", "(key: string, default?: string): string|nil", "The stored string, else default (or nil).", &GetString)
			.Function("SetString", "(key: string, value: string)", "Stores a string (keys up to 256 bytes, values up to 1 MiB).", &SetString)
			.Function("GetNumber", "(key: string, default?: number): number|nil", "The stored number, else default (or nil).", &GetNumber)
			.Function("SetNumber", "(key: string, value: number)", "Stores a finite number.", &SetNumber)
			.Function("GetBool", "(key: string, default?: boolean): boolean|nil", "The stored boolean, else default (or nil).", &GetBool)
			.Function("SetBool", "(key: string, value: boolean)", "Stores a boolean.", &SetBool)
			.Function("HasKey", "(key: string): boolean", "True when a value is stored under key.", &HasKey)
			.Function("DeleteKey", "(key: string)", "Removes the value stored under key.", &DeleteKey)
			.Function("DeleteAll", "()", "Removes every stored value.", &DeleteAll)
			.Function("Save", "()", "Writes the values to disk now.", &Save);
	}

}
