#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Asset/Mesh/MeshData.h"

#include <string>

namespace Melaphyre {

	// A triangle mesh with one or more submeshes (one per material slot). Built-in primitives and
	// glTF meshes are StaticMesh assets; the CPU data stays available for physics and picking.
	class StaticMesh : public Asset
	{
	public:
		MP_ASSET_TYPE(StaticMesh)

		StaticMesh(MeshData data, std::string name)
			: m_Data(std::move(data)), m_Name(std::move(name))
		{
		}

		const MeshData& GetMeshData() const { return m_Data; }
		const std::vector<Submesh>& GetSubmeshes() const { return m_Data.Submeshes; }
		const AABB& GetBounds() const { return m_Data.Bounds; }
		const std::string& GetName() const { return m_Name; }
	private:
		MeshData m_Data;
		std::string m_Name;
	};

}
