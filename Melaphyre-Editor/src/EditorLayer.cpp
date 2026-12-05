#include "EditorLayer.h"

#include "Commands/Builtin/BuiltinCommands.h"
#include "Commands/CommandRegistry.h"
#include "Commands/PluginCommandMirror.h"
#include "Editor/EditorContext.h"
#include "Remote/BatchFile.h"
#include "Remote/EditorRemote.h"
#include "Viewport/EditorViewportService.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Debug/Instrumentor.h"
#include "Melaphyre/ImGui/ImGuiLayer.h"
#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <IconsFontAwesome6.h>
#include <glm/gtc/matrix_transform.hpp>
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
		constexpr std::chrono::milliseconds GuiPumpBudget{ 4 };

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
		if (m_Editor)
			m_Editor->SetViewportService(nullptr);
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
		if (m_Options.IdleTimeoutSeconds && m_Remote->IsRunning() && m_Remote->GetServer().GetConnectionCount() == 0)
		{
			const double idle = std::chrono::duration<double>(now - m_Remote->GetServer().GetLastActivity()).count();
			if (idle >= *m_Options.IdleTimeoutSeconds)
				Shutdown(EditorExitCode::Success, true, "idle timeout");
		}
	}

	void EditorLayer::OnUpdate(Timestep timestep)
	{
		MP_PROFILE_FUNCTION();

		if (!m_Editor || m_ShuttingDown)
			return;
		m_Time += timestep;
		m_DeltaTime = timestep;
		const bool headless = !Application::Get().HasWindow();
		if (m_ExecPending)
			RunExec();
		if (m_ShuttingDown)
			return;

		// Plugin commands follow plugin loads and hot reloads before remote calls can name them.
		if (m_PluginCommands)
			m_PluginCommands->Sync();
		m_Remote->Pump(headless ? std::chrono::milliseconds::max() : GuiPumpBudget);
		m_Editor->Update(timestep);

		if (const std::optional<QuitRequest>& quit = m_Editor->GetQuitRequest())
		{
			Shutdown(EditorExitCode::Success, quit->WriteRecovery, "editor.quit");
			return;
		}
		CheckLifetime();
		if (headless && m_Remote->IsRunning() && !m_ShuttingDown)
			WaitForNextFrame();
	}

	void EditorLayer::WaitForNextFrame()
	{
		// A serving headless editor sleeps until a request arrives; while the game runs, it wakes
		// for the next fixed-length frame.
		const auto now = std::chrono::steady_clock::now();
		std::chrono::milliseconds timeout = std::chrono::duration_cast<std::chrono::milliseconds>(LifetimeCheckInterval);
		if (m_Editor->IsPlaying() && !m_Editor->IsPaused())
		{
			m_NextFrame = std::max(m_NextFrame + HeadlessFrame, now - HeadlessFrame);
			if (m_NextFrame <= now)
				return;
			timeout = std::chrono::ceil<std::chrono::milliseconds>(m_NextFrame - now);
		}
		m_Remote->GetServer().WaitForWork(timeout);
	}

	void EditorLayer::OnImGuiRender()
	{
		MP_PROFILE_FUNCTION();

		DrawMenuBar();
		ImGui::DockSpaceOverViewport();
		if (m_ShowDemoWindow)
			ImGui::ShowDemoWindow(&m_ShowDemoWindow);
		if (m_ShowSceneWindow)
			DrawSceneWindow();
	}

	void EditorLayer::OnEvent([[maybe_unused]] Event& event)
	{
	}

	void EditorLayer::DrawSceneWindow()
	{
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
		const bool open = ImGui::Begin(ICON_FA_CUBES "  Scene", &m_ShowSceneWindow);
		ImGui::PopStyleVar();
		auto* imguiLayer = dynamic_cast<ImGuiLayer*>(Application::Get().GetUIFrameHost());
		if (!open || !m_Editor || !m_Viewports || !imguiLayer)
		{
			if (open && !m_Viewports)
				ImGui::TextUnformatted("The scene renderer is unavailable (see the log).");
			ImGui::End();
			return;
		}

		const ImGuiIO& io = ImGui::GetIO();
		const ImVec2 size = ImGui::GetContentRegionAvail();
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const glm::uvec2 pixels(static_cast<uint32_t>(std::max(size.x * io.DisplayFramebufferScale.x, 0.0f)), static_cast<uint32_t>(std::max(size.y * io.DisplayFramebufferScale.y, 0.0f)));

		EditorCamera& camera = m_Viewports->GetCamera();
		EditorCameraInput input;
		if (ImGui::IsWindowHovered())
		{
			input.MouseDelta = glm::vec2(io.MouseDelta.x, io.MouseDelta.y);
			input.Wheel = io.MouseWheel;
			input.Look = ImGui::IsMouseDown(ImGuiMouseButton_Right) && !io.KeyAlt;
			input.Orbit = ImGui::IsMouseDown(ImGuiMouseButton_Left) && io.KeyAlt;
			input.Dolly = ImGui::IsMouseDown(ImGuiMouseButton_Right) && io.KeyAlt;
			input.Pan = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
			input.Cursor = glm::vec2(io.MousePos.x - origin.x, io.MousePos.y - origin.y) * glm::vec2(io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
			if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt && m_Viewports->GetSceneViewRenderer())
			{
				const uint32_t x = static_cast<uint32_t>(std::max(io.MousePos.x - origin.x, 0.0f) * io.DisplayFramebufferScale.x);
				const uint32_t y = static_cast<uint32_t>(std::max(io.MousePos.y - origin.y, 0.0f) * io.DisplayFramebufferScale.y);
				// The selection changes only through editor.select, like every edit.
				m_Viewports->GetSceneViewRenderer()->RequestPick(x, y, [this](std::optional<UUID> entity) {
					if (!m_Registry)
						return;
					// No entity under the cursor clears the selection (neither entities nor assets).
					Json params = Json::object();
					if (entity)
						params["entities"] = Json::array({ std::to_string(static_cast<uint64_t>(*entity)) });
					const CommandResult result = m_Registry->Execute("editor.select", params);
					if (!result.IsOk())
						MP_WARN("Cannot select the picked entity: {}", result.GetError().Message);
				});
			}
		}
		camera.OnUpdate(m_DeltaTime, input);

		if (pixels.x > 0 && pixels.y > 0)
		{
			ViewportFrame frame;
			frame.Time = m_Time;
			frame.DeltaTime = m_DeltaTime;
			frame.ContentScale = imguiLayer->GetContentScale();
			if (nvrhi::ITexture* output = m_Viewports->RenderSceneView(pixels, frame))
				ImGui::Image(imguiLayer->GetRenderer().RegisterTexture(output), size);
		}

		Scene& scene = m_Editor->GetActiveScene();
		const std::vector<UUID>& selection = m_Editor->GetSelection().Get().Entities;
		if (!selection.empty())
		{
			if (const Entity selected = scene.GetEntityByUUID(selection.back()))
			{
				ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + 8.0f));
				ImGui::Text("Selected: %s", selected.GetName().c_str());
			}
		}
		ImGui::End();
	}

	void EditorLayer::DrawMenuBar()
	{
		if (!ImGui::BeginMainMenuBar())
			return;

		if (ImGui::BeginMenu("File"))
		{
			if (ImGui::MenuItem(ICON_FA_RIGHT_FROM_BRACKET "  Exit"))
				Application::Get().Close();
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("View"))
		{
			ImGui::MenuItem(ICON_FA_CUBES "  Scene", nullptr, &m_ShowSceneWindow);
			ImGui::MenuItem(ICON_FA_BOOK "  ImGui Demo", nullptr, &m_ShowDemoWindow);
			ImGui::EndMenu();
		}
		ImGui::EndMainMenuBar();
	}

}
