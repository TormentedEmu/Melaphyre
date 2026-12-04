#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Layer.h"

#include <cstddef>
#include <vector>

namespace Melaphyre {

	// Owns the layers of an application, ordered bottom to top: regular layers first, then
	// overlays (which always stay above every regular layer). Pushing attaches a layer, popping
	// detaches it, and destruction detaches the remaining layers from the top down.
	//
	// The stack must not be modified while it is being iterated; Application defers changes made
	// from layer callbacks until the iteration has finished.
	class LayerStack
	{
	public:
		using Iterator = std::vector<Scope<Layer>>::iterator;
		using ReverseIterator = std::vector<Scope<Layer>>::reverse_iterator;

		LayerStack() = default;
		~LayerStack();

		LayerStack(const LayerStack&) = delete;
		LayerStack& operator=(const LayerStack&) = delete;

		// Inserts the layer below the overlays and attaches it.
		Layer& PushLayer(Scope<Layer> layer);
		// Inserts the overlay on top and attaches it.
		Layer& PushOverlay(Scope<Layer> overlay);
		// Detaches a regular layer and returns ownership; null when it is not in the stack. The layer
		// is identified by address only, so a stale pointer is safe to pass.
		Scope<Layer> PopLayer(const Layer* layer);
		// Detaches an overlay and returns ownership; null when it is not in the stack.
		Scope<Layer> PopOverlay(const Layer* overlay);
		// Detaches and destroys every layer, from the top down.
		void Clear();

		size_t GetSize() const { return m_Layers.size(); }
		bool IsEmpty() const { return m_Layers.empty(); }

		Iterator begin() { return m_Layers.begin(); }
		Iterator end() { return m_Layers.end(); }
		ReverseIterator rbegin() { return m_Layers.rbegin(); }
		ReverseIterator rend() { return m_Layers.rend(); }
	private:
		std::vector<Scope<Layer>> m_Layers;
		size_t m_LayerInsertIndex = 0; // regular layers occupy [0, m_LayerInsertIndex)
	};

}
