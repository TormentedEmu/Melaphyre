#pragma once

#include "Melaphyre/Core/Layer.h"

namespace Melaphyre {

	// The game player's layer. In Phase 1 it only owns the runtime's lifetime; loading the exported
	// project and running its start scene arrive with the runtime phase (Docs/Roadmap.md).
	class RuntimeLayer : public Layer
	{
	public:
		RuntimeLayer();

		void OnAttach() override;
		void OnDetach() override;
	};

}
