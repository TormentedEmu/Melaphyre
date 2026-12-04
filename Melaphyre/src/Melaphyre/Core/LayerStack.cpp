#include "mppch.h"
#include "LayerStack.h"

#include "Melaphyre/Core/Assert.h"

#include <algorithm>
#include <iterator>

namespace Melaphyre {

	LayerStack::~LayerStack()
	{
		Clear();
	}

	Layer& LayerStack::PushLayer(Scope<Layer> layer)
	{
		MP_CORE_ASSERT(layer, "PushLayer() called with a null layer");
		Layer& reference = *layer;
		m_Layers.insert(m_Layers.begin() + static_cast<std::ptrdiff_t>(m_LayerInsertIndex), std::move(layer));
		m_LayerInsertIndex++;
		reference.OnAttach();
		return reference;
	}

	Layer& LayerStack::PushOverlay(Scope<Layer> overlay)
	{
		MP_CORE_ASSERT(overlay, "PushOverlay() called with a null layer");
		Layer& reference = *overlay;
		m_Layers.push_back(std::move(overlay));
		reference.OnAttach();
		return reference;
	}

	Scope<Layer> LayerStack::PopLayer(const Layer* layer)
	{
		const auto layersEnd = m_Layers.begin() + static_cast<std::ptrdiff_t>(m_LayerInsertIndex);
		const auto it = std::find_if(m_Layers.begin(), layersEnd, [&](const Scope<Layer>& candidate) { return candidate.get() == layer; });
		if (it == layersEnd)
			return nullptr;

		Scope<Layer> popped = std::move(*it);
		m_Layers.erase(it);
		m_LayerInsertIndex--;
		popped->OnDetach();
		return popped;
	}

	Scope<Layer> LayerStack::PopOverlay(const Layer* overlay)
	{
		const auto overlaysBegin = m_Layers.begin() + static_cast<std::ptrdiff_t>(m_LayerInsertIndex);
		const auto it = std::find_if(overlaysBegin, m_Layers.end(), [&](const Scope<Layer>& candidate) { return candidate.get() == overlay; });
		if (it == m_Layers.end())
			return nullptr;

		Scope<Layer> popped = std::move(*it);
		m_Layers.erase(it);
		popped->OnDetach();
		return popped;
	}

	void LayerStack::Clear()
	{
		while (!m_Layers.empty())
		{
			Scope<Layer> layer = std::move(m_Layers.back());
			m_Layers.pop_back();
			if (m_LayerInsertIndex > m_Layers.size())
				m_LayerInsertIndex = m_Layers.size();
			layer->OnDetach();
		}
		m_LayerInsertIndex = 0;
	}

}
