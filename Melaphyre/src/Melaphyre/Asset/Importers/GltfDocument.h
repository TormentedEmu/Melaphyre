#pragma once

#include "Melaphyre/Asset/AssetMetadata.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Asset/Importers/ModelMeshSettings.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

struct cgltf_data;
struct cgltf_node;
struct cgltf_texture;
struct cgltf_image;

namespace Melaphyre {

	// Which optional sub-asset kinds a model's table lists (the glTF importer's settings).
	struct GltfSubAssetOptions
	{
		bool ImportMaterials = true;
		bool ImportSkins = true;
		bool ImportAnimations = true;
		ModelMeshSettings Meshes; // their generated levels of detail
	};

	// A parsed glTF 2.0 / GLB file with its buffers loaded and validated (Docs/Design/Assets.md
	// §11.1-11.3). Files are read through the engine's file system (UTF-8 paths on every platform),
	// never outside `allowedRoot`, and every external file read is recorded as a dependency.
	class GltfDocument
	{
		struct PrivateTag
		{
			explicit PrivateTag() = default;
		};
	public:
		explicit GltfDocument(PrivateTag) {}
		~GltfDocument();
		GltfDocument(const GltfDocument&) = delete;
		GltfDocument& operator=(const GltfDocument&) = delete;

		// Parses, loads buffers, runs cgltf_validate and the engine's own checks (required
		// extensions, alignment). `allowedRoot` empty = no restriction.
		// `filesRead` (optional) receives every file read or looked for, also when loading fails.
		static Result<Ref<GltfDocument>> Load(const std::filesystem::path& path, const std::filesystem::path& allowedRoot, std::vector<ImportFileRecord>* filesRead = nullptr);

		const cgltf_data& GetData() const { return *m_Data; }
		const std::filesystem::path& GetPath() const { return m_Path; }
		// Every file the document read (the glTF file itself and its external buffers), with hashes.
		const std::vector<ImportFileRecord>& GetFiles() const { return m_Files; }

		// A glTF name with its JSON escapes decoded (cgltf keeps the raw token text); empty for null.
		static std::string DecodeName(const char* name);

		// The image bytes of a texture: from a buffer view, a base64 data URI or a relative file
		// (percent- and JSON-decoded, never outside the allowed root). External files read are added to
		// `files`.
		Result<std::vector<uint8_t>> ReadImage(const cgltf_texture& texture, std::vector<ImportFileRecord>& files) const;

		// The sub-asset table of the file's current structure (Docs/Design/Assets.md §6): one Mesh<i>
		// per mesh (and Mesh<i>@LOD<n> per generated level), Material<i> per material, Texture<t> per texture in the colour space of its first
		// use, Texture<t>@sRGB / @Linear for textures used both ways, Skeleton<i> per skin and
		// Animation<i> per animation (Docs/Design/Animation.md §3); materials, skins and animations only
		// when `options` asks for them. Handles are left 0.
		std::vector<SubAssetEntry> BuildSubAssetTable(const GltfSubAssetOptions& options) const;
		// The sub-asset key for texture `index` sampled as colour (sRGB) or data (linear).
		std::string GetTextureKey(size_t index, bool srgb) const;
		// The colour space of each texture's first use (true = sRGB); unused textures are sRGB.
		const std::vector<bool>& GetTextureColorSpaces() const { return m_TextureSrgb; }
		// Whether texture `index` is used as a normal map and in no other linear slot (it may then be
		// compressed to two channels).
		bool IsNormalMap(size_t index) const { return index < m_TextureNormal.size() && m_TextureNormal[index]; }
		// Whether texture `index` is used only as an occlusion map (sampled through .r alone).
		bool IsRedChannelOnly(size_t index) const { return index < m_TextureRedOnly.size() && m_TextureRedOnly[index]; }

		// The nodes a model instantiates: the default scene's (or the first scene's) root nodes, or
		// every parentless node without scenes.
		const std::vector<const cgltf_node*>& GetRootNodes() const { return m_RootNodes; }
		// Per node, in the instantiated graph (depth first from the roots, each node once): its parent
		// there (-1 for roots and for nodes outside the graph) and its depth (1 for roots, 0 outside).
		const std::vector<int32_t>& GetNodeParents() const { return m_NodeParents; }
		const std::vector<uint32_t>& GetNodeDepths() const { return m_NodeDepths; }
		// The skins nodes bind mesh `meshIndex` with (each once, ascending).
		std::span<const uint32_t> GetMeshSkins(size_t meshIndex) const;
		// The lowest index of a skin that has node `nodeIndex` among its joints, or -1.
		int32_t GetFirstSkinOfJoint(size_t nodeIndex) const;
	private:
		void ComputeTextureColorSpaces();
		// The tables above, computed once per document so imports of its parts stay linear in its size.
		void ComputeNodeTables();
	private:
		cgltf_data* m_Data = nullptr;
		std::filesystem::path m_Path;
		std::filesystem::path m_AllowedRoot;
		std::vector<ImportFileRecord> m_Files;
		std::vector<bool> m_TextureSrgb;
		std::vector<bool> m_TextureNormal;
		std::vector<bool> m_TextureRedOnly;
		std::vector<bool> m_TextureUsedBothWays;
		std::vector<const cgltf_node*> m_RootNodes;
		std::vector<int32_t> m_NodeParents;
		std::vector<uint32_t> m_NodeDepths;
		std::vector<std::vector<uint32_t>> m_MeshSkins;
		std::vector<int32_t> m_FirstSkinOfJoint;
	};

}
