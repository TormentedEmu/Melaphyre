#pragma once

#include "Melaphyre/Core/Timestep.h"
#include "Melaphyre/Events/Event.h"

#include <string>
#include <utility>

namespace Melaphyre {

	// A slice of application behaviour (editor, game runtime, overlays). Layers are owned by the
	// application's LayerStack: attached when pushed, updated every frame from the bottom of the
	// stack up, given events from the top down, and detached when popped or on shutdown. When the
	// application has a UI frame host (the ImGui layer), OnImGuiRender() runs after every layer's
	// OnUpdate(), also bottom-up, inside the UI frame.
	class Layer
	{
	public:
		explicit Layer(std::string name = "Layer")
			: m_DebugName(std::move(name))
		{
		}

		virtual ~Layer() = default;

		Layer(const Layer&) = delete;
		Layer& operator=(const Layer&) = delete;

		virtual void OnAttach() {}
		virtual void OnDetach() {}
		virtual void OnUpdate([[maybe_unused]] Timestep timestep) {}
		virtual void OnImGuiRender() {}
		virtual void OnEvent([[maybe_unused]] Event& event) {}

		const std::string& GetName() const { return m_DebugName; }
	protected:
		std::string m_DebugName;
	};

}
