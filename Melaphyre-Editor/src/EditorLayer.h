#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Layer.h"
#include "Melaphyre/Core/UUID.h"

#include <glm/glm.hpp>

#include <optional>
#include <vector>

namespace Melaphyre {

	class Scene;
	class SceneRenderer;

	// The editor's main layer. So far it shows a full-window dock space with a menu bar, the ImGui demo
	// window and a "Scene" window that renders the renderer's demo scene through a SceneRenderer (orbit
	// with the right mouse button, zoom with the wheel, click to select). The panels, the real scene
	// views and the command layer are added by later phases (Docs/Roadmap.md).
	class EditorLayer : public Layer
	{
	public:
		EditorLayer();
		~EditorLayer() override;

		void OnAttach() override;
		void OnDetach() override;
		void OnUpdate(Timestep timestep) override;
		void OnImGuiRender() override;
		void OnEvent(Event& event) override;
	private:
		void DrawMenuBar();
		void DrawSceneWindow();
		glm::mat4 GetOrbitViewMatrix() const;
	private:
		bool m_ShowDemoWindow = false;
		bool m_ShowSceneWindow = true;

		Ref<Scene> m_Scene;
		Scope<SceneRenderer> m_SceneRenderer;
		std::vector<UUID> m_Selection;
		float m_Time = 0.0f;
		float m_DeltaTime = 0.0f;
		// Orbit camera around a target.
		glm::vec3 m_OrbitTarget = glm::vec3(0.0f, 0.8f, 0.0f);
		float m_OrbitYaw = 0.0f;     // degrees about +Y
		float m_OrbitPitch = -18.0f; // degrees
		float m_OrbitDistance = 10.0f;
	};

}
