#include "mppch.h"
#include "Application.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Input.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Debug/Profiler.h"

#include <cmath>
#include <cstdio>
#include <system_error>

namespace Melaphyre {

	Application* Application::s_Instance = nullptr;

	// How long a minimized application sleeps between checks when the window system has no events.
	static constexpr double MinimizedWaitTimeout = 0.1;

	Application::Application(const ApplicationSpecification& specification)
		: m_Specification(specification)
	{
		MP_PROFILE_FUNCTION();

		MP_CORE_ASSERT(!s_Instance, "Only one Application may exist at a time");
		s_Instance = this;
		Input::SetActiveState(&m_InputState);

		if (m_Specification.FixedFrameTime && !(std::isfinite(*m_Specification.FixedFrameTime) && *m_Specification.FixedFrameTime > 0.0f))
		{
			MP_CORE_ERROR("Ignoring the fixed frame time {} of '{}': it must be a positive number of seconds", *m_Specification.FixedFrameTime, m_Specification.Name);
			m_Specification.FixedFrameTime.reset();
		}

		if (!m_Specification.WorkingDirectory.empty())
		{
			std::error_code error;
			std::filesystem::current_path(m_Specification.WorkingDirectory, error);
			if (error)
				MP_CORE_ERROR("Cannot change the working directory to '{}': {}", m_Specification.WorkingDirectory, error.message());
		}

		if (!m_Specification.Headless)
		{
			WindowSpecification windowSpecification;
			windowSpecification.Title = m_Specification.Name;
			windowSpecification.Width = m_Specification.WindowWidth;
			windowSpecification.Height = m_Specification.WindowHeight;
			windowSpecification.Resizable = m_Specification.WindowResizable;
			windowSpecification.Fullscreen = m_Specification.WindowFullscreen;

			Result<Scope<Window>> window = Window::Create(windowSpecification);
			if (!window)
			{
				MP_CORE_CRITICAL("Cannot open the window of '{}': {}", m_Specification.Name, window.GetError());
				m_Running = false;
				m_ExitCode = 1;
				return;
			}

			m_Window = std::move(*window);
			m_Window->SetEventCallback(MP_BIND_EVENT_FN(OnEvent));
		}

		MP_CORE_INFO("Application '{}' started ({})", m_Specification.Name, m_Window ? "windowed" : "headless");
	}

	Application::~Application()
	{
		MP_PROFILE_FUNCTION();

		// Layers detach while the window still exists.
		DetachAllLayers();
		m_UIFrameHost = nullptr;
		m_GraphicsContext = nullptr;
		m_Window.reset();

		Input::SetActiveState(nullptr);
		s_Instance = nullptr;
		MP_CORE_INFO("Application '{}' shut down after {} frame(s)", m_Specification.Name, m_FrameCount);
	}

	void Application::Run()
	{
		MP_PROFILE_FUNCTION();

		m_LastFrameTime = Platform::GetTime();
		while (m_Running)
		{
			// One profiler frame per iteration (Docs/Design/Profiler.md); a minimized window's wait is
			// outside it.
			std::optional<ProfileFrameScope> profileFrame(std::in_place);

			const double time = Platform::GetTime();
			const Timestep timestep(m_Specification.FixedFrameTime.value_or(static_cast<float>(time - m_LastFrameTime)));
			m_LastFrameTime = time;

			ExecuteMainThreadQueue();

			if (m_Window)
			{
				MP_PROFILE_SCOPE_CATEGORY("Poll Events", Input);
				m_Window->PollEvents();
				m_Window->PollGamepads(m_InputState);
				m_Minimized = m_Window->IsMinimized();
			}

			if (m_GraphicsContext && m_GraphicsContext->IsLost())
			{
				MP_CORE_CRITICAL("The GPU device was lost; '{}' is closing", m_Specification.Name);
				m_ExitCode = 1;
				m_Running = false;
				break;
			}

			m_InputState.BeginFrame();
			if (!m_Minimized)
				RunFrame(timestep);
			m_InputState.EndFrame();

			m_FrameCount++;
			if (m_Specification.FrameLimit && m_FrameCount >= *m_Specification.FrameLimit)
				m_Running = false;
			profileFrame.reset();

			// A minimized window shows nothing: sleep until the window system has events instead of
			// spinning.
			if (m_Running && m_Minimized && m_Window)
				m_Window->WaitEvents(MinimizedWaitTimeout);
		}

		// The GPU finishes the last frames before the layers that own its resources are detached.
		if (m_GraphicsContext)
			m_GraphicsContext->WaitIdle();
	}

	void Application::RunFrame(Timestep timestep)
	{
		MP_PROFILE_FUNCTION();

		// A lost device is reported by the check at the start of the next iteration.
		if (m_GraphicsContext && !m_GraphicsContext->BeginFrame())
			return;
		m_GraphicsFrameBegun = m_GraphicsContext != nullptr;

		m_LayerIterationDepth++;
		for (Scope<Layer>& layer : m_LayerStack)
			layer->OnUpdate(timestep);

		if (m_UIFrameHost)
		{
			m_UIFrameHost->BeginUIFrame();
			for (Scope<Layer>& layer : m_LayerStack)
				layer->OnImGuiRender();
			m_UIFrameHost->EndUIFrame();
		}
		m_LayerIterationDepth--;
		ApplyPendingLayerOperations();

		if (m_GraphicsContext && m_GraphicsFrameBegun)
			m_GraphicsContext->EndFrame();
		m_GraphicsFrameBegun = false;
	}

	void Application::RunNestedFrame(const std::function<void(Timestep)>& update)
	{
		MP_PROFILE_FUNCTION();
		// A profiler frame of its own (flagged Nested) inside the stopped one: the profiler keeps recording
		// and publishing the editor's frames however long the stop lasts, and the stopped frame is one long
		// frame around them (Docs/Design/Profiler.md §4).
		const ProfileFrameScope profileFrame;

		const double time = Platform::GetTime();
		const Timestep timestep(m_Specification.FixedFrameTime.value_or(static_cast<float>(time - m_LastFrameTime)));
		m_LastFrameTime = time;

		if (m_Window)
		{
			m_Window->PollEvents();
			m_Window->PollGamepads(m_InputState);
			m_Minimized = m_Window->IsMinimized();
		}
		if (m_GraphicsContext && m_GraphicsContext->IsLost())
		{
			MP_CORE_CRITICAL("The GPU device was lost; '{}' is closing", m_Specification.Name);
			m_ExitCode = 1;
			m_Running = false;
			return;
		}
		m_InputState.BeginFrame();
		update(timestep);
		if (m_Minimized || !m_Running)
		{
			m_InputState.EndFrame();
			if (m_Running && m_Window)
				m_Window->WaitEvents(MinimizedWaitTimeout);
			return;
		}
		// The interrupted frame's graphics frame is used by the first nested frame; later ones begin
		// their own.
		if (m_GraphicsContext && !m_GraphicsFrameBegun)
		{
			if (!m_GraphicsContext->BeginFrame())
			{
				m_InputState.EndFrame();
				return;
			}
			m_GraphicsFrameBegun = true;
		}
		if (m_UIFrameHost)
		{
			m_UIFrameHost->BeginUIFrame();
			for (Scope<Layer>& layer : m_LayerStack)
				layer->OnImGuiRender();
			m_UIFrameHost->EndUIFrame();
		}
		if (m_GraphicsContext && m_GraphicsFrameBegun)
			m_GraphicsContext->EndFrame();
		m_GraphicsFrameBegun = false;
		m_InputState.EndFrame();
	}

	void Application::BeginNestedFrames()
	{
		m_NestedFramesRestoreBegun = m_GraphicsFrameBegun;
	}

	void Application::FinishNestedFrames()
	{
		m_LastFrameTime = Platform::GetTime();
		if (m_NestedFramesRestoreBegun && m_GraphicsContext && !m_GraphicsFrameBegun && !m_GraphicsContext->IsLost())
			m_GraphicsFrameBegun = m_GraphicsContext->BeginFrame();
	}

	void Application::PollEventsWhileStopped(std::chrono::milliseconds wait)
	{
		if (m_Window)
		{
			m_Window->PollEvents();
			m_Window->PollGamepads(m_InputState);
			m_Minimized = m_Window->IsMinimized();
			if (m_Running && wait.count() > 0)
				m_Window->WaitEvents(std::chrono::duration<double>(wait).count());
		}
		m_LastFrameTime = Platform::GetTime();
	}

	void Application::Close()
	{
		m_Running = false;
	}

	void Application::DetachAllLayers()
	{
		// Layers own GPU resources: the GPU finishes its work before they are detached.
		if (m_GraphicsContext)
			m_GraphicsContext->WaitIdle();
		m_LayerStack.Clear();
	}

	void Application::OnEvent(Event& event)
	{
		MP_PROFILE_FUNCTION();

		// The input state sees every event, also those a layer handles, so it never misses a release.
		m_InputState.OnEvent(event);

		EventDispatcher dispatcher(event);
		dispatcher.Dispatch<WindowResizeEvent>(MP_BIND_EVENT_FN(OnWindowResize));

		m_LayerIterationDepth++;
		for (auto it = m_LayerStack.rbegin(); it != m_LayerStack.rend() && !event.Handled; ++it)
			(*it)->OnEvent(event);
		m_LayerIterationDepth--;
		ApplyPendingLayerOperations();

		// Layers see a close request first and may refuse it by handling the event.
		if (!event.Handled)
			dispatcher.Dispatch<WindowCloseEvent>(MP_BIND_EVENT_FN(OnWindowClose));
	}

	Layer& Application::PushLayer(Scope<Layer> layer)
	{
		MP_CORE_ASSERT(layer, "PushLayer() called with a null layer");
		if (m_LayerIterationDepth == 0)
			return m_LayerStack.PushLayer(std::move(layer));

		Layer& reference = *layer;
		m_PendingLayerOperations.push_back({ LayerOperation::PushLayer, std::move(layer), nullptr, std::string() });
		return reference;
	}

	Layer& Application::PushOverlay(Scope<Layer> overlay)
	{
		MP_CORE_ASSERT(overlay, "PushOverlay() called with a null layer");
		if (m_LayerIterationDepth == 0)
			return m_LayerStack.PushOverlay(std::move(overlay));

		Layer& reference = *overlay;
		m_PendingLayerOperations.push_back({ LayerOperation::PushOverlay, std::move(overlay), nullptr, std::string() });
		return reference;
	}

	void Application::PopLayer(Layer& layer)
	{
		if (m_LayerIterationDepth == 0)
		{
			if (!m_LayerStack.PopLayer(&layer))
				MP_CORE_WARN("PopLayer(): layer '{}' is not in the layer stack", layer.GetName());
			return;
		}
		m_PendingLayerOperations.push_back({ LayerOperation::PopLayer, nullptr, &layer, layer.GetName() });
	}

	void Application::PopOverlay(Layer& overlay)
	{
		if (m_LayerIterationDepth == 0)
		{
			if (!m_LayerStack.PopOverlay(&overlay))
				MP_CORE_WARN("PopOverlay(): overlay '{}' is not in the layer stack", overlay.GetName());
			return;
		}
		m_PendingLayerOperations.push_back({ LayerOperation::PopOverlay, nullptr, &overlay, overlay.GetName() });
	}

	void Application::SubmitToMainThread(std::function<void()> function)
	{
		std::scoped_lock lock(m_MainThreadQueueMutex);
		m_MainThreadQueue.push_back(std::move(function));
	}

	Window& Application::GetWindow()
	{
		MP_CORE_ASSERT(m_Window, "Application '{}' has no window (headless)", m_Specification.Name);
		return *m_Window;
	}

	Application& Application::Get()
	{
		MP_CORE_ASSERT(s_Instance, "No Application exists");
		return *s_Instance;
	}

	bool Application::OnWindowClose(WindowCloseEvent&)
	{
		Close();
		return true;
	}

	bool Application::OnWindowResize(WindowResizeEvent& event)
	{
		m_Minimized = event.GetWidth() == 0 || event.GetHeight() == 0;
		// The event carries screen coordinates; the swapchain needs pixels.
		if (m_GraphicsContext && m_Window)
		{
			const glm::uvec2 framebufferSize = m_Window->GetFramebufferSize();
			m_GraphicsContext->OnFramebufferResize(framebufferSize.x, framebufferSize.y);
		}
		return false;
	}

	void Application::ExecuteMainThreadQueue()
	{
		{
			std::scoped_lock lock(m_MainThreadQueueMutex);
			std::swap(m_MainThreadQueue, m_ExecutingMainThreadQueue);
		}

		// Run outside the lock, so submitted functions may submit more work (for the next frame).
		for (std::function<void()>& function : m_ExecutingMainThreadQueue)
			function();
		m_ExecutingMainThreadQueue.clear();
	}

	void Application::ApplyPendingLayerOperations()
	{
		if (m_LayerIterationDepth > 0 || m_PendingLayerOperations.empty())
			return;

		// Nothing iterates the stack now, so layer changes made by OnAttach()/OnDetach() during
		// these operations apply immediately and never add to the pending list.
		std::vector<PendingLayerOperation> operations = std::move(m_PendingLayerOperations);
		m_PendingLayerOperations.clear();
		for (PendingLayerOperation& operation : operations)
		{
			switch (operation.Operation)
			{
				case LayerOperation::PushLayer: m_LayerStack.PushLayer(std::move(operation.NewLayer)); break;
				case LayerOperation::PushOverlay: m_LayerStack.PushOverlay(std::move(operation.NewLayer)); break;
				// The target may already be gone (popped twice), so only its saved name is used here.
				case LayerOperation::PopLayer:
					if (!m_LayerStack.PopLayer(operation.Target))
						MP_CORE_WARN("PopLayer(): layer '{}' is not in the layer stack", operation.TargetName);
					break;
				case LayerOperation::PopOverlay:
					if (!m_LayerStack.PopOverlay(operation.Target))
						MP_CORE_WARN("PopOverlay(): overlay '{}' is not in the layer stack", operation.TargetName);
					break;
			}
		}
	}

	bool IsInformationalCommandLine(int argc, const char* const* argv)
	{
		return CommandLine::FindFlagEarly(argc, argv, "help") || CommandLine::FindFlagEarly(argc, argv, "version");
	}

	std::optional<int> ParseApplicationCommandLine(CommandLine& commandLine, const ApplicationCommandLineArgs& args, ApplicationSpecification& specification)
	{
		commandLine.AddFlag("headless", "Run without a window");
		commandLine.AddOption("frames", "N", "Exit after N frames");
		commandLine.AddOption(std::string(LogFileOptionName), "PATH", "Write the log to PATH (emptied first) instead of <user log directory>/<executable name>.log");

		Result<void> parsed = commandLine.Parse(args.Count, args.Args);
		std::optional<uint64_t> frameLimit;
		if (parsed && commandLine.Has("frames"))
		{
			Result<uint64_t> frames = CommandLine::ParseInteger<uint64_t>(*commandLine.GetValue("frames"));
			if (!frames)
				parsed = Error("Invalid value for --frames: {}", frames.GetError());
			else if (*frames == 0)
				parsed = Error("Invalid value for --frames: must be at least 1");
			else
				frameLimit = *frames;
		}
		// ApplicationMain() opened the file before the options were declared; a run that asked for a log
		// file it cannot write must not go on without it (verification runs read it afterwards).
		if (parsed && !IsInformationalCommandLine(args.Count, args.Args) && commandLine.Has(LogFileOptionName))
		{
			const std::string value = *commandLine.GetValue(LogFileOptionName);
			std::error_code error;
			const std::filesystem::path requested = std::filesystem::absolute(FileSystem::FromUTF8(value), error).lexically_normal();
			if (value.empty())
				parsed = Error("Invalid value for --{}: the path is empty", LogFileOptionName);
			else if (Log::GetLogFilePath() != requested)
				parsed = Error("Invalid value for --{}: '{}' cannot be written", LogFileOptionName, value);
		}
		if (parsed && !commandLine.GetPositionalArguments().empty())
			parsed = Error("Unexpected argument '{}'", commandLine.GetPositionalArguments().front());

		if (!parsed)
		{
			// Usage errors are the executable's own command-line output, so they go to stderr
			// directly rather than through the log.
			fmt::print(stderr, "{}: {}\nRun '{} --help' for the list of options.\n", commandLine.GetProgramName(), parsed.GetError(), commandLine.GetProgramName());
			std::fflush(stderr);
			return 2;
		}

		if (commandLine.Has("help"))
		{
			fmt::print("{}", commandLine.GetHelpText());
			std::fflush(stdout);
			return 0;
		}

		specification.CommandLineArgs = args;
		specification.Headless = commandLine.Has("headless");
		specification.FrameLimit = frameLimit;
		return std::nullopt;
	}

}
