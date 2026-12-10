#include "mppch.h"
#include "GltfImporter.h"

#include "Melaphyre/Asset/AnimationClip.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/ColorSpace.h"
#include "Melaphyre/Asset/Importers/GltfAccessors.h"
#include "Melaphyre/Asset/Importers/GltfDocument.h"
#include "Melaphyre/Asset/Importers/ImageDecoding.h"
#include "Melaphyre/Asset/Importers/ModelMeshSettings.h"
#include "Melaphyre/Asset/Importers/RootMotionSettings.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/Mesh/MeshProcessing.h"
#include "Melaphyre/Asset/Mesh/TangentGenerator.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/Skeleton.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Math/Math.h"

#include <cgltf.h>
#include <glm/gtc/type_ptr.hpp>

#include <array>
#include <charconv>
#include <numeric>
#include <span>
#include <unordered_set>

namespace Melaphyre {

	namespace {

		// Decoded vertex data of one mesh may not exceed this (malicious files).
		constexpr uint64_t MaxMeshBytes = 2ull << 30;

		struct GltfSettings
		{
			float ImportScale = 1.0f;
			bool FlipFacing = false;
			bool GenerateTangents = false; // Tangents: Generate
			bool ImportMaterials = true;
			bool ImportCameras = false;
			bool ImportLights = false;
			float LightIntensityScale = 1.0f;
			uint32_t TextureMaxSize = 8192;
			uint32_t TextureAnisotropy = 8;
			TextureCompressionQuality TextureCompression = TextureCompressionQuality::None;
			bool ImportSkins = true;
			bool ImportAnimations = true;
			std::string RootMotionNode; // empty: the root joint of the animated skin
			ModelMeshSettings Meshes;
			RootMotionSettings RootMotion;

			static GltfSettings From(const ImportSettings& settings)
			{
				GltfSettings result;
				result.ImportScale = static_cast<float>(settings.GetFloat("ImportScale", 1.0));
				result.FlipFacing = settings.GetBool("FlipFacing", false);
				result.GenerateTangents = settings.GetString("Tangents", "ImportOrGenerate") == "Generate";
				result.ImportMaterials = settings.GetBool("ImportMaterials", true);
				result.ImportCameras = settings.GetBool("ImportCameras", false);
				result.ImportLights = settings.GetBool("ImportLights", false);
				result.LightIntensityScale = static_cast<float>(settings.GetFloat("LightIntensityScale", 1.0));
				result.TextureMaxSize = static_cast<uint32_t>(std::clamp<int64_t>(settings.GetInt("TextureMaxSize", 8192), 32, 16384));
				result.TextureAnisotropy = static_cast<uint32_t>(std::clamp<int64_t>(settings.GetInt("TextureAnisotropy", 8), 1, 16));
				result.TextureCompression = TextureCompressionQualityFromString(settings.GetString("TextureCompression", "None"));
				result.ImportSkins = settings.GetBool("ImportSkins", true);
				result.ImportAnimations = settings.GetBool("ImportAnimations", true);
				result.RootMotionNode = settings.GetString("RootMotionNode", "");
				result.Meshes = ModelMeshSettings::From(settings);
				result.RootMotion = RootMotionSettings::From(settings);
				return result;
			}

			GltfSubAssetOptions GetSubAssetOptions() const
			{
				GltfSubAssetOptions options;
				options.ImportMaterials = ImportMaterials;
				options.ImportSkins = ImportSkins;
				options.ImportAnimations = ImportAnimations;
				options.Meshes = Meshes;
				return options;
			}
		};

		// FlipFacing turns the whole file half a turn about +Y: every position, direction and transform in it,
		// rather than its root nodes, which clips animate, scripts rotate and a mesh used by itself has none of.
		glm::vec3 TurnAround(const glm::vec3& vector)
		{
			return glm::vec3(-vector.x, vector.y, -vector.z);
		}

		// The rotation that does in the turned frame what `rotation` does in the file's: R * rotation * R^-1.
		glm::quat TurnAround(const glm::quat& rotation)
		{
			return glm::quat(rotation.w, -rotation.x, rotation.y, -rotation.z);
		}

		glm::mat4 TurnAround(const glm::mat4& matrix)
		{
			constexpr float Sign[4] = { -1.0f, 1.0f, -1.0f, 1.0f };
			glm::mat4 result(1.0f);
			for (int column = 0; column < 4; column++)
			{
				for (int row = 0; row < 4; row++)
					result[column][row] = matrix[column][row] * Sign[column] * Sign[row];
			}
			return result;
		}

		AssetHandle FindHandle(const std::vector<SubAssetEntry>& entries, std::string_view key)
		{
			for (const SubAssetEntry& entry : entries)
			{
				if (entry.Key == key)
					return entry.Handle;
			}
			return 0;
		}

		std::string ObjectName(const char* rawName, std::string_view kind, size_t index)
		{
			const std::string name = GltfDocument::DecodeName(rawName);
			return name.empty() ? fmt::format("{}{}", kind, index) : name;
		}

		// "Mesh12" -> 12 for prefix "Mesh"; the rest of the key (after the number) goes to `suffix`.
		std::optional<size_t> ParseKeyIndex(std::string_view key, std::string_view prefix, std::string_view* suffix = nullptr)
		{
			if (!key.starts_with(prefix))
				return std::nullopt;
			const std::string_view digits = key.substr(prefix.size());
			size_t index = 0;
			const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), index);
			if (error != std::errc() || end == digits.data())
				return std::nullopt;
			const std::string_view rest(end, static_cast<size_t>(digits.data() + digits.size() - end));
			if (suffix)
				*suffix = rest;
			else if (!rest.empty())
				return std::nullopt;
			return index;
		}

		bool IsTriangleMode(cgltf_primitive_type type)
		{
			return type == cgltf_primitive_type_triangles || type == cgltf_primitive_type_triangle_strip || type == cgltf_primitive_type_triangle_fan;
		}

		// A primitive becomes a submesh when it is made of triangles and has positions. Failed
		// primitives stay as empty submeshes so material slots keep their indices.
		bool IsSubmeshPrimitive(const cgltf_primitive& primitive)
		{
			return IsTriangleMode(primitive.type) && cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0) != nullptr;
		}

		AssetHandle MaterialHandle(const ImportContext& context, const cgltf_data& data, const cgltf_material* material, bool importMaterials)
		{
			if (!material || !importMaterials)
				return 0;
			const std::string key = fmt::format("Material{}", cgltf_material_index(&data, material));
			if (const AssetHandle remap = context.Settings.GetAssetMapEntry("MaterialRemaps", key); static_cast<uint64_t>(remap) != 0)
				return remap;
			return FindHandle(context.SubAssets, key);
		}

		int32_t EffectiveTexCoord(const cgltf_texture_view& view)
		{
			return view.has_transform && view.transform.has_texcoord ? view.transform.texcoord : view.texcoord;
		}

		// --- Meshes -------------------------------------------------------------------------------

		bool IsQuantizedComponent(cgltf_component_type type)
		{
			return type == cgltf_component_type_r_8 || type == cgltf_component_type_r_8u || type == cgltf_component_type_r_16 || type == cgltf_component_type_r_16u;
		}

		// Attribute formats allowed by the glTF specification (and KHR_mesh_quantization).
		Result<void> CheckAttributeFormat(const cgltf_attribute& attribute, bool quantization)
		{
			const cgltf_accessor& accessor = *attribute.data;
			const cgltf_component_type component = accessor.component_type;
			const bool isFloat = component == cgltf_component_type_r_32f;
			const bool isUnorm = accessor.normalized && (component == cgltf_component_type_r_8u || component == cgltf_component_type_r_16u);
			const bool isSnorm = accessor.normalized && (component == cgltf_component_type_r_8 || component == cgltf_component_type_r_16);
			bool valid = true;
			switch (attribute.type)
			{
				case cgltf_attribute_type_position: valid = accessor.type == cgltf_type_vec3 && (isFloat || (quantization && IsQuantizedComponent(component))); break;
				case cgltf_attribute_type_normal: valid = accessor.type == cgltf_type_vec3 && (isFloat || (quantization && isSnorm)); break;
				case cgltf_attribute_type_tangent: valid = accessor.type == cgltf_type_vec4 && (isFloat || (quantization && isSnorm)); break;
				case cgltf_attribute_type_texcoord: valid = accessor.type == cgltf_type_vec2 && (isFloat || isUnorm || (quantization && IsQuantizedComponent(component))); break;
				case cgltf_attribute_type_color: valid = (accessor.type == cgltf_type_vec3 || accessor.type == cgltf_type_vec4) && (isFloat || isUnorm); break;
				default: break;
			}
			if (!valid)
				return Error("attribute '{}' has an unsupported format", attribute.name ? attribute.name : "?");
			return {};
		}

		// The attributes the engine's vertex layout has room for.
		bool IsUsedAttribute(const cgltf_attribute& attribute)
		{
			switch (attribute.type)
			{
				case cgltf_attribute_type_position:
				case cgltf_attribute_type_normal:
				case cgltf_attribute_type_tangent:
				case cgltf_attribute_type_color: return attribute.index == 0;
				case cgltf_attribute_type_texcoord: return attribute.index <= 1;
				default: return false;
			}
		}

		template<typename Vector>
		std::vector<Vector> ToVectors(const std::vector<float>& values)
		{
			constexpr size_t components = static_cast<size_t>(Vector::length());
			std::vector<Vector> vectors(values.size() / components);
			for (size_t i = 0; i < vectors.size(); i++)
			{
				for (size_t c = 0; c < components; c++)
					vectors[i][static_cast<int>(c)] = values[i * components + c];
			}
			return vectors;
		}

		bool AllFinite(const std::vector<float>& values)
		{
			return std::all_of(values.begin(), values.end(), [](float value) { return std::isfinite(value); });
		}

		struct PrimitiveContext
		{
			const cgltf_data* Data = nullptr;
			const GltfSettings* Settings = nullptr;
			bool Quantization = false;
			std::vector<std::string>* Ignored = nullptr; // attribute names ignored (reported once per mesh)
			size_t RepairedNormals = 0;
			uint32_t JointLimit = 0;       // > 0: a skinned mesh whose joint indices must stay below it
			size_t UnweightedVertices = 0; // skinned vertices without weights, bound to joint 0
		};

		bool IsSkinAttribute(const cgltf_attribute& attribute)
		{
			return attribute.type == cgltf_attribute_type_joints || attribute.type == cgltf_attribute_type_weights;
		}

		// glTF allows any number of JOINTS_n / WEIGHTS_n sets; more are refused (malicious files).
		constexpr cgltf_int MaxInfluenceSets = 8;

		struct Influence
		{
			uint32_t Joint = 0;
			float Weight = 0.0f; // 0: an empty slot
		};

		// Heavier first; equal weights keep the lower joint index (deterministic); empty slots last.
		bool IsHeavier(const Influence& a, const Influence& b)
		{
			if (a.Weight != b.Weight)
				return a.Weight > b.Weight;
			return a.Joint < b.Joint;
		}

		// Adds an influence to a vertex's four largest so far: a joint already kept gains the weight,
		// another takes the lightest slot if it is heavier.
		void MergeInfluence(std::array<Influence, 4>& kept, const Influence& influence)
		{
			bool merged = false;
			for (Influence& slot : kept)
			{
				if (slot.Weight > 0.0f && slot.Joint == influence.Joint)
				{
					slot.Weight += influence.Weight;
					merged = true;
					break;
				}
			}
			if (!merged)
			{
				if (!IsHeavier(influence, kept[3]))
					return;
				kept[3] = influence;
			}
			std::sort(kept.begin(), kept.end(), IsHeavier);
		}

		// Every JOINTS_n / WEIGHTS_n pair of a skinned primitive, merged into each vertex's four largest
		// influences (renormalized). The sets are read one at a time into a per-vertex accumulator, so
		// memory does not grow with their number (at most MaxInfluenceSets); a joint repeated in a later
		// set (invalid glTF) adds to its weight while it is among the four kept. Parts without skin
		// attributes stay unskinned (AppendPart binds them to joint 0).
		Result<void> ReadSkin(const cgltf_primitive& primitive, size_t vertexCount, PrimitiveContext& context, MeshData& part)
		{
			std::vector<std::array<Influence, 4>> kept;
			for (cgltf_int set = 0;; set++)
			{
				const cgltf_accessor* joints = cgltf_find_accessor(&primitive, cgltf_attribute_type_joints, set);
				const cgltf_accessor* weights = cgltf_find_accessor(&primitive, cgltf_attribute_type_weights, set);
				if (!joints && !weights)
					break;
				if (set >= MaxInfluenceSets)
					return Error("more than {} JOINTS_n / WEIGHTS_n sets", MaxInfluenceSets);
				if (!joints || !weights)
					return Error("{}_{} has no matching {}_{}", joints ? "JOINTS" : "WEIGHTS", set, joints ? "WEIGHTS" : "JOINTS", set);
				const bool jointFormat = joints->type == cgltf_type_vec4 && !joints->normalized && (joints->component_type == cgltf_component_type_r_8u || joints->component_type == cgltf_component_type_r_16u);
				const bool weightFloat = weights->component_type == cgltf_component_type_r_32f;
				const bool weightUnorm = weights->normalized && (weights->component_type == cgltf_component_type_r_8u || weights->component_type == cgltf_component_type_r_16u);
				if (!jointFormat)
					return Error("JOINTS_{} must be VEC4 of unsigned bytes or shorts", set);
				if (weights->type != cgltf_type_vec4 || !(weightFloat || weightUnorm))
					return Error("WEIGHTS_{} must be VEC4 of floats or normalized unsigned bytes or shorts", set);
				if (joints->count != vertexCount || weights->count != vertexCount)
					return Error("JOINTS_{} / WEIGHTS_{} have {} / {} elements, POSITION has {}", set, set, joints->count, weights->count, vertexCount);
				Result<std::vector<float>> jointValues = GltfAccessors::UnpackFloats(*joints, 4);
				if (jointValues.IsError())
					return Error("JOINTS_{}: {}", set, jointValues.GetError());
				Result<std::vector<float>> weightValues = GltfAccessors::UnpackFloats(*weights, 4);
				if (weightValues.IsError())
					return Error("WEIGHTS_{}: {}", set, weightValues.GetError());
				if (kept.empty())
					kept.resize(vertexCount);

				for (size_t vertex = 0; vertex < vertexCount; vertex++)
				{
					for (size_t slot = 0; slot < 4; slot++)
					{
						const float weight = (*weightValues)[vertex * 4 + slot];
						const float joint = (*jointValues)[vertex * 4 + slot];
						if (!std::isfinite(weight) || weight < 0.0f)
							return Error("vertex {}: skin weight {} is negative or not finite", vertex, weight);
						if (weight == 0.0f)
							continue;
						if (joint >= static_cast<float>(context.JointLimit))
							return Error("vertex {}: joint index {} exceeds the skin's {} joints", vertex, joint, context.JointLimit);
						MergeInfluence(kept[vertex], { static_cast<uint32_t>(joint), weight });
					}
				}
			}
			if (kept.empty())
				return {};

			part.Joints.resize(vertexCount);
			part.Weights.resize(vertexCount);
			for (size_t vertex = 0; vertex < vertexCount; vertex++)
			{
				const std::array<Influence, 4>& influences = kept[vertex];
				float sum = 0.0f;
				for (const Influence& influence : influences)
					sum += influence.Weight;
				glm::u16vec4 joints(0);
				glm::vec4 weights(1.0f, 0.0f, 0.0f, 0.0f);
				if (sum > 0.0f && std::isfinite(sum))
				{
					weights = glm::vec4(0.0f);
					for (size_t i = 0; i < influences.size(); i++)
					{
						joints[static_cast<int>(i)] = static_cast<uint16_t>(influences[i].Joint);
						weights[static_cast<int>(i)] = influences[i].Weight / sum;
					}
				}
				else
					context.UnweightedVertices++;
				part.Joints[vertex] = joints;
				part.Weights[vertex] = weights;
			}
			return {};
		}

		Result<void> BuildPrimitive(const cgltf_primitive& primitive, PrimitiveContext& context, MeshData& part)
		{
			const cgltf_accessor* positionAccessor = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
			const size_t vertexCount = positionAccessor->count;
			// Bound every allocation before making it: 88 bytes per vertex in the engine's layout (112 with
			// room for decoding); skinned vertices add their joints and weights (24) and, while the sets are
			// read, one set and the influence accumulator (64).
			const bool skinned = context.JointLimit > 0;
			const uint64_t bytesPerVertex = skinned ? 112 + 24 + 64 : 112;
			if (vertexCount > GltfAccessors::MaxElements || static_cast<uint64_t>(vertexCount) * bytesPerVertex > MaxMeshBytes)
				return Error("{} vertices exceed the limit of {} ({} MiB of vertex data)", vertexCount, MaxMeshBytes / bytesPerVertex, MaxMeshBytes >> 20);
			if (skinned)
			{
				if (Result<void> skin = ReadSkin(primitive, vertexCount, context, part); skin.IsError())
					return skin;
			}

			bool hasNormals = false;
			bool hasTangents = false;
			bool hasUV0 = false;
			bool hasUV1 = false;
			for (cgltf_size a = 0; a < primitive.attributes_count; a++)
			{
				const cgltf_attribute& attribute = primitive.attributes[a];
				const std::string attributeName = attribute.name ? attribute.name : "?";
				const bool used = IsUsedAttribute(attribute);
				if (!used)
				{
					const bool readAsSkin = skinned && IsSkinAttribute(attribute);
					if (!readAsSkin && std::find(context.Ignored->begin(), context.Ignored->end(), attributeName) == context.Ignored->end())
						context.Ignored->push_back(attributeName);
					continue;
				}
				if (Result<void> format = CheckAttributeFormat(attribute, context.Quantization); format.IsError())
					return format;
				if (attribute.data->count != vertexCount)
					return Error("attribute '{}' has {} elements, POSITION has {}", attributeName, attribute.data->count, vertexCount);

				switch (attribute.type)
				{
					case cgltf_attribute_type_position:
					{
						Result<std::vector<float>> values = GltfAccessors::UnpackFloats(*attribute.data, 3);
						if (values.IsError())
							return Error("POSITION: {}", values.GetError());
						if (!AllFinite(*values))
							return Error("POSITION contains NaN or infinite values");
						part.Positions = ToVectors<glm::vec3>(*values);
						for (glm::vec3& position : part.Positions)
							position = (context.Settings->FlipFacing ? TurnAround(position) : position) * context.Settings->ImportScale;
						break;
					}
					case cgltf_attribute_type_normal:
					{
						Result<std::vector<float>> values = GltfAccessors::UnpackFloats(*attribute.data, 3);
						if (values.IsError())
							return Error("NORMAL: {}", values.GetError());
						part.Normals = ToVectors<glm::vec3>(*values);
						if (context.Settings->FlipFacing)
						{
							for (glm::vec3& normal : part.Normals)
								normal = TurnAround(normal);
						}
						hasNormals = true;
						break;
					}
					case cgltf_attribute_type_tangent:
					{
						Result<std::vector<float>> values = GltfAccessors::UnpackFloats(*attribute.data, 4);
						if (values.IsError())
							return Error("TANGENT: {}", values.GetError());
						part.Tangents = ToVectors<glm::vec4>(*values);
						if (context.Settings->FlipFacing)
						{
							for (glm::vec4& tangent : part.Tangents)
								tangent = glm::vec4(TurnAround(glm::vec3(tangent)), tangent.w);
						}
						hasTangents = true;
						break;
					}
					case cgltf_attribute_type_texcoord:
					{
						Result<std::vector<float>> values = GltfAccessors::UnpackFloats(*attribute.data, 2);
						if (values.IsError())
							return Error("{}: {}", attributeName, values.GetError());
						if (!AllFinite(*values))
							return Error("{} contains NaN or infinite values", attributeName);
						(attribute.index == 0 ? part.UV0 : part.UV1) = ToVectors<glm::vec2>(*values);
						(attribute.index == 0 ? hasUV0 : hasUV1) = true;
						break;
					}
					case cgltf_attribute_type_color:
					{
						const uint32_t components = static_cast<uint32_t>(cgltf_num_components(attribute.data->type));
						Result<std::vector<float>> values = GltfAccessors::UnpackFloats(*attribute.data, components);
						if (values.IsError())
							return Error("COLOR_0: {}", values.GetError());
						part.Colors.resize(vertexCount);
						for (size_t v = 0; v < vertexCount; v++)
						{
							const float* color = &(*values)[v * components];
							part.Colors[v] = glm::vec4(color[0], color[1], color[2], components == 4 ? color[3] : 1.0f);
							if (!std::isfinite(part.Colors[v].x) || !std::isfinite(part.Colors[v].y) || !std::isfinite(part.Colors[v].z) || !std::isfinite(part.Colors[v].w))
								part.Colors[v] = glm::vec4(1.0f);
						}
						break;
					}
					default: break;
				}
			}
			// Indices (sequential for non-indexed primitives), then triangle lists.
			std::vector<uint32_t> indices;
			if (primitive.indices)
			{
				Result<std::vector<uint32_t>> unpacked = GltfAccessors::UnpackIndices(*primitive.indices);
				if (unpacked.IsError())
					return Error("indices: {}", unpacked.GetError());
				indices = std::move(*unpacked);
				for (uint32_t index : indices)
				{
					if (index >= vertexCount)
						return Error("index {} is out of range ({} vertices)", index, vertexCount);
				}
			}
			else
			{
				indices.resize(vertexCount);
				std::iota(indices.begin(), indices.end(), 0u);
			}

			// Strips and fans triple their index count.
			if (static_cast<uint64_t>(indices.size()) * 3 * sizeof(uint32_t) > MaxMeshBytes)
				return Error("{} indices exceed the mesh size limit", indices.size());
			if (primitive.type == cgltf_primitive_type_triangle_strip)
				indices = MeshProcessing::TriangulateStrip(indices);
			else if (primitive.type == cgltf_primitive_type_triangle_fan)
				indices = MeshProcessing::TriangulateFan(indices);
			else if (indices.size() % 3 != 0)
				return Error("{} indices is not a whole number of triangles", indices.size());
			MeshProcessing::RemoveDegenerateTriangles(indices);
			part.Indices = std::move(indices);

			part.FillMissingAttributes();
			if (!hasUV1)
				part.UV1 = part.UV0;
			MeshProcessing::RemoveUnusedVertices(part);

			if (!hasNormals)
			{
				// Flat shading; provided tangents are meaningless without the normals they belong to.
				// Welding can merge the corners of zero-area triangles, which are dropped then.
				MeshProcessing::GenerateFlatNormals(part);
				if (MeshProcessing::RemoveDegenerateTriangles(part.Indices) > 0)
					MeshProcessing::RemoveUnusedVertices(part);
				hasTangents = false;
			}
			else
				context.RepairedNormals += MeshProcessing::RepairNormals(part);

			if (hasTangents && !context.Settings->GenerateTangents)
			{
				for (uint32_t v = 0; v < part.GetVertexCount(); v++)
				{
					const glm::vec3 tangent(part.Tangents[v]);
					const float length = glm::length(tangent);
					if (std::isfinite(length) && length > 1e-6f)
						part.Tangents[v] = glm::vec4(tangent / length, part.Tangents[v].w < 0.0f ? -1.0f : 1.0f);
					else
						part.Tangents[v] = TangentGenerator::TangentFromNormal(part.Normals[v]);
				}
				return {};
			}

			// MikkTSpace from the UV set the material's normal map samples (TEXCOORD_1 when it says so).
			uint32_t uvSet = 0;
			if (primitive.material && primitive.material->normal_texture.texture && EffectiveTexCoord(primitive.material->normal_texture) == 1 && hasUV1)
				uvSet = 1;
			if (uvSet == 1 || hasUV0)
				return TangentGenerator::GenerateMikkTSpace(part, uvSet);
			TangentGenerator::GenerateFromNormals(part);
			return {};
		}

		Result<Ref<Asset>> ImportMesh(ImportContext& context, const GltfDocument& document, const GltfSettings& settings, const ModelMeshSettings::MeshKey& key)
		{
			const size_t index = key.Mesh;
			const cgltf_data& data = document.GetData();
			if (index >= data.meshes_count)
				return Error("mesh {} does not exist", index);

			const cgltf_mesh& mesh = data.meshes[index];
			const std::string name = ObjectName(mesh.name, "Mesh", index);
			bool quantization = false;
			for (cgltf_size e = 0; e < data.extensions_used_count; e++)
				quantization = quantization || std::string_view(data.extensions_used[e]) == "KHR_mesh_quantization";

			MeshData result;
			std::vector<std::string> ignored;
			PrimitiveContext primitiveContext;
			primitiveContext.Data = &data;
			primitiveContext.Settings = &settings;
			primitiveContext.Quantization = quantization;
			primitiveContext.Ignored = &ignored;
			if (settings.ImportSkins)
			{
				// Joint indices must be valid for every skin the mesh is bound with.
				const std::span<const uint32_t> skins = document.GetMeshSkins(index);
				for (size_t s = 0; s < skins.size(); s++)
				{
					const uint32_t joints = static_cast<uint32_t>(std::min<cgltf_size>(data.skins[skins[s]].joints_count, Skeleton::MaxJoints));
					primitiveContext.JointLimit = s == 0 ? joints : std::min(primitiveContext.JointLimit, joints);
				}
			}
			size_t skipped = 0;
			for (cgltf_size p = 0; p < mesh.primitives_count; p++)
			{
				const cgltf_primitive& primitive = mesh.primitives[p];
				if (!IsSubmeshPrimitive(primitive))
				{
					if (IsTriangleMode(primitive.type))
						context.Warn("mesh {} \"{}\" primitive {}: no POSITION attribute; skipped", index, name, p);
					else
						skipped++;
					continue;
				}

				MeshData part;
				if (Result<void> built = BuildPrimitive(primitive, primitiveContext, part); built.IsError())
				{
					context.Fail("mesh {} \"{}\" primitive {}: {}", index, name, p, built.GetError());
					part = MeshData();
				}
				else if (part.Indices.empty())
					context.Warn("mesh {} \"{}\" primitive {}: no triangles", index, name, p);

				const uint64_t vertexBytes = primitiveContext.JointLimit > 0 ? 88 + 24 : 88; // the layout, with joints and weights
				const uint64_t bytes = static_cast<uint64_t>(result.GetVertexCount() + part.GetVertexCount()) * vertexBytes + static_cast<uint64_t>(result.GetIndexCount() + part.GetIndexCount()) * 4;
				if (bytes > MaxMeshBytes)
					return Error("mesh {} \"{}\" exceeds 2 GiB of vertex data", index, name);
				MeshProcessing::AppendPart(result, part, fmt::format("{}#{}", name, p), MaterialHandle(context, data, primitive.material, settings.ImportMaterials));
			}

			if (skipped > 0)
				context.Warn("mesh {} \"{}\": {} point or line primitives were skipped (meshes are made of triangles)", index, name, skipped);
			if (!ignored.empty())
				context.Info("mesh {} \"{}\": attributes {} are not used", index, name, fmt::join(ignored, ", "));
			if (primitiveContext.RepairedNormals > 0)
				context.Warn("mesh {} \"{}\": {} zero or invalid normals were recomputed", index, name, primitiveContext.RepairedNormals);
			if (primitiveContext.UnweightedVertices > 0)
				context.Warn("mesh {} \"{}\": {} vertices without skin weights were bound to joint 0", index, name, primitiveContext.UnweightedVertices);
			if (result.Submeshes.empty())
				return Error("mesh {} \"{}\" has no triangle primitives", index, name);
			result.ComputeJointBounds();
			result = settings.Meshes.Reduce(std::move(result), key.Level, name, context);
			if (Result<void> valid = result.Validate(); valid.IsError())
				return Error("mesh {} \"{}\": {}", index, name, valid.GetError());
			return std::static_pointer_cast<Asset>(CreateRef<StaticMesh>(std::move(result), name));
		}

		// --- Materials ------------------------------------------------------------------------------

		struct TextureSlot
		{
			const char* Name;
			const cgltf_texture_view* View;
			bool Srgb;
			AssetHandle* Map;
			uint32_t* UVSet;
		};

		bool SameTransform(const cgltf_texture_view& left, const cgltf_texture_view& right)
		{
			const auto effective = [](const cgltf_texture_view& view) {
				cgltf_texture_transform transform = {};
				transform.scale[0] = 1.0f;
				transform.scale[1] = 1.0f;
				if (view.has_transform)
					transform = view.transform;
				return std::array<float, 5>{ transform.offset[0], transform.offset[1], transform.rotation, transform.scale[0], transform.scale[1] };
			};
			return effective(left) == effective(right);
		}

		glm::vec3 LinearToSrgb(const float* color)
		{
			return glm::vec3(ColorSpace::LinearToSrgb(color[0]), ColorSpace::LinearToSrgb(color[1]), ColorSpace::LinearToSrgb(color[2]));
		}

		Result<Ref<Asset>> ImportMaterial(ImportContext& context, const GltfDocument& document, size_t index)
		{
			const cgltf_data& data = document.GetData();
			if (index >= data.materials_count)
				return Error("material {} does not exist", index);

			const cgltf_material& material = data.materials[index];
			const std::string name = ObjectName(material.name, "Material", index);
			const auto clamp01 = [](float value) { return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f; };

			MaterialProperties properties;
			cgltf_texture_view baseColorView = {};
			const cgltf_pbr_metallic_roughness& pbr = material.pbr_metallic_roughness;
			if (!material.has_pbr_metallic_roughness && material.has_pbr_specular_glossiness)
			{
				const cgltf_pbr_specular_glossiness& specular = material.pbr_specular_glossiness;
				context.Warn("material {} \"{}\": KHR_materials_pbrSpecularGlossiness was approximated with metallic-roughness", index, name);
				properties.BaseColor = glm::vec4(LinearToSrgb(specular.diffuse_factor), clamp01(specular.diffuse_factor[3]));
				properties.Metallic = 0.0f;
				properties.Roughness = clamp01(1.0f - specular.glossiness_factor);
				baseColorView = specular.diffuse_texture;
			}
			else
			{
				// cgltf initializes these to the glTF defaults (1) even without pbrMetallicRoughness.
				properties.BaseColor = glm::vec4(LinearToSrgb(pbr.base_color_factor), clamp01(pbr.base_color_factor[3]));
				properties.Metallic = clamp01(pbr.metallic_factor);
				properties.Roughness = clamp01(pbr.roughness_factor);
				baseColorView = pbr.base_color_texture;
			}

			// texture views without a texture are zero-filled by cgltf (scale 0): read scales only when
			// the texture exists.
			if (material.normal_texture.texture)
				properties.NormalScale = std::isfinite(material.normal_texture.scale) ? material.normal_texture.scale : 1.0f;
			if (material.occlusion_texture.texture)
				properties.OcclusionStrength = clamp01(material.occlusion_texture.scale);
			properties.Emissive = LinearToSrgb(material.emissive_factor);
			properties.EmissiveIntensity = material.has_emissive_strength && std::isfinite(material.emissive_strength.emissive_strength) ? std::max(material.emissive_strength.emissive_strength, 0.0f) : 1.0f;
			properties.AlphaMode = material.alpha_mode == cgltf_alpha_mode_mask ? MaterialAlphaMode::Mask : material.alpha_mode == cgltf_alpha_mode_blend ? MaterialAlphaMode::Blend
																																						  : MaterialAlphaMode::Opaque;
			properties.AlphaCutoff = clamp01(material.alpha_cutoff);
			properties.DoubleSided = material.double_sided;

			const cgltf_texture_view* metallicRoughnessView = material.has_pbr_metallic_roughness ? &pbr.metallic_roughness_texture : nullptr;
			const TextureSlot slots[] = {
				{ "baseColorTexture", &baseColorView, true, &properties.BaseColorMap, &properties.BaseColorMapUVSet },
				{ "metallicRoughnessTexture", metallicRoughnessView, false, &properties.MetallicRoughnessMap, &properties.MetallicRoughnessMapUVSet },
				{ "normalTexture", &material.normal_texture, false, &properties.NormalMap, &properties.NormalMapUVSet },
				{ "occlusionTexture", &material.occlusion_texture, false, &properties.OcclusionMap, &properties.OcclusionMapUVSet },
				{ "emissiveTexture", &material.emissive_texture, true, &properties.EmissiveMap, &properties.EmissiveMapUVSet },
			};

			const cgltf_texture_view* transformSource = nullptr;
			for (const TextureSlot& slot : slots)
			{
				if (!slot.View || !slot.View->texture)
					continue;
				const size_t textureIndex = cgltf_texture_index(&data, slot.View->texture);
				const std::string key = document.GetTextureKey(textureIndex, slot.Srgb);
				*slot.Map = FindHandle(context.SubAssets, key);
				if (static_cast<uint64_t>(*slot.Map) == 0)
					context.Warn("material {} \"{}\": {} {} has no sub-asset", index, name, slot.Name, key);

				const int32_t texCoord = EffectiveTexCoord(*slot.View);
				if (texCoord < 0 || texCoord > 1)
					context.Warn("material {} \"{}\": {} uses TEXCOORD_{}; only 0 and 1 are supported, 0 was used", index, name, slot.Name, texCoord);
				*slot.UVSet = texCoord == 1 ? 1u : 0u;
				if (!transformSource)
					transformSource = slot.View;
			}

			// One UV transform per material: the base colour texture's, else the first textured slot's.
			if (baseColorView.texture)
				transformSource = &baseColorView;
			if (transformSource)
			{
				bool differs = false;
				for (const TextureSlot& slot : slots)
				{
					if (slot.View && slot.View->texture && !SameTransform(*slot.View, *transformSource))
						differs = true;
				}
				if (differs)
					context.Warn("material {} \"{}\": its textures use different KHR_texture_transform values; the {} one is used for all", index, name, transformSource == &baseColorView ? "base colour" : "first texture's");
				if (transformSource->has_transform)
				{
					const cgltf_texture_transform& transform = transformSource->transform;
					properties.Tiling = glm::vec2(transform.scale[0], transform.scale[1]);
					properties.Offset = glm::vec2(transform.offset[0], transform.offset[1]);
					properties.UVRotation = glm::degrees(transform.rotation);
				}
			}

			if (material.unlit)
				context.Warn("material {} \"{}\": KHR_materials_unlit is not supported; it is shaded as a lit material", index, name);
			std::vector<std::string_view> ignoredExtensions;
			if (material.has_clearcoat)
				ignoredExtensions.push_back("clearcoat");
			if (material.has_transmission)
				ignoredExtensions.push_back("transmission");
			if (material.has_volume)
				ignoredExtensions.push_back("volume");
			if (material.has_ior)
				ignoredExtensions.push_back("ior");
			if (material.has_specular)
				ignoredExtensions.push_back("specular");
			if (material.has_sheen)
				ignoredExtensions.push_back("sheen");
			if (material.has_iridescence)
				ignoredExtensions.push_back("iridescence");
			if (material.has_anisotropy)
				ignoredExtensions.push_back("anisotropy");
			if (material.has_dispersion)
				ignoredExtensions.push_back("dispersion");
			if (material.has_diffuse_transmission)
				ignoredExtensions.push_back("diffuse transmission");
			if (!ignoredExtensions.empty())
				context.Info("material {} \"{}\": {} not supported and ignored", index, name, fmt::join(ignoredExtensions, ", "));

			return std::static_pointer_cast<Asset>(CreateRef<Material>(properties, name));
		}

		// --- Textures -------------------------------------------------------------------------------

		TextureFilter MapFilter(const cgltf_sampler* sampler, bool& generateMipmaps)
		{
			generateMipmaps = true;
			if (!sampler)
				return TextureFilter::Trilinear;
			const cgltf_filter_type minFilter = sampler->min_filter;
			if (minFilter == cgltf_filter_type_nearest || minFilter == cgltf_filter_type_linear)
				generateMipmaps = false;
			if (sampler->mag_filter == cgltf_filter_type_nearest)
				return TextureFilter::Point;
			if (minFilter == cgltf_filter_type_nearest_mipmap_nearest || minFilter == cgltf_filter_type_linear_mipmap_nearest)
				return TextureFilter::Bilinear;
			return TextureFilter::Trilinear;
		}

		TextureWrap MapWrap(cgltf_wrap_mode mode)
		{
			switch (mode)
			{
				case cgltf_wrap_mode_clamp_to_edge: return TextureWrap::Clamp;
				case cgltf_wrap_mode_mirrored_repeat: return TextureWrap::Mirror;
				default: return TextureWrap::Repeat;
			}
		}

		Result<Ref<Asset>> ImportTexture(ImportContext& context, const GltfDocument& document, const GltfSettings& settings, size_t index, std::string_view variant)
		{
			const cgltf_data& data = document.GetData();
			if (index >= data.textures_count)
				return Error("texture {} does not exist", index);
			bool srgb = document.GetTextureColorSpaces()[index];
			if (variant == "@sRGB")
				srgb = true;
			else if (variant == "@Linear")
				srgb = false;
			else if (!variant.empty())
				return Error("'Texture{}{}' is not a texture key", index, variant);

			const cgltf_texture& texture = data.textures[index];
			std::vector<ImportFileRecord> files;
			Result<std::vector<uint8_t>> bytes = document.ReadImage(texture, files);
			for (const ImportFileRecord& file : files)
				context.RecordFile(file);
			if (bytes.IsError())
				return Error("texture {}: {}", index, bytes.GetError());
			Result<DecodedImage> image = ImageDecoding::Decode(*bytes);
			if (image.IsError())
				return Error("texture {}: {}", index, image.GetError());

			TextureImportOptions options;
			options.Usage = srgb ? TextureUsage::Color : (document.IsNormalMap(index) ? TextureUsage::Normal : TextureUsage::Linear);
			options.RedChannelOnly = !srgb && document.IsRedChannelOnly(index);
			options.Filter = MapFilter(texture.sampler, options.GenerateMipmaps);
			options.WrapU = texture.sampler ? MapWrap(texture.sampler->wrap_s) : TextureWrap::Repeat;
			options.WrapV = texture.sampler ? MapWrap(texture.sampler->wrap_t) : TextureWrap::Repeat;
			options.Anisotropy = settings.TextureAnisotropy;
			options.MaxSize = settings.TextureMaxSize;
			options.Compression = settings.TextureCompression;
			Result<Ref<Texture2D>> created = ImageDecoding::CreateTexture(*image, options, context.Cancelled);
			if (created.IsError())
				return Error("texture {}: {}", index, created.GetError());
			return std::static_pointer_cast<Asset>(*created);
		}

		// --- Model ----------------------------------------------------------------------------------

		void SetTransform(ModelNode& node, const cgltf_node& source, const GltfSettings& settings, ImportContext& context, size_t index)
		{
			if (source.has_matrix)
			{
				const glm::mat4 matrix = glm::make_mat4(source.matrix);
				glm::vec3 translation;
				glm::quat rotation;
				glm::vec3 scale;
				if (Math::DecomposeTransform(matrix, translation, rotation, scale))
				{
					node.Translation = translation;
					node.Rotation = rotation;
					node.Scale = scale;
				}
				else
				{
					context.Warn("node {} \"{}\": its matrix cannot be decomposed; only its translation and axis lengths were kept", index, node.Name);
					node.Translation = glm::vec3(matrix[3]);
					node.Scale = glm::vec3(glm::length(glm::vec3(matrix[0])), glm::length(glm::vec3(matrix[1])), glm::length(glm::vec3(matrix[2])));
				}
			}
			else
			{
				if (source.has_translation)
					node.Translation = glm::vec3(source.translation[0], source.translation[1], source.translation[2]);
				if (source.has_rotation)
				{
					const glm::quat rotation(source.rotation[3], source.rotation[0], source.rotation[1], source.rotation[2]);
					const float length = glm::length(rotation);
					node.Rotation = std::isfinite(length) && length > 1e-6f ? rotation / length : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
				}
				if (source.has_scale)
					node.Scale = glm::vec3(source.scale[0], source.scale[1], source.scale[2]);
			}
			node.Translation *= settings.ImportScale;
			if (settings.FlipFacing)
			{
				node.Translation = TurnAround(node.Translation);
				node.Rotation = TurnAround(node.Rotation);
			}
			if (!Math::IsFinite(node.Translation) || !Math::IsFinite(node.Scale))
			{
				context.Warn("node {} \"{}\": non-finite transform replaced by identity", index, node.Name);
				node.Translation = glm::vec3(0.0f);
				node.Scale = glm::vec3(1.0f);
			}
		}

		std::optional<ModelCamera> ConvertCamera(const cgltf_camera& camera)
		{
			ModelCamera result;
			if (camera.type == cgltf_camera_type_perspective)
			{
				const cgltf_camera_perspective& perspective = camera.data.perspective;
				result.Projection = ModelCameraProjection::Perspective;
				result.FieldOfView = std::clamp(glm::degrees(perspective.yfov), 1.0f, 179.0f);
				result.NearClip = std::max(perspective.znear, 1e-4f);
				result.FarClip = perspective.has_zfar ? perspective.zfar : 1000.0f;
			}
			else if (camera.type == cgltf_camera_type_orthographic)
			{
				const cgltf_camera_orthographic& orthographic = camera.data.orthographic;
				result.Projection = ModelCameraProjection::Orthographic;
				result.OrthographicSize = std::max(orthographic.ymag, 1e-4f);
				result.NearClip = orthographic.znear;
				result.FarClip = orthographic.zfar;
			}
			else
				return std::nullopt;
			if (!(result.FarClip > result.NearClip))
				result.FarClip = result.NearClip + 1000.0f;
			return result;
		}

		ModelLight ConvertLight(const cgltf_light& light, float intensityScale)
		{
			ModelLight result;
			result.Type = light.type == cgltf_light_type_directional ? ModelLightType::Directional : light.type == cgltf_light_type_spot ? ModelLightType::Spot
																																		 : ModelLightType::Point;
			result.Color = LinearToSrgb(light.color);
			result.Intensity = std::max(light.intensity, 0.0f) * intensityScale;
			// glTF range 0 = infinite: use the distance where the light falls to 0.001.
			result.Range = light.range > 0.0f ? light.range : std::min(std::sqrt(std::max(light.intensity, 0.0f) / 0.001f), 1000.0f);
			result.InnerConeAngle = glm::degrees(light.spot_inner_cone_angle);
			result.OuterConeAngle = glm::degrees(light.spot_outer_cone_angle);
			return result;
		}

		// Animation channels may target nodes up to this deep (their name paths are stored per channel).
		constexpr uint32_t MaxNodePathDepth = 1024;

		// The name path of a node from the model's root, root first (entity names, so channels bind by
		// name); empty for nodes outside the instantiated graph and deeper than MaxNodePathDepth.
		std::vector<std::string> NodePath(const GltfDocument& document, size_t index)
		{
			const uint32_t depth = document.GetNodeDepths()[index];
			if (depth == 0 || depth > MaxNodePathDepth)
				return {};
			const cgltf_data& data = document.GetData();
			std::vector<std::string> path(depth);
			int32_t node = static_cast<int32_t>(index);
			for (uint32_t level = depth; level > 0 && node >= 0; level--)
			{
				path[level - 1] = ObjectName(data.nodes[node].name, "Node", static_cast<size_t>(node));
				node = document.GetNodeParents()[static_cast<size_t>(node)];
			}
			return path;
		}

		// --- Skins ----------------------------------------------------------------------------------

		Result<Ref<Asset>> ImportSkeleton(ImportContext& context, const GltfDocument& document, const GltfSettings& settings, size_t index)
		{
			const cgltf_data& data = document.GetData();
			if (index >= data.skins_count)
				return Error("skin {} does not exist", index);
			const cgltf_skin& skin = data.skins[index];
			const std::string name = ObjectName(skin.name, "Skeleton", index);
			if (skin.joints_count == 0)
				return Error("skin {} \"{}\" has no joints", index, name);
			if (skin.joints_count > Skeleton::MaxJoints)
				return Error("skin {} \"{}\" has {} joints, more than the limit of {}", index, name, skin.joints_count, Skeleton::MaxJoints);

			std::vector<float> inverseBind;
			if (skin.inverse_bind_matrices)
			{
				const cgltf_accessor& accessor = *skin.inverse_bind_matrices;
				if (accessor.type != cgltf_type_mat4 || accessor.component_type != cgltf_component_type_r_32f || accessor.normalized)
					return Error("skin {} \"{}\": inverseBindMatrices must be MAT4 floats", index, name);
				if (accessor.count < skin.joints_count)
					return Error("skin {} \"{}\": {} inverse bind matrices for {} joints", index, name, accessor.count, skin.joints_count);
				Result<std::vector<float>> values = GltfAccessors::UnpackFloats(accessor, 16);
				if (values.IsError())
					return Error("skin {} \"{}\": inverseBindMatrices: {}", index, name, values.GetError());
				if (!AllFinite(*values))
					return Error("skin {} \"{}\": inverseBindMatrices contain NaN or infinite values", index, name);
				inverseBind = std::move(*values);
			}

			std::unordered_map<const cgltf_node*, int32_t> jointIndices;
			for (cgltf_size j = 0; j < skin.joints_count; j++)
				jointIndices.try_emplace(skin.joints[j], static_cast<int32_t>(j));

			std::vector<SkeletonJoint> joints(skin.joints_count);
			for (cgltf_size j = 0; j < skin.joints_count; j++)
			{
				const cgltf_node& node = *skin.joints[j];
				const size_t nodeIndex = cgltf_node_index(&data, &node);
				SkeletonJoint& joint = joints[j];
				joint.Name = ObjectName(node.name, "Node", nodeIndex);

				ModelNode rest;
				rest.Name = joint.Name;
				SetTransform(rest, node, settings, context, nodeIndex);
				joint.Translation = rest.Translation;
				joint.Rotation = rest.Rotation;
				joint.Scale = rest.Scale;

				// The nearest ancestor that is a joint of this skin (cgltf_validate rejects cycles).
				for (const cgltf_node* ancestor = node.parent; ancestor; ancestor = ancestor->parent)
				{
					if (const auto found = jointIndices.find(ancestor); found != jointIndices.end())
					{
						joint.Parent = found->second;
						break;
					}
				}
				if (!inverseBind.empty())
				{
					joint.InverseBindMatrix = glm::make_mat4(&inverseBind[j * 16]);
					// Positions are scaled by ImportScale: S * IBM * S^-1 scales the translation only.
					joint.InverseBindMatrix[3] = glm::vec4(glm::vec3(joint.InverseBindMatrix[3]) * settings.ImportScale, joint.InverseBindMatrix[3].w);
					if (settings.FlipFacing)
						joint.InverseBindMatrix = TurnAround(joint.InverseBindMatrix);
				}
			}
			return std::static_pointer_cast<Asset>(CreateRef<Skeleton>(std::move(joints), name));
		}

		// --- Animations -----------------------------------------------------------------------------

		// Clips may not be longer than this (malicious key times).
		constexpr float MaxClipDuration = 1e6f;

		std::string_view InterpolationName(cgltf_interpolation_type interpolation)
		{
			switch (interpolation)
			{
				case cgltf_interpolation_type_step: return "STEP";
				case cgltf_interpolation_type_cubic_spline: return "CUBICSPLINE";
				default: return "LINEAR";
			}
		}

		// One channel's keys, checked against glTF 2.0 §3.11 and the engine's limits.
		Result<AnimationChannel> ReadChannel(const cgltf_animation_channel& source, AnimationProperty property, const GltfSettings& settings)
		{
			const cgltf_animation_sampler& sampler = *source.sampler;
			const cgltf_accessor& input = *sampler.input;
			const cgltf_accessor& output = *sampler.output;
			AnimationChannel channel;
			channel.Property = property;
			switch (sampler.interpolation)
			{
				case cgltf_interpolation_type_step: channel.Interpolation = AnimationInterpolation::Step; break;
				case cgltf_interpolation_type_cubic_spline: channel.Interpolation = AnimationInterpolation::CubicSpline; break;
				default: channel.Interpolation = AnimationInterpolation::Linear; break;
			}

			if (input.type != cgltf_type_scalar || input.component_type != cgltf_component_type_r_32f || input.normalized)
				return Error("the sampler input must be SCALAR floats");
			const bool rotation = property == AnimationProperty::Rotation;
			const uint32_t components = rotation ? 4 : 3;
			const bool floatOutput = output.component_type == cgltf_component_type_r_32f && !output.normalized;
			const bool normalizedOutput = rotation && output.normalized &&
				(output.component_type == cgltf_component_type_r_8 || output.component_type == cgltf_component_type_r_8u || output.component_type == cgltf_component_type_r_16 || output.component_type == cgltf_component_type_r_16u);
			if (output.type != (rotation ? cgltf_type_vec4 : cgltf_type_vec3) || !(floatOutput || normalizedOutput))
				return Error("the sampler output must be {} floats{}", rotation ? "VEC4" : "VEC3", rotation ? " or normalized integers" : "");
			if (input.count == 0)
				return Error("the sampler has no keys");
			const cgltf_size valuesPerKey = channel.Interpolation == AnimationInterpolation::CubicSpline ? 3 : 1;
			if (input.count > GltfAccessors::MaxElements || output.count != input.count * valuesPerKey)
				return Error("{} output values for {} keys ({} needs {} per key)", output.count, input.count, InterpolationName(sampler.interpolation), valuesPerKey);

			Result<std::vector<float>> times = GltfAccessors::UnpackFloats(input, 1);
			if (times.IsError())
				return Error("input: {}", times.GetError());
			for (size_t key = 0; key < times->size(); key++)
			{
				const float time = (*times)[key];
				if (!std::isfinite(time) || time < 0.0f || time > MaxClipDuration)
					return Error("key {} has the time {} (times must be between 0 and {} seconds)", key, time, MaxClipDuration);
				if (key > 0 && !(time > (*times)[key - 1]))
					return Error("key times are not strictly increasing at key {} ({} after {})", key, time, (*times)[key - 1]);
			}
			Result<std::vector<float>> values = GltfAccessors::UnpackFloats(output, components);
			if (values.IsError())
				return Error("output: {}", values.GetError());
			if (!AllFinite(*values))
				return Error("the output contains NaN or infinite values");

			channel.Times = std::move(*times);
			channel.Values.resize(output.count);
			for (size_t i = 0; i < output.count; i++)
			{
				const float* value = &(*values)[i * components];
				glm::vec4 converted(value[0], value[1], value[2], rotation ? value[3] : 0.0f);
				const bool isValue = valuesPerKey == 1 || i % 3 == 1; // cubic spline tangents are not normalized
				if (property == AnimationProperty::Translation)
					converted *= settings.ImportScale;
				else if (rotation && isValue)
				{
					const float length = glm::length(converted);
					if (!(length > 1e-6f))
						return Error("key {} has a zero rotation quaternion", i / valuesPerKey);
					converted /= length;
				}
				// Translations, and x, y, z, w of rotations: both change the signs of x and z.
				if (settings.FlipFacing && property != AnimationProperty::Scale)
					converted = glm::vec4(-converted.x, converted.y, -converted.z, converted.w);
				channel.Values[i] = converted;
			}
			return channel;
		}

		// The decoded keys, values and target paths of one clip may not exceed this (malicious files: many
		// channels can share one huge sampler).
		constexpr uint64_t MaxClipBytes = 1ull << 30;

		// What a channel's keys, values and target path will take once read (before anything is decoded).
		uint64_t ChannelBytes(const cgltf_animation_channel& channel, const std::vector<std::string>& path)
		{
			uint64_t bytes = static_cast<uint64_t>(channel.sampler->input->count) * sizeof(float) + static_cast<uint64_t>(channel.sampler->output->count) * sizeof(glm::vec4);
			for (const std::string& name : path)
				bytes += sizeof(std::string) + name.size();
			return bytes;
		}

		// The top-most joint of the first skin (lowest index) whose joints the animation animates
		// (Docs/Design/Animation.md §6), or the node the RootMotionNode setting names; null for none.
		// Linear in the file's size: the document knows each node's first skin.
		const cgltf_node* FindRootMotionNode(ImportContext& context, const GltfDocument& document, const cgltf_animation& animation, const GltfSettings& settings)
		{
			const cgltf_data& data = document.GetData();
			if (!settings.RootMotionNode.empty())
			{
				for (cgltf_size n = 0; n < data.nodes_count; n++)
				{
					if (document.GetNodeDepths()[n] != 0 && ObjectName(data.nodes[n].name, "Node", n) == settings.RootMotionNode)
						return &data.nodes[n];
				}
				context.Warn("RootMotionNode '{}' is not a node of the model; its clips have no root motion", settings.RootMotionNode);
				return nullptr;
			}
			int32_t skinIndex = -1;
			for (cgltf_size c = 0; c < animation.channels_count; c++)
			{
				if (!animation.channels[c].target_node)
					continue;
				const int32_t skin = document.GetFirstSkinOfJoint(cgltf_node_index(&data, animation.channels[c].target_node));
				if (skin >= 0 && (skinIndex < 0 || skin < skinIndex))
					skinIndex = skin;
			}
			if (skinIndex < 0)
				return nullptr;
			const cgltf_skin& skin = data.skins[skinIndex];
			const std::unordered_set<const cgltf_node*> joints(skin.joints, skin.joints + skin.joints_count);
			// Per node: whether an ancestor is a joint of the skin (-1: not known yet), filled along each
			// walk so every node is visited once.
			std::vector<int8_t> jointAbove(data.nodes_count, -1);
			std::vector<size_t> walked;
			for (cgltf_size j = 0; j < skin.joints_count; j++)
			{
				walked.clear();
				int8_t answer = 0;
				for (const cgltf_node* node = skin.joints[j];;)
				{
					const cgltf_node* parent = node->parent;
					if (!parent)
						break;
					if (joints.contains(parent))
					{
						answer = 1;
						break;
					}
					const size_t parentIndex = cgltf_node_index(&data, parent);
					if (jointAbove[parentIndex] >= 0)
					{
						answer = jointAbove[parentIndex];
						break;
					}
					walked.push_back(parentIndex);
					node = parent;
				}
				for (size_t index : walked)
					jointAbove[index] = answer;
				if (answer == 0)
					return skin.joints[j];
			}
			return nullptr;
		}

		// The rotation and scale from a node's parent to the model, in the rest pose.
		glm::mat3 ParentToModel(const cgltf_node& node, const GltfSettings& settings)
		{
			glm::mat3 result(1.0f);
			for (const cgltf_node* parent = node.parent; parent; parent = parent->parent)
			{
				glm::mat4 local;
				cgltf_node_transform_local(parent, glm::value_ptr(local));
				result = glm::mat3(local) * result;
			}
			if (settings.FlipFacing)
			{
				const glm::mat3 turn(glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
				result = turn * result * turn;
			}
			return result;
		}

		// A node's local translation in the rest pose, as its clips' keys give it.
		glm::vec3 RestTranslation(const cgltf_node& node, const GltfSettings& settings)
		{
			glm::mat4 local;
			cgltf_node_transform_local(&node, glm::value_ptr(local));
			const glm::vec3 translation = glm::vec3(local[3]) * settings.ImportScale;
			return settings.FlipFacing ? TurnAround(translation) : translation;
		}

		Result<Ref<Asset>> ImportAnimation(ImportContext& context, const GltfDocument& document, const GltfSettings& settings, size_t index)
		{
			const cgltf_data& data = document.GetData();
			if (index >= data.animations_count)
				return Error("animation {} does not exist", index);
			const cgltf_animation& animation = data.animations[index];
			const std::string name = ObjectName(animation.name, "Animation", index);
			const cgltf_node* rootMotionNode = FindRootMotionNode(context, document, animation, settings);

			std::vector<AnimationChannel> channels;
			// Animated (node, path) pairs: node index * 4 + path.
			std::unordered_set<uint64_t> targets;
			int32_t rootTranslation = AnimationClip::NoChannel;
			int32_t rootRotation = AnimationClip::NoChannel;
			size_t morphChannels = 0;
			size_t outsideChannels = 0;
			uint64_t clipBytes = 0;
			for (cgltf_size c = 0; c < animation.channels_count; c++)
			{
				const cgltf_animation_channel& source = animation.channels[c];
				AnimationProperty property = AnimationProperty::Translation;
				switch (source.target_path)
				{
					case cgltf_animation_path_type_translation: property = AnimationProperty::Translation; break;
					case cgltf_animation_path_type_rotation: property = AnimationProperty::Rotation; break;
					case cgltf_animation_path_type_scale: property = AnimationProperty::Scale; break;
					case cgltf_animation_path_type_weights: morphChannels++; continue;
					default: context.Warn("animation {} \"{}\" channel {}: unknown target path; skipped", index, name, c); continue;
				}
				const size_t node = source.target_node ? cgltf_node_index(&data, source.target_node) : 0;
				const uint32_t depth = source.target_node ? document.GetNodeDepths()[node] : 0;
				if (depth == 0)
				{
					outsideChannels++;
					continue;
				}
				if (depth > MaxNodePathDepth)
				{
					context.Fail("animation {} \"{}\" channel {}: its node \"{}\" is {} levels deep, more than the limit of {}; skipped", index, name, c, ObjectName(source.target_node->name, "Node", node), depth, MaxNodePathDepth);
					continue;
				}
				if (!targets.insert(static_cast<uint64_t>(node) * 4 + static_cast<uint64_t>(property)).second)
				{
					context.Fail("animation {} \"{}\" channel {}: its node and path are already animated by another channel; skipped", index, name, c);
					continue;
				}
				std::vector<std::string> path = NodePath(document, node);
				clipBytes += ChannelBytes(source, path);
				if (clipBytes > MaxClipBytes)
					return Error("animation {} \"{}\" needs more than {} MiB for its keys (at channel {})", index, name, MaxClipBytes >> 20, c);
				Result<AnimationChannel> channel = ReadChannel(source, property, settings);
				if (channel.IsError())
				{
					context.Fail("animation {} \"{}\" channel {}: {}", index, name, c, channel.GetError());
					continue;
				}
				channel->TargetPath = std::move(path);
				if (source.target_node == rootMotionNode && property == AnimationProperty::Translation)
					rootTranslation = static_cast<int32_t>(channels.size());
				else if (source.target_node == rootMotionNode && property == AnimationProperty::Rotation)
					rootRotation = static_cast<int32_t>(channels.size());
				channels.push_back(std::move(channel).GetValue());
			}
			if (morphChannels > 0)
				context.Info("animation {} \"{}\": {} morph-target weight channels were skipped (morph targets are not supported)", index, name, morphChannels);
			if (outsideChannels > 0)
				context.Warn("animation {} \"{}\": {} channels target nodes outside the model's scene; skipped", index, name, outsideChannels);
			if (channels.empty())
				return Error("animation {} \"{}\" has no usable channels", index, name);

			if (rootMotionNode && rootTranslation != AnimationClip::NoChannel)
				settings.RootMotion.Apply(channels[static_cast<size_t>(rootTranslation)], ParentToModel(*rootMotionNode, settings), RestTranslation(*rootMotionNode, settings));
			Ref<AnimationClip> clip = CreateRef<AnimationClip>(std::move(channels), name);
			if (rootMotionNode)
			{
				std::vector<std::string> rootPath = NodePath(document, cgltf_node_index(&data, rootMotionNode));
				if (!rootPath.empty())
					clip->SetRootMotion(std::move(rootPath), rootTranslation, rootRotation);
				else
					context.Warn("animation {} \"{}\": the root motion node is outside the model's scene or too deep; the clip has no root motion", index, name);
			}
			return std::static_pointer_cast<Asset>(clip);
		}

		Result<Ref<Asset>> ImportModel(ImportContext& context, const GltfDocument& document, const GltfSettings& settings)
		{
			const cgltf_data& data = document.GetData();
			const std::vector<const cgltf_node*>& roots = document.GetRootNodes();

			ModelDescription description;
			bool instancing = false;
			// glTF node index -> description node index (-1: not instantiated).
			std::vector<int32_t> nodeIndices(data.nodes_count, -1);
			// Depth-first without recursion (node chains can be arbitrarily deep).
			std::vector<std::pair<const cgltf_node*, int32_t>> stack;
			for (auto it = roots.rbegin(); it != roots.rend(); ++it)
				stack.emplace_back(*it, -1);
			while (!stack.empty())
			{
				const auto [source, parent] = stack.back();
				stack.pop_back();
				const size_t sourceIndex = cgltf_node_index(&data, source);

				ModelNode node;
				node.Name = ObjectName(source->name, "Node", sourceIndex);
				node.Parent = parent;
				SetTransform(node, *source, settings, context, sourceIndex);
				if (source->mesh)
				{
					const size_t mesh = cgltf_mesh_index(&data, source->mesh);
					node.Mesh = FindHandle(context.SubAssets, ModelMeshSettings::MakeKey(mesh));
					node.LODMeshes = settings.Meshes.FindLevels(context.SubAssets, mesh);
					if (source->skin && settings.ImportSkins)
						node.Skin = static_cast<int32_t>(cgltf_skin_index(&data, source->skin));
					for (cgltf_size p = 0; p < source->mesh->primitives_count; p++)
					{
						if (IsSubmeshPrimitive(source->mesh->primitives[p]))
							node.Materials.push_back(MaterialHandle(context, data, source->mesh->primitives[p].material, settings.ImportMaterials));
					}
				}
				if (settings.ImportCameras && source->camera)
					node.Camera = ConvertCamera(*source->camera);
				if (settings.ImportLights && source->light)
					node.Light = ConvertLight(*source->light, settings.LightIntensityScale);
				// Cameras and lights look along their own -Z, which turned around with everything else.
				if (settings.FlipFacing && (node.Camera || node.Light))
				{
					if (!source->mesh && source->children_count == 0)
						node.Rotation = node.Rotation * glm::angleAxis(glm::pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
					else
						context.Warn("node {} \"{}\": its camera or light looks backwards (FlipFacing cannot turn it without the mesh or the nodes on it)", sourceIndex, node.Name);
				}
				instancing = instancing || source->has_mesh_gpu_instancing;

				const uint32_t nodeIndex = static_cast<uint32_t>(description.Nodes.size());
				nodeIndices[sourceIndex] = static_cast<int32_t>(nodeIndex);
				if (parent < 0)
					description.Roots.push_back(nodeIndex);
				else
					description.Nodes[static_cast<size_t>(parent)].Children.push_back(nodeIndex);
				description.Nodes.push_back(std::move(node));

				for (cgltf_size c = source->children_count; c > 0; c--)
					stack.emplace_back(source->children[c - 1], static_cast<int32_t>(nodeIndex));
			}

			if (instancing)
				context.Warn("EXT_mesh_gpu_instancing is not supported; each instanced node shows one instance");

			if (settings.ImportSkins)
			{
				size_t missingJoints = 0;
				for (cgltf_size s = 0; s < data.skins_count; s++)
				{
					const cgltf_skin& skin = data.skins[s];
					ModelSkin& modelSkin = description.Skins.emplace_back();
					modelSkin.Skeleton = FindHandle(context.SubAssets, fmt::format("Skeleton{}", s));
					for (cgltf_size j = 0; j < skin.joints_count; j++)
					{
						const int32_t node = nodeIndices[cgltf_node_index(&data, skin.joints[j])];
						missingJoints += node < 0 ? 1 : 0;
						modelSkin.JointNodes.push_back(node);
					}
				}
				if (missingJoints > 0)
					context.Warn("{} skin joints are nodes outside the model's scene; skinned meshes keep their bind pose there", missingJoints);
			}
			else if (data.skins_count > 0)
				context.Info("{} skins were not imported (ImportSkins is off): skinned meshes are static", data.skins_count);
			if (settings.ImportAnimations)
			{
				for (cgltf_size a = 0; a < data.animations_count; a++)
					description.Animations.push_back(FindHandle(context.SubAssets, fmt::format("Animation{}", a)));
			}
			else if (data.animations_count > 0)
				context.Info("{} animations were not imported (ImportAnimations is off)", data.animations_count);
			bool morphTargets = false;
			for (cgltf_size m = 0; m < data.meshes_count && !morphTargets; m++)
			{
				for (cgltf_size p = 0; p < data.meshes[m].primitives_count && !morphTargets; p++)
					morphTargets = data.meshes[m].primitives[p].targets_count > 0;
			}
			if (morphTargets)
				context.Info("morph targets are not supported; meshes show their base shape");
			return std::static_pointer_cast<Asset>(CreateRef<Model>(std::move(description), AssetPath::GetStem(context.AssetPath)));
		}

		Result<Ref<GltfDocument>> LoadDocument(ImportContext& context)
		{
			std::error_code error;
			const auto time = std::filesystem::last_write_time(context.SourcePath, error);
			const uint64_t size = error ? 0 : static_cast<uint64_t>(std::filesystem::file_size(context.SourcePath, error));
			const std::string key = fmt::format("glTF:{}:{}:{}", FileSystem::ToUTF8(context.SourcePath), error ? 0 : time.time_since_epoch().count(), size);

			Ref<GltfDocument> document = context.Cache ? context.Cache->Find<GltfDocument>(key) : nullptr;
			if (!document)
			{
				std::vector<ImportFileRecord> files;
				Result<Ref<GltfDocument>> loaded = GltfDocument::Load(context.SourcePath, context.ProjectDirectory, &files);
				if (loaded.IsError())
				{
					for (const ImportFileRecord& file : files)
						context.RecordFile(file);
					return Error(loaded.GetError());
				}
				document = *loaded;
				if (context.Cache)
					context.Cache->Store(key, document);
			}
			for (const ImportFileRecord& file : document->GetFiles())
				context.RecordFile(file);
			return document;
		}

		// The kind and variant of a sub-asset key for matching: "Mesh", "Material", "Texture@sRGB".
		std::string KeyKind(const SubAssetEntry& entry)
		{
			const size_t at = entry.Key.find('@');
			const std::string variant = at == std::string::npos ? std::string() : entry.Key.substr(at);
			return fmt::format("{}{}", AssetTypeToString(entry.Type), variant);
		}

		// Whether the entry's name came from the file (generated names equal the key without variant).
		bool HasRealName(const SubAssetEntry& entry)
		{
			return !entry.Name.empty() && entry.Name != entry.Key.substr(0, entry.Key.find('@'));
		}

	}

	const ImportSettingsSchema& GltfImporter::GetSettingsSchema() const
	{
		static const ImportSettingsSchema s_Schema = [] {
			ImportSettingsSchema schema;
			schema.push_back(ImportSettingInfo::MakeFloat("ImportScale", 1.0, 1e-4, 1e4, "Scales positions and node translations"));
			schema.push_back(ImportSettingInfo::MakeBool("FlipFacing", false,
				"Turn the model 180 degrees about +Y: glTF models face +Z, and the engine's forward is -Z"));
			schema.push_back(ImportSettingInfo::MakeChoice("Tangents", "ImportOrGenerate", { "ImportOrGenerate", "Generate" }, "Use the file's tangents when present, or always generate MikkTSpace tangents"));
			schema.push_back(ImportSettingInfo::MakeBool("ImportMaterials", true, "Import materials (otherwise meshes use the default material)"));
			schema.push_back(ImportSettingInfo::MakeBool("ImportCameras", false, "Create camera components"));
			schema.push_back(ImportSettingInfo::MakeBool("ImportLights", false, "Create light components (KHR_lights_punctual)"));
			schema.push_back(ImportSettingInfo::MakeFloat("LightIntensityScale", 1.0, 0.0, 1e6, "Multiplies imported light intensities"));
			ImportSettingInfo maxSize = ImportSettingInfo::MakeInt("TextureMaxSize", 8192, 32, 16384, "Larger textures are downsampled");
			maxSize.PowerOfTwo = true;
			schema.push_back(std::move(maxSize));
			schema.push_back(ImportSettingInfo::MakeInt("TextureAnisotropy", 8, 1, 16, "Anisotropic filtering of the textures"));
			schema.push_back(ImportSettingInfo::MakeChoice("TextureCompression", std::string(ImportDefaults::ProjectChoice), { std::string(ImportDefaults::ProjectChoice), "None", "Fast", "Normal", "High" }, "Block compression of the textures (BC7 colour and data, BC5 normal maps). Project: the project's own choice (Project Settings, Assets)"));
			ModelMeshSettings::AddToSchema(schema);
			schema.push_back(ImportSettingInfo::MakeAssetMap("MaterialRemaps", "Material<i> -> material asset used instead (after Extract Material)"));
			schema.push_back(ImportSettingInfo::MakeBool("ImportSkins", true, "Import skins: skeletons and skinned meshes (otherwise skinned meshes import as static meshes)"));
			schema.push_back(ImportSettingInfo::MakeBool("ImportAnimations", true, "Import animation clips"));
			schema.push_back(ImportSettingInfo::MakeString("RootMotionNode", "", "Node whose motion is the clips' root motion (empty: the root joint of the animated skin)"));
			RootMotionSettings::AddToSchema(schema);
			return schema;
		}();
		return s_Schema;
	}

	void GltfImporter::ApplyDefaults(ImportSettings& settings, const ImportDefaults& defaults) const
	{
		defaults.ApplyToTextures(settings, "TextureCompression", "TextureMaxSize", true);
	}

	Result<void> GltfImporter::UpdateSubAssets(ImportContext& context) const
	{
		MP_PROFILE_FUNCTION();

		Result<Ref<GltfDocument>> document = LoadDocument(context);
		if (document.IsError())
			return Error(document.GetError());

		std::vector<SubAssetEntry> entries = (*document)->BuildSubAssetTable(GltfSettings::From(context.Settings).GetSubAssetOptions());
		std::vector<SubAssetEntry> previous = std::move(context.SubAssets);
		std::vector<bool> used(previous.size(), false);

		// 1. By kind and file-given name, when the name is unique among the old and new entries.
		const auto countNames = [](const std::vector<SubAssetEntry>& list, const SubAssetEntry& entry) {
			return std::count_if(list.begin(), list.end(), [&](const SubAssetEntry& other) { return KeyKind(other) == KeyKind(entry) && other.Name == entry.Name; });
		};
		for (SubAssetEntry& entry : entries)
		{
			if (!HasRealName(entry) || countNames(entries, entry) != 1 || countNames(previous, entry) != 1)
				continue;
			for (size_t i = 0; i < previous.size(); i++)
			{
				if (!used[i] && KeyKind(previous[i]) == KeyKind(entry) && previous[i].Name == entry.Name)
				{
					entry.Handle = previous[i].Handle;
					used[i] = true;
					break;
				}
			}
		}
		// 2. By key.
		for (SubAssetEntry& entry : entries)
		{
			if (static_cast<uint64_t>(entry.Handle) != 0)
				continue;
			for (size_t i = 0; i < previous.size(); i++)
			{
				if (!used[i] && previous[i].Key == entry.Key && previous[i].Type == entry.Type)
				{
					entry.Handle = previous[i].Handle;
					used[i] = true;
					break;
				}
			}
		}

		// 3. New handles for the rest; old unmatched entries are gone.
		context.SubAssets = entries;
		for (SubAssetEntry& entry : context.SubAssets)
		{
			if (static_cast<uint64_t>(entry.Handle) == 0)
			{
				entry.Handle = context.AllocateHandle();
				if (static_cast<uint64_t>(entry.Handle) == 0)
					return Error("the file's structure changed but the sub-asset table is read-only");
			}
		}

		std::vector<std::string> removed;
		for (size_t i = 0; i < previous.size(); i++)
		{
			if (!used[i])
				removed.push_back(fmt::format("{} \"{}\"", previous[i].Key, previous[i].Name));
		}
		if (!removed.empty())
			context.Warn("sub-assets no longer in the file (references to them are now missing): {}", fmt::join(removed, ", "));
		return {};
	}

	Result<Ref<Asset>> GltfImporter::Import(ImportContext& context) const
	{
		MP_PROFILE_FUNCTION();

		Result<Ref<GltfDocument>> document = LoadDocument(context);
		if (document.IsError())
			return Error(document.GetError());
		const GltfSettings settings = GltfSettings::From(context.Settings);

		const std::string_view key = context.SubAssetKey;
		if (key.empty())
			return ImportModel(context, **document, settings);

		std::string_view variant;
		if (std::optional<ModelMeshSettings::MeshKey> mesh = settings.Meshes.ParseKey(key))
			return ImportMesh(context, **document, settings, *mesh);
		if (std::optional<size_t> index = ParseKeyIndex(key, "Material"))
			return ImportMaterial(context, **document, *index);
		if (std::optional<size_t> index = ParseKeyIndex(key, "Texture", &variant))
			return ImportTexture(context, **document, settings, *index, variant);
		if (std::optional<size_t> index = ParseKeyIndex(key, "Skeleton"))
			return ImportSkeleton(context, **document, settings, *index);
		if (std::optional<size_t> index = ParseKeyIndex(key, "Animation"))
			return ImportAnimation(context, **document, settings, *index);
		return Error("'{}' is not a glTF sub-asset key", key);
	}

}
