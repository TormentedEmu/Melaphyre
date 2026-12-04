#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Result.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Melaphyre {

	// Triangle data of a mesh asset for mesh colliders: every submesh concatenated, in the mesh's
	// own space. Front faces are counter-clockwise (glTF), which is what physics expects.
	struct MeshColliderData
	{
		std::string Name;                 // for messages ("Assets/Models/Crate.glb#Mesh0")
		std::vector<glm::vec3> Positions;
		std::vector<uint32_t> Indices;    // a triangle list: three indices per triangle
	};

	// Supplies mesh collider data for a mesh asset. The physics module does not depend on the asset
	// system; the application connects the asset manager through PhysicsSystem::SetMeshColliderProvider.
	// Called on the main thread when a mesh collider is built (results are cached until
	// PhysicsSystem::InvalidateMeshCollider). An error (unknown mesh, no CPU data) makes the collider
	// skip with a warning that includes the message.
	using MeshColliderProvider = std::function<Result<MeshColliderData>(AssetHandle mesh)>;

}
