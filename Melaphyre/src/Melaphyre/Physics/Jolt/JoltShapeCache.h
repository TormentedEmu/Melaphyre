#pragma once

// Private to Melaphyre/Physics: cooked mesh collider shapes, shared by every PhysicsScene (shapes are
// the only Jolt objects that may be shared between Jolt physics systems). Main thread only.

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Physics/ColliderGeometry.h"
#include "Melaphyre/Physics/MeshColliderData.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/Shape/Shape.h>

#include <glm/glm.hpp>

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace Melaphyre {

	struct CookedMeshCollider
	{
		JPH::RefConst<JPH::Shape> Shape;       // unscaled, in mesh space; null when cooking failed
		std::string Error;                     // why cooking failed
		std::string Warning;                   // cooked with an approximation (degenerate hull → box)
		std::vector<glm::vec3> WirePositions;  // what the shape covers, for wireframes
		std::vector<MeshEdge> WireEdges;
	};

	class JoltShapeCache
	{
	public:
		void SetProvider(MeshColliderProvider provider);
		bool HasProvider() const { return static_cast<bool>(m_Provider); }

		// The cooked shape of a mesh: a MeshShape, or a ConvexHullShape when `convex` (the hull of every
		// position, at most 256 vertices; degenerate input becomes a box of the bounds). Failures are
		// cached too, until Invalidate().
		const CookedMeshCollider& Get(AssetHandle mesh, bool convex);

		void Invalidate(AssetHandle mesh);
		void Clear();
	private:
		CookedMeshCollider Cook(AssetHandle mesh, bool convex) const;
	private:
		MeshColliderProvider m_Provider;
		std::map<std::pair<AssetHandle, bool>, CookedMeshCollider> m_Entries;
	};

}
