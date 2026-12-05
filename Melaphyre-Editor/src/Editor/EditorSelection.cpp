#include "EditorSelection.h"

#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <algorithm>

namespace Melaphyre {

	void EditorSelection::Set(SelectionState state)
	{
		if (state.Entities.empty() && state.Assets.empty())
			state = {};
		else if (state.Kind == SelectionKind::Entities)
			state.Assets.clear();
		else if (state.Kind == SelectionKind::Assets)
			state.Entities.clear();

		if (state == m_State)
			return;
		m_State = std::move(state);
		m_Version++;
	}

	void EditorSelection::Prune(const Scene& scene)
	{
		if (m_State.Kind != SelectionKind::Entities)
			return;
		SelectionState pruned = m_State;
		std::erase_if(pruned.Entities, [&scene](UUID id) { return !scene.GetEntityByUUID(id).IsValid(); });
		if (std::find(pruned.Entities.begin(), pruned.Entities.end(), UUID(pruned.Active)) == pruned.Entities.end())
			pruned.Active = pruned.Entities.empty() ? 0 : static_cast<uint64_t>(pruned.Entities.back());
		Set(std::move(pruned));
	}

}
