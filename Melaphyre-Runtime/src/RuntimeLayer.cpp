#include "RuntimeLayer.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/SceneAsset.h"
#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/BuildInfo.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Debug/ProfileCaptureFile.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Engine/Engine.h"
#include "Melaphyre/Engine/EngineProfiling.h"
#include "Melaphyre/Engine/VerificationReport.h"
#include "Melaphyre/Input/InputBindingOverrides.h"
#include "Melaphyre/Networking/NetworkSystem.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Renderer/DemoScene.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/RenderPassProfiling.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Debug/DebugAdapterServer.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/Scripting/ScriptSystem.h"
#include "Melaphyre/UI/UISystem.h"

#include <algorithm>
#include <system_error>

namespace Melaphyre {

	namespace {

		// The logger engine code writes to (MP_CORE_*); applications, scripts and plugins use "App".
		constexpr std::string_view EngineLoggerName = "Core";

		// GLFW has no hidden-and-confined mode: a confined cursor stays visible.
		CursorMode ToCursorMode(const CursorState& state)
		{
			switch (state.LockMode)
			{
				case CursorLockMode::Locked: return CursorMode::Locked;
				case CursorLockMode::Confined: return CursorMode::Confined;
				case CursorLockMode::None: break;
			}
			return state.Visible ? CursorMode::Normal : CursorMode::Hidden;
		}

	}

	RuntimeLayer::RuntimeLayer(const RuntimeSpecification& specification)
		: Layer("RuntimeLayer"), m_Specification(specification), m_ClearColor(CameraComponent().BackgroundColor)
	{
	}

	RuntimeLayer::~RuntimeLayer() = default;

	void RuntimeLayer::OnAttach()
	{
		MP_PROFILE_FUNCTION();

		// The EngineLayer below has already reported a failed start (exit code 1) and closed.
		if (!Engine::IsInitialized())
			return;

		Application& application = Application::Get();
		MP_INFO("Runtime started ({}, {})", application.HasWindow() ? "windowed" : "headless", GraphicsDevice::Exists() ? "graphics" : "no graphics");
		m_Started = true;
		// Problems while the engine started (plugin builds, the project's assets) count too.
		CountLoggedErrors();

		ScriptSettings scripting = ScriptEngine::GetSettings();
		scripting.RandomSeed = m_Specification.RandomSeed;
		scripting.RecordApiCoverage = m_Specification.ApiCoverage;
		ScriptEngine::SetSettings(scripting);
		if (m_Specification.PrefsFile)
			ScriptEngine::SetPrefsFile(m_Specification.PrefsFile);
		if (m_Specification.InputOverridesFile)
			InputBindingOverrides::SetFile(m_Specification.InputOverridesFile);

		if (GraphicsDevice::Exists())
		{
			GraphicsDevice& device = GraphicsDevice::Get();
			RunGpuWork(device, "RuntimeLayer::OnAttach", [&]() {
				m_CommandList = device.GetDevice()->createCommandList();
			});
		}
		InstallHostServices();
		StartDebugAdapter();
		if (m_Specification.LuaDebugWait)
			WaitForDebugger();
		if (!application.IsRunning())
			return;

		if (m_Specification.DemoScene)
		{
			m_Scene = CreateRendererDemoScene();
			if (Renderer::IsInitialized())
				m_Renderer = CreateScope<SceneRenderer>(SceneRendererSpecification{ .GameView = true, .DebugName = "Runtime" });
			StartProfiling();
			return;
		}

		const Ref<Project>& project = Project::GetActive();
		std::string reference = m_Specification.StartScene;
		if (reference.empty() && project)
		{
			// Asset references use '/' on every platform.
			reference = FileSystem::ToUTF8(project->GetSettings().StartScene);
			std::replace(reference.begin(), reference.end(), '\\', '/');
		}
		m_StartSceneReference = reference;
		if (reference.empty())
		{
			ReportFailure("The project has no start scene: set StartScene in the project file or pass --scene <path>");
			application.Close();
			return;
		}

		Result<AssetHandle> handle = AssetManager::GetActive().ResolveReference(reference, AssetType::Scene);
		if (handle.IsError())
		{
			ReportFailure(fmt::format("The start scene '{}' was not found: {}", reference, handle.GetError()));
			application.Close();
			return;
		}
		Result<Ref<Scene>> scene = LoadScene(*handle, reference);
		if (scene.IsError())
		{
			ReportFailure(fmt::format("The start scene could not be loaded: {}", scene.GetError()));
			application.Close();
			return;
		}
		StartScene(std::move(*scene));
		m_StartSceneLoaded = true;
		m_StartSceneName = m_Scene->GetName();
		StartProfiling();
	}

	void RuntimeLayer::StartProfiling()
	{
		if (!m_Specification.ProfileFile)
			return;
		// From the next frame on (the first frame of the game).
		Profiler::StartCapture(m_Specification.ProfileFrames);
		MP_INFO("Profiling {} frame(s) into '{}'", m_Specification.ProfileFrames, FileSystem::ToUTF8(*m_Specification.ProfileFile));
	}

	void RuntimeLayer::OnDetach()
	{
		MP_PROFILE_FUNCTION();

		if (m_Started)
		{
			WriteProfile(true);
			Finish();
		}
		StopDebugAdapter();
		m_Renderer.reset();
		m_Scene.reset();
		m_CommandList = nullptr;
		MP_INFO("Runtime shutting down");
	}

	void RuntimeLayer::OnUpdate(Timestep timestep)
	{
		MP_PROFILE_FUNCTION();

		if (!m_Started)
			return;
		if (m_DebugAdapter)
			m_DebugAdapter->Pump();

		m_Time += timestep;
		UpdateScreenSize();
		// The profiler's counters and script entity names come from the running scene.
		EngineProfiling::SetScene(m_Scene);
		if (m_Scene)
		{
			if (m_Scene->IsRunning())
			{
				Profiler::MarkGameFrame();
				m_Scene->OnUpdateRuntime(timestep);
				m_SceneFrames++;
				CheckConnection();
			}
			else
			{
				m_Scene->OnUpdateEditor(timestep);
			}
		}
		// The safe point for Scene.Load: the old scene has finished its frame.
		SwitchToPendingScene();

		Render(timestep);
		CountLoggedErrors();

		WriteProfile(false);
		m_FrameLimiter.EndFrame(GetFrameRateCap());
		// Test runs end after the last frame they may run.
		if (m_Specification.Test && !m_QuitRequested && m_Specification.TimeoutFrames > 0 && Application::Get().GetFrameCount() + 1 >= m_Specification.TimeoutFrames)
		{
			m_TimedOut = true;
			MP_ERROR("The test run timed out: the game did not call Application.Quit within {} frames", m_Specification.TimeoutFrames);
			Application::Get().Close();
		}
	}

	void RuntimeLayer::WriteProfile(bool finishing)
	{
		if (!m_Specification.ProfileFile || m_ProfileWritten)
			return;
		if (finishing)
		{
			// The run ended first: the capture keeps the frames it has, with the GPU timings the GPU finished.
			Profiler::EndCapture();
			if (Profiler::GetCaptureStatus().State == ProfileCaptureState::Finishing && GraphicsDevice::Exists())
				GraphicsDevice::Get().WaitIdle();
			Profiler::FinishCaptureWithoutGpu();
		}
		const Ref<const ProfileCapture> capture = Profiler::GetCapture();
		if (Profiler::GetCaptureStatus().State != ProfileCaptureState::Complete || !capture)
			return;
		m_ProfileWritten = true;
		const std::filesystem::path& file = *m_Specification.ProfileFile;
		Result<void> written = m_Specification.ProfileChromeTrace ? ProfileCaptureFile::SaveChromeTrace(*capture, file) : ProfileCaptureFile::Save(*capture, file);
		if (written.IsError())
		{
			ReportFailure(fmt::format("The profiler capture could not be written: {}", written.GetError()));
			return;
		}
		MP_INFO("Profiler capture of {} frame(s) written to '{}'", capture->Frames.size(), FileSystem::ToUTF8(file));
	}

	void RuntimeLayer::StartDebugAdapter()
	{
		if (!m_Specification.LuaDebugPort)
			return;
		DebugAdapterServerSpecification specification;
		specification.Port = *m_Specification.LuaDebugPort;
		// A source project maps scripts to its files; an exported game (Assets.mpak) serves their text
		// through the protocol instead (clients can name their copy of the sources with "projectRoot").
		if (const Ref<Project>& project = Project::GetActive(); project && FileSystem::IsDirectory(project->GetProjectDirectory() / "Assets"))
			specification.Adapter.ProjectDirectory = project->GetProjectDirectory();
		m_DebugAdapter = CreateScope<DebugAdapterServer>();
		m_DebugAdapter->SetHost(this);
		if (Result<void> started = m_DebugAdapter->Start(specification); started.IsError())
		{
			ReportFailure(fmt::format("--lua-debug-port: {}", started.GetError()));
			m_DebugAdapter.reset();
			return;
		}
		LuaDebugger::Get().SetHost(this);
		MP_INFO("Lua debugger: attach a Debug Adapter Protocol client (VS Code) to 127.0.0.1:{}", m_DebugAdapter->GetPort());
	}

	void RuntimeLayer::WaitForDebugger()
	{
		if (!m_DebugAdapter)
			return;
		MP_INFO("Waiting for a Lua debugger client to attach and configure (--lua-debug-wait)");
		Application& application = Application::Get();
		while (application.IsRunning() && !m_DebugAdapter->IsClientConfigured())
		{
			application.PollEventsWhileStopped(std::chrono::milliseconds(0));
			m_DebugAdapter->Pump();
			m_DebugAdapter->WaitForWork(std::chrono::milliseconds(50));
		}
	}

	void RuntimeLayer::StopDebugAdapter()
	{
		if (!m_DebugAdapter)
			return;
		m_DebugAdapter->NotifyTerminated(Application::Get().GetExitCode());
		m_DebugAdapter->Stop();
		m_DebugAdapter.reset();
		LuaDebugger& debugger = LuaDebugger::Get();
		if (debugger.GetHost() == this)
			debugger.SetHost(nullptr);
		debugger.EndAbort();
	}

	std::optional<std::string> RuntimeLayer::GetStopBlocker()
	{
		if (!Application::Get().IsRunning())
			return std::string("the game is closing");
		if (!m_DebugAdapter || !m_DebugAdapter->HasClient())
			return std::string("no Lua debugger client is connected");
		return std::nullopt;
	}

	void RuntimeLayer::PumpWhileStopped()
	{
		Application& application = Application::Get();
		if (!application.IsRunning())
		{
			// The window closed (or the client ended the game): the stopped scripts end without running
			// another line, and the game quits as usual.
			LuaDebugger::Get().RequestAbort();
			return;
		}
		// The window keeps answering (it shows the last frame); other game processes keep the connection.
		application.PollEventsWhileStopped(std::chrono::milliseconds(0));
		if (m_DebugAdapter)
			m_DebugAdapter->Pump();
		if (m_Scene)
		{
			if (NetworkSystem* network = NetworkSystem::Get(*m_Scene))
				network->KeepAlive();
		}
		if (LuaDebugger::Get().IsStopped() && m_DebugAdapter)
			m_DebugAdapter->WaitForWork(std::chrono::milliseconds(16));
	}

	void RuntimeLayer::TerminateDebuggee()
	{
		MP_INFO("The Lua debugger client ended the game");
		if (LuaDebugger::Get().IsStopped())
			LuaDebugger::Get().RequestAbort();
		Application::Get().Close();
	}

	int32_t RuntimeLayer::GetFrameRateCap() const
	{
		// Test runs are as fast as possible (the frame time is fixed anyway) unless --frame-rate paces them.
		if (m_Specification.Test)
			return m_Specification.FrameRate.value_or(0);
		const int32_t requested = ScriptEngine::GetTargetFrameRate();
		if (requested != UncappedFrameRate)
			return requested;
		return m_Specification.FrameRate.value_or(0);
	}

	void RuntimeLayer::InstallHostServices()
	{
		auto onQuit = [this](int32_t exitCode) { OnQuitRequested(exitCode); };
		ScriptEngine::SetQuitHandler(onQuit);
		auto onSceneLoad = [this](const SceneLoadRequest& request) { return OnSceneLoadRequested(request); };
		ScriptEngine::SetSceneLoadHandler(onSceneLoad);
		if (Application::Get().HasWindow())
		{
			auto onCursor = [this](const CursorState& state) { ApplyCursorState(state); };
			ScriptEngine::SetCursorHandler(onCursor);
			auto onFullscreen = [](bool fullscreen) { Application::Get().GetWindow().SetFullscreen(fullscreen); };
			ScriptEngine::SetFullscreenHandler(onFullscreen);
		}
		UpdateScreenSize();
	}

	void RuntimeLayer::RemoveHostServices()
	{
		// Back to a visible, free cursor (through the handler) and no frame-rate cap.
		ScriptEngine::ResetHostRequests();
		ScriptEngine::SetQuitHandler({});
		ScriptEngine::SetSceneLoadHandler({});
		ScriptEngine::SetCursorHandler({});
		ScriptEngine::SetFullscreenHandler({});
		ScriptEngine::SetScreenSize(std::nullopt);
	}

	Result<void> RuntimeLayer::OnSceneLoadRequested(const SceneLoadRequest& request)
	{
		// Parsed now, so a broken file is an error in the calling script; started after the frame.
		Result<Ref<Scene>> scene = LoadScene(request.Scene, request.Path);
		if (scene.IsError())
			return Error(scene.GetError());
		m_PendingScene = std::move(*scene);
		m_PendingScenePath = request.Path;
		return {};
	}

	void RuntimeLayer::OnQuitRequested(int32_t exitCode)
	{
		MP_INFO("Application.Quit({}) was called", exitCode);
		m_QuitRequested = true;
		m_QuitExitCode = std::clamp(exitCode, 0, MaxQuitExitCode);
		// The loop ends after this frame.
		Application::Get().Close();
	}

	void RuntimeLayer::ApplyCursorState(const CursorState& state)
	{
		Application& application = Application::Get();
		if (application.HasWindow())
			application.GetWindow().SetCursorMode(ToCursorMode(state));
	}

	Result<Ref<Scene>> RuntimeLayer::LoadScene(AssetHandle handle, std::string_view reference) const
	{
		Ref<SceneAsset> asset = AssetManager::GetAsset<SceneAsset>(handle);
		if (!asset)
			return Error("'{}' could not be loaded as a scene (see the log)", reference);
		std::vector<std::string> warnings;
		Result<Ref<Scene>> scene = asset->Load(&AssetManager::GetActive(), &warnings);
		for (const std::string& warning : warnings)
			MP_WARN("{}: {}", asset->GetAssetPath(), warning);
		return scene;
	}

	void RuntimeLayer::StartScene(Ref<Scene> scene)
	{
		MP_PROFILE_FUNCTION();

		m_Scene = std::move(scene);
		if (!m_Renderer && Renderer::IsInitialized())
		{
			SceneRendererSpecification specification;
			specification.DebugName = "Runtime";
			specification.GameView = true;
			if (const Ref<Project>& project = Project::GetActive())
			{
				specification.Width = project->GetSettings().Player.Width;
				specification.Height = project->GetSettings().Player.Height;
			}
			m_Renderer = CreateScope<SceneRenderer>(specification);
		}
		UpdateScreenSize();
		MP_INFO("Starting scene '{}'", m_Scene->GetName());
		m_Scene->OnRuntimeStart();
		StartNetwork();
	}

	void RuntimeLayer::StartNetwork()
	{
		if (m_Specification.Network == RuntimeNetworkRole::None)
			return;
		// A server that cannot listen (or a client that cannot connect) has nothing to do: the run ends.
		const auto fail = [this](const std::string& message) {
			ReportFailure(message);
			Application::Get().Close();
		};
		NetworkSystem* network = NetworkSystem::Get(*m_Scene);
		if (!network)
			return fail(fmt::format("The scene '{}' has no network system", m_Scene->GetName()));
		const NetworkSettings& settings = network->GetSettings();
		const uint16_t port = m_Specification.NetworkPort.value_or(static_cast<uint16_t>(settings.Port));
		if (m_Specification.Network == RuntimeNetworkRole::Client)
		{
			if (Result<void> connecting = network->Connect(m_Specification.NetworkAddress, port); connecting.IsError())
				fail(fmt::format("The network could not start: {}", connecting.GetError()));
			return;
		}
		Result<uint16_t> bound = network->StartServer(settings.BindAddress, port, settings.MaxClients, m_Specification.Network == RuntimeNetworkRole::Host);
		if (bound.IsError())
			fail(fmt::format("The network could not start: {}", bound.GetError()));
	}

	void RuntimeLayer::CheckConnection()
	{
		if (!m_Specification.QuitOnDisconnect || m_QuitRequested)
			return;
		NetworkSystem* network = NetworkSystem::Get(*m_Scene);
		if (!network || network->GetRole() != NetworkRole::Offline || network->GetLastDisconnectReason() == NetworkDisconnectReason::None)
			return;
		const NetworkDisconnectReason reason = network->GetLastDisconnectReason();
		const bool closedByServer = reason == NetworkDisconnectReason::ServerShutdown || reason == NetworkDisconnectReason::Disconnected || reason == NetworkDisconnectReason::Kicked;
		MP_INFO("The connection to the server ended ({}): --quit-on-disconnect ends the run", NetworkDisconnectReasonName(reason));
		OnQuitRequested(closedByServer ? 0 : 1);
	}

	void RuntimeLayer::StopScene()
	{
		if (!m_Scene)
			return;
		if (m_Scene->IsRunning())
		{
			// The scene's Lua state (and its coverage counts) ends with the scene.
			RecordApiCoverage();
			m_Scene->OnRuntimeStop();
		}
		m_Scene.reset();
	}

	void RuntimeLayer::SwitchToPendingScene()
	{
		if (!m_PendingScene)
			return;
		Ref<Scene> next = std::move(m_PendingScene);
		m_PendingScene.reset();
		// Quitting wins over a switch requested in the same frame: the next scene would only start to stop.
		if (m_QuitRequested)
			return;
		MP_INFO("Scene.Load: switching to '{}'", m_PendingScenePath);
		StopScene();
		StartScene(std::move(next));
	}

	void RuntimeLayer::UpdateScreenSize()
	{
		// The window's size in screen coordinates, the units of Input.mousePosition; headless runs
		// report the size the renderer draws at.
		Application& application = Application::Get();
		ScriptScreenSize size;
		if (application.HasWindow())
		{
			size = { application.GetWindow().GetWidth(), application.GetWindow().GetHeight() };
			// Screen.fullScreen reads what the window is (the player settings start it fullscreen).
			ScriptEngine::SetFullscreenState(application.GetWindow().IsFullscreen());
		}
		else if (m_Renderer)
			size = { m_Renderer->GetWidth(), m_Renderer->GetHeight() };
		else
			return; // the project's player resolution (ScriptEngine's default)

		// Minimized: keep the last size.
		if (size.Width > 0 && size.Height > 0)
			ScriptEngine::SetScreenSize(size);
	}

	void RuntimeLayer::Render(Timestep timestep)
	{
		if (!m_CommandList || !GraphicsDevice::Exists())
			return;

		GraphicsDevice& device = GraphicsDevice::Get();
		Application& application = Application::Get();
		// A minimized window has no back buffer: nothing would be shown.
		const bool visible = !application.HasWindow() || device.HasBackBuffer();
		if (m_Scene && m_Renderer && m_Renderer->IsReady() && visible)
		{
			// Windowed: the swapchain's size; headless: the renderer keeps its own (offscreen).
			if (device.HasBackBuffer())
				m_Renderer->SetViewportSize(device.GetBackBufferWidth(), device.GetBackBufferHeight());
			SceneRendererOptions options;
			options.Time = m_Time;
			options.DeltaTime = timestep;
			options.ContentScale = application.HasWindow() ? application.GetWindow().GetContentScale().x : 1.0f;
			// Canvases at the size the UI hit-tests Input.mousePosition at (the window's screen coordinates).
			options.UIScreenSize = UISystem::GetScreenSize();
			m_Renderer->Render(*m_Scene, options);
		}
		Present();
	}

	void RuntimeLayer::Present()
	{
		GraphicsDevice& device = GraphicsDevice::Get();
		if (!device.HasBackBuffer())
			return;

		// The display is UNORM (display-encoded), like the camera background colour and the renderer's output.
		const bool recorded = RunGpuWork(device, "RuntimeLayer::Present", [&]() {
			m_CommandList->open();
			{
				static const RenderPassId s_Pass("Blit to Screen", ProfileCategory::Rendering);
				const RenderPassScope passScope(m_CommandList, s_Pass, &device.GetGpuProfiler());
				if (m_Renderer && m_Renderer->GetOutputTexture() && m_Scene)
					m_Renderer->BlitOutput(m_CommandList, device.GetBackBufferFramebuffer());
				else
					m_CommandList->clearTextureFloat(device.GetBackBuffer(), nvrhi::AllSubresources, nvrhi::Color(m_ClearColor.r, m_ClearColor.g, m_ClearColor.b, m_ClearColor.a));
			}
			m_CommandList->close();
		});
		if (recorded)
			device.ExecuteCommandList(m_CommandList);
	}

	void RuntimeLayer::CountLoggedErrors()
	{
		const Ref<LogBuffer>& buffer = Log::GetBuffer();
		if (!buffer)
			return;
		const std::vector<LogEntry> entries = buffer->GetEntriesAfter(m_LogSequence);
		if (entries.empty())
			return;
		// The ring buffer dropped entries before they were seen: their levels are unknown.
		if (entries.front().Sequence > m_LogSequence + 1 && m_LogSequence > 0)
			ReportFailure(fmt::format("{} log messages were dropped before they could be checked for errors", entries.front().Sequence - m_LogSequence - 1));
		for (const LogEntry& entry : entries)
		{
			if (entry.Level >= LogLevel::Error && entry.Logger == EngineLoggerName)
				m_EngineErrors++;
		}
		m_LogSequence = entries.back().Sequence;
	}

	void RuntimeLayer::RecordApiCoverage()
	{
		if (!m_Specification.ApiCoverage || !m_Scene)
			return;
		ScriptSystem* scripts = m_Scene->GetSystem<ScriptSystem>();
		LuaContext* context = scripts ? scripts->GetExistingLuaContext() : nullptr;
		if (!context)
			return;
		const std::vector<std::string>& labels = context->GetApiRegistry().GetCoverageLabels();
		const std::vector<uint32_t>& counts = context->GetCoverageCounts();
		for (size_t i = 0; i < labels.size(); i++)
			m_ApiCoverage[labels[i]] += i < counts.size() ? counts[i] : 0;
	}

	std::optional<uint64_t> RuntimeLayer::CountUnusedApi() const
	{
		if (m_ApiCoverage.empty())
			return std::nullopt;
		uint64_t unused = 0;
		std::string list;
		for (const auto& [label, uses] : m_ApiCoverage)
		{
			if (uses > 0)
				continue;
			unused++;
			list += "\n  " + label;
		}
		if (unused > 0)
			MP_ERROR("API coverage: {} of {} Lua API members were not used by any script:{}", unused, m_ApiCoverage.size(), list);
		else
			MP_INFO("API coverage: every one of the {} Lua API members was used", m_ApiCoverage.size());
		return unused;
	}

	void RuntimeLayer::ReportFailure(std::string_view message)
	{
		MP_ERROR("{}", message);
		m_Failures++;
	}

	void RuntimeLayer::Finish()
	{
		m_PendingScene.reset();
		// OnDisable/OnDestroy run now: their faults count too.
		StopScene();
		RemoveHostServices();
		if (m_Specification.PrefsFile)
		{
			ScriptEngine::SetPrefsFile(std::nullopt);
			std::error_code error;
			std::filesystem::remove(*m_Specification.PrefsFile, error);
		}
		if (m_Specification.InputOverridesFile)
		{
			InputBindingOverrides::SetFile(std::nullopt);
			std::error_code error;
			std::filesystem::remove(*m_Specification.InputOverridesFile, error);
		}

		uint64_t unusedApi = 0;
		if (m_Specification.ApiCoverage)
		{
			std::optional<uint64_t> unused = CountUnusedApi();
			if (!unused)
				ReportFailure("API coverage: no scene ran a script");
			unusedApi = unused.value_or(0);
		}
		CountLoggedErrors();

		const uint64_t problems = m_EngineErrors + m_Failures + unusedApi;
		uint64_t exitCode = 0;
		if (m_Specification.Test)
		{
			uint64_t unfinished = 0;
			if (!m_QuitRequested)
			{
				if (!m_TimedOut)
					MP_ERROR("The test run ended before the game called Application.Quit");
				unfinished = 1;
			}
			exitCode = static_cast<uint64_t>(m_QuitExitCode) + problems + unfinished;
			MP_INFO("Test run finished: {} failure(s) (reported by the game: {}, engine errors: {}, runtime failures: {}, unused API: {}, unfinished: {})", exitCode, m_QuitExitCode, m_EngineErrors, m_Failures, unusedApi, unfinished);
		}
		else
		{
			exitCode = m_QuitExitCode != 0 ? static_cast<uint64_t>(m_QuitExitCode) : (problems > 0 ? 1 : 0);
			if (problems > 0)
				MP_ERROR("The run had problems: {} engine error(s), {} runtime failure(s), {} unused API member(s)", m_EngineErrors, m_Failures, unusedApi);
		}

		// POSIX keeps 8 bits of an exit status: a count of 256 must not read as success.
		Application& application = Application::Get();
		int code = std::max(application.GetExitCode(), static_cast<int>(std::min<uint64_t>(exitCode, MaxQuitExitCode)));
		// A verification run without its report proves nothing: it fails.
		if (m_Specification.VerifyReportFile && !WriteReportFile(code))
			code = std::max(code, 1);
		application.SetExitCode(code);
		m_Started = false;
	}

	bool RuntimeLayer::WriteReportFile(int exitCode) const
	{
		VerificationReport report;
		report.Build = ReportedBuild::FromBuildInfo(GetBuildInfo());
		if (const Ref<Project>& project = Project::GetActive())
			report.Game = project->GetSettings().Name;
		report.StartScene = m_StartSceneReference;
		report.StartSceneLoaded = m_StartSceneLoaded;
		report.StartSceneName = m_StartSceneName;
		report.Frames = m_SceneFrames;
		report.RequestedFrames = m_Specification.RequestedFrames;
		report.ScriptFaults = ScriptEngine::GetFaultCount();
		report.EngineErrors = m_EngineErrors;
		report.RuntimeFailures = m_Failures;
		if (GraphicsDevice::Exists())
		{
			const GraphicsDevice& device = GraphicsDevice::Get();
			report.ValidationEnabled = device.GetInfo().ValidationEnabled;
			report.ValidationMessages = device.GetValidationStats().GetTotal();
		}
		report.QuitRequested = m_QuitRequested;
		report.QuitExitCode = m_QuitExitCode;
		report.ExitCode = exitCode;

		const std::filesystem::path& file = *m_Specification.VerifyReportFile;
		if (Result<void> written = FileSystem::WriteTextAtomic(file, WriteVerificationReport(report)); written.IsError())
		{
			MP_ERROR("The verification report could not be written: {}", written.GetError());
			return false;
		}
		MP_INFO("Verification report written to '{}' ({} frames, start scene {})", file, report.Frames, m_StartSceneLoaded ? fmt::format("'{}' loaded", m_StartSceneName) : std::string("not loaded"));
		return true;
	}

}
