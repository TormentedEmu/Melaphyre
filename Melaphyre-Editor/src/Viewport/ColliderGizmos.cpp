#include "ColliderGizmos.h"

#include "Melaphyre/Physics/ColliderWireframes.h"
#include "Melaphyre/Renderer/DebugDraw.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

#include <unordered_set>

namespace Melaphyre::ColliderGizmos {

	namespace {

		constexpr float Width = 1.0f;

		// Whether an ancestor of `entity` is selected too: that ancestor's outlines already cover it.
		bool HasSelectedAncestor(const Scene& scene, Entity entity, const std::unordered_set<UUID>& selected)
		{
			const entt::registry& registry = scene.GetRegistry();
			UUID parent = registry.get<RelationshipComponent>(entity.GetHandle()).Parent;
			for (size_t depth = 0; parent.IsValid() && depth <= scene.GetEntityCount(); depth++)
			{
				if (selected.contains(parent))
					return true;
				const Entity ancestor = scene.GetEntityByUUID(parent);
				if (!ancestor)
					return false;
				parent = registry.get<RelationshipComponent>(ancestor.GetHandle()).Parent;
			}
			return false;
		}

	}

	size_t AddSelection(const Scene& scene, std::span<const UUID> selection, DebugDrawList& lines)
	{
		if (selection.empty())
			return 0;

		const std::unordered_set<UUID> selected(selection.begin(), selection.end());
		ColliderWireframes wireframes;
		for (UUID id : selection)
		{
			const Entity entity = scene.GetEntityByUUID(id);
			if (entity && !HasSelectedAncestor(scene, entity, selected))
				AppendSubtreeColliderWireframes(entity, wireframes);
		}
		for (const WireLine& line : wireframes.Solid)
			lines.AddLine(line.Start, line.End, ColliderWireColors::Solid, Width);
		for (const WireLine& line : wireframes.Trigger)
			lines.AddLine(line.Start, line.End, ColliderWireColors::Trigger, Width);
		for (const WireLine& line : wireframes.Invalid)
			lines.AddLine(line.Start, line.End, ColliderWireColors::Invalid, Width);
		return wireframes.Solid.size() + wireframes.Trigger.size() + wireframes.Invalid.size();
	}

}
