#pragma once

#include "Melaphyre/Core/Layer.h"

namespace Melaphyre {

	// The editor's main layer. So far it shows a full-window dock space with a menu bar and the ImGui
	// demo window; the panels, the scene views and the command layer are added by later phases
	// (Docs/Roadmap.md).
	class EditorLayer : public Layer
	{
	public:
		EditorLayer();

		void OnAttach() override;
		void OnDetach() override;
		void OnUpdate(Timestep timestep) override;
		void OnImGuiRender() override;
		void OnEvent(Event& event) override;
	private:
		void DrawMenuBar();
	private:
		bool m_ShowDemoWindow = true;
	};

}
