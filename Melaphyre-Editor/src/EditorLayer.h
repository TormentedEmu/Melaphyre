#pragma once

#include "Remote/EditorOptions.h"
#include "UI/EditorUI.h"

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Layer.h"

#include <glm/glm.hpp>

#include <chrono>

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
		// The remote state the UI last got (it is copied only when it changes).
		uint64_t m_LastRemoteCommandCount = 0;
		uint32_t m_LastRemoteConnections = 0;
		std::chrono::steady_clock::time_point m_LastLifetimeCheck;
		std::chrono::steady_clock::time_point m_NextFrame;
	};

}
