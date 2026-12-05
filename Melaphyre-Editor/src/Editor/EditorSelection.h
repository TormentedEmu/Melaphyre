#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/UUID.h"

#include <cstdint>
#include <vector>

namespace Melaphyre {

	class Scene;

	enum class SelectionKind
	{
		None = 0,
		Entities,
		Assets
	};

	// What is selected: entities or assets, never both (Unity's rule), in selection order, with an
	// active item (the last one selected).
	struct SelectionState
	{
		SelectionKind Kind = SelectionKind::None;
		std::vector<UUID> Entities;
		std::vector<AssetHandle> Assets;
		uint64_t Active = 0; // UUID or asset handle; 0 = none

		bool operator==(const SelectionState&) const = default;
	};

	// The editor's one global selection (Docs/Design/Editor.md §7). Changed only through
	// editor.select; undo entries record and restore it.
	class EditorSelection
	{
	public:
		const SelectionState& Get() const { return m_State; }
		void Set(SelectionState state);
		void Clear() { Set({}); }
		// Drops entities that no longer exist in `scene`.
		void Prune(const Scene& scene);
		uint64_t GetVersion() const { return m_Version; }
	private:
		SelectionState m_State;
		uint64_t m_Version = 0;
	};

}
