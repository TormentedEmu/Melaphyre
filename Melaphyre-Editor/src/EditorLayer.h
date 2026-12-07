#pragma once

#include "Remote/EditorOptions.h"
#include "UI/EditorUI.h"

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Layer.h"

#include <glm/glm.hpp>

#include <chrono>
#include <optional>
#include <string>

namespace Melaphyre {

	class CommandRegistry;
	class EditorContext;
	class EditorRemote;
	class EditorViewportService;
	class ImGuiLayer;
	class PluginCommandMirror;

	// The editor's main layer: owns the editor state (EditorContext), the command registry and remote
	// control, the viewport service (view.* commands, also headless when a GPU exists), runs --exec
	// batch files, play mode and, in headless mode, the paced serve loop. The windowed editor adds the
	// editor UI (EditorUI) and hosts it on the ImGui layer and the window (IEditorUiHost).
	class EditorLayer : public Layer, public IEditorUiHost
	{
	public:
		explicit EditorLayer(EditorOptions options = {});
		~EditorLayer() override;

		void OnAttach() override;
		void OnDetach() override;
		void OnUpdate(Timestep timestep) override;
		void OnImGuiRender() override;
		void OnEvent(Event& event) override;

		EditorContext* GetEditor() { return m_Editor.get(); }
		CommandRegistry* GetCommands() { return m_Registry.get(); }

		// --idle-timeout: whether a headless editor has been idle long enough to exit. Any client keeps it
		// alive (a remote connection or a debug adapter client), and so does recent traffic of either.
		struct IdleState
		{
			size_t RemoteConnections = 0;
			bool AdapterClient = false;
			std::chrono::steady_clock::time_point LastRemoteActivity;
			std::chrono::steady_clock::time_point LastAdapterActivity;
		};
		static bool IsIdleFor(const IdleState& state, std::chrono::steady_clock::time_point now, double timeoutSeconds);

		// IEditorUiHost
		ImTextureID RegisterTexture(nvrhi::ITexture* texture) override;
		Result<ViewportImage> CaptureFrame() override;
		void RefreshStyle() override;
		void SetCursorCaptured(bool captured) override;
		void RequestClose() override;
	private:
		bool OpenStartupProject();
		void RunExec();
		// Ends the application; `recovery` keeps an unsaved scene in Library/Recovery.
		void Shutdown(int exitCode, bool recovery, std::string_view reason);
		void CheckLifetime();
		void WaitForNextFrame();
		void CreateUI();
		// The status bar's copy of the remote state (only when it changed).
		void UpdateRemoteActivity();

		// The Lua debugger's stop loop (Docs/Design/LuaDebugger.md §3): the game is frozen inside a
		// script; the windowed editor keeps drawing (nested frames), every editor keeps serving commands.
		void PumpWhileStopped();
		void UpdateWhileStopped(Timestep timestep);
		std::optional<std::string> GetStopBlocker() const;
		void OnDebuggerResumed();
	private:
		EditorOptions m_Options;
		Scope<EditorContext> m_Editor;
		Scope<CommandRegistry> m_Registry;
		Scope<EditorRemote> m_Remote;
		Scope<PluginCommandMirror> m_PluginCommands;
		Scope<EditorViewportService> m_Viewports;
		Scope<EditorUI> m_UI;
		ImGuiLayer* m_ImGui = nullptr;
		bool m_ExecPending = false;
		bool m_ShuttingDown = false;
		bool m_CursorCaptured = false;
		bool m_InUIFrame = false;     // inside OnImGuiRender: the game cannot stop there
		bool m_InEvent = false;       // inside OnEvent (a platform callback): the game cannot stop there
		bool m_NestedFrames = false;  // the stop loop runs nested application frames
		// The remote state the UI last got (it is copied only when it changes).
		uint64_t m_LastRemoteCommandCount = 0;
		uint32_t m_LastRemoteConnections = 0;
		std::chrono::steady_clock::time_point m_LastLifetimeCheck;
		std::chrono::steady_clock::time_point m_NextFrame;
	};

}
