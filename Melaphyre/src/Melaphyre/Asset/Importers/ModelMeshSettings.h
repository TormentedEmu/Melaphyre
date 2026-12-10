#pragma once

#include "Melaphyre/Asset/AssetMetadata.h"
#include "Melaphyre/Asset/ImportSettings.h"
#include "Melaphyre/Asset/Mesh/MeshData.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	struct ImportContext;

	// How a model importer (glTF, FBX) reduces its meshes (Docs/Design/AssetPipeline.md §10): a triangle
	// budget, and generated levels of detail, which are sub-assets of their own: "Mesh<i>@LOD<n>" next to
	// "Mesh<i>".
	struct ModelMeshSettings
	{
		static constexpr uint32_t MaxLODLevels = 7; // LODGroupComponent::MaxLevels with the mesh itself

		uint32_t MaxTriangles = 0;  // of each mesh; 0: no limit
		uint32_t LODLevels = 0;     // generated levels of each mesh
		float LODReduction = 0.5f;  // the part of its triangles a level keeps of the one before it

		// A mesh sub-asset: the source file's mesh and its level (0: the mesh itself).
		struct MeshKey
		{
			size_t Mesh = 0;
			uint32_t Level = 0;
		};

		static ModelMeshSettings From(const ImportSettings& settings);
		static void AddToSchema(ImportSettingsSchema& schema);

		static std::string MakeKey(size_t mesh, uint32_t level = 0);
		// nullopt for the keys of other sub-assets, and for levels these settings do not generate.
		std::optional<MeshKey> ParseKey(std::string_view key) const;
		// Adds a mesh's sub-assets to a file's table: the mesh and its levels.
		void AddEntries(std::vector<SubAssetEntry>& entries, size_t mesh, const std::string& name) const;
		// The handles of a mesh's levels, the most detailed first; empty without generated levels.
		std::vector<AssetHandle> FindLevels(const std::vector<SubAssetEntry>& entries, size_t mesh) const;
		// The triangle budget, then the level's reduction; `name` is for the import's messages.
		MeshData Reduce(MeshData mesh, uint32_t level, std::string_view name, ImportContext& context) const;
	};

}
