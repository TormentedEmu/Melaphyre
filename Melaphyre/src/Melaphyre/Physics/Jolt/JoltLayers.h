#pragma once

// Private to Melaphyre/Physics: the object-layer encoding and Jolt's layer filters
// (Docs/Design/Physics.md §6).

#include "Melaphyre/Physics/CollisionMatrix.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

#include <cstdint>

namespace Melaphyre {

	// The class of a body, packed into its object layer next to the user layer.
	enum class BodyClass : uint8_t
	{
		Static = 0,      // solid colliders of entities without a rigidbody; never active
		Moving = 1,      // rigidbodies (dynamic and kinematic) and character inner bodies
		StaticSensor = 2 // triggers of entities without a rigidbody: always-active kinematic sensors
	};

	constexpr JPH::ObjectLayer MakeObjectLayer(uint32_t userLayer, BodyClass bodyClass)
	{
		return static_cast<JPH::ObjectLayer>((userLayer << 2) | static_cast<uint32_t>(bodyClass));
	}

	constexpr uint32_t GetUserLayer(JPH::ObjectLayer layer)
	{
		return static_cast<uint32_t>(layer) >> 2;
	}

	constexpr BodyClass GetBodyClass(JPH::ObjectLayer layer)
	{
		return static_cast<BodyClass>(static_cast<uint32_t>(layer) & 3u);
	}

	namespace BroadPhaseLayers {

		inline constexpr JPH::BroadPhaseLayer NonMoving(0);
		inline constexpr JPH::BroadPhaseLayer Moving(1);
		inline constexpr JPH::BroadPhaseLayer StaticSensor(2);
		inline constexpr uint32_t Count = 3;

	}

	class JoltBroadPhaseLayerInterface final : public JPH::BroadPhaseLayerInterface
	{
	public:
		JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::Count; }
		JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override;
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
		const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override;
#endif
	};

	// Static colliders and static triggers only meet moving bodies.
	class JoltObjectVsBroadPhaseLayerFilter final : public JPH::ObjectVsBroadPhaseLayerFilter
	{
	public:
		bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer tree) const override;
	};

	// The user-layer matrix plus the class rule: at least one side must be moving. Read by Jolt's
	// worker threads during a step; changed on the main thread between steps only.
	class JoltObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter
	{
	public:
		explicit JoltObjectLayerPairFilter(const CollisionMatrix& matrix)
			: m_Matrix(matrix)
		{
		}

		bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override;

		CollisionMatrix& GetMatrix() { return m_Matrix; }
		const CollisionMatrix& GetMatrix() const { return m_Matrix; }
	private:
		CollisionMatrix m_Matrix;
	};

}
