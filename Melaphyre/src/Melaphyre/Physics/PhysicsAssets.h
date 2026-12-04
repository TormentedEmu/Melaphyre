#pragma once

#include "Melaphyre/Physics/MeshColliderData.h"

namespace Melaphyre {

	class StaticMesh;

	// Collider triangles of a mesh: every submesh flattened into one triangle list (submesh base
	// vertices applied). Fails for meshes without triangles or with out-of-range indices.
	Result<MeshColliderData> MakeMeshColliderData(const StaticMesh& mesh);

	// The mesh-collider provider over the active asset manager (PhysicsSystem::SetMeshColliderProvider).
	Result<MeshColliderData> LoadMeshColliderFromAssets(AssetHandle mesh);

}
