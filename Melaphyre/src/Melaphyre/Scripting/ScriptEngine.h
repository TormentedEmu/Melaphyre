#pragma once

#include "Melaphyre/Core/Base.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class IScriptAssetProvider;
	class LuaApiBinder;
	class ScriptDefinitionCache;
	class ScriptPrefs;

	// Limits and seeding of every Lua state the engine creates (project settings; tests use small
	// budgets).
	struct ScriptSettings
	{
		size_t MemoryLimit = 512ull * 1024 * 1024; // bytes per Lua state; 0 = unlimited
		uint64_t InstructionBudget = 250'000'000;  // per engine→Lua call (≈ 1 s of pure Lua); 0 = unlimited
		uint64_t DefinitionBudget = 10'000'000;    // evaluating the top level of a script file
		std::optional<int64_t> RandomSeed;         // math.random seed; nullopt: from the clock (logged)
		bool RecordApiCoverage = false;            // count API use per Lua state (the coverage test)
	};

	// Lua bindings contributed by another module (physics, audio, plugins). `Register` runs for
	// every new Lua state, after the built-in API, and binds through the LuaApiBinder
	// (Scripting/Lua/LuaApiBinder.h), which also records the documentation and coverage metadata.
	struct ScriptBindingModule
	{
		std::string Name;
		std::function<void(LuaApiBinder& binder)> Register;
	};

	// Process-wide state of the Lua scripting module (Docs/Architecture.md §4.11): the script asset
	// provider, settings, binding modules, the edit-mode definition cache and the Prefs store. Every
	// function runs on the main thread. Initialize() registers the "Scripting" scene system, which
	// creates one sandboxed Lua state per running scene.
	class ScriptEngine
	{
	public:
		static void Initialize();
		static void Shutdown();
		static bool IsInitialized();

		// Where script sources and prefabs come from (the asset manager; tests use an in-memory
		// provider). May be null: scenes with scripts then report that scripts cannot be loaded.
		static void SetAssetProvider(Ref<IScriptAssetProvider> provider);
		static const Ref<IScriptAssetProvider>& GetAssetProvider();

		static const ScriptSettings& GetSettings();
		static void SetSettings(const ScriptSettings& settings);

		// Extension point for other modules; a module with the same name is replaced.
		static void AddBindingModule(ScriptBindingModule module);
		static void RemoveBindingModule(std::string_view name);
		static const std::vector<ScriptBindingModule>& GetBindingModules();

		// Application.Quit(): the runtime closes the application, the editor stops Play mode. Without
		// a handler the request is logged and ignored.
		static void SetQuitHandler(std::function<void()> handler);
		static void RequestQuit();

		// Application.isEditor.
		static void SetEditor(bool isEditor);
		static bool IsEditor();

		// Prefs: persistent key/value store of the active project. The file defaults to
		// <user data directory>/Prefs/<project name>.prefs.yaml; tests redirect it.
		static ScriptPrefs& GetPrefs();
		static void SetPrefsFile(std::optional<std::filesystem::path> file);
		static std::filesystem::path GetPrefsFile();

		// Edit-mode script definitions (properties schema, errors), kept current by hot reload.
		static ScriptDefinitionCache& GetDefinitions();

		// Number of scenes whose scripting system is running (hot reload reports changes to them).
		static uint32_t GetRunningSystemCount();
	private:
		friend class ScriptSystem;
		static void OnSystemStarted();
		static void OnSystemStopped();
	};

}
