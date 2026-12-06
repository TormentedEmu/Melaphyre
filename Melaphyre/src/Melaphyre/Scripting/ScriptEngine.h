#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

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
	struct ScriptingSettings;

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

	// The pixel size of the view scripts see (Screen.width/height, Camera conversions).
	struct ScriptScreenSize
	{
		uint32_t Width = 0;
		uint32_t Height = 0;

		bool operator==(const ScriptScreenSize&) const = default;
	};

	// How scripts want the mouse cursor (Screen.cursorVisible, Screen.cursorLockMode; Unity's
	// Cursor.visible and Cursor.lockState).
	enum class CursorLockMode : uint8_t
	{
		None = 0, // moves freely
		Locked,   // held at the centre of the view; mouse deltas keep arriving
		Confined  // kept inside the view
	};

	struct CursorState
	{
		bool Visible = true;
		CursorLockMode LockMode = CursorLockMode::None;

		bool operator==(const CursorState&) const = default;
	};

	// A Scene.Load request: the scene asset to switch to.
	struct SceneLoadRequest
	{
		AssetHandle Scene = 0;
		std::string Path; // its reference text ("Assets/Scenes/Level2.scene"), for messages
	};

	// Application.targetFrameRate without a cap.
	inline constexpr int32_t UncappedFrameRate = -1;
	// The largest exit code Application.Quit accepts (POSIX keeps the low 8 bits of an exit status).
	inline constexpr int32_t MaxQuitExitCode = 255;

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
		// Takes the memory limit and the instruction budgets from a project's settings, keeping the
		// random seed and coverage recording. Engine::OpenProjectAssets applies the active project's;
		// Lua states created afterwards use them.
		static void ApplyProjectSettings(const ScriptingSettings& settings);

		// Extension point for other modules; a module with the same name is replaced.
		static void AddBindingModule(ScriptBindingModule module);
		static void RemoveBindingModule(std::string_view name);
		static const std::vector<ScriptBindingModule>& GetBindingModules();

		// Application.Quit(exitCode): the runtime closes the application after the frame and exits with
		// the code (0 to MaxQuitExitCode), the editor stops Play mode. Without a handler the request is
		// logged and ignored.
		static void SetQuitHandler(std::function<void(int32_t exitCode)> handler);
		static void RequestQuit(int32_t exitCode = 0);

		// Application.isEditor.
		static void SetEditor(bool isEditor);
		static bool IsEditor();

		// --- Host services (the runtime player; the editor's Play mode) -------------------------
		// The view scripts draw into: the window in the runtime, the Game view in the editor. Input
		// mouse positions must be in the same pixels (from its top-left corner). Without a size set
		// by the host (nullopt), the active project's player resolution, else 1280 x 720.
		static void SetScreenSize(std::optional<ScriptScreenSize> size);
		static ScriptScreenSize GetScreenSize();

		// The cursor state scripts asked for. The handler applies it to the window; without one
		// (headless runs) requests are only recorded.
		static void SetCursorHandler(std::function<void(const CursorState&)> handler);
		static const CursorState& GetCursorState();
		// Records the state and forwards it to the handler (when it changed).
		static void RequestCursorState(const CursorState& state);

		// Screen.fullScreen: whether the game's window covers the screen. The handler switches the window;
		// without one (the editor's Game view, headless runs) requests are only recorded. Hosts with a
		// window report its actual state with SetFullscreenState (at start-up and when it changes).
		static void SetFullscreenHandler(std::function<void(bool fullscreen)> handler);
		static bool IsFullscreen();
		// Records the request and forwards it to the handler (when it changed).
		static void RequestFullscreen(bool fullscreen);
		static void SetFullscreenState(bool fullscreen);

		// Scene.Load: the handler receives a validated request (a Scene asset) from inside a script
		// call and switches scenes after the current frame (never from inside the call: the running
		// scene is still updating). The last request of a frame wins. Its error is raised in the
		// script. Without a handler Scene.Load raises an error saying that no host is installed.
		static void SetSceneLoadHandler(std::function<Result<void>(const SceneLoadRequest&)> handler);
		static bool HasSceneLoadHandler();
		static Result<void> RequestSceneLoad(const SceneLoadRequest& request);

		// Application.targetFrameRate: frames per second the host should cap its loop to
		// (UncappedFrameRate: no cap beyond VSync). The host reads it every frame.
		static void SetTargetFrameRate(int32_t framesPerSecond);
		static int32_t GetTargetFrameRate();

		// Back to the defaults (cursor visible and free, through the handler; no frame-rate cap; the
		// fullscreen record windowed, leaving the window as it is). For hosts when Play stops: these
		// requests deliberately survive Scene.Load, like Unity's.
		static void ResetHostRequests();

		// Prefs: persistent key/value store of the active project. The file defaults to
		// <user data directory>/Prefs/<project name>.prefs.yaml; tests redirect it.
		static ScriptPrefs& GetPrefs();
		static void SetPrefsFile(std::optional<std::filesystem::path> file);
		static std::filesystem::path GetPrefsFile();

		// Edit-mode script definitions (properties schema, errors), kept current by hot reload.
		static ScriptDefinitionCache& GetDefinitions();

		// Number of scenes whose scripting system is running (hot reload reports changes to them).
		static uint32_t GetRunningSystemCount();
		// Behaviour instances stopped by an error in any scene since the process started (each is also
		// logged as an engine error); hosts report it (the runtime's verification report).
		static uint64_t GetFaultCount();
	private:
		friend class ScriptSystem;
		static void OnSystemStarted();
		static void OnSystemStopped();
		static void OnInstanceFaulted();
	};

}
