#pragma once

#include "Melaphyre/Core/Layer.h"

namespace Melaphyre {

	// The editor's main layer. In Phase 1 it only owns the editor's lifetime; the panels, the scene
	// views and the command layer are added by later phases (Docs/Roadmap.md).
	class EditorLayer : public Layer
	{
	public:
		EditorLayer();

		void OnAttach() override;
		void OnDetach() override;
		void OnUpdate(Timestep timestep) override;
		void OnEvent(Event& event) override;
	};

}
