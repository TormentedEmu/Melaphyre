#include "mppch.h"
#include "PhysicsScene.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/Jolt/JoltQueryFilters.h"
#include "Melaphyre/Physics/Jolt/JoltScene.h"
#include "Melaphyre/Physics/Jolt/JoltUtils.h"
#include "Melaphyre/Scene/Scene.h"

#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

namespace Melaphyre {

	namespace {

		// Jolt needs a finite ray; precision is poor beyond a few kilometers anyway.
		constexpr float MaxQueryDistance = 1e5f;

		struct QueryFilters
		{
			QueryBroadPhaseFilter BroadPhase;
			LayerMaskObjectLayerFilter ObjectLayer;
			QueryBodyFilter Body;
			QueryShapeFilter Shape;

			QueryFilters(const JoltScene& scene, uint32_t layerMask, bool includeTriggers)
				: BroadPhase(includeTriggers), ObjectLayer(layerMask), Body(includeTriggers), Shape(scene, includeTriggers)
			{
			}
		};

		bool IncludeTriggers(const JoltScene& scene, QueryTriggerInteraction triggers)
		{
			switch (triggers)
			{
				case QueryTriggerInteraction::UseGlobal: return scene.Specification.QueriesHitTriggers;
				case QueryTriggerInteraction::Ignore: return false;
				case QueryTriggerInteraction::Collide: return true;
			}
			return true;
		}

		// Normalized direction and clamped distance, or false (with a warning) for invalid input.
		bool ValidateRay(const JoltScene& scene, std::string_view api, const glm::vec3& origin, const glm::vec3& direction, float maxDistance, glm::vec3& outDirection, float& outDistance)
		{
			if (!Math::IsFinite(origin) || !Math::IsFinite(direction))
			{
				scene.WarnRateLimited(api, "the origin or direction is not finite");
				return false;
			}
			const float length = glm::length(direction);
			if (!(length > 1e-6f))
			{
				scene.WarnRateLimited(api, "the direction is zero");
				return false;
			}
			if (std::isnan(maxDistance) || maxDistance <= 0.0f)
			{
				scene.WarnRateLimited(api, fmt::format("the maximum distance {} is not positive", maxDistance));
				return false;
			}
			outDirection = direction / length;
			outDistance = std::min(maxDistance, MaxQueryDistance);
			return true;
		}

		// Collider owner and body owner of a sub-shape of a body; false when the body is not ours or its
		// collider's entity is gone.
		bool ResolveHit(const JoltScene& scene, JPH::BodyID bodyID, const JPH::SubShapeID& subShapeID, Entity& outCollider, Entity& outBody)
		{
			const JoltBody* body = scene.FindBody(bodyID);
			if (body == nullptr || body->Record == nullptr)
				return false;
			const int32_t slot = ResolveSlot(*body, subShapeID);
			const UUID collider = slot >= 0 ? body->Slots[static_cast<size_t>(slot)].ColliderEntity : body->Record->Owner;
			outCollider = scene.GetEntity(collider);
			outBody = scene.GetEntity(body->Record->Owner);
			return outCollider.IsValid();
		}

		bool FillRaycastHit(const JoltScene& scene, const JPH::RRayCast& ray, const JPH::RayCastResult& result, float distance, RaycastHit& outHit)
		{
			RaycastHit hit;
			if (!ResolveHit(scene, result.mBodyID, result.mSubShapeID2, hit.HitEntity, hit.BodyEntity))
				return false;
			const JPH::RVec3 point = ray.GetPointOnRay(result.mFraction);
			hit.Point = FromJolt(point);
			hit.Distance = result.mFraction * distance;
			// RayCastResult carries no normal: ask the hit shape.
			JPH::BodyLockRead lock(scene.System->GetBodyLockInterface(), result.mBodyID);
			if (lock.Succeeded())
				hit.Normal = FromJolt(lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, point));
			outHit = hit;
			return true;
		}

		// The closest hit of a shape cast that does not start inside the collider (Unity's SphereCast
		// ignores colliders overlapping the start).
		// (Jolt's SIMD result type is not stored as a member: MSVC warns about the alignment padding.)
		class ClosestSweepCollector final : public JPH::CastShapeCollector
		{
		public:
			void AddHit(const JPH::ShapeCastResult& result) override
			{
				if (result.mFraction <= 0.0f || result.mFraction >= GetEarlyOutFraction())
					return;
				HasHit = true;
				Fraction = result.mFraction;
				Body = result.mBodyID2;
				SubShape = result.mSubShapeID2;
				ContactPoint = FromJolt(result.mContactPointOn2);
				PenetrationAxis = FromJolt(result.mPenetrationAxis);
				UpdateEarlyOutFraction(result.mFraction);
			}
		public:
			bool HasHit = false;
			float Fraction = 0.0f;
			JPH::BodyID Body;
			JPH::SubShapeID SubShape;
			glm::vec3 ContactPoint = glm::vec3(0.0f); // relative to the cast's base offset
			glm::vec3 PenetrationAxis = glm::vec3(0.0f);
		};

		uint32_t CollectOverlaps(const JoltScene& scene, const JPH::Shape& shape, const glm::vec3& center, const glm::quat& rotation, uint32_t layerMask, bool includeTriggers, std::vector<Entity>& outEntities)
		{
			const QueryFilters filters(scene, layerMask, includeTriggers);
			JPH::CollideShapeSettings settings;
			settings.mBackFaceMode = JPH::EBackFaceMode::IgnoreBackFaces;
			JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
			const JPH::RMat44 transform = JPH::RMat44::sRotationTranslation(ToJolt(rotation), ToJoltR(center));
			scene.System->GetNarrowPhaseQuery().CollideShape(&shape, JPH::Vec3::sOne(), transform, settings, ToJoltR(center), collector, filters.BroadPhase, filters.ObjectLayer, filters.Body, filters.Shape);

			// Each collider entity once, sorted by UUID (Jolt only guarantees the content, not the order).
			std::vector<UUID> ids;
			ids.reserve(collector.mHits.size());
			for (const JPH::CollideShapeResult& hit : collector.mHits)
			{
				Entity collider, body;
				if (ResolveHit(scene, hit.mBodyID2, hit.mSubShapeID2, collider, body))
					ids.push_back(collider.GetUUID());
			}
			std::sort(ids.begin(), ids.end(), [](UUID a, UUID b) { return static_cast<uint64_t>(a) < static_cast<uint64_t>(b); });
			ids.erase(std::unique(ids.begin(), ids.end()), ids.end());

			outEntities.clear();
			outEntities.reserve(ids.size());
			for (UUID id : ids)
				outEntities.push_back(scene.GetEntity(id));
			return static_cast<uint32_t>(outEntities.size());
		}

	}

	bool PhysicsScene::Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, RaycastHit& outHit, uint32_t layerMask, QueryTriggerInteraction triggers) const
	{
		MP_PROFILE_FUNCTION();
		const JoltScene& scene = *m_Scene;
		scene.AssertMainThread();

		glm::vec3 unit;
		float distance = 0.0f;
		if (!ValidateRay(scene, "Physics.Raycast", origin, direction, maxDistance, unit, distance))
			return false;

		const JPH::RRayCast ray(ToJoltR(origin), ToJolt(unit * distance));
		JPH::RayCastSettings settings;
		settings.SetBackFaceMode(JPH::EBackFaceMode::IgnoreBackFaces);
		// A ray that starts inside a collider does not hit it (Unity).
		settings.mTreatConvexAsSolid = false;
		JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> collector;
		const QueryFilters filters(scene, layerMask, IncludeTriggers(scene, triggers));
		scene.System->GetNarrowPhaseQuery().CastRay(ray, settings, collector, filters.BroadPhase, filters.ObjectLayer, filters.Body, filters.Shape);
		if (!collector.HadHit())
			return false;
		return FillRaycastHit(scene, ray, collector.mHit, distance, outHit);
	}

	uint32_t PhysicsScene::RaycastAll(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, std::vector<RaycastHit>& outHits, uint32_t layerMask, QueryTriggerInteraction triggers) const
	{
		MP_PROFILE_FUNCTION();
		const JoltScene& scene = *m_Scene;
		scene.AssertMainThread();
		outHits.clear();

		glm::vec3 unit;
		float distance = 0.0f;
		if (!ValidateRay(scene, "Physics.RaycastAll", origin, direction, maxDistance, unit, distance))
			return 0;

		const JPH::RRayCast ray(ToJoltR(origin), ToJolt(unit * distance));
		JPH::RayCastSettings settings;
		settings.SetBackFaceMode(JPH::EBackFaceMode::IgnoreBackFaces);
		settings.mTreatConvexAsSolid = false;
		// The closest hit of every body.
		JPH::ClosestHitPerBodyCollisionCollector<JPH::CastRayCollector> collector;
		const QueryFilters filters(scene, layerMask, IncludeTriggers(scene, triggers));
		scene.System->GetNarrowPhaseQuery().CastRay(ray, settings, collector, filters.BroadPhase, filters.ObjectLayer, filters.Body, filters.Shape);

		std::vector<JPH::RayCastResult> results(collector.mHits.begin(), collector.mHits.end());
		std::sort(results.begin(), results.end(), [](const JPH::RayCastResult& a, const JPH::RayCastResult& b) {
			if (a.mFraction != b.mFraction)
				return a.mFraction < b.mFraction;
			return a.mBodyID.GetIndexAndSequenceNumber() < b.mBodyID.GetIndexAndSequenceNumber();
		});
		outHits.reserve(results.size());
		for (const JPH::RayCastResult& result : results)
		{
			RaycastHit hit;
			if (FillRaycastHit(scene, ray, result, distance, hit))
				outHits.push_back(hit);
		}
		return static_cast<uint32_t>(outHits.size());
	}

	bool PhysicsScene::SphereCast(const glm::vec3& origin, float radius, const glm::vec3& direction, float maxDistance, RaycastHit& outHit, uint32_t layerMask, QueryTriggerInteraction triggers) const
	{
		MP_PROFILE_FUNCTION();
		const JoltScene& scene = *m_Scene;
		scene.AssertMainThread();

		glm::vec3 unit;
		float distance = 0.0f;
		if (!ValidateRay(scene, "Physics.SphereCast", origin, direction, maxDistance, unit, distance))
			return false;
		if (!std::isfinite(radius) || radius <= 0.0f)
		{
			scene.WarnRateLimited("Physics.SphereCast", fmt::format("the radius {} is not positive", radius));
			return false;
		}

		JPH::SphereShape sphere(radius);
		sphere.SetEmbedded();
		const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(&sphere, JPH::Vec3::sOne(), JPH::RMat44::sTranslation(ToJoltR(origin)), ToJolt(unit * distance));
		JPH::ShapeCastSettings settings;
		settings.SetBackFaceMode(JPH::EBackFaceMode::IgnoreBackFaces);
		settings.mReturnDeepestPoint = false;
		ClosestSweepCollector collector;
		const QueryFilters filters(scene, layerMask, IncludeTriggers(scene, triggers));
		const JPH::RVec3 baseOffset = ToJoltR(origin);
		scene.System->GetNarrowPhaseQuery().CastShape(cast, settings, baseOffset, collector, filters.BroadPhase, filters.ObjectLayer, filters.Body, filters.Shape);
		if (!collector.HasHit)
			return false;

		RaycastHit hit;
		if (!ResolveHit(scene, collector.Body, collector.SubShape, hit.HitEntity, hit.BodyEntity))
			return false;
		hit.Point = origin + collector.ContactPoint;
		const float axisLength = glm::length(collector.PenetrationAxis);
		hit.Normal = axisLength > 1e-6f ? -collector.PenetrationAxis / axisLength : -unit;
		hit.Distance = collector.Fraction * distance;
		outHit = hit;
		return true;
	}

	uint32_t PhysicsScene::OverlapSphere(const glm::vec3& center, float radius, std::vector<Entity>& outEntities, uint32_t layerMask, QueryTriggerInteraction triggers) const
	{
		MP_PROFILE_FUNCTION();
		const JoltScene& scene = *m_Scene;
		scene.AssertMainThread();
		outEntities.clear();
		if (!Math::IsFinite(center) || !std::isfinite(radius) || radius <= 0.0f)
		{
			scene.WarnRateLimited("Physics.OverlapSphere", "the center is not finite or the radius is not positive");
			return 0;
		}

		JPH::SphereShape sphere(radius);
		sphere.SetEmbedded();
		return CollectOverlaps(scene, sphere, center, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), layerMask, IncludeTriggers(scene, triggers), outEntities);
	}

	uint32_t PhysicsScene::OverlapBox(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation, std::vector<Entity>& outEntities, uint32_t layerMask, QueryTriggerInteraction triggers) const
	{
		MP_PROFILE_FUNCTION();
		const JoltScene& scene = *m_Scene;
		scene.AssertMainThread();
		outEntities.clear();
		const bool validExtents = Math::IsFinite(halfExtents) && halfExtents.x >= 0.0f && halfExtents.y >= 0.0f && halfExtents.z >= 0.0f;
		if (!Math::IsFinite(center) || !validExtents || !Math::IsFinite(rotation) || glm::length(rotation) < 1e-6f)
		{
			scene.WarnRateLimited("Physics.OverlapBox", "the center, half extents or rotation is not valid");
			return 0;
		}

		const float minHalfExtent = std::min({ halfExtents.x, halfExtents.y, halfExtents.z });
		JPH::BoxShape box(ToJolt(halfExtents), std::min(DefaultConvexRadius, 0.2f * minHalfExtent));
		box.SetEmbedded();
		return CollectOverlaps(scene, box, center, glm::normalize(rotation), layerMask, IncludeTriggers(scene, triggers), outEntities);
	}

}
