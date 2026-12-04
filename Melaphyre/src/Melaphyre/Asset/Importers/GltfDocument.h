#pragma once

#include "Melaphyre/Asset/AssetMetadata.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct cgltf_data;
struct cgltf_texture;
struct cgltf_image;

namespace Melaphyre {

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
		static Result<Ref<GltfDocument>> Load(const std::filesystem::path& path, const std::filesystem::path& allowedRoot);

		const cgltf_data& GetData() const { return *m_Data; }
		const std::filesystem::path& GetPath() const { return m_Path; }
		const std::vector<std::filesystem::path>& GetDependencies() const { return m_Dependencies; }

		// A glTF name with its JSON escapes decoded (cgltf keeps the raw token text); empty for null.
		static std::string DecodeName(const char* name);

		// The image bytes of a texture: from a buffer view, a base64 data URI or a relative file
		// (percent- and JSON-decoded, never outside the allowed root). External files are added to
		// `dependencies`.
		Result<std::vector<uint8_t>> ReadImage(const cgltf_texture& texture, std::vector<std::filesystem::path>& dependencies) const;

		// The sub-asset table of the file's current structure (Docs/Design/Assets.md §6): one Mesh<i>
		// per mesh, Material<i> per material (when `importMaterials`), Texture<t> per texture in the
		// colour space of its first use, and Texture<t>@sRGB / @Linear for textures used both ways.
		// Handles are left 0.
		std::vector<SubAssetEntry> BuildSubAssetTable(bool importMaterials) const;
		// The sub-asset key for texture `index` sampled as colour (sRGB) or data (linear).
		std::string GetTextureKey(size_t index, bool srgb) const;
		// The colour space of each texture's first use (true = sRGB); unused textures are sRGB.
		const std::vector<bool>& GetTextureColorSpaces() const { return m_TextureSrgb; }
	private:
		void ComputeTextureColorSpaces();
	private:
		cgltf_data* m_Data = nullptr;
		std::filesystem::path m_Path;
		std::filesystem::path m_AllowedRoot;
		std::vector<std::filesystem::path> m_Dependencies;
		std::vector<bool> m_TextureSrgb;
		std::vector<bool> m_TextureUsedBothWays;
	};

}
