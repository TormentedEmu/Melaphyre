#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Layer.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

namespace Melaphyre {

	class Scene;
	class SceneRenderer;

	// The game player's layer: renders its scene from the scene's primary camera with a SceneRenderer
	// and copies the image to the window. Without a scene it clears the window to the default camera
	// background colour; loading the exported project and its start scene arrive with the runtime phase
	// (Docs/Roadmap.md). `demoScene` (the --demo-scene flag) shows the renderer's built-in demo scene.
	class RuntimeLayer : public Layer
	{
	public:
		explicit RuntimeLayer(bool demoScene = false);
		~RuntimeLayer() override;

		void OnAttach() override;
		void OnDetach() override;
		void OnUpdate(Timestep timestep) override;

		// The scene to show (null: none). The runtime phase sets the project's start scene here.
		void SetScene(Ref<Scene> scene);
	private:
		void Present();
	private:
		nvrhi::CommandListHandle m_CommandList;
		glm::vec4 m_ClearColor = glm::vec4(0.0f);
		Ref<Scene> m_Scene;
		Scope<SceneRenderer> m_Renderer;
		float m_Time = 0.0f;
		bool m_DemoScene = false;
	};

}
