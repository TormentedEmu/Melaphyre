#include "mppch.h"
#include "GltfDocument.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/Base64.h"
#include "Melaphyre/Asset/Importers/GltfAccessors.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/VirtualFileSystem.h"

#include <cgltf.h>

#include <algorithm>
#include <limits>
#include <utility>

namespace Melaphyre {

	namespace {

		constexpr std::string_view s_SupportedRequiredExtensions[] = {
			"KHR_texture_transform",
			"KHR_materials_emissive_strength",
			"KHR_mesh_quantization",
			"KHR_lights_punctual",
		};

		struct ReadContext
		{
			std::filesystem::path AllowedRoot;
			std::filesystem::path MainPath;
			std::vector<ImportFileRecord>* Files = nullptr;
			std::string Error;
		};

		bool IsInside(const std::filesystem::path& root, const std::filesystem::path& path)
		{
			return root.empty() || AssetPath::MakeRelative(root, path).has_value();
		}

		// cgltf's file callback contract (cgltf.h 1.15): `path` is UTF-8; when *size is non-zero exactly
		// that many bytes are wanted (external buffers pass their byteLength), otherwise the whole file.
		// Memory returned here is freed by ReleaseFile.
		cgltf_result ReadFile(const cgltf_memory_options*, const cgltf_file_options* fileOptions, const char* path, cgltf_size* size, void** data)
		{
			ReadContext& context = *static_cast<ReadContext*>(fileOptions->user_data);
			const std::filesystem::path filePath = FileSystem::FromUTF8(path).lexically_normal();
			if (!IsInside(context.AllowedRoot, filePath))
			{
				context.Error = fmt::format("'{}' is outside the project", path);
				return cgltf_result_file_not_found;
			}
			Result<ScopedBuffer> bytes = ImportContext::ReadRecorded(filePath, *context.Files);
			if (bytes.IsError())
			{
				context.Error = bytes.GetError();
				return VirtualFileSystem::Exists(filePath) ? cgltf_result_io_error : cgltf_result_file_not_found;
			}
			const size_t wanted = *size != 0 ? static_cast<size_t>(*size) : static_cast<size_t>(bytes->Size());
			if (bytes->Size() < wanted)
			{
				context.Error = fmt::format("'{}' has {} bytes, {} are needed", path, bytes->Size(), wanted);
				return cgltf_result_io_error;
			}

			void* memory = std::malloc(std::max<size_t>(wanted, 1));
			if (!memory)
				return cgltf_result_out_of_memory;
			if (wanted > 0)
				std::memcpy(memory, bytes->Data(), wanted);
			*size = wanted;
			*data = memory;
			return cgltf_result_success;
		}

		void ReleaseFile(const cgltf_memory_options*, const cgltf_file_options*, void* data)
		{
			std::free(data);
		}

		std::string_view ResultToString(cgltf_result result)
		{
			switch (result)
			{
				case cgltf_result_success: return "success";
				case cgltf_result_data_too_short: return "the data is too short";
				case cgltf_result_unknown_format: return "unknown format";
				case cgltf_result_invalid_json: return "invalid JSON";
				case cgltf_result_invalid_gltf: return "invalid glTF";
				case cgltf_result_invalid_options: return "invalid options";
				case cgltf_result_file_not_found: return "file not found";
				case cgltf_result_io_error: return "I/O error";
				case cgltf_result_out_of_memory: return "out of memory";
				case cgltf_result_legacy_gltf: return "glTF 1.0 files are not supported";
				default: return "unknown error";
			}
		}

	}

	GltfDocument::~GltfDocument()
	{
		cgltf_free(m_Data);
	}

	Result<Ref<GltfDocument>> GltfDocument::Load(const std::filesystem::path& path, const std::filesystem::path& allowedRoot, std::vector<ImportFileRecord>* filesRead)
	{
		MP_PROFILE_FUNCTION();

		Ref<GltfDocument> document = CreateRef<GltfDocument>(PrivateTag());
		// Reported on every return: a missing buffer is a dependency the importer waits for.
		struct ReportFiles
		{
			std::vector<ImportFileRecord>* Out;
			const std::vector<ImportFileRecord>& Files;
			~ReportFiles()
			{
				if (Out)
					*Out = Files;
			}
		} report{ filesRead, document->m_Files };
		document->m_Path = path.lexically_normal();
		document->m_AllowedRoot = allowedRoot.empty() ? std::filesystem::path() : allowedRoot.lexically_normal();

		ReadContext readContext;
		readContext.AllowedRoot = document->m_AllowedRoot;
		readContext.MainPath = document->m_Path;
		readContext.Files = &document->m_Files;

		cgltf_options options = {};
		options.file.read = &ReadFile;
		options.file.release = &ReleaseFile;
		options.file.user_data = &readContext;

		const std::string utf8Path = FileSystem::ToUTF8(document->m_Path);
		const auto fail = [&](std::string_view stage, cgltf_result result) {
			const std::string detail = readContext.Error.empty() ? std::string() : fmt::format(" ({})", readContext.Error);
			return Error("{}: {}{}", stage, ResultToString(result), detail);
		};

		cgltf_result result = cgltf_parse_file(&options, utf8Path.c_str(), &document->m_Data);
		if (result != cgltf_result_success)
			return fail("parsing failed", result);
		result = cgltf_load_buffers(&options, document->m_Data, utf8Path.c_str());
		if (result != cgltf_result_success)
			return fail("loading buffers failed", result);
		result = cgltf_validate(document->m_Data);
		if (result != cgltf_result_success)
			return fail("validation failed", result);

		const cgltf_data& data = *document->m_Data;
		std::vector<std::string> unsupported;
		for (cgltf_size i = 0; i < data.extensions_required_count; i++)
		{
			const std::string_view extension = data.extensions_required[i] ? data.extensions_required[i] : "";
			if (std::find(std::begin(s_SupportedRequiredExtensions), std::end(s_SupportedRequiredExtensions), extension) == std::end(s_SupportedRequiredExtensions))
				unsupported.emplace_back(extension);
		}
		if (!unsupported.empty())
			return Error("the file requires unsupported extensions: {}", fmt::join(unsupported, ", "));

		for (cgltf_size i = 0; i < data.accessors_count; i++)
		{
			if (Result<void> aligned = GltfAccessors::CheckAlignment(data.accessors[i]); aligned.IsError())
				return Error("accessor {}: {}", i, aligned.GetError());
		}

		document->ComputeTextureColorSpaces();
		document->ComputeNodeTables();
		return document;
	}

	void GltfDocument::ComputeNodeTables()
	{
		const cgltf_data& data = *m_Data;
		m_RootNodes.clear();
		const cgltf_scene* scene = data.scene ? data.scene : (data.scenes_count > 0 ? &data.scenes[0] : nullptr);
		if (scene)
			m_RootNodes.assign(scene->nodes, scene->nodes + scene->nodes_count);
		else
		{
			for (cgltf_size i = 0; i < data.nodes_count; i++)
			{
				if (!data.nodes[i].parent)
					m_RootNodes.push_back(&data.nodes[i]);
			}
		}

		// Depth first, each node once (cgltf_validate rejects cycles; a node listed twice keeps its first
		// place, like the instantiated entities).
		m_NodeParents.assign(data.nodes_count, -1);
		m_NodeDepths.assign(data.nodes_count, 0);
		std::vector<std::pair<const cgltf_node*, int32_t>> stack;
		for (auto it = m_RootNodes.rbegin(); it != m_RootNodes.rend(); ++it)
			stack.emplace_back(*it, -1);
		while (!stack.empty())
		{
			const auto [node, parent] = stack.back();
			stack.pop_back();
			const size_t index = cgltf_node_index(&data, node);
			if (m_NodeDepths[index] != 0)
				continue;
			m_NodeParents[index] = parent;
			const uint32_t parentDepth = parent >= 0 ? m_NodeDepths[static_cast<size_t>(parent)] : 0;
			m_NodeDepths[index] = parentDepth == std::numeric_limits<uint32_t>::max() ? parentDepth : parentDepth + 1;
			for (cgltf_size c = node->children_count; c > 0; c--)
				stack.emplace_back(node->children[c - 1], static_cast<int32_t>(index));
		}

		m_MeshSkins.assign(data.meshes_count, {});
		for (cgltf_size n = 0; n < data.nodes_count; n++)
		{
			const cgltf_node& node = data.nodes[n];
			if (node.mesh && node.skin)
				m_MeshSkins[cgltf_mesh_index(&data, node.mesh)].push_back(static_cast<uint32_t>(cgltf_skin_index(&data, node.skin)));
		}
		for (std::vector<uint32_t>& skins : m_MeshSkins)
		{
			std::sort(skins.begin(), skins.end());
			skins.erase(std::unique(skins.begin(), skins.end()), skins.end());
		}

		m_FirstSkinOfJoint.assign(data.nodes_count, -1);
		for (cgltf_size s = data.skins_count; s > 0; s--)
		{
			const cgltf_skin& skin = data.skins[s - 1];
			for (cgltf_size j = 0; j < skin.joints_count; j++)
				m_FirstSkinOfJoint[cgltf_node_index(&data, skin.joints[j])] = static_cast<int32_t>(s - 1);
		}
	}

	std::span<const uint32_t> GltfDocument::GetMeshSkins(size_t meshIndex) const
	{
		return meshIndex < m_MeshSkins.size() ? std::span<const uint32_t>(m_MeshSkins[meshIndex]) : std::span<const uint32_t>();
	}

	int32_t GltfDocument::GetFirstSkinOfJoint(size_t nodeIndex) const
	{
		return nodeIndex < m_FirstSkinOfJoint.size() ? m_FirstSkinOfJoint[nodeIndex] : -1;
	}

	std::string GltfDocument::DecodeName(const char* name)
	{
		if (!name)
			return {};
		std::string text(name);
		text.resize(cgltf_decode_string(text.data()));
		return text;
	}

	Result<std::vector<uint8_t>> GltfDocument::ReadImage(const cgltf_texture& texture, std::vector<ImportFileRecord>& files) const
	{
		const cgltf_image* image = texture.image;
		if (!image)
		{
			if (texture.has_basisu || texture.has_webp)
				return Error("only a KHR_texture_basisu or EXT_texture_webp image is given; those formats are not supported");
			return Error("the texture has no image");
		}

		if (image->buffer_view)
		{
			const uint8_t* bytes = cgltf_buffer_view_data(image->buffer_view);
			if (!bytes)
				return Error("the image's buffer is not loaded");
			return std::vector<uint8_t>(bytes, bytes + image->buffer_view->size);
		}
		if (!image->uri)
			return Error("the image has neither a bufferView nor a uri");

		const std::string_view uri = image->uri;
		if (uri.starts_with("data:"))
		{
			const size_t comma = uri.find(',');
			if (comma == std::string_view::npos)
				return Error("malformed data URI");
			const std::string_view header = uri.substr(5, comma - 5);
			if (!header.ends_with(";base64"))
				return Error("only base64 data URIs are supported");
			Result<std::vector<uint8_t>> bytes = Base64::Decode(uri.substr(comma + 1));
			if (bytes.IsError())
				return Error("data URI: {}", bytes.GetError());
			return bytes;
		}

		std::string decoded(uri);
		decoded.resize(cgltf_decode_string(decoded.data()));
		decoded.resize(cgltf_decode_uri(decoded.data()));
		const size_t colon = decoded.find(':');
		if (colon != std::string::npos && colon < decoded.find('/'))
			return Error("image URI '{}': only relative file paths and data URIs are supported", decoded);
		const std::filesystem::path relative = FileSystem::FromUTF8(decoded);
		if (decoded.empty() || relative.has_root_path())
			return Error("image URI '{}' is not a relative path", decoded);

		const std::filesystem::path imagePath = (m_Path.parent_path() / relative).lexically_normal();
		if (!IsInside(m_AllowedRoot, imagePath))
			return Error("image '{}' is outside the project", decoded);
		Result<ScopedBuffer> bytes = ImportContext::ReadRecorded(imagePath, files);
		if (bytes.IsError())
			return Error(bytes.GetError());
		const std::span<const uint8_t> span = bytes->GetSpan();
		return std::vector<uint8_t>(span.begin(), span.end());
	}

	void GltfDocument::ComputeTextureColorSpaces()
	{
		const cgltf_data& data = *m_Data;
		std::vector<int> firstUse(data.textures_count, -1); // -1 unused, 0 linear, 1 sRGB
		std::vector<int> normalUses(data.textures_count, 0);
		std::vector<int> otherLinearUses(data.textures_count, 0);
		m_TextureUsedBothWays.assign(data.textures_count, false);

		std::vector<int> occlusionUses(data.textures_count, 0);
		std::vector<int> otherUses(data.textures_count, 0);
		const auto use = [&](const cgltf_texture* texture, bool srgb, bool normal = false, bool occlusion = false) {
			if (!texture)
				return;
			const size_t index = cgltf_texture_index(&data, texture);
			if (normal)
				normalUses[index]++;
			else if (!srgb)
				otherLinearUses[index]++;
			// Occlusion reads only .r: such a texture may be stored as one channel (BC4).
			if (occlusion)
				occlusionUses[index]++;
			else
				otherUses[index]++;
			if (firstUse[index] < 0)
				firstUse[index] = srgb ? 1 : 0;
			else if ((firstUse[index] == 1) != srgb)
				m_TextureUsedBothWays[index] = true;
		};

		for (cgltf_size m = 0; m < data.materials_count; m++)
		{
			const cgltf_material& material = data.materials[m];
			if (material.has_pbr_metallic_roughness)
			{
				use(material.pbr_metallic_roughness.base_color_texture.texture, true);
				use(material.pbr_metallic_roughness.metallic_roughness_texture.texture, false);
			}
			else if (material.has_pbr_specular_glossiness)
				use(material.pbr_specular_glossiness.diffuse_texture.texture, true);
			use(material.normal_texture.texture, false, true);
			use(material.occlusion_texture.texture, false, false, true);
			use(material.emissive_texture.texture, true);
		}

		m_TextureSrgb.resize(data.textures_count);
		m_TextureNormal.resize(data.textures_count);
		m_TextureRedOnly.resize(data.textures_count);
		for (size_t t = 0; t < data.textures_count; t++)
		{
			m_TextureSrgb[t] = firstUse[t] != 0;
			m_TextureNormal[t] = normalUses[t] > 0 && otherLinearUses[t] == 0;
			m_TextureRedOnly[t] = occlusionUses[t] > 0 && otherUses[t] == 0;
		}
	}

	std::vector<SubAssetEntry> GltfDocument::BuildSubAssetTable(const GltfSubAssetOptions& options) const
	{
		const cgltf_data& data = *m_Data;
		std::vector<SubAssetEntry> entries;

		for (cgltf_size i = 0; i < data.meshes_count; i++)
		{
			const std::string key = fmt::format("Mesh{}", i);
			const std::string name = DecodeName(data.meshes[i].name);
			entries.push_back({ key, name.empty() ? key : name, AssetType::StaticMesh, 0 });
		}

		if (options.ImportMaterials)
		{
			for (cgltf_size i = 0; i < data.materials_count; i++)
			{
				const std::string key = fmt::format("Material{}", i);
				const std::string name = DecodeName(data.materials[i].name);
				entries.push_back({ key, name.empty() ? key : name, AssetType::Material, 0 });
			}
		}

		for (cgltf_size i = 0; i < data.textures_count; i++)
		{
			const cgltf_texture& texture = data.textures[i];
			const std::string key = fmt::format("Texture{}", i);
			std::string name = DecodeName(texture.name);
			if (name.empty() && texture.image)
				name = DecodeName(texture.image->name);
			if (name.empty())
				name = key;
			entries.push_back({ key, name, AssetType::Texture2D, 0 });
			if (m_TextureUsedBothWays[i])
				entries.push_back({ GetTextureKey(i, !m_TextureSrgb[i]), name, AssetType::Texture2D, 0 });
		}

		if (options.ImportSkins)
		{
			for (cgltf_size i = 0; i < data.skins_count; i++)
			{
				const std::string key = fmt::format("Skeleton{}", i);
				const std::string name = DecodeName(data.skins[i].name);
				entries.push_back({ key, name.empty() ? key : name, AssetType::Skeleton, 0 });
			}
		}

		if (options.ImportAnimations)
		{
			for (cgltf_size i = 0; i < data.animations_count; i++)
			{
				const std::string key = fmt::format("Animation{}", i);
				const std::string name = DecodeName(data.animations[i].name);
				entries.push_back({ key, name.empty() ? key : name, AssetType::AnimationClip, 0 });
			}
		}

		std::sort(entries.begin(), entries.end(), [](const SubAssetEntry& left, const SubAssetEntry& right) { return left.Key < right.Key; });
		return entries;
	}

	std::string GltfDocument::GetTextureKey(size_t index, bool srgb) const
	{
		if (index < m_TextureSrgb.size() && m_TextureSrgb[index] != srgb)
			return fmt::format("Texture{}@{}", index, srgb ? "sRGB" : "Linear");
		return fmt::format("Texture{}", index);
	}

}
