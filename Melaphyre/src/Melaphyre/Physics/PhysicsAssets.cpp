#include "mppch.h"
#include "PhysicsAssets.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/StaticMesh.h"

namespace Melaphyre {

	Result<MeshColliderData> MakeMeshColliderData(const StaticMesh& mesh)
	{
		const MeshData& data = mesh.GetMeshData();
		const size_t vertexCount = data.Positions.size();

		MeshColliderData collider;
		collider.Name = mesh.GetName();
		collider.Positions = data.Positions;
		collider.Indices.reserve(data.Indices.size());
		for (const Submesh& submesh : data.Submeshes)
		{
			if (static_cast<size_t>(submesh.IndexOffset) + submesh.IndexCount > data.Indices.size())
				return Error("mesh '{}': submesh '{}' indexes past the index buffer", mesh.GetName(), submesh.Name);
			for (uint32_t i = 0; i < submesh.IndexCount; i++)
			{
				const uint64_t index = static_cast<uint64_t>(submesh.BaseVertex) + data.Indices[submesh.IndexOffset + i];
				if (index >= vertexCount)
					return Error("mesh '{}': submesh '{}' has an index past its vertices", mesh.GetName(), submesh.Name);
				collider.Indices.push_back(static_cast<uint32_t>(index));
			}
		}

		if (collider.Indices.size() < 3)
			return Error("mesh '{}' has no triangles", mesh.GetName());
		return collider;
	}

	Result<MeshColliderData> LoadMeshColliderFromAssets(AssetHandle mesh)
	{
		Ref<StaticMesh> asset = AssetManager::GetAsset<StaticMesh>(mesh);
		if (!asset)
			return Error("asset {} is not a mesh that can be loaded", mesh);
		return MakeMeshColliderData(*asset);
	}

}
