#pragma once

#include "Melaphyre/Core/Layer.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

namespace Melaphyre {

	// The game player's layer. So far it clears the window to the default camera background color;
	// loading the exported project and running its start scene arrive with the runtime phase
	// (Docs/Roadmap.md).
	class RuntimeLayer : public Layer
	{
	public:
		RuntimeLayer();

		void OnAttach() override;
		void OnDetach() override;
		void OnUpdate(Timestep timestep) override;
	private:
		nvrhi::CommandListHandle m_CommandList;
		glm::vec4 m_ClearColor = glm::vec4(0.0f);
	};

}
