#pragma once

#include "Remote/EditorOptions.h"

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Layer.h"

#include <glm/glm.hpp>

#include <chrono>

namespace Melaphyre {

	class CommandRegistry;
	class EditorContext;
	class EditorRemote;
	class SceneRenderer;

	// The editor's main layer: owns the editor state (EditorContext), the command registry and remote
	// control, runs --exec batch files, play mode and, in headless mode, the paced serve loop. The
	// windowed editor shows a dock space with a "Scene" window that renders the active scene through a
	// SceneRenderer (orbit with the right mouse button, zoom with the wheel, click to select through
	// editor.select). The full panels arrive with the editor UI phase (Docs/Roadmap.md) and submit
	// every edit through the command registry.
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
		void DrawSceneWindow();
		glm::mat4 GetOrbitViewMatrix() const;
	private:
		EditorOptions m_Options;
		Scope<EditorContext> m_Editor;
		Scope<CommandRegistry> m_Registry;
		Scope<EditorRemote> m_Remote;
		Scope<SceneRenderer> m_SceneRenderer;
		bool m_ExecPending = false;
		bool m_ShuttingDown = false;
		bool m_ShowDemoWindow = false;
		bool m_ShowSceneWindow = true;
		std::chrono::steady_clock::time_point m_LastLifetimeCheck;
		std::chrono::steady_clock::time_point m_NextFrame;

		float m_Time = 0.0f;
		float m_DeltaTime = 0.0f;
		// Orbit camera around a target.
		glm::vec3 m_OrbitTarget = glm::vec3(0.0f, 0.8f, 0.0f);
		float m_OrbitYaw = 0.0f;     // degrees about +Y
		float m_OrbitPitch = -18.0f; // degrees
		float m_OrbitDistance = 10.0f;
	};

}
