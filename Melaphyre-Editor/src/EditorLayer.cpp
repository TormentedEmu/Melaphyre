#include "EditorLayer.h"

#include "Commands/Builtin/BuiltinCommands.h"
#include "Commands/CommandRegistry.h"
#include "Commands/PluginCommandMirror.h"
#include "Editor/EditorContext.h"
#include "Editor/EditorDebugger.h"
#include "Remote/BatchFile.h"
#include "Remote/EditorRemote.h"
#include "UI/Theme.h"
#include "Viewport/EditorViewportService.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Window.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/ImGui/ImGuiLayer.h"
#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>

namespace Melaphyre {

	namespace {

		// Set by SIGINT/SIGTERM (Ctrl+C, `kill`): the editor shuts down gracefully at the next frame.
		std::atomic<bool> s_StopSignalled = false;
		static_assert(std::atomic<bool>::is_always_lock_free, "the signal flag must be lock-free");

		extern "C" void OnStopSignal(int)
		{
			s_StopSignalled.store(true);
		}

		constexpr std::chrono::microseconds HeadlessFrame{ 16667 }; // 1/60 s while playing
		constexpr std::chrono::seconds LifetimeCheckInterval{ 1 };
		// A paused game with a network session answers its peers at least this often.
		constexpr std::chrono::milliseconds NetworkKeepAliveInterval{ 50 };
		constexpr std::chrono::milliseconds GuiPumpBudget{ 4 };
		// A headless editor stopped in the debugger checks its servers this often.
		constexpr std::chrono::milliseconds StoppedPollInterval{ 16 };

	}

	EditorLayer::EditorLayer(EditorOptions options)
		: Layer("EditorLayer"), m_Options(std::move(options))
	{
	}

	EditorLayer::~EditorLayer() = default;

	void EditorLayer::OnAttach()
	{
		MP_PROFILE_FUNCTION();

		Application& application = Application::Get();
		const bool headless = !application.HasWindow();
		MP_INFO("Editor started ({})", headless ? "headless" : "windowed");

		m_Editor = CreateScope<EditorContext>(headless ? EditorMode::Headless : EditorMode::Gui);
		m_Registry = CreateScope<CommandRegistry>(m_Editor.get());
		RegisterBuiltinCommands(*m_Registry);
		if (PluginManager::IsInitialized())
			m_PluginCommands = CreateScope<PluginCommandMirror>(*m_Registry, PluginManager::GetRegistry());
		m_Remote = CreateScope<EditorRemote>(*m_Registry, *m_Editor);
		// The game may stop in the Lua debugger inside any update: this layer keeps the editor going then.
		EditorDebugger::StopLoop stopLoop;
		stopLoop.Pump = [this] { PumpWhileStopped(); };
		stopLoop.Blocker = [this] { return GetStopBlocker(); };
		stopLoop.Resumed = [this] { OnDebuggerResumed(); };
		m_Editor->GetDebugger().SetStopLoop(std::move(stopLoop));
		// The view.* commands work wherever a GPU renders: the windowed editor and headless editors
		// with a device.
		if (Renderer::IsInitialized())
		{
			m_Viewports = CreateScope<EditorViewportService>(*m_Editor);
			m_Editor->SetViewportService(m_Viewports.get());
		}
		m_LastLifetimeCheck = std::chrono::steady_clock::now();
		m_NextFrame = m_LastLifetimeCheck;

		if (headless)
		{
			std::signal(SIGINT, OnStopSignal);
			std::signal(SIGTERM, OnStopSignal);
		}
		if (!OpenStartupProject())
			return;
		m_ExecPending = !m_Options.Exec.empty();
		if (!headless)
			CreateUI();
	}

	bool EditorLayer::OpenStartupProject()
	{
		Application& application = Application::Get();
		FileLock lock;
		if (!m_Options.NewProject.empty())
		{
			std::error_code error;
			const std::filesystem::path directory = std::filesystem::absolute(m_Options.NewProject, error);
			const std::string name = m_Options.Name.empty() ? FileSystem::ToUTF8(directory.filename()) : m_Options.Name;
			if (std::optional<CommandError> created = m_Editor->CreateProject(directory, name, m_Options.Template == "Empty" ? ProjectTemplate::Empty : ProjectTemplate::Starter3D))
			{
				MP_CRITICAL("Cannot create the project: {}", created->Message);
				Shutdown(EditorExitCode::ProjectError, false, "project error");
				return false;
			}
		}
		else if (!m_Options.Project.empty())
		{
			std::error_code error;
			std::filesystem::path directory = std::filesystem::absolute(m_Options.Project, error);
			if (FileSystem::Exists(directory) && !FileSystem::IsDirectory(directory))
				directory = directory.parent_path();
			Expected<FileLock> acquired = EditorRemote::LockProject(directory);
			if (!acquired)
			{
				MP_CRITICAL("{}", acquired.GetError().Message);
				Shutdown(EditorExitCode::ProjectError, false, "project locked");
				return false;
			}
			lock = std::move(*acquired);
			if (std::optional<CommandError> opened = m_Editor->OpenProject(directory))
			{
				MP_CRITICAL("Cannot open the project: {}", opened->Message);
				Shutdown(EditorExitCode::ProjectError, false, "project error");
				return false;
			}
		}

		EditorRemoteSpecification remote;
		remote.Port = m_Options.Port;
		remote.MaxMessageBytes = m_Options.MaxMessageBytes;
		remote.Mode = application.HasWindow() ? "gui" : "headless";
		remote.Serve = m_Editor->HasProject() && (application.HasWindow() ? !m_Options.NoRpc : m_Options.Serve);
		if (std::optional<CommandError> started = m_Remote->Start(remote, std::move(lock)))
		{
			MP_CRITICAL("{}", started->Message);
			Shutdown(started->Code == ErrorCode::Locked ? EditorExitCode::ProjectError : EditorExitCode::ServerError, false, "remote control error");
			return false;
		}
		if (m_Remote->IsRunning())
			MP_INFO("Session file: {}", FileSystem::ToUTF8(m_Remote->GetSessionFile()));
		return true;
	}

	void EditorLayer::OnDetach()
	{
		// The ImGui overlay detaches (and is destroyed) before this layer: touch it only while it is
		// still the application's UI host.
		const bool imguiAlive = m_ImGui && Application::Get().GetUIFrameHost() == m_ImGui;
		if (m_UI && imguiAlive)
			SetCursorCaptured(false);
		m_UI.reset();
		if (imguiAlive)
			m_ImGui->SetStyleProvider(nullptr);
		m_ImGui = nullptr;
		if (m_Editor)
		{
			m_Editor->SetViewportService(nullptr);
			m_Editor->GetDebugger().SetStopLoop({});
		}
		m_Viewports.reset();
		if (m_Remote)
			m_Remote->Stop();
		m_Remote.reset();
		m_PluginCommands.reset();
		m_Registry.reset();
		m_Editor.reset();
		if (!Application::Get().HasWindow())
		{
			std::signal(SIGINT, SIG_DFL);
			std::signal(SIGTERM, SIG_DFL);
		}
		MP_INFO("Editor shutting down");
	}

	void EditorLayer::RunExec()
	{
		m_ExecPending = false;
		if (m_PluginCommands)
			m_PluginCommands->Sync();
		const BatchFile::Outcome outcome = BatchFile::Run(*m_Registry, m_Options.Exec);
		const std::string text = JsonUtils::DumpPretty(outcome.Document) + "\n";
		if (m_Options.ExecOutput.empty())
		{
			// stdout also carries the console log: the result is the last line.
			std::fputs(JsonUtils::Dump(outcome.Document).c_str(), stdout);
			std::fputc('\n', stdout);
			std::fflush(stdout);
		}
		else if (Result<void> written = FileSystem::WriteTextAtomic(m_Options.ExecOutput, text); written.IsError())
			MP_ERROR("Cannot write the --exec result: {}", written.GetError());

		if (outcome.Succeeded)
			MP_INFO("Batch '{}' succeeded", FileSystem::ToUTF8(m_Options.Exec));
		else
			MP_ERROR("Batch '{}' failed", FileSystem::ToUTF8(m_Options.Exec));
		if (!m_Remote->IsRunning())
			Shutdown(outcome.Succeeded ? EditorExitCode::Success : EditorExitCode::ExecFailed, false, "batch finished");
	}

	void EditorLayer::Shutdown(int exitCode, bool recovery, std::string_view reason)
	{
		if (m_ShuttingDown)
			return;
		m_ShuttingDown = true;
		if (recovery && m_Editor)
			m_Editor->WriteRecoveryFile();
		// The layout is saved while the ImGui context still exists.
		if (m_UI)
			m_UI->SaveAll();
		MP_INFO("Editor exiting: {}", reason);
		Application::Get().SetExitCode(exitCode);
		Application::Get().Close();
	}

	void EditorLayer::CheckLifetime()
	{
		if (s_StopSignalled.load())
		{
			Shutdown(EditorExitCode::Success, true, "stop signal");
			return;
		}
		const auto now = std::chrono::steady_clock::now();
		if (now - m_LastLifetimeCheck < LifetimeCheckInterval)
			return;
		m_LastLifetimeCheck = now;
		if (m_Options.ParentPid && !Process::IsProcessAlive(*m_Options.ParentPid))
		{
			Shutdown(EditorExitCode::Success, true, "the parent process ended");
			return;
		}
		if (m_Options.IdleTimeoutSeconds && m_Remote->IsRunning())
		{
			IdleState state;
			state.RemoteConnections = m_Remote->GetServer().GetConnectionCount();
			state.AdapterClient = m_Editor->GetDebugger().HasAdapterClient();
			state.LastRemoteActivity = m_Remote->GetServer().GetLastActivity();
			state.LastAdapterActivity = m_Editor->GetDebugger().GetAdapterLastActivity();
			if (IsIdleFor(state, now, *m_Options.IdleTimeoutSeconds))
				Shutdown(EditorExitCode::Success, true, "idle timeout");
		}
	}

	bool EditorLayer::IsIdleFor(const IdleState& state, std::chrono::steady_clock::time_point now, double timeoutSeconds)
	{
		if (state.RemoteConnections > 0 || state.AdapterClient)
			return false;
		const std::chrono::steady_clock::time_point last = std::max(state.LastRemoteActivity, state.LastAdapterActivity);
		return std::chrono::duration<double>(now - last).count() >= timeoutSeconds;
	}

	void EditorLayer::OnUpdate(Timestep timestep)
	{
		MP_PROFILE_FUNCTION();

		if (!m_Editor || m_ShuttingDown)
			return;
		const bool headless = !Application::Get().HasWindow();
		if (m_ExecPending)
			RunExec();
		if (m_ShuttingDown)
			return;

		// Plugin commands follow plugin loads and hot reloads before remote calls can name them.
		if (m_PluginCommands)
			m_PluginCommands->Sync();
		// What the panels queued last frame runs first, outside the UI frame (a script it runs may stop
		// in the Lua debugger while the UI keeps drawing).
		if (m_UI)
		{
			m_UI->FlushCommands();
			m_Remote->SetPaused(m_UI->IsRemotePaused());
		}
		m_Remote->Pump(headless ? std::chrono::milliseconds::max() : GuiPumpBudget);
		m_Editor->GetDebugger().PumpAdapter();
		m_Editor->Update(timestep);
		if (m_UI)
		{
			UpdateRemoteActivity();
			m_UI->OnUpdate(timestep);
		}

		if (const std::optional<QuitRequest>& quit = m_Editor->GetQuitRequest())
		{
			Shutdown(EditorExitCode::Success, quit->WriteRecovery, "editor.quit");
			return;
		}
		CheckLifetime();
		if (headless && m_Remote->IsRunning() && !m_ShuttingDown)
			WaitForNextFrame();
	}

	void EditorLayer::UpdateRemoteActivity()
	{
		// The status bar's copy changes only with the remote state (the UI times the pulse itself).
		const uint64_t commands = m_Remote->GetCommandCount();
		const uint32_t connections = static_cast<uint32_t>(m_Remote->GetServer().GetConnectionCount());
		if (commands == m_LastRemoteCommandCount && connections == m_LastRemoteConnections)
			return;
		m_LastRemoteCommandCount = commands;
		m_LastRemoteConnections = connections;
		RemoteActivity activity;
		activity.Connections = connections;
		activity.CommandCount = commands;
		activity.RecentCommands.assign(m_Remote->GetRecentCommands().begin(), m_Remote->GetRecentCommands().end());
		m_UI->SetRemoteActivity(std::move(activity));
	}

	std::optional<std::string> EditorLayer::GetStopBlocker() const
	{
		if (m_ShuttingDown || !Application::Get().IsRunning())
			return std::string("the editor is closing");
		if (m_InUIFrame)
			return std::string("the editor is drawing its windows");
		// The stop loop polls the window's events, which the platform forbids from its own callbacks.
		if (m_InEvent)
			return std::string("the editor is handling a window event");
		if (!m_UI && !m_Remote->IsRunning() && !m_Editor->GetDebugger().HasAdapterClient())
			return std::string("nothing could continue the game: no window, no remote control and no debug adapter client");
		return std::nullopt;
	}

	void EditorLayer::PumpWhileStopped()
	{
		CheckLifetime();
		if (const std::optional<QuitRequest>& quit = m_Editor->GetQuitRequest(); quit && !m_ShuttingDown)
			Shutdown(EditorExitCode::Success, quit->WriteRecovery, "editor.quit");
		if (m_ShuttingDown || !Application::Get().IsRunning())
		{
			// Closing (the window, editor.quit, a stop signal, the idle timeout): the stopped scripts end
			// without running another line, then the editor closes as usual.
			LuaDebugger::Get().RequestAbort();
			return;
		}
		if (!m_UI)
		{
			m_Remote->Pump();
			m_Editor->GetDebugger().PumpAdapter();
			m_Editor->KeepAliveWhileStopped();
			if (LuaDebugger::Get().IsStopped())
				m_Remote->GetServer().WaitForWork(StoppedPollInterval);
			return;
		}
		Application& application = Application::Get();
		if (!m_NestedFrames)
		{
			application.BeginNestedFrames();
			m_NestedFrames = true;
		}
		application.RunNestedFrame([this](Timestep timestep) { UpdateWhileStopped(timestep); });
	}

	void EditorLayer::UpdateWhileStopped(Timestep timestep)
	{
		// The editor's own work only: the game, the engine's layer (assets, plugins, audio pumping) and
		// the main-thread queue wait until the game continues.
		m_UI->FlushCommands();
		m_Remote->SetPaused(m_UI->IsRemotePaused());
		m_Remote->Pump(GuiPumpBudget);
		m_Editor->GetDebugger().PumpAdapter();
		m_Editor->KeepAliveWhileStopped();
		UpdateRemoteActivity();
		m_UI->OnUpdate(timestep);
	}

	void EditorLayer::OnDebuggerResumed()
	{
		if (!m_NestedFrames)
			return;
		m_NestedFrames = false;
		Application::Get().FinishNestedFrames();
	}

	void EditorLayer::WaitForNextFrame()
	{
		// A serving headless editor sleeps until a request arrives; while the game runs (or a live profiler
		// capture records frames), it wakes for the next fixed-length frame.
		const auto now = std::chrono::steady_clock::now();
		std::chrono::milliseconds timeout = std::chrono::duration_cast<std::chrono::milliseconds>(LifetimeCheckInterval);
		const bool capturing = Profiler::GetCaptureStatus().State == ProfileCaptureState::Capturing;
		if ((m_Editor->IsPlaying() && !m_Editor->IsPaused()) || capturing)
		{
			m_NextFrame = std::max(m_NextFrame + HeadlessFrame, now - HeadlessFrame);
			if (m_NextFrame <= now)
				return;
			timeout = std::chrono::ceil<std::chrono::milliseconds>(m_NextFrame - now);
		}
		else if (m_Editor->HasNetworkSession())
			timeout = NetworkKeepAliveInterval;
		// A debug adapter client's messages do not wake the RPC server: answer them promptly anyway.
		if (m_Editor->GetDebugger().HasAdapterClient())
			timeout = std::min(timeout, StoppedPollInterval);
		m_Remote->GetServer().WaitForWork(timeout);
	}

	void EditorLayer::OnImGuiRender()
	{
		MP_PROFILE_FUNCTION();

		if (m_UI && !m_ShuttingDown)
		{
			m_InUIFrame = true;
			m_UI->Draw();
			m_InUIFrame = false;
		}
	}

	void EditorLayer::OnEvent(Event& event)
	{
		if (!m_UI)
			return;
		// Nothing here should run game scripts (they are queued), but if anything does, it cannot stop.
		const bool wasInEvent = m_InEvent;
		m_InEvent = true;
		struct Restore
		{
			bool& Flag;
			bool Value;
			~Restore() { Flag = Value; }
		} restore{ m_InEvent, wasInEvent };
		if (event.GetEventType() == EventType::WindowClose)
		{
			// The editor answers the close request (Docs/Design/Editor.md §4.2): the unsaved-changes
			// prompt first, then RequestClose(). Handling the event keeps the application open until
			// then. Closing again while that prompt waits quits at once and keeps the unsaved scene in
			// Library/Recovery, so a stuck prompt never traps the person.
			event.Handled = true;
			if (m_ShuttingDown)
				return;
			if (m_UI->IsQuitPending())
				Shutdown(EditorExitCode::Success, true, "the window was closed again");
			else
				m_UI->RequestQuit();
			return;
		}
		m_UI->OnEvent(event);
	}

	void EditorLayer::CreateUI()
	{
		m_ImGui = dynamic_cast<ImGuiLayer*>(Application::Get().GetUIFrameHost());
		if (!m_ImGui || !m_ImGui->IsActive())
			return;
		// The editor routes window input itself (to the game while the Game view owns it).
		m_ImGui->SetBlockEvents(false);
		EditorFonts fonts;
		fonts.Regular = m_ImGui->GetUIFont();
		fonts.Mono = m_ImGui->GetMonospaceFont();
		if (Result<std::filesystem::path> resources = FileSystem::GetResourcesDirectory(); resources)
		{
			fonts.SemiBold = m_ImGui->AddFontWithIcons(*resources / "Fonts" / "Inter" / "Inter-SemiBold.ttf");
			fonts.Bold = m_ImGui->AddFontWithIcons(*resources / "Fonts" / "Inter" / "Inter-Bold.ttf");
		}
		fonts.SemiBold = fonts.SemiBold ? fonts.SemiBold : fonts.Regular;
		fonts.Bold = fonts.Bold ? fonts.Bold : fonts.SemiBold;
		ImGuiIO& io = ImGui::GetIO();
		io.ConfigWindowsMoveFromTitleBarOnly = true;
		m_UI = CreateScope<EditorUI>(*m_Editor, *m_Registry, m_Viewports.get(), *this, fonts, EditorPreferences::GetDefaultFile());
		EditorUI* ui = m_UI.get();
		const float baseFontSize = ImGui::GetStyle().FontSizeBase;
		auto provider = [ui, baseFontSize](float contentScale) { return Theme::BuildScaledStyle(contentScale * ui->GetUiScalePreference(), baseFontSize, ui->GetStyleTint()); };
		m_ImGui->SetStyleProvider(provider);
	}

	ImTextureID EditorLayer::RegisterTexture(nvrhi::ITexture* texture)
	{
		return m_ImGui && texture ? m_ImGui->GetRenderer().RegisterTexture(texture) : ImTextureID(0);
	}

	Result<ViewportImage> EditorLayer::CaptureFrame()
	{
		if (!m_ImGui)
			return Error("the editor has no UI");
		Result<ImGuiFrameCapture> capture = m_ImGui->CaptureLastFrame();
		if (capture.IsError())
			return Error(capture.GetError());
		Result<std::vector<uint8_t>> png = SceneRenderer::EncodePNG(capture->Pixels, capture->Width, capture->Height);
		if (png.IsError())
			return Error(png.GetError());
		ViewportImage image;
		image.Width = capture->Width;
		image.Height = capture->Height;
		image.Png = std::move(*png);
		return image;
	}

	void EditorLayer::RefreshStyle()
	{
		if (m_ImGui)
			m_ImGui->RefreshStyle();
	}

	void EditorLayer::SetCursorCaptured(bool captured)
	{
		if (captured == m_CursorCaptured || !Application::Get().HasWindow() || !ImGui::GetCurrentContext())
			return;
		m_CursorCaptured = captured;
		Application::Get().GetWindow().SetCursorMode(captured ? CursorMode::Locked : CursorMode::Normal);
		// ImGui must not move its own cursor while the camera or the game has it.
		ImGuiIO& io = ImGui::GetIO();
		if (captured)
			io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
		else
			io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
	}

	void EditorLayer::RequestClose()
	{
		// The UI asks after the unsaved changes were saved or deliberately discarded: no recovery file.
		Shutdown(EditorExitCode::Success, false, "closed from the editor");
	}

}
