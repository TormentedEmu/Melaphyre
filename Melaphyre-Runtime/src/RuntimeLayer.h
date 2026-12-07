#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/FrameLimiter.h"
#include "Melaphyre/Core/Layer.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Scripting/Debug/DebugAdapter.h"
#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	class DebugAdapterServer;
	class Scene;
	class SceneRenderer;
	struct CursorState;
	struct SceneLoadRequest;

	// The network role a run starts in every scene (--server, --host, --connect).
	enum class RuntimeNetworkRole
	{
		None = 0,
		Server,
		Host,
		Client
	};

	// What the game player runs and how it reports (Docs/Architecture.md §4.16).
	struct RuntimeSpecification
	{
		// The renderer's built-in demo scene instead of a game (no project).
		bool DemoScene = false;
		// The first scene as reference text ("Assets/Scenes/Level2.scene"); empty: the project's start scene.
		std::string StartScene;
		// Test run: the exit code is the number of failures, the sum of the code the game passes to
		// Application.Quit, script faults and other engine errors, unexercised Lua API (ApiCoverage)
		// and one for a run that ends before the game quit (TimeoutFrames reached, window closed).
		bool Test = false;
		uint64_t TimeoutFrames = 0; // Test: frames before an unfinished run ends (0: no limit)
		// Count Lua API use in every scene; members no script used are failures.
		bool ApiCoverage = false;
		// Frames per second when no script sets Application.targetFrameRate (0: as fast as possible):
		// --frame-rate, else the project's Player.HeadlessFrameRate in headless runs. Empty: no cap
		// (windowed runs are paced by VSync). Test runs ignore scripts' requests and are paced only by
		// --frame-rate (tests of networked games need real time between frames).
		std::optional<int32_t> FrameRate;
		// math.random seed of every scene (fixed in test runs); empty: from the clock.
		std::optional<int64_t> RandomSeed;
		// Prefs file for the run (test runs use a temporary one, deleted at the end); empty: the default.
		std::optional<std::filesystem::path> PrefsFile;
		// Input binding overrides for the run (test runs: a temporary file, deleted at the end); empty: the
		// player's file in the user data directory.
		std::optional<std::filesystem::path> InputOverridesFile;
		// --verify-report: where the run's VerificationReport goes when it ends (written atomically; a
		// report that cannot be written fails the run). Empty: no report.
		std::optional<std::filesystem::path> VerifyReportFile;
		uint64_t RequestedFrames = 0; // --frames, for the report (0: no limit)
		// Started after each scene starts (Docs/Design/Networking.md §8.3); the port and the server address
		// default to the project's Network settings.
		RuntimeNetworkRole Network = RuntimeNetworkRole::None;
		std::string NetworkAddress;           // Client: the server
		std::optional<uint16_t> NetworkPort;
		// Client: the run ends when the connection ends (exit code 0 when the server closed it, else 1).
		bool QuitOnDisconnect = false;
		// --profile: a profiler capture of the first ProfileFrames frames after the start scene starts,
		// written to this file once complete (or when the run ends first, with the frames it has); the
		// capture format, or a Chrome trace (ProfileChromeTrace). Docs/Design/Profiler.md §11.
		std::optional<std::filesystem::path> ProfileFile;
		uint32_t ProfileFrames = 300;
		bool ProfileChromeTrace = false;
		// --lua-debug-port: the Lua debugger's Debug Adapter Protocol server on 127.0.0.1 (VS Code attaches
		// to it; Docs/Design/LuaDebugger.md §8). Empty: off. --lua-debug-wait: the start scene loads once a
		// client attached and finished its configuration (so breakpoints in OnCreate and OnStart stop).
		std::optional<uint16_t> LuaDebugPort;
		bool LuaDebugWait = false;
	};

	// The game player (Melaphyre-Runtime): loads and starts the start scene of the active project,
	// updates it every frame, renders it from its primary camera with a SceneRenderer and copies the
	// image to the window (or renders offscreen when headless). It implements the scripting host
	// services: Application.Quit closes the application with the exit code, Screen reports the window
	// size, cursor requests go to the window, Scene.Load switches scenes after the frame (load errors
	// are raised in the calling script) and Application.targetFrameRate caps the frame rate.
	//
	// Errors logged by the engine ("Core" logger: script faults, asset, physics, audio and plugin
	// failures) and the player's own failures make the run fail: the exit code is at least 1, or counts
	// them in test runs. Messages scripts and plugins write themselves (Debug.LogError, Log.Error) are
	// the game's own output; games report failures through Application.Quit(exitCode). Push it above
	// the EngineLayer.
	//
	// With --lua-debug-port it hosts the Lua debugger: while the game is stopped at a breakpoint it keeps
	// the window and the debug adapter answering (Docs/Design/LuaDebugger.md §3).
	class RuntimeLayer : public Layer, public ILuaDebugHost, public IDebugAdapterHost
	{
	public:
		explicit RuntimeLayer(const RuntimeSpecification& specification);
		~RuntimeLayer() override;

		void OnAttach() override;
		void OnDetach() override;
		void OnUpdate(Timestep timestep) override;

		// ILuaDebugHost
		std::optional<std::string> GetStopBlocker() override;
		void PumpWhileStopped() override;
		// IDebugAdapterHost
		void TerminateDebuggee() override;
	private:
		void InstallHostServices();
		void RemoveHostServices();
		Result<void> OnSceneLoadRequested(const SceneLoadRequest& request);
		void OnQuitRequested(int32_t exitCode);
		void ApplyCursorState(const CursorState& state);

		Result<Ref<Scene>> LoadScene(AssetHandle handle, std::string_view reference) const;
		void StartScene(Ref<Scene> scene);
		// Starts the command line's network role in the scene that just started.
		void StartNetwork();
		// --quit-on-disconnect: quits once the client's session has ended.
		void CheckConnection();
		void StopScene();
		void SwitchToPendingScene();
		void UpdateScreenSize();

		void Render(Timestep timestep);
		void Present();

		// --lua-debug-port / --lua-debug-wait.
		void StartDebugAdapter();
		void WaitForDebugger();
		void StopDebugAdapter();
		// The frame-rate cap for this frame (<= 0: none), see RuntimeSpecification::FrameRate.
		int32_t GetFrameRateCap() const;

		// Counts the engine's error messages logged since the last call.
		void CountLoggedErrors();
		void RecordApiCoverage();
		// Lua API members no scene used; nullopt when no scene ever ran a script.
		std::optional<uint64_t> CountUnusedApi() const;
		// A failure the player found itself: logged and counted.
		void ReportFailure(std::string_view message);
		void Finish();
		// Writes the --verify-report file; false (logged) when it cannot be written.
		bool WriteReportFile(int exitCode) const;
		// --profile: starts the capture with the first scene, and writes it once it is complete; `finishing`
		// (the run ends) writes what there is.
		void StartProfiling();
		void WriteProfile(bool finishing);
	private:
		RuntimeSpecification m_Specification;
		nvrhi::CommandListHandle m_CommandList;
		glm::vec4 m_ClearColor = glm::vec4(0.0f);
		Ref<Scene> m_Scene;
		Ref<Scene> m_PendingScene; // Scene.Load: replaces m_Scene after the frame
		std::string m_PendingScenePath;
		Scope<SceneRenderer> m_Renderer;
		Scope<DebugAdapterServer> m_DebugAdapter;
		FrameLimiter m_FrameLimiter;
		std::map<std::string, uint64_t> m_ApiCoverage; // coverage label -> uses, over every scene
		std::string m_StartSceneReference; // what the run started with (verification report)
		std::string m_StartSceneName;      // set once the start scene runs
		uint64_t m_SceneFrames = 0;        // frames that updated a running scene
		uint64_t m_LogSequence = 0; // the newest log entry already counted
		uint64_t m_EngineErrors = 0;
		uint64_t m_Failures = 0;
		int32_t m_QuitExitCode = 0;
		float m_Time = 0.0f;
		bool m_Started = false; // the engine runs and the host services are installed
		bool m_StartSceneLoaded = false;
		bool m_QuitRequested = false;
		bool m_TimedOut = false;
		bool m_ProfileWritten = false;
	};

}
