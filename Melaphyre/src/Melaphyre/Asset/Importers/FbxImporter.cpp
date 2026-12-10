#include "mppch.h"
#include "FbxImporter.h"

#include "Melaphyre/Asset/AnimationClip.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/Importers/ImageDecoding.h"
#include "Melaphyre/Asset/Importers/ModelMeshSettings.h"
#include "Melaphyre/Asset/Importers/RootMotionSettings.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/Mesh/MeshData.h"
#include "Melaphyre/Asset/Mesh/TangentGenerator.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/Skeleton.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/Texture/TextureCompression.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/VirtualFileSystem.h"

#include <ufbx.h>

#include <glm/gtc/matrix_inverse.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <unordered_map>

namespace Melaphyre {

	namespace {

		// The engine's budgets on top of ufbx's own checks (the glTF importer's limits for geometry). The
		// memory caps bound what a hostile file can make the editor allocate. Measured on the Universal
		// Animation Library's Unity FBX (23.7 MB, 65 joints): loading takes 64 MiB of results and 8 MiB of
		// scratch (2.8 and 0.34 times the file), and baking one clip about 1 MiB. The load caps allow 4 and
		// 2 times the largest file accepted (1.4 and 6 times the measured ratios).
		constexpr uint64_t MaxFileSize = 512ull << 20;
		constexpr size_t MaxLoadResultMemory = 2ull << 30;
		constexpr size_t MaxLoadTempMemory = 1ull << 30;
		// A baked key is a time and a value in doubles plus ufbx's flags: 40 bytes (ufbx_baked_vec3) or 48
		// (ufbx_baked_quat). MaxClipKeys keys of 48 bytes are 192 MiB, inside the bake cap, so a clip over
		// the key budget is refused by that check rather than by ufbx running out of memory.
		constexpr size_t MaxClipKeys = 4u << 20;
		constexpr size_t MaxBakeMemory = 256ull << 20; // per clip, for results and for scratch
		constexpr size_t MaxVertices = 16u << 20;
		constexpr size_t MaxIndices = 64u << 20;
		constexpr size_t MaxNodes = 1u << 20;
		constexpr size_t MaxPathDepth = 1024;

		struct FbxSettings
		{
			float ImportScale = 1.0f;
			bool FlipFacing = false;
			bool ImportMaterials = true;
			bool ImportSkins = true;
			bool ImportAnimations = true;
			std::string RootMotionNode;
			double SampleRate = 30.0;
			TextureCompressionQuality TextureCompression = TextureCompressionQuality::None;
			uint32_t TextureMaxSize = 8192;
			uint32_t TextureAnisotropy = 8;
			ModelMeshSettings Meshes;
			RootMotionSettings RootMotion;

			static FbxSettings From(const ImportSettings& settings)
			{
				FbxSettings result;
				result.ImportScale = static_cast<float>(settings.GetFloat("ImportScale", 1.0));
				result.FlipFacing = settings.GetBool("FlipFacing", false);
				result.ImportMaterials = settings.GetBool("ImportMaterials", true);
				result.ImportSkins = settings.GetBool("ImportSkins", true);
				result.ImportAnimations = settings.GetBool("ImportAnimations", true);
				result.RootMotionNode = settings.GetString("RootMotionNode", "");
				result.SampleRate = static_cast<double>(settings.GetInt("AnimationSampleRate", 30));
				result.TextureCompression = TextureCompressionQualityFromString(settings.GetString("TextureCompression", "None"));
				result.TextureMaxSize = static_cast<uint32_t>(std::clamp<int64_t>(settings.GetInt("TextureMaxSize", 8192), 32, 16384));
				result.TextureAnisotropy = static_cast<uint32_t>(std::clamp<int64_t>(settings.GetInt("TextureAnisotropy", 8), 1, 16));
				result.Meshes = ModelMeshSettings::From(settings);
				result.RootMotion = RootMotionSettings::From(settings);
				return result;
			}
		};

		// How materials use a texture (its colour space and whether it is a normal map).
		enum class TextureUse : uint8_t
		{
			Unused = 0,
			Color,
			Normal,
			Occlusion, // sampled through .r only
			Linear
		};

		// A parsed file and the tables every sub-asset import needs.
		class FbxScene
		{
		public:
			~FbxScene() { ufbx_free_scene(Scene); }

			ufbx_scene* Scene = nullptr;
			std::vector<ImportFileRecord> Files;
			std::vector<const ufbx_node*> Order;       // instantiated nodes, depth first (the root excluded)
			std::vector<int32_t> ModelIndex;           // per node typed id: index in Order, -1 for the root
			std::vector<uint32_t> Depth;               // per node typed id: 1 for top-level nodes
			std::vector<TextureUse> Textures;          // per texture
		};

		// ufbx's doubles as floats. Converting a double outside float's range is undefined behaviour, so such
		// values (and infinities and NaN) become NaN here, which every finiteness check refuses.
		float ToFloat(double value)
		{
			if (!(std::abs(value) <= static_cast<double>(std::numeric_limits<float>::max())))
				return std::numeric_limits<float>::quiet_NaN();
			return static_cast<float>(value);
		}

		// A material value from the file, or `fallback` when it does not fit a float.
		float ToFloatOr(double value, float fallback)
		{
			const float result = ToFloat(value);
			return std::isfinite(result) ? result : fallback;
		}

		glm::vec3 ToVec3(const ufbx_vec3& value)
		{
			return glm::vec3(ToFloat(value.x), ToFloat(value.y), ToFloat(value.z));
		}

		glm::quat ToQuat(const ufbx_quat& value)
		{
			return glm::quat(ToFloat(value.w), ToFloat(value.x), ToFloat(value.y), ToFloat(value.z));
		}

		glm::mat4 ToMat4(const ufbx_matrix& matrix)
		{
			glm::mat4 result(1.0f);
			for (int column = 0; column < 4; column++)
				result[column] = glm::vec4(ToVec3(matrix.cols[column]), column == 3 ? 1.0f : 0.0f);
			return result;
		}

		std::string ToString(const ufbx_string& text)
		{
			return std::string(text.data, text.length);
		}

		std::string ObjectName(const ufbx_string& name, std::string_view kind, size_t index)
		{
			return name.length > 0 ? ToString(name) : fmt::format("{}{}", kind, index);
		}

		bool IsFinite(const glm::vec3& value)
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
		}

		bool IsFinite(const glm::vec4& value)
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w);
		}

		// A unit quaternion, or nullopt for a non-finite or zero one (the glTF importer's rule).
		std::optional<glm::quat> NormalizedRotation(const glm::quat& rotation)
		{
			const float length = glm::length(rotation);
			if (!std::isfinite(length) || length < 1e-6f)
				return std::nullopt;
			return rotation / length;
		}

		// Translation, rotation (normalized) and scale of a node or joint; an error for non-finite values.
		Result<void> ReadTransform(const ufbx_transform& transform, float importScale, glm::vec3& translation, glm::quat& rotation, glm::vec3& scale)
		{
			translation = ToVec3(transform.translation) * importScale;
			scale = ToVec3(transform.scale);
			const std::optional<glm::quat> normalized = NormalizedRotation(ToQuat(transform.rotation));
			if (!IsFinite(translation) || !IsFinite(scale) || !normalized)
				return Error("its transform is not finite");
			rotation = *normalized;
			return {};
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

		void MarkTexture(FbxScene& scene, const ufbx_material_map& map, TextureUse use)
		{
			if (!map.texture)
				return;
			// A texture in several slots: colour keeps its first use, a normal map stays one when a colour
			// slot shows it too, and data shared between slots is plain linear (also occlusion used anywhere
			// else: one channel would lose what the other slot reads).
			TextureUse& current = scene.Textures[map.texture->typed_id];
			if (current == TextureUse::Unused)
				current = use;
			else if (current == use || current == TextureUse::Color || (current == TextureUse::Normal && use == TextureUse::Color))
				return;
			else
				current = TextureUse::Linear;
		}

		Result<Ref<FbxScene>> LoadScene(ImportContext& context, const FbxSettings& settings)
		{
			MP_PROFILE_FUNCTION();

			const std::string cacheKey = fmt::format("FBX:{}:{}", FileSystem::ToUTF8(context.SourcePath), settings.FlipFacing);
			if (context.Cache)
			{
				if (Ref<FbxScene> cached = context.Cache->Find<FbxScene>(cacheKey))
				{
					for (const ImportFileRecord& file : cached->Files)
						context.RecordFile(file);
					return cached;
				}
			}

			Result<ScopedBuffer> bytes = context.ReadFile(context.SourcePath);
			if (bytes.IsError())
				return Error(bytes.GetError());
			if (bytes->Size() > MaxFileSize)
				return Error("the file is larger than {} MiB", MaxFileSize >> 20);

			ufbx_load_opts options = {};
			// The engine's frame (glTF's): right-handed, +Y up, the file's front towards +Z, or towards -Z
			// for files whose content faces away from their declared front (FlipFacing: a turn about +Y).
			options.target_axes = ufbx_axes_right_handed_y_up;
			if (settings.FlipFacing)
			{
				options.target_axes.right = UFBX_COORDINATE_AXIS_NEGATIVE_X;
				options.target_axes.front = UFBX_COORDINATE_AXIS_NEGATIVE_Z;
			}
			options.target_unit_meters = 1.0;
			options.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
			options.generate_missing_normals = true;
			options.clean_skin_weights = true;
			options.load_external_files = false; // textures are read below, inside the project only
			options.temp_allocator.memory_limit = MaxLoadTempMemory;
			options.result_allocator.memory_limit = MaxLoadResultMemory;
			ufbx_error error = {};
			ufbx_scene* loaded = ufbx_load_memory(bytes->Data(), bytes->Size(), &options, &error);
			if (!loaded)
				return Error("not a readable FBX file: {}", ToString(error.description));

			Ref<FbxScene> scene = CreateRef<FbxScene>();
			scene->Scene = loaded;
			scene->Files = context.FilesRead;
			const ufbx_scene& data = *loaded;
			if (data.nodes.count > MaxNodes)
				return Error("{} nodes exceed the limit of {}", data.nodes.count, MaxNodes);

			// Depth first from the root's children, without recursion.
			scene->ModelIndex.assign(data.nodes.count, -1);
			scene->Depth.assign(data.nodes.count, 0);
			std::vector<std::pair<const ufbx_node*, uint32_t>> stack;
			for (size_t i = data.root_node->children.count; i > 0; i--)
				stack.emplace_back(data.root_node->children.data[i - 1], 1u);
			while (!stack.empty())
			{
				const auto [node, depth] = stack.back();
				stack.pop_back();
				if (scene->ModelIndex[node->typed_id] >= 0 || depth > MaxPathDepth)
					continue;
				scene->ModelIndex[node->typed_id] = static_cast<int32_t>(scene->Order.size());
				scene->Depth[node->typed_id] = depth;
				scene->Order.push_back(node);
				for (size_t c = node->children.count; c > 0; c--)
					stack.emplace_back(node->children.data[c - 1], depth + 1);
			}

			scene->Textures.assign(data.textures.count, TextureUse::Unused);
			for (size_t m = 0; m < data.materials.count; m++)
			{
				const ufbx_material_pbr_maps& pbr = data.materials.data[m]->pbr;
				MarkTexture(*scene, pbr.base_color, TextureUse::Color);
				MarkTexture(*scene, pbr.emission_color, TextureUse::Color);
				MarkTexture(*scene, pbr.normal_map, TextureUse::Normal);
				MarkTexture(*scene, pbr.ambient_occlusion, TextureUse::Occlusion);
			}

			if (context.Cache)
				context.Cache->Store(cacheKey, scene);
			return scene;
		}

		// Node names from the top-level node down to `node` (the path animation channels use).
		std::vector<std::string> NodePath(const FbxScene& scene, const ufbx_node* node)
		{
			const uint32_t depth = scene.Depth[node->typed_id];
			if (depth == 0)
				return {};
			std::vector<std::string> path(depth);
			for (uint32_t level = depth; level > 0 && node && node != scene.Scene->root_node; level--)
			{
				path[level - 1] = ObjectName(node->name, "Node", node->typed_id);
				node = node->parent;
			}
			return path;
		}

		// --- Meshes ----------------------------------------------------------------------------------

		struct CornerKey
		{
			uint32_t Position = 0;
			uint32_t Normal = 0;
			uint32_t UV = 0;
			uint32_t Color = 0;

			bool operator==(const CornerKey&) const = default;
		};

		struct CornerKeyHash
		{
			size_t operator()(const CornerKey& key) const
			{
				uint64_t hash = key.Position;
				hash = hash * 0x9E3779B97F4A7C15ull + key.Normal;
				hash = hash * 0x9E3779B97F4A7C15ull + key.UV;
				hash = hash * 0x9E3779B97F4A7C15ull + key.Color;
				return static_cast<size_t>(hash ^ (hash >> 29));
			}
		};

		// The four strongest influences of a control point, renormalized; joint 0 with weight 1 when none.
		void ReadInfluences(const ufbx_skin_deformer& skin, uint32_t vertex, glm::u16vec4& joints, glm::vec4& weights)
		{
			joints = glm::u16vec4(0);
			weights = glm::vec4(0.0f);
			if (vertex >= skin.vertices.count)
			{
				weights.x = 1.0f;
				return;
			}
			const ufbx_skin_vertex& source = skin.vertices.data[vertex];
			std::array<std::pair<float, uint32_t>, 4> strongest = {};
			for (uint32_t i = 0; i < source.num_weights && source.weight_begin + i < skin.weights.count; i++)
			{
				const ufbx_skin_weight& weight = skin.weights.data[source.weight_begin + i];
				const float value = ToFloat(weight.weight);
				if (!(value > 0.0f) || weight.cluster_index >= skin.clusters.count)
					continue;
				auto weakest = std::min_element(strongest.begin(), strongest.end());
				if (value > weakest->first)
					*weakest = { value, weight.cluster_index };
			}
			float sum = 0.0f;
			for (const auto& [value, cluster] : strongest)
				sum += value;
			if (sum <= 0.0f)
			{
				weights.x = 1.0f;
				return;
			}
			for (int i = 0; i < 4; i++)
			{
				joints[i] = static_cast<uint16_t>(strongest[i].second);
				weights[i] = strongest[i].first / sum;
			}
		}

		Result<Ref<Asset>> ImportMesh(ImportContext& context, const FbxScene& scene, const FbxSettings& settings, const ModelMeshSettings::MeshKey& key)
		{
			MP_PROFILE_FUNCTION();

			const size_t index = key.Mesh;
			const ufbx_scene& fbx = *scene.Scene;
			if (index >= fbx.meshes.count)
				return Error("mesh {} does not exist", index);
			const ufbx_mesh& mesh = *fbx.meshes.data[index];
			const std::string name = mesh.name.length > 0 ? ToString(mesh.name) : (mesh.instances.count > 0 ? ObjectName(mesh.instances.data[0]->name, "Mesh", index) : fmt::format("Mesh{}", index));
			if (mesh.num_indices > MaxIndices || mesh.num_vertices > MaxVertices || mesh.num_triangles > MaxIndices / 3)
				return Error("mesh \"{}\" is larger than the limits ({} vertices, {} triangles)", name, MaxVertices, MaxIndices / 3);
			if (!mesh.vertex_position.exists)
				return Error("mesh \"{}\" has no positions", name);

			const ufbx_skin_deformer* skin = settings.ImportSkins && mesh.skin_deformers.count > 0 ? mesh.skin_deformers.data[0] : nullptr;
			if (skin && skin->clusters.count > Skeleton::MaxJoints)
				return Error("mesh \"{}\" is skinned to {} joints, more than {}", name, skin->clusters.count, Skeleton::MaxJoints);
			// Skinned vertices move into the model's space at bind time (the joints' inverse bind matrices
			// start there, as in glTF); the others into their node's space, which the node transform places.
			glm::mat4 toNode(1.0f);
			if (skin && skin->clusters.count > 0)
				toNode = ToMat4(skin->clusters.data[0]->geometry_to_world);
			else if (skin && mesh.instances.count > 0)
				toNode = ToMat4(mesh.instances.data[0]->geometry_to_world);
			else if (mesh.instances.count > 0)
				toNode = ToMat4(mesh.instances.data[0]->geometry_to_node);
			const glm::mat3 normalMatrix = glm::inverseTranspose(glm::mat3(toNode));

			// One submesh per material part (a part with no faces stays, so slots line up with materials).
			std::vector<std::vector<uint32_t>> parts;
			if (mesh.material_parts.count > 0)
			{
				for (size_t p = 0; p < mesh.material_parts.count; p++)
				{
					const ufbx_mesh_part& part = mesh.material_parts.data[p];
					parts.emplace_back(part.face_indices.data, part.face_indices.data + part.face_indices.count);
				}
			}
			else
			{
				std::vector<uint32_t>& all = parts.emplace_back(mesh.num_faces);
				std::iota(all.begin(), all.end(), 0u);
			}

			MeshData data;
			std::vector<uint32_t> triangle(std::max<size_t>(mesh.max_face_triangles, 1) * 3);
			for (size_t p = 0; p < parts.size(); p++)
			{
				if (context.IsCancelled())
					return Error("the import was cancelled");
				MeshData part;
				std::unordered_map<CornerKey, uint32_t, CornerKeyHash> welded;
				for (uint32_t faceIndex : parts[p])
				{
					if (faceIndex >= mesh.faces.count)
						continue;
					const ufbx_face face = mesh.faces.data[faceIndex];
					if (face.num_indices < 3)
						continue;
					const uint32_t triangles = ufbx_triangulate_face(triangle.data(), triangle.size(), &mesh, face);
					for (uint32_t t = 0; t < triangles * 3; t++)
					{
						const uint32_t corner = triangle[mesh.reversed_winding ? t - t % 3 + 2 - t % 3 : t];
						CornerKey cornerKey;
						cornerKey.Position = mesh.vertex_position.indices.data[corner];
						cornerKey.Normal = mesh.vertex_normal.exists ? mesh.vertex_normal.indices.data[corner] : 0;
						cornerKey.UV = mesh.vertex_uv.exists ? mesh.vertex_uv.indices.data[corner] : 0;
						cornerKey.Color = mesh.vertex_color.exists ? mesh.vertex_color.indices.data[corner] : 0;
						const auto [found, inserted] = welded.try_emplace(cornerKey, static_cast<uint32_t>(part.Positions.size()));
						if (inserted)
						{
							const glm::vec3 position = glm::vec3(toNode * glm::vec4(ToVec3(mesh.vertex_position.values.data[cornerKey.Position]), 1.0f)) * settings.ImportScale;
							if (!IsFinite(position))
								return Error("mesh \"{}\" has a position that is not finite", name);
							part.Positions.push_back(position);
							glm::vec3 normal = mesh.vertex_normal.exists ? normalMatrix * ToVec3(mesh.vertex_normal.values.data[cornerKey.Normal]) : glm::vec3(0.0f, 1.0f, 0.0f);
							const float length = glm::length(normal);
							part.Normals.push_back(std::isfinite(length) && length > 1e-12f ? normal / length : glm::vec3(0.0f, 1.0f, 0.0f));
							if (mesh.vertex_uv.exists)
							{
								// FBX UVs start at the bottom-left, the engine's (glTF's) at the top-left.
								const ufbx_vec2 uv = mesh.vertex_uv.values.data[cornerKey.UV];
								const glm::vec2 value(ToFloat(uv.x), 1.0f - ToFloat(uv.y));
								if (!std::isfinite(value.x) || !std::isfinite(value.y))
									return Error("mesh \"{}\" has a texture coordinate that is not finite", name);
								part.UV0.push_back(value);
							}
							if (mesh.vertex_color.exists)
							{
								const ufbx_vec4 color = mesh.vertex_color.values.data[cornerKey.Color];
								const glm::vec4 value(ToFloat(color.x), ToFloat(color.y), ToFloat(color.z), ToFloat(color.w));
								if (!IsFinite(value))
									return Error("mesh \"{}\" has a vertex colour that is not finite", name);
								part.Colors.push_back(value);
							}
							if (skin)
							{
								glm::u16vec4 joints;
								glm::vec4 weights;
								ReadInfluences(*skin, mesh.vertex_indices.data[corner], joints, weights);
								part.Joints.push_back(joints);
								part.Weights.push_back(weights);
							}
							if (data.Positions.size() + part.Positions.size() > MaxVertices)
								return Error("mesh \"{}\" has more than {} vertices", name, MaxVertices);
						}
						part.Indices.push_back(found->second);
					}
				}

				part.FillMissingAttributes();
				if (!part.Indices.empty() && mesh.vertex_uv.exists)
				{
					if (Result<void> tangents = TangentGenerator::GenerateMikkTSpace(part); tangents.IsError())
						context.Warn("mesh \"{}\" part {}: {}; tangents follow the normals instead", name, p, tangents.GetError());
				}
				else if (!part.Indices.empty())
					TangentGenerator::GenerateFromNormals(part);

				Submesh submesh;
				submesh.IndexOffset = static_cast<uint32_t>(data.Indices.size());
				submesh.IndexCount = static_cast<uint32_t>(part.Indices.size());
				submesh.BaseVertex = static_cast<uint32_t>(data.Positions.size());
				submesh.VertexCount = part.GetVertexCount();
				const ufbx_material* material = p < mesh.materials.count ? mesh.materials.data[p] : nullptr;
				submesh.DefaultMaterial = settings.ImportMaterials && material ? FindHandle(context.SubAssets, fmt::format("Material{}", material->typed_id)) : AssetHandle(0);
				submesh.Name = material ? ObjectName(material->name, "Material", material->typed_id) : name;
				data.Positions.insert(data.Positions.end(), part.Positions.begin(), part.Positions.end());
				data.Normals.insert(data.Normals.end(), part.Normals.begin(), part.Normals.end());
				data.Tangents.insert(data.Tangents.end(), part.Tangents.begin(), part.Tangents.end());
				data.UV0.insert(data.UV0.end(), part.UV0.begin(), part.UV0.end());
				data.UV1.insert(data.UV1.end(), part.UV1.begin(), part.UV1.end());
				data.Colors.insert(data.Colors.end(), part.Colors.begin(), part.Colors.end());
				data.Joints.insert(data.Joints.end(), part.Joints.begin(), part.Joints.end());
				data.Weights.insert(data.Weights.end(), part.Weights.begin(), part.Weights.end());
				data.Indices.insert(data.Indices.end(), part.Indices.begin(), part.Indices.end());
				data.Submeshes.push_back(std::move(submesh));
			}

			data.ComputeBounds();
			if (data.IsSkinned())
				data.ComputeJointBounds();
			data = settings.Meshes.Reduce(std::move(data), key.Level, name, context);
			if (Result<void> valid = data.Validate(); valid.IsError())
				return Error("mesh \"{}\" is invalid: {}", name, valid.GetError());
			return std::static_pointer_cast<Asset>(CreateRef<StaticMesh>(std::move(data), name));
		}

		// --- Skeletons and animations ------------------------------------------------------------------

		// The cluster of `skin` whose bone is `node`, or -1.
		int32_t FindCluster(const ufbx_skin_deformer& skin, const ufbx_node* node)
		{
			for (size_t c = 0; c < skin.clusters.count; c++)
			{
				if (skin.clusters.data[c]->bone_node == node)
					return static_cast<int32_t>(c);
			}
			return -1;
		}

		Result<Ref<Asset>> ImportSkeleton(const FbxScene& scene, const FbxSettings& settings, size_t index)
		{
			const ufbx_scene& data = *scene.Scene;
			if (index >= data.skin_deformers.count)
				return Error("skeleton {} does not exist", index);
			const ufbx_skin_deformer& skin = *data.skin_deformers.data[index];
			if (skin.clusters.count > Skeleton::MaxJoints)
				return Error("skin {} has {} joints, more than {}", index, skin.clusters.count, Skeleton::MaxJoints);
			std::vector<SkeletonJoint> joints(skin.clusters.count);
			for (size_t c = 0; c < skin.clusters.count; c++)
			{
				const ufbx_skin_cluster& cluster = *skin.clusters.data[c];
				SkeletonJoint& joint = joints[c];
				const ufbx_node* bone = cluster.bone_node;
				joint.Name = bone ? ObjectName(bone->name, "Joint", c) : fmt::format("Joint{}", c);
				// The nearest ancestor that is a joint of this skin (cycles are impossible: parents form a tree).
				for (const ufbx_node* parent = bone ? bone->parent : nullptr; parent && joint.Parent < 0; parent = parent->parent)
					joint.Parent = FindCluster(skin, parent);
				if (bone)
				{
					if (Result<void> read = ReadTransform(bone->local_transform, settings.ImportScale, joint.Translation, joint.Rotation, joint.Scale); read.IsError())
						return Error("joint \"{}\": {}", joint.Name, read.GetError());
				}
				// Model space (the skinned vertices' space) to the joint at bind time; a singular bind matrix
				// has no inverse.
				const glm::mat4 bind = ToMat4(cluster.bind_to_world);
				const float determinant = glm::determinant(bind);
				if (!std::isfinite(determinant) || std::abs(determinant) < 1e-12f)
					return Error("joint \"{}\" has a singular or non-finite bind matrix", joint.Name);
				joint.InverseBindMatrix = glm::inverse(bind);
				joint.InverseBindMatrix[3] = glm::vec4(glm::vec3(joint.InverseBindMatrix[3]) * settings.ImportScale, 1.0f);
				for (int column = 0; column < 4; column++)
				{
					if (!IsFinite(joint.InverseBindMatrix[column]))
						return Error("joint \"{}\" has a non-finite inverse bind matrix", joint.Name);
				}
			}
			return std::static_pointer_cast<Asset>(CreateRef<Skeleton>(std::move(joints), skin.name.length > 0 ? ToString(skin.name) : fmt::format("Skeleton{}", index)));
		}

		// The node whose motion is root motion: the RootMotionNode setting, else the top-most joint of the
		// first skin.
		const ufbx_node* FindRootMotionNode(const FbxScene& scene, const FbxSettings& settings)
		{
			const ufbx_scene& data = *scene.Scene;
			if (!settings.RootMotionNode.empty())
			{
				for (const ufbx_node* node : scene.Order)
				{
					if (ToString(node->name) == settings.RootMotionNode)
						return node;
				}
				return nullptr;
			}
			if (data.skin_deformers.count == 0)
				return nullptr;
			const ufbx_skin_deformer& skin = *data.skin_deformers.data[0];
			const ufbx_node* best = nullptr;
			for (size_t c = 0; c < skin.clusters.count; c++)
			{
				const ufbx_node* bone = skin.clusters.data[c]->bone_node;
				if (bone && (!best || scene.Depth[bone->typed_id] < scene.Depth[best->typed_id]))
					best = bone;
			}
			return best;
		}

		template<typename Key, typename Convert>
		AnimationChannel MakeChannel(std::vector<std::string> path, AnimationProperty property, const Key* keys, size_t count, Convert convert)
		{
			AnimationChannel channel;
			channel.TargetPath = std::move(path);
			channel.Property = property;
			channel.Interpolation = AnimationInterpolation::Linear;
			for (size_t k = 0; k < count; k++)
			{
				const float time = ToFloat(std::max(keys[k].time, 0.0));
				// Strictly increasing, finite times (bakes can repeat a time at steps).
				if (!std::isfinite(time) || (!channel.Times.empty() && time <= channel.Times.back()))
					continue;
				channel.Times.push_back(time);
				channel.Values.push_back(convert(keys[k].value));
			}
			return channel;
		}

		Result<Ref<Asset>> ImportAnimation(ImportContext& context, const FbxScene& scene, const FbxSettings& settings, size_t index)
		{
			MP_PROFILE_FUNCTION();

			const ufbx_scene& data = *scene.Scene;
			if (index >= data.anim_stacks.count)
				return Error("animation {} does not exist", index);
			const ufbx_anim_stack& stack = *data.anim_stacks.data[index];
			const std::string name = ObjectName(stack.name, "Animation", index);

			ufbx_bake_opts options = {};
			options.resample_rate = settings.SampleRate;
			options.trim_start_time = true;
			options.temp_allocator.memory_limit = MaxBakeMemory;
			options.result_allocator.memory_limit = MaxBakeMemory;
			ufbx_error error = {};
			std::unique_ptr<ufbx_baked_anim, decltype(&ufbx_free_baked_anim)> baked(ufbx_bake_anim(&data, stack.anim, &options, &error), &ufbx_free_baked_anim);
			if (!baked)
				return Error("animation \"{}\" cannot be baked: {}", name, ToString(error.description));

			const ufbx_node* rootMotion = FindRootMotionNode(scene, settings);
			int32_t rootTranslation = AnimationClip::NoChannel;
			int32_t rootRotation = AnimationClip::NoChannel;
			std::vector<AnimationChannel> channels;
			size_t keys = 0;
			for (size_t n = 0; n < baked->nodes.count; n++)
			{
				if (context.IsCancelled())
					return Error("the import was cancelled");
				const ufbx_baked_node& source = baked->nodes.data[n];
				if (source.typed_id >= data.nodes.count)
					continue;
				const ufbx_node* node = data.nodes.data[source.typed_id];
				std::vector<std::string> path = NodePath(scene, node);
				if (path.empty())
					continue;
				keys += source.translation_keys.count + source.rotation_keys.count + source.scale_keys.count;
				if (keys > MaxClipKeys)
					return Error("animation \"{}\" has more than {} keys", name, MaxClipKeys);
				const float scale = settings.ImportScale;
				AnimationChannel translation = MakeChannel(path, AnimationProperty::Translation, source.translation_keys.data, source.translation_keys.count, [scale](const ufbx_vec3& value) { return glm::vec4(ToVec3(value) * scale, 0.0f); });
				AnimationChannel rotation = MakeChannel(path, AnimationProperty::Rotation, source.rotation_keys.data, source.rotation_keys.count, [](const ufbx_quat& value) {
					const glm::quat q = ToQuat(value);
					return glm::vec4(q.x, q.y, q.z, q.w);
				});
				AnimationChannel scaling = MakeChannel(std::move(path), AnimationProperty::Scale, source.scale_keys.data, source.scale_keys.count, [](const ufbx_vec3& value) { return glm::vec4(ToVec3(value), 0.0f); });
				if (!translation.Times.empty())
				{
					if (node == rootMotion)
						rootTranslation = static_cast<int32_t>(channels.size());
					channels.push_back(std::move(translation));
				}
				if (!rotation.Times.empty())
				{
					if (node == rootMotion)
						rootRotation = static_cast<int32_t>(channels.size());
					channels.push_back(std::move(rotation));
				}
				if (!scaling.Times.empty())
					channels.push_back(std::move(scaling));
			}
			// Keys as the glTF importer accepts them: finite values, unit rotations.
			for (AnimationChannel& channel : channels)
			{
				for (glm::vec4& value : channel.Values)
				{
					if (!IsFinite(value))
						return Error("animation \"{}\" has non-finite key values (node \"{}\")", name, channel.TargetPath.back());
					if (channel.Property == AnimationProperty::Rotation)
					{
						const std::optional<glm::quat> rotation = NormalizedRotation(glm::quat(value.w, value.x, value.y, value.z));
						if (!rotation)
							return Error("animation \"{}\" has a zero rotation key (node \"{}\")", name, channel.TargetPath.back());
						value = glm::vec4(rotation->x, rotation->y, rotation->z, rotation->w);
					}
				}
			}
			if (channels.empty())
				return Error("animation \"{}\" animates no node of the model", name);

			if (rootMotion && rootTranslation != AnimationClip::NoChannel)
			{
				const glm::mat3 parentToModel = rootMotion->parent ? glm::mat3(ToMat4(rootMotion->parent->node_to_world)) : glm::mat3(1.0f);
				settings.RootMotion.Apply(channels[static_cast<size_t>(rootTranslation)], parentToModel, ToVec3(rootMotion->local_transform.translation) * settings.ImportScale);
			}
			Ref<AnimationClip> clip = CreateRef<AnimationClip>(std::move(channels), name);
			if (rootMotion)
			{
				std::vector<std::string> rootPath = NodePath(scene, rootMotion);
				if (!rootPath.empty())
					clip->SetRootMotion(std::move(rootPath), rootTranslation, rootRotation);
			}
			return std::static_pointer_cast<Asset>(clip);
		}

		// --- Materials and textures --------------------------------------------------------------------

		AssetHandle TextureHandle(const ImportContext& context, const ufbx_material_map& map)
		{
			return map.texture ? FindHandle(context.SubAssets, fmt::format("Texture{}", map.texture->typed_id)) : AssetHandle(0);
		}

		Result<Ref<Asset>> ImportMaterial(ImportContext& context, const FbxScene& scene, size_t index)
		{
			const ufbx_scene& data = *scene.Scene;
			if (index >= data.materials.count)
				return Error("material {} does not exist", index);
			const ufbx_material& material = *data.materials.data[index];
			const ufbx_material_pbr_maps& pbr = material.pbr;
			MaterialProperties properties;
			// FBX colours are what the authoring tool shows: sRGB, like the engine's material colours.
			if (pbr.base_color.has_value)
			{
				const float factor = pbr.base_factor.has_value ? ToFloatOr(pbr.base_factor.value_real, 1.0f) : 1.0f;
				const glm::vec3 color = ToVec3(pbr.base_color.value_vec3) * factor;
				if (IsFinite(color))
					properties.BaseColor = glm::vec4(glm::clamp(color, glm::vec3(0.0f), glm::vec3(1.0f)), 1.0f);
			}
			if (pbr.opacity.has_value && pbr.opacity.value_real < 0.999)
			{
				properties.BaseColor.a = std::clamp(ToFloatOr(pbr.opacity.value_real, 1.0f), 0.0f, 1.0f);
				properties.AlphaMode = MaterialAlphaMode::Blend;
			}
			if (pbr.metalness.has_value)
				properties.Metallic = std::clamp(ToFloatOr(pbr.metalness.value_real, properties.Metallic), 0.0f, 1.0f);
			if (pbr.roughness.has_value)
				properties.Roughness = std::clamp(ToFloatOr(pbr.roughness.value_real, properties.Roughness), 0.0f, 1.0f);
			if (pbr.emission_color.has_value)
			{
				const float factor = pbr.emission_factor.has_value ? ToFloatOr(pbr.emission_factor.value_real, 1.0f) : 1.0f;
				const glm::vec3 emission = ToVec3(pbr.emission_color.value_vec3);
				if (IsFinite(emission))
					properties.Emissive = glm::clamp(emission, glm::vec3(0.0f), glm::vec3(1.0f));
				properties.EmissiveIntensity = std::max(factor, 0.0f);
			}
			properties.BaseColorMap = TextureHandle(context, pbr.base_color);
			properties.NormalMap = TextureHandle(context, pbr.normal_map);
			properties.EmissiveMap = TextureHandle(context, pbr.emission_color);
			properties.OcclusionMap = TextureHandle(context, pbr.ambient_occlusion);
			if (pbr.roughness.texture || pbr.metalness.texture)
				context.Info("material \"{}\": separate roughness and metalness maps are not imported (the engine packs them in one texture)", ObjectName(material.name, "Material", index));
			return std::static_pointer_cast<Asset>(CreateRef<Material>(properties, ObjectName(material.name, "Material", index)));
		}

		// A path from the file with '/' separators. ufbx converts separators in `filename` only; an FBX
		// written on Windows keeps "Textures\Wood.png" in RelativeFilename and FileName, which POSIX would
		// read as one name with a backslash in it.
		std::string ToGenericPath(const ufbx_string& text)
		{
			std::string path = ToString(text);
			std::replace(path.begin(), path.end(), '\\', '/');
			return path;
		}

		// "C:/..." or "C:": absolute on Windows, a relative name elsewhere; absolute everywhere here.
		bool IsDrivePath(std::string_view path)
		{
			return path.size() >= 2 && path[1] == ':' && std::isalpha(static_cast<unsigned char>(path[0]));
		}

		// The texture's bytes: embedded content, else a file next to the model (or below its folder).
		Result<ScopedBuffer> ReadTexture(ImportContext& context, const ufbx_texture& texture)
		{
			if (texture.content.size > 0)
				return ScopedBuffer::Copy(texture.content.data, texture.content.size);
			const std::filesystem::path folder = context.SourcePath.parent_path();
			std::vector<std::filesystem::path> candidates;
			for (const ufbx_string* name : { &texture.relative_filename, &texture.filename })
			{
				const std::string generic = ToGenericPath(*name);
				const std::filesystem::path path = FileSystem::FromUTF8(generic);
				if (!generic.empty() && !path.has_root_path() && !IsDrivePath(generic))
					candidates.push_back((folder / path).lexically_normal());
			}
			// The file name after the last separator of either kind ("C:\Art\Wood.png" on any OS).
			const std::string absolute = ToGenericPath(texture.absolute_filename);
			if (const std::string name = absolute.substr(absolute.find_last_of('/') + 1); !name.empty() && name != "." && name != "..")
				candidates.push_back(folder / FileSystem::FromUTF8(name));
			for (const std::filesystem::path& candidate : candidates)
			{
				if (!context.IsPathAllowed(candidate))
					continue;
				if (VirtualFileSystem::Exists(candidate))
					return context.ReadFile(candidate);
				// A file put there later takes precedence: the import is stale then.
				context.RecordMissing(candidate);
			}
			return Error("the image '{}' was not found next to the model", ToString(texture.filename));
		}

		Result<Ref<Asset>> ImportTexture(ImportContext& context, const FbxScene& scene, const FbxSettings& settings, size_t index)
		{
			const ufbx_scene& data = *scene.Scene;
			if (index >= data.textures.count)
				return Error("texture {} does not exist", index);
			const ufbx_texture& texture = *data.textures.data[index];
			Result<ScopedBuffer> bytes = ReadTexture(context, texture);
			if (bytes.IsError())
				return Error("texture {}: {}", index, bytes.GetError());
			Result<DecodedImage> image = ImageDecoding::Decode(bytes->GetSpan());
			if (image.IsError())
				return Error("texture {}: {}", index, image.GetError());
			TextureImportOptions options;
			switch (scene.Textures[index])
			{
				case TextureUse::Normal: options.Usage = TextureUsage::Normal; break;
				case TextureUse::Linear: options.Usage = TextureUsage::Linear; break;
				case TextureUse::Occlusion:
					options.Usage = TextureUsage::Linear;
					options.RedChannelOnly = true;
					break;
				default: options.Usage = TextureUsage::Color; break;
			}
			options.MaxSize = settings.TextureMaxSize;
			options.Anisotropy = settings.TextureAnisotropy;
			options.Compression = settings.TextureCompression;
			Result<Ref<Texture2D>> created = ImageDecoding::CreateTexture(*image, options, context.Cancelled);
			if (created.IsError())
				return Error("texture {}: {}", index, created.GetError());
			return std::static_pointer_cast<Asset>(*created);
		}

		// --- Model -------------------------------------------------------------------------------------

		Result<Ref<Asset>> ImportModel(ImportContext& context, const FbxScene& scene, const FbxSettings& settings)
		{
			const ufbx_scene& data = *scene.Scene;
			ModelDescription description;
			description.Nodes.resize(scene.Order.size());
			for (size_t i = 0; i < scene.Order.size(); i++)
			{
				const ufbx_node* source = scene.Order[i];
				ModelNode& node = description.Nodes[i];
				node.Name = ObjectName(source->name, "Node", source->typed_id);
				node.Parent = source->parent ? scene.ModelIndex[source->parent->typed_id] : -1;
				if (node.Parent >= 0)
					description.Nodes[static_cast<size_t>(node.Parent)].Children.push_back(static_cast<uint32_t>(i));
				else
					description.Roots.push_back(static_cast<uint32_t>(i));
				if (Result<void> read = ReadTransform(source->local_transform, settings.ImportScale, node.Translation, node.Rotation, node.Scale); read.IsError())
					return Error("node \"{}\": {}", node.Name, read.GetError());
				if (const ufbx_mesh* mesh = source->mesh)
				{
					node.Mesh = FindHandle(context.SubAssets, ModelMeshSettings::MakeKey(mesh->typed_id));
					node.LODMeshes = settings.Meshes.FindLevels(context.SubAssets, mesh->typed_id);
					const size_t slots = std::max<size_t>(mesh->material_parts.count, 1);
					for (size_t slot = 0; slot < slots; slot++)
					{
						const ufbx_material* material = slot < source->materials.count ? source->materials.data[slot] : (slot < mesh->materials.count ? mesh->materials.data[slot] : nullptr);
						node.Materials.push_back(settings.ImportMaterials && material ? FindHandle(context.SubAssets, fmt::format("Material{}", material->typed_id)) : AssetHandle(0));
					}
					if (settings.ImportSkins && mesh->skin_deformers.count > 0)
						node.Skin = static_cast<int32_t>(mesh->skin_deformers.data[0]->typed_id);
				}
			}
			if (settings.ImportSkins)
			{
				for (size_t s = 0; s < data.skin_deformers.count; s++)
				{
					const ufbx_skin_deformer& skin = *data.skin_deformers.data[s];
					ModelSkin& modelSkin = description.Skins.emplace_back();
					modelSkin.Skeleton = FindHandle(context.SubAssets, fmt::format("Skeleton{}", s));
					for (size_t c = 0; c < skin.clusters.count; c++)
					{
						const ufbx_node* bone = skin.clusters.data[c]->bone_node;
						modelSkin.JointNodes.push_back(bone ? scene.ModelIndex[bone->typed_id] : -1);
					}
				}
			}
			if (settings.ImportAnimations)
			{
				for (size_t a = 0; a < data.anim_stacks.count; a++)
					description.Animations.push_back(FindHandle(context.SubAssets, fmt::format("Animation{}", a)));
			}
			const double meters = data.settings.unit_meters;
			context.Info("{} nodes, {} meshes, {} materials, {} skins, {} animations (file units: {} m, converted to metres, +Y up)", description.Nodes.size(), data.meshes.count, data.materials.count, data.skin_deformers.count,
				data.anim_stacks.count, meters);
			return std::static_pointer_cast<Asset>(CreateRef<Model>(std::move(description), AssetPath::GetStem(context.AssetPath)));
		}

		// "Mesh12" -> 12 for `kind` "Mesh"; nullopt for anything else.
		std::optional<size_t> ParseKeyIndex(std::string_view key, std::string_view kind)
		{
			if (!key.starts_with(kind) || key.size() == kind.size())
				return std::nullopt;
			const std::string_view digits = key.substr(kind.size());
			size_t index = 0;
			const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), index);
			if (error != std::errc() || end != digits.data() + digits.size() || (digits.size() > 1 && digits[0] == '0'))
				return std::nullopt;
			return index;
		}

	}

	const ImportSettingsSchema& FbxImporter::GetSettingsSchema() const
	{
		static const ImportSettingsSchema s_Schema = [] {
			ImportSettingsSchema schema;
			schema.push_back(ImportSettingInfo::MakeFloat("ImportScale", 1.0, 1e-4, 1e4, "Scales positions and node translations (after the conversion to metres)"));
			schema.push_back(ImportSettingInfo::MakeBool("FlipFacing", false,
				"Turn the model 180 degrees about +Y: for files whose characters face away from their declared front (as Blender exports for Unity often do)"));
			schema.push_back(ImportSettingInfo::MakeBool("ImportMaterials", true, "Import materials and their textures (otherwise meshes use the default material)"));
			schema.push_back(ImportSettingInfo::MakeBool("ImportSkins", true, "Import skins: skeletons and skinned meshes (otherwise skinned meshes import as static meshes)"));
			schema.push_back(ImportSettingInfo::MakeBool("ImportAnimations", true, "Import animation clips (every take, baked to linear keys)"));
			schema.push_back(ImportSettingInfo::MakeString("RootMotionNode", "", "Node whose motion is the clips' root motion (empty: the root joint of the first skin)"));
			RootMotionSettings::AddToSchema(schema);
			schema.push_back(ImportSettingInfo::MakeInt("AnimationSampleRate", 30, 1, 240, "Keys per second of the baked clips"));
			ImportSettingInfo maxSize = ImportSettingInfo::MakeInt("TextureMaxSize", 8192, 32, 16384, "Larger textures are downsampled");
			maxSize.PowerOfTwo = true;
			schema.push_back(std::move(maxSize));
			schema.push_back(ImportSettingInfo::MakeInt("TextureAnisotropy", 8, 1, 16, "Anisotropic filtering of the textures"));
			schema.push_back(ImportSettingInfo::MakeChoice("TextureCompression", std::string(ImportDefaults::ProjectChoice), { std::string(ImportDefaults::ProjectChoice), "None", "Fast", "Normal", "High" }, "Block compression of the textures (BC7 colour and data, BC5 normal maps). Project: the project's own choice (Project Settings, Assets)"));
			ModelMeshSettings::AddToSchema(schema);
			return schema;
		}();
		return s_Schema;
	}

	void FbxImporter::ApplyDefaults(ImportSettings& settings, const ImportDefaults& defaults) const
	{
		defaults.ApplyToTextures(settings, "TextureCompression", "TextureMaxSize", true);
	}

	Result<void> FbxImporter::UpdateSubAssets(ImportContext& context) const
	{
		MP_PROFILE_FUNCTION();

		const FbxSettings settings = FbxSettings::From(context.Settings);
		Result<Ref<FbxScene>> loaded = LoadScene(context, settings);
		if (loaded.IsError())
			return Error(loaded.GetError());
		const FbxScene& scene = **loaded;
		const ufbx_scene& data = *scene.Scene;

		std::vector<SubAssetEntry> entries;
		for (size_t i = 0; i < data.meshes.count; i++)
		{
			const ufbx_mesh& mesh = *data.meshes.data[i];
			const std::string name = mesh.name.length > 0 ? ToString(mesh.name) : (mesh.instances.count > 0 ? ObjectName(mesh.instances.data[0]->name, "Mesh", i) : fmt::format("Mesh{}", i));
			settings.Meshes.AddEntries(entries, i, name);
		}
		if (settings.ImportMaterials)
		{
			for (size_t i = 0; i < data.materials.count; i++)
				entries.push_back({ fmt::format("Material{}", i), ObjectName(data.materials.data[i]->name, "Material", i), AssetType::Material, 0 });
			for (size_t i = 0; i < data.textures.count; i++)
			{
				if (scene.Textures[i] != TextureUse::Unused)
					entries.push_back({ fmt::format("Texture{}", i), ObjectName(data.textures.data[i]->name, "Texture", i), AssetType::Texture2D, 0 });
			}
		}
		if (settings.ImportSkins)
		{
			for (size_t i = 0; i < data.skin_deformers.count; i++)
				entries.push_back({ fmt::format("Skeleton{}", i), ObjectName(data.skin_deformers.data[i]->name, "Skeleton", i), AssetType::Skeleton, 0 });
		}
		if (settings.ImportAnimations)
		{
			for (size_t i = 0; i < data.anim_stacks.count; i++)
				entries.push_back({ fmt::format("Animation{}", i), ObjectName(data.anim_stacks.data[i]->name, "Animation", i), AssetType::AnimationClip, 0 });
		}

		// Handles stay with their keys (FBX files keep their objects' order), so references survive
		// re-imports and setting changes.
		std::vector<SubAssetEntry> previous = std::move(context.SubAssets);
		for (SubAssetEntry& entry : entries)
		{
			const auto kept = std::find_if(previous.begin(), previous.end(), [&](const SubAssetEntry& old) { return old.Key == entry.Key && old.Type == entry.Type; });
			if (kept != previous.end())
				entry.Handle = kept->Handle;
		}
		context.SubAssets = std::move(entries);
		for (SubAssetEntry& entry : context.SubAssets)
		{
			if (static_cast<uint64_t>(entry.Handle) == 0)
			{
				entry.Handle = context.AllocateHandle();
				if (static_cast<uint64_t>(entry.Handle) == 0)
					return Error("the file's structure changed but the sub-asset table is read-only");
			}
		}
		std::sort(context.SubAssets.begin(), context.SubAssets.end(), [](const SubAssetEntry& left, const SubAssetEntry& right) { return left.Key < right.Key; });
		return {};
	}

	Result<Ref<Asset>> FbxImporter::Import(ImportContext& context) const
	{
		MP_PROFILE_FUNCTION();

		const FbxSettings settings = FbxSettings::From(context.Settings);
		Result<Ref<FbxScene>> loaded = LoadScene(context, settings);
		if (loaded.IsError())
			return Error(loaded.GetError());
		const FbxScene& scene = **loaded;
		const std::string_view key = context.SubAssetKey;
		if (key.empty())
			return ImportModel(context, scene, settings);
		if (std::optional<ModelMeshSettings::MeshKey> mesh = settings.Meshes.ParseKey(key))
			return ImportMesh(context, scene, settings, *mesh);
		if (std::optional<size_t> index = ParseKeyIndex(key, "Material"))
			return ImportMaterial(context, scene, *index);
		if (std::optional<size_t> index = ParseKeyIndex(key, "Texture"))
			return ImportTexture(context, scene, settings, *index);
		if (std::optional<size_t> index = ParseKeyIndex(key, "Skeleton"))
			return ImportSkeleton(scene, settings, *index);
		if (std::optional<size_t> index = ParseKeyIndex(key, "Animation"))
			return ImportAnimation(context, scene, settings, *index);
		return Error("'{}' is not an FBX sub-asset key", key);
	}

}
