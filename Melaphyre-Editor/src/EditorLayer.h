#pragma once

#include "Remote/EditorOptions.h"

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Layer.h"

#include <chrono>

namespace Melaphyre {

	class CommandRegistry;
	class EditorContext;
	class EditorRemote;

	// The editor's main layer: owns the editor state (EditorContext), the command registry and remote
	// control, runs --exec batch files, play mode and, in headless mode, the paced serve loop. The
	// windowed editor still shows a placeholder dock space; the panels arrive with the editor UI phase
	// (Docs/Roadmap.md) and will submit every edit through the command registry.
	class EditorLayer : public Layer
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
	private:
		bool OpenStartupProject();
		void RunExec();
		// Ends the application; `recovery` keeps an unsaved scene in Library/Recovery.
		void Shutdown(int exitCode, bool recovery, std::string_view reason);
		void CheckLifetime();
		void WaitForNextFrame();
		void DrawMenuBar();
	private:
		EditorOptions m_Options;
		Scope<EditorContext> m_Editor;
		Scope<CommandRegistry> m_Registry;
		Scope<EditorRemote> m_Remote;
		bool m_ExecPending = false;
		bool m_ShuttingDown = false;
		bool m_ShowDemoWindow = false;
		std::chrono::steady_clock::time_point m_LastLifetimeCheck;
		std::chrono::steady_clock::time_point m_NextFrame;
	};

}
