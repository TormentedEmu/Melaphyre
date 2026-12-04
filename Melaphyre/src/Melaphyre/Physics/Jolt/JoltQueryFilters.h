#pragma once

// Private to Melaphyre/Physics: filters for queries and character moves (Docs/Design/Physics.md §11).
// Used on the main thread outside the physics step.

#include "Melaphyre/Physics/Jolt/JoltBodyRecord.h"
#include "Melaphyre/Physics/Jolt/JoltLayers.h"
#include "Melaphyre/Physics/Jolt/JoltScene.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>

#include <cstdint>

namespace Melaphyre {

	// Bodies on the user layers of a layer mask.
	class LayerMaskObjectLayerFilter final : public JPH::ObjectLayerFilter
	{
	public:
		explicit LayerMaskObjectLayerFilter(uint32_t layerMask)
			: m_LayerMask(layerMask)
		{
		}

		bool ShouldCollide(JPH::ObjectLayer layer) const override { return ((m_LayerMask >> GetUserLayer(layer)) & 1u) != 0; }
	private:
		uint32_t m_LayerMask;
	};

	// Every broadphase tree, minus the static triggers when triggers are excluded.
	class QueryBroadPhaseFilter final : public JPH::BroadPhaseLayerFilter
	{
	public:
		explicit QueryBroadPhaseFilter(bool includeTriggers)
			: m_IncludeTriggers(includeTriggers)
		{
		}

		bool ShouldCollide(JPH::BroadPhaseLayer layer) const override { return m_IncludeTriggers || layer != BroadPhaseLayers::StaticSensor; }
	private:
		bool m_IncludeTriggers;
	};

	// Sensor bodies (static triggers, trigger-only rigidbodies) when triggers are excluded.
	class QueryBodyFilter final : public JPH::BodyFilter
	{
	public:
		explicit QueryBodyFilter(bool includeTriggers)
			: m_IncludeTriggers(includeTriggers)
		{
		}

		bool ShouldCollideLocked(const JPH::Body& body) const override { return m_IncludeTriggers || !body.IsSensor(); }
	private:
		bool m_IncludeTriggers;
	};

	// Trigger colliders of rigidbodies that also have solid colliders (their body is no sensor), and
	// colliders whose entity was destroyed since the last step.
	class QueryShapeFilter final : public JPH::ShapeFilter
	{
	public:
		QueryShapeFilter(const JoltScene& scene, bool includeTriggers)
			: m_Scene(scene), m_IncludeTriggers(includeTriggers)
		{
		}

		bool ShouldCollide(const JPH::Shape* shape2, const JPH::SubShapeID& subShapeID2) const override { return Accept(shape2, subShapeID2); }

		bool ShouldCollide([[maybe_unused]] const JPH::Shape* shape1, [[maybe_unused]] const JPH::SubShapeID& subShapeID1, const JPH::Shape* shape2, const JPH::SubShapeID& subShapeID2) const override
		{
			return Accept(shape2, subShapeID2);
		}
	private:
		bool Accept(const JPH::Shape* shape, const JPH::SubShapeID& subShapeID) const
		{
			const JoltBody* body = m_Scene.FindBody(mBodyID2);
			if (body == nullptr || (!body->HasDeadSlots && (m_IncludeTriggers || !body->HasMixedTriggers)))
				return true;

			int32_t slot = 0;
			if (body->CompoundShape != nullptr)
			{
				// The root and the compound itself are visited before their children (empty IDs).
				if (shape == body->RootShape || shape == body->CompoundShape)
					return true;
				slot = ResolveSlot(*body, subShapeID);
			}
			if (slot < 0 || static_cast<size_t>(slot) >= body->Slots.size())
				return true;
			const ColliderSlot& collider = body->Slots[static_cast<size_t>(slot)];
			return !collider.Dead && (m_IncludeTriggers || !collider.IsTrigger);
		}
	private:
		const JoltScene& m_Scene;
		bool m_IncludeTriggers;
	};

}
