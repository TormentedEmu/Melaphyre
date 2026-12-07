#pragma once

#include "Melaphyre/Core/Assert.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Core/GraphicsContext.h"
#include "Melaphyre/Core/InputState.h"
#include "Melaphyre/Core/LayerStack.h"
#include "Melaphyre/Core/UIFrameHost.h"
#include "Melaphyre/Core/Window.h"
#include "Melaphyre/Events/ApplicationEvent.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Melaphyre {

	struct ApplicationCommandLineArgs
	{
		int Count = 0;
		char** Args = nullptr;

		const char* operator[](int index) const
		{
			MP_CORE_ASSERT(index >= 0 && index < Count, "Command-line argument index {} out of range", index);
			return Args[index];
		}
	};

	struct ApplicationSpecification
	{
		std::string Name = "Melaphyre Application";
		// Empty: keep the working directory the process was started in.
		std::filesystem::path WorkingDirectory;
		ApplicationCommandLineArgs CommandLineArgs;
		// Run without a window (tests, batch runs, servers). Layers must check HasWindow().
		bool Headless = false;
		uint32_t WindowWidth = 1600;
		uint32_t WindowHeight = 900;
		bool WindowResizable = true;
		bool WindowFullscreen = false; // borderless fullscreen on the window's monitor
		// Stop after this many frames (automated runs); run until closed when empty.
		std::optional<uint64_t> FrameLimit;
		// Every frame's timestep in seconds, whatever the wall clock (deterministic automated runs);
		// the measured frame time when empty. Must be positive and finite.
		std::optional<float> FixedFrameTime;
	};

	// The application: owns the window (unless headless), the input state and the layer stack, and
	// runs the main loop. One instance exists at a time, created by CreateApplication().
	//
	// Each frame: work submitted with SubmitToMainThread() runs, window events are processed
	// (input first, then layers from the top down), the input state is latched, the graphics context
	// begins a frame, the layers are updated from the bottom up, the UI frame host (if any) wraps every
	// layer's OnImGuiRender(), and the graphics context ends the frame (presents). While the window is
	// minimized none of this runs and the loop sleeps until the window system has events. A lost GPU
	// device ends the loop with exit code 1; the GPU is idle before the layers are detached.
	class Application
	{
	public:
		explicit Application(const ApplicationSpecification& specification);
		virtual ~Application();

		Application(const Application&) = delete;
		Application& operator=(const Application&) = delete;

		// Runs the main loop until Close() is called, the window is closed or the frame limit is
		// reached. Returns immediately when the window could not be created.
		void Run();
		// Ends the main loop after the current frame. Thread-safe.
		void Close();
		// Detaches every layer (top first) once the GPU is idle; the destructor does it too.
		// ApplicationMain() calls it before reading the exit code, so layers may still set the exit
		// code in OnDetach() (results of work they finish while shutting down).
		void DetachAllLayers();

		void OnEvent(Event& event);

		// --- Nested frames (the Lua debugger's stop loop, Docs/Design/LuaDebugger.md §3) -----------------
		// From inside a layer's OnUpdate that cannot return yet (the game is stopped in the debugger
		// mid-frame): BeginNestedFrames() once, then RunNestedFrame() runs one frame of `update` instead of
		// the layers' OnUpdate, the UI frame (every layer's OnImGuiRender), presents it and handles the
		// window's events; the main-thread queue and the layers' updates wait for the real next frame.
		// While the window is minimized it only waits for events. FinishNestedFrames() then leaves the
		// graphics frame as the interrupted code had it, so it finishes its frame as if nothing happened.
		// Each nested frame is a profiler frame of its own (Profiler frames nest). Main thread only.
		void BeginNestedFrames();
		void RunNestedFrame(const std::function<void(Timestep)>& update);
		void FinishNestedFrames();
		// Window events only (a host without a UI frame: the game player's stop loop); records the time so
		// the next frame's timestep does not include the wait.
		void PollEventsWhileStopped(std::chrono::milliseconds wait);

		// Layer stack changes made from layer callbacks take effect once the current iteration over
		// the layers has finished.
		Layer& PushLayer(Scope<Layer> layer);
		Layer& PushOverlay(Scope<Layer> overlay);
		void PopLayer(Layer& layer);
		void PopOverlay(Layer& overlay);

		template<typename T, typename... Args>
		T& PushLayer(Args&&... args)
		{
			return static_cast<T&>(PushLayer(CreateScope<T>(std::forward<Args>(args)...)));
		}

		template<typename T, typename... Args>
		T& PushOverlay(Args&&... args)
		{
			return static_cast<T&>(PushOverlay(CreateScope<T>(std::forward<Args>(args)...)));
		}

		// Queues `function` to run on the main thread at the start of the next frame. Thread-safe.
		void SubmitToMainThread(std::function<void()> function);

		// The graphics device the main loop drives, or null without graphics. Not owned: the engine
		// sets it when it creates the device and clears it before destroying the device.
		void SetGraphicsContext(GraphicsContext* context) { m_GraphicsContext = context; }
		GraphicsContext* GetGraphicsContext() const { return m_GraphicsContext; }
		// The UI layer that wraps Layer::OnImGuiRender() each frame, or null. Not owned: the UI layer
		// sets it when attached and clears it when detached.
		void SetUIFrameHost(UIFrameHost* host) { m_UIFrameHost = host; }
		UIFrameHost* GetUIFrameHost() const { return m_UIFrameHost; }

		bool HasWindow() const { return m_Window != nullptr; }
		Window& GetWindow();
		InputState& GetInputState() { return m_InputState; }
		const ApplicationSpecification& GetSpecification() const { return m_Specification; }

		bool IsRunning() const { return m_Running; }
		bool IsMinimized() const { return m_Minimized; }
		uint64_t GetFrameCount() const { return m_FrameCount; }

		// The process exit code returned from main(); 0 unless set (or the window failed to open).
		int GetExitCode() const { return m_ExitCode; }
		void SetExitCode(int exitCode) { m_ExitCode = exitCode; }

		static Application& Get();
		static bool Exists() { return s_Instance != nullptr; }
	private:
		bool OnWindowClose(WindowCloseEvent& event);
		bool OnWindowResize(WindowResizeEvent& event);
		void RunFrame(Timestep timestep);
		void ExecuteMainThreadQueue();
		void ApplyPendingLayerOperations();
	private:
		enum class LayerOperation
		{
			PushLayer = 0,
			PushOverlay,
			PopLayer,
			PopOverlay
		};

		struct PendingLayerOperation
		{
			LayerOperation Operation = LayerOperation::PushLayer;
			Scope<Layer> NewLayer;    // for pushes
			Layer* Target = nullptr;  // for pops
			std::string TargetName;   // for pops, saved while the target is known to be alive
		};

		ApplicationSpecification m_Specification;
		Scope<Window> m_Window;
		GraphicsContext* m_GraphicsContext = nullptr;
		UIFrameHost* m_UIFrameHost = nullptr;
		InputState m_InputState;
		LayerStack m_LayerStack;
		uint32_t m_LayerIterationDepth = 0;
		std::vector<PendingLayerOperation> m_PendingLayerOperations;

		std::atomic<bool> m_Running = true;
		bool m_Minimized = false;
		int m_ExitCode = 0;
		uint64_t m_FrameCount = 0;
		double m_LastFrameTime = 0.0;
		bool m_GraphicsFrameBegun = false; // between a successful BeginFrame and its EndFrame
		bool m_NestedFramesRestoreBegun = false;

		std::vector<std::function<void()>> m_MainThreadQueue;
		std::vector<std::function<void()>> m_ExecutingMainThreadQueue;
		std::mutex m_MainThreadQueueMutex;

		static Application* s_Instance;
	};

	// What CreateApplication() returns: the application to run, or (when App is null) the exit code
	// to return right away, for example after printing --help or reporting invalid arguments.
	struct ApplicationLaunch
	{
		Scope<Application> App;
		int ExitCode = 0;
	};

	// Defined by each executable (EditorApp.cpp, RuntimeApp.cpp); called by ApplicationMain().
	ApplicationLaunch CreateApplication(const ApplicationCommandLineArgs& args);

	// The body of main() (see EntryPoint.h): initializes logging (the log file is named after the
	// executable), installs the fatal-error handler, runs the application returned by
	// CreateApplication(), detaches its layers and shuts everything down. Returns the process exit
	// code (read after the layers detached).
	int ApplicationMain(int argc, char** argv);

	// --log-file <PATH>: the log goes to PATH (emptied first, never rotated) instead of
	// <user log directory>/<executable name>.log. ApplicationMain() applies it before anything logs.
	inline constexpr std::string_view LogFileOptionName = "log-file";

	// --help or --version: the run only prints, so ApplicationMain() logs neither to the console nor to a
	// file (the output stays parseable and the log files of real runs are not rotated away).
	bool IsInformationalCommandLine(int argc, const char* const* argv);

	// Parses the command line of a standard application. Declares --headless, --frames <N> and
	// --log-file <PATH> in addition to the options already declared on `commandLine`, and applies them
	// to `specification`. Returns std::nullopt to go on, or the exit code to return right away: 0
	// after printing the help text for --help, 2 after reporting invalid arguments (also a log file
	// that could not be opened).
	std::optional<int> ParseApplicationCommandLine(CommandLine& commandLine, const ApplicationCommandLineArgs& args, ApplicationSpecification& specification);

}
