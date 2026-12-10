#include "mppch.h"
#include "AssetCodecs.h"

#include "Melaphyre/Asset/AnimationClip.h"
#include "Melaphyre/Asset/EnvironmentMap.h"
#include "Melaphyre/Asset/Font.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/Skeleton.h"
#include "Melaphyre/Asset/Sprite.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/Texture2D.h"

#include <glm/gtc/type_precision.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace Melaphyre {

	namespace {

		// Limits of decoded objects, far above anything an importer produces, so a corrupt count is
		// refused before it sizes anything (the byte checks of BinaryReader::ReadCount come first).
		constexpr uint32_t MaxTextureDimension = 32768;
		constexpr uint32_t MaxNodes = 1u << 20;
		// The importers' node path limit (GltfImporter, FbxImporter).
		constexpr uint32_t MaxPathLength = 1024;

		// --- Primitive helpers -----------------------------------------------------------------------

		void WriteVec2(BinaryWriter& writer, const glm::vec2& value)
		{
			writer.WriteF32(value.x);
			writer.WriteF32(value.y);
		}

		void WriteVec3(BinaryWriter& writer, const glm::vec3& value)
		{
			writer.WriteF32(value.x);
			writer.WriteF32(value.y);
			writer.WriteF32(value.z);
		}

		void WriteVec4(BinaryWriter& writer, const glm::vec4& value)
		{
			writer.WriteF32(value.x);
			writer.WriteF32(value.y);
			writer.WriteF32(value.z);
			writer.WriteF32(value.w);
		}

		void WriteQuat(BinaryWriter& writer, const glm::quat& value)
		{
			writer.WriteF32(value.x);
			writer.WriteF32(value.y);
			writer.WriteF32(value.z);
			writer.WriteF32(value.w);
		}

		void WriteMat4(BinaryWriter& writer, const glm::mat4& value)
		{
			for (int column = 0; column < 4; column++)
				WriteVec4(writer, value[column]);
		}

		void WriteAABB(BinaryWriter& writer, const AABB& box)
		{
			WriteVec3(writer, box.Min);
			WriteVec3(writer, box.Max);
		}

		void WriteHandle(BinaryWriter& writer, AssetHandle handle)
		{
			writer.WriteU64(static_cast<uint64_t>(handle));
		}

		glm::vec2 ReadVec2(BinaryReader& reader)
		{
			const float x = reader.ReadF32();
			const float y = reader.ReadF32();
			return glm::vec2(x, y);
		}

		glm::vec3 ReadVec3(BinaryReader& reader)
		{
			const float x = reader.ReadF32();
			const float y = reader.ReadF32();
			const float z = reader.ReadF32();
			return glm::vec3(x, y, z);
		}

		glm::vec4 ReadVec4(BinaryReader& reader)
		{
			const float x = reader.ReadF32();
			const float y = reader.ReadF32();
			const float z = reader.ReadF32();
			const float w = reader.ReadF32();
			return glm::vec4(x, y, z, w);
		}

		glm::quat ReadQuat(BinaryReader& reader)
		{
			const float x = reader.ReadF32();
			const float y = reader.ReadF32();
			const float z = reader.ReadF32();
			const float w = reader.ReadF32();
			return glm::quat(w, x, y, z);
		}

		glm::mat4 ReadMat4(BinaryReader& reader)
		{
			glm::mat4 value(1.0f);
			for (int column = 0; column < 4; column++)
				value[column] = ReadVec4(reader);
			return value;
		}

		AABB ReadAABB(BinaryReader& reader)
		{
			AABB box;
			box.Min = ReadVec3(reader);
			box.Max = ReadVec3(reader);
			return box;
		}

		AssetHandle ReadHandle(BinaryReader& reader)
		{
			return AssetHandle(reader.ReadU64());
		}

		// An enum stored as a byte; values above `last` fail the reader.
		template<typename E>
		E ReadEnum(BinaryReader& reader, E last, std::string_view what)
		{
			const uint8_t value = reader.ReadU8();
			if (value > static_cast<uint8_t>(last))
			{
				reader.Fail(fmt::format("{} {} is not a known value", what, value));
				return E{};
			}
			return static_cast<E>(value);
		}

		template<typename T, typename Writer>
		void WriteArray(BinaryWriter& writer, const std::vector<T>& values, Writer write)
		{
			writer.WriteU32(static_cast<uint32_t>(values.size()));
			for (const T& value : values)
				write(writer, value);
		}

		// Reads a count of elements of at least `elementSize` bytes, then each element.
		template<typename T, typename Reader>
		std::vector<T> ReadArray(BinaryReader& reader, uint64_t elementSize, Reader read)
		{
			const uint32_t count = reader.ReadCount(elementSize);
			std::vector<T> values;
			values.reserve(count);
			for (uint32_t i = 0; i < count && reader.IsOk(); i++)
				values.push_back(read(reader));
			return values;
		}

		// Arrays of float vectors and of integers in one copy each (decoding speed is what the cache is
		// for); the encoding is the same as element by element.
		template<int N>
		std::vector<glm::vec<N, float>> ReadFloatVectors(BinaryReader& reader)
		{
			const uint32_t count = reader.ReadCount(N * 4);
			std::vector<float> floats(static_cast<size_t>(count) * N);
			reader.ReadF32Array(floats);
			std::vector<glm::vec<N, float>> values(count);
			for (size_t i = 0; i < values.size(); i++)
			{
				for (int component = 0; component < N; component++)
					values[i][component] = floats[i * N + component];
			}
			return values;
		}

		template<typename T>
		std::vector<T> ReadScalars(BinaryReader& reader)
		{
			const uint32_t count = reader.ReadCount(4);
			std::vector<T> values(count);
			if constexpr (std::is_same_v<T, float>)
				reader.ReadF32Array(values);
			else
				reader.ReadU32Array(values);
			return values;
		}

		void WriteStrings(BinaryWriter& writer, const std::vector<std::string>& strings)
		{
			WriteArray(writer, strings, [](BinaryWriter& out, const std::string& text) { out.WriteString(text); });
		}

		std::vector<std::string> ReadStrings(BinaryReader& reader)
		{
			return ReadArray<std::string>(reader, 4, [](BinaryReader& in) { return in.ReadString(); });
		}

		bool IsFinite(const glm::vec3& value)
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
		}

		// Importers store normalized rotations; anything far from unit length is damage.
		bool IsUnit(const glm::quat& rotation)
		{
			const float length = glm::length(rotation);
			return std::isfinite(length) && std::abs(length - 1.0f) < 1e-3f;
		}

		// --- Texture2D ---------------------------------------------------------------------------------

		void WriteTexture(const Texture2D& texture, BinaryWriter& writer)
		{
			const TextureSpecification& specification = texture.GetSpecification();
			writer.WriteU32(specification.Width);
			writer.WriteU32(specification.Height);
			writer.WriteU8(static_cast<uint8_t>(specification.Format));
			writer.WriteBool(specification.GenerateMipmaps);
			writer.WriteU32(specification.MipLevels);
			writer.WriteU8(static_cast<uint8_t>(specification.Filter));
			writer.WriteU32(specification.Anisotropy);
			writer.WriteU8(static_cast<uint8_t>(specification.WrapU));
			writer.WriteU8(static_cast<uint8_t>(specification.WrapV));
			writer.WriteBool(specification.ReadWrite);
			writer.WriteU32(texture.GetSourceChannels());
			writer.WriteBool(texture.HasAlpha());
			const std::span<const uint8_t> pixels = texture.GetData();
			writer.WriteU64(pixels.size());
			writer.WriteBytes(pixels);
		}

		Result<Ref<Asset>> ReadTexture(BinaryReader& reader)
		{
			TextureSpecification specification;
			specification.Width = reader.ReadU32();
			specification.Height = reader.ReadU32();
			specification.Format = ReadEnum(reader, TextureFormat::BC4_UNORM, "texture format");
			specification.GenerateMipmaps = reader.ReadBool();
			specification.MipLevels = reader.ReadU32();
			specification.Filter = ReadEnum(reader, TextureFilter::Trilinear, "texture filter");
			specification.Anisotropy = reader.ReadU32();
			specification.WrapU = ReadEnum(reader, TextureWrap::Mirror, "texture wrap mode");
			specification.WrapV = ReadEnum(reader, TextureWrap::Mirror, "texture wrap mode");
			specification.ReadWrite = reader.ReadBool();
			const uint32_t channels = reader.ReadU32();
			const bool hasAlpha = reader.ReadBool();
			const uint64_t size = reader.ReadU64();
			if (!reader.IsOk())
				return Error(reader.GetError());

			if (specification.Format == TextureFormat::None || specification.Width == 0 || specification.Height == 0 || specification.Width > MaxTextureDimension || specification.Height > MaxTextureDimension)
				return Error("invalid texture: {}x{} {}", specification.Width, specification.Height, TextureFormatToString(specification.Format));
			if (specification.Anisotropy < 1 || specification.Anisotropy > 16 || channels < 1 || channels > 4)
				return Error("invalid texture settings (anisotropy {}, {} channels)", specification.Anisotropy, channels);
			TextureSpecification full = specification;
			full.GenerateMipmaps = true;
			if (specification.MipLevels < 1 || specification.MipLevels > full.GetMipLevelCount())
				return Error("a {}x{} texture cannot have {} mip levels", specification.Width, specification.Height, specification.MipLevels);
			const uint64_t expected = GetTextureDataSize(specification);
			if (size != expected)
				return Error("a {}x{} {} texture with {} levels needs {} bytes, the artifact has {}", specification.Width, specification.Height, TextureFormatToString(specification.Format), specification.MipLevels, expected,
					size);
			const std::span<const uint8_t> pixels = reader.ReadBytes(size);
			if (!reader.IsOk())
				return Error(reader.GetError());

			Ref<Texture2D> texture = CreateRef<Texture2D>(specification, ScopedBuffer::Copy(pixels.data(), pixels.size()));
			texture->SetSourceInfo(channels, hasAlpha);
			return std::static_pointer_cast<Asset>(texture);
		}

		// --- Sprite ------------------------------------------------------------------------------------

		void WriteSprite(const Sprite& sprite, BinaryWriter& writer)
		{
			const SpriteSpecification& specification = sprite.GetSpecification();
			writer.WriteString(sprite.GetName());
			WriteHandle(writer, specification.Texture);
			WriteVec2(writer, specification.TextureSize);
			WriteVec4(writer, specification.Rect);
			WriteVec2(writer, specification.Pivot);
			WriteVec4(writer, specification.Border);
			writer.WriteF32(specification.PixelsPerUnit);
		}

		Result<Ref<Asset>> ReadSprite(BinaryReader& reader)
		{
			const std::string name = reader.ReadString();
			SpriteSpecification specification;
			specification.Texture = ReadHandle(reader);
			specification.TextureSize = ReadVec2(reader);
			specification.Rect = ReadVec4(reader);
			specification.Pivot = ReadVec2(reader);
			specification.Border = ReadVec4(reader);
			specification.PixelsPerUnit = reader.ReadF32();
			if (!reader.IsOk())
				return Error(reader.GetError());
			if (!std::isfinite(specification.PixelsPerUnit) || specification.PixelsPerUnit <= 0.0f)
				return Error("invalid sprite: {} pixels per unit", specification.PixelsPerUnit);
			// The constructor keeps the rect, pivot and borders inside the texture.
			return std::static_pointer_cast<Asset>(CreateRef<Sprite>(specification, name));
		}

		// --- StaticMesh --------------------------------------------------------------------------------

		void WriteMesh(const StaticMesh& mesh, BinaryWriter& writer)
		{
			const MeshData& data = mesh.GetMeshData();
			writer.WriteString(mesh.GetName());
			WriteArray(writer, data.Positions, WriteVec3);
			WriteArray(writer, data.Normals, WriteVec3);
			WriteArray(writer, data.Tangents, WriteVec4);
			WriteArray(writer, data.UV0, WriteVec2);
			WriteArray(writer, data.UV1, WriteVec2);
			WriteArray(writer, data.Colors, WriteVec4);
			WriteArray(writer, data.Joints, [](BinaryWriter& out, const glm::u16vec4& joints) {
				for (int i = 0; i < 4; i++)
					out.WriteU16(joints[i]);
			});
			WriteArray(writer, data.Weights, WriteVec4);
			WriteArray(writer, data.JointBounds, WriteAABB);
			WriteArray(writer, data.Indices, [](BinaryWriter& out, uint32_t index) { out.WriteU32(index); });
			WriteArray(writer, data.Submeshes, [](BinaryWriter& out, const Submesh& submesh) {
				out.WriteU32(submesh.IndexOffset);
				out.WriteU32(submesh.IndexCount);
				out.WriteU32(submesh.BaseVertex);
				out.WriteU32(submesh.VertexCount);
				WriteAABB(out, submesh.Bounds);
				WriteHandle(out, submesh.DefaultMaterial);
				out.WriteString(submesh.Name);
			});
			WriteAABB(writer, data.Bounds);
		}

		Result<Ref<Asset>> ReadMesh(BinaryReader& reader)
		{
			const std::string name = reader.ReadString();
			MeshData data;
			data.Positions = ReadFloatVectors<3>(reader);
			data.Normals = ReadFloatVectors<3>(reader);
			data.Tangents = ReadFloatVectors<4>(reader);
			data.UV0 = ReadFloatVectors<2>(reader);
			data.UV1 = ReadFloatVectors<2>(reader);
			data.Colors = ReadFloatVectors<4>(reader);
			data.Joints = ReadArray<glm::u16vec4>(reader, 8, [](BinaryReader& in) {
				glm::u16vec4 joints(0);
				for (int i = 0; i < 4; i++)
					joints[i] = in.ReadU16();
				return joints;
			});
			data.Weights = ReadFloatVectors<4>(reader);
			data.JointBounds = ReadArray<AABB>(reader, 24, ReadAABB);
			data.Indices = ReadScalars<uint32_t>(reader);
			data.Submeshes = ReadArray<Submesh>(reader, 4 * 4 + 24 + 8 + 4, [](BinaryReader& in) {
				Submesh submesh;
				submesh.IndexOffset = in.ReadU32();
				submesh.IndexCount = in.ReadU32();
				submesh.BaseVertex = in.ReadU32();
				submesh.VertexCount = in.ReadU32();
				submesh.Bounds = ReadAABB(in);
				submesh.DefaultMaterial = ReadHandle(in);
				submesh.Name = in.ReadString();
				return submesh;
			});
			data.Bounds = ReadAABB(reader);
			if (!reader.IsOk())
				return Error(reader.GetError());

			if (Result<void> valid = data.Validate(); valid.IsError())
				return Error("invalid mesh '{}': {}", name, valid.GetError());
			for (const glm::vec3& position : data.Positions)
			{
				if (!IsFinite(position))
					return Error("invalid mesh '{}': a position is not finite", name);
			}
			return std::static_pointer_cast<Asset>(CreateRef<StaticMesh>(std::move(data), name));
		}

		// --- Model -------------------------------------------------------------------------------------

		void WriteModel(const Model& model, BinaryWriter& writer)
		{
			const ModelDescription& description = model.GetDescription();
			writer.WriteString(model.GetName());
			WriteArray(writer, description.Nodes, [](BinaryWriter& out, const ModelNode& node) {
				out.WriteString(node.Name);
				out.WriteI32(node.Parent);
				WriteArray(out, node.Children, [](BinaryWriter& o, uint32_t child) { o.WriteU32(child); });
				WriteVec3(out, node.Translation);
				WriteQuat(out, node.Rotation);
				WriteVec3(out, node.Scale);
				WriteHandle(out, node.Mesh);
				WriteArray(out, node.LODMeshes, WriteHandle);
				WriteArray(out, node.Materials, WriteHandle);
				out.WriteI32(node.Skin);
				out.WriteBool(node.Camera.has_value());
				if (node.Camera)
				{
					out.WriteU8(static_cast<uint8_t>(node.Camera->Projection));
					out.WriteF32(node.Camera->FieldOfView);
					out.WriteF32(node.Camera->OrthographicSize);
					out.WriteF32(node.Camera->NearClip);
					out.WriteF32(node.Camera->FarClip);
				}
				out.WriteBool(node.Light.has_value());
				if (node.Light)
				{
					out.WriteU8(static_cast<uint8_t>(node.Light->Type));
					WriteVec3(out, node.Light->Color);
					out.WriteF32(node.Light->Intensity);
					out.WriteF32(node.Light->Range);
					out.WriteF32(node.Light->InnerConeAngle);
					out.WriteF32(node.Light->OuterConeAngle);
				}
			});
			WriteArray(writer, description.Roots, [](BinaryWriter& out, uint32_t root) { out.WriteU32(root); });
			WriteArray(writer, description.Skins, [](BinaryWriter& out, const ModelSkin& skin) {
				WriteHandle(out, skin.Skeleton);
				WriteArray(out, skin.JointNodes, [](BinaryWriter& o, int32_t node) { o.WriteI32(node); });
			});
			WriteArray(writer, description.Animations, WriteHandle);
		}

		// Every node is reached exactly once from the roots through Children, and Parent agrees: the
		// instantiator walks the tree recursively and must never loop or index out of range.
		Result<void> ValidateModel(const ModelDescription& description)
		{
			const size_t count = description.Nodes.size();
			std::vector<bool> visited(count, false);
			std::vector<uint32_t> pending;
			for (uint32_t root : description.Roots)
			{
				if (root >= count || description.Nodes[root].Parent != -1)
					return Error("root {} is not a parentless node", root);
				pending.push_back(root);
			}
			size_t reached = 0;
			while (!pending.empty())
			{
				const uint32_t index = pending.back();
				pending.pop_back();
				if (visited[index])
					return Error("node {} is reached twice", index);
				visited[index] = true;
				reached++;
				const ModelNode& node = description.Nodes[index];
				for (uint32_t child : node.Children)
				{
					if (child >= count || description.Nodes[child].Parent != static_cast<int32_t>(index))
						return Error("node {} lists child {} that is not its child", index, child);
					pending.push_back(child);
				}
				if (node.Skin < -1 || node.Skin >= static_cast<int32_t>(description.Skins.size()))
					return Error("node {} uses skin {} of {}", index, node.Skin, description.Skins.size());
				if (!IsFinite(node.Translation) || !IsFinite(node.Scale) || !IsUnit(node.Rotation))
					return Error("node {} has a transform that is not finite or a rotation that is not a unit quaternion", index);
			}
			if (reached != count)
				return Error("{} of {} nodes are not in the tree", count - reached, count);
			for (const ModelSkin& skin : description.Skins)
			{
				for (int32_t joint : skin.JointNodes)
				{
					if (joint < -1 || joint >= static_cast<int32_t>(count))
						return Error("a skin joint names node {} of {}", joint, count);
				}
			}
			return {};
		}

		Result<Ref<Asset>> ReadModel(BinaryReader& reader)
		{
			const std::string name = reader.ReadString();
			ModelDescription description;
			const uint32_t nodeCount = reader.ReadCount(4 + 4 + 4 + 40 + 8 + 4 + 4 + 4 + 2, MaxNodes);
			description.Nodes.reserve(nodeCount);
			for (uint32_t n = 0; n < nodeCount && reader.IsOk(); n++)
			{
				ModelNode& node = description.Nodes.emplace_back();
				node.Name = reader.ReadString();
				node.Parent = reader.ReadI32();
				node.Children = ReadArray<uint32_t>(reader, 4, [](BinaryReader& in) { return in.ReadU32(); });
				node.Translation = ReadVec3(reader);
				node.Rotation = ReadQuat(reader);
				node.Scale = ReadVec3(reader);
				node.Mesh = ReadHandle(reader);
				node.LODMeshes = ReadArray<AssetHandle>(reader, 8, ReadHandle);
				node.Materials = ReadArray<AssetHandle>(reader, 8, ReadHandle);
				node.Skin = reader.ReadI32();
				if (reader.ReadBool())
				{
					ModelCamera camera;
					camera.Projection = ReadEnum(reader, ModelCameraProjection::Orthographic, "camera projection");
					camera.FieldOfView = reader.ReadF32();
					camera.OrthographicSize = reader.ReadF32();
					camera.NearClip = reader.ReadF32();
					camera.FarClip = reader.ReadF32();
					node.Camera = camera;
				}
				if (reader.ReadBool())
				{
					ModelLight light;
					light.Type = ReadEnum(reader, ModelLightType::Spot, "light type");
					light.Color = ReadVec3(reader);
					light.Intensity = reader.ReadF32();
					light.Range = reader.ReadF32();
					light.InnerConeAngle = reader.ReadF32();
					light.OuterConeAngle = reader.ReadF32();
					node.Light = light;
				}
				if (node.Parent < -1 || node.Parent >= static_cast<int32_t>(nodeCount))
					reader.Fail(fmt::format("node {} has parent {} of {}", n, node.Parent, nodeCount));
			}
			description.Roots = ReadArray<uint32_t>(reader, 4, [](BinaryReader& in) { return in.ReadU32(); });
			description.Skins = ReadArray<ModelSkin>(reader, 12, [](BinaryReader& in) {
				ModelSkin skin;
				skin.Skeleton = ReadHandle(in);
				skin.JointNodes = ReadArray<int32_t>(in, 4, [](BinaryReader& i) { return i.ReadI32(); });
				return skin;
			});
			description.Animations = ReadArray<AssetHandle>(reader, 8, ReadHandle);
			if (!reader.IsOk())
				return Error(reader.GetError());
			if (Result<void> valid = ValidateModel(description); valid.IsError())
				return Error("invalid model '{}': {}", name, valid.GetError());
			return std::static_pointer_cast<Asset>(CreateRef<Model>(std::move(description), name));
		}

		// --- Skeleton ----------------------------------------------------------------------------------

		void WriteSkeleton(const Skeleton& skeleton, BinaryWriter& writer)
		{
			writer.WriteString(skeleton.GetName());
			WriteArray(writer, skeleton.GetJoints(), [](BinaryWriter& out, const SkeletonJoint& joint) {
				out.WriteString(joint.Name);
				out.WriteI32(joint.Parent);
				WriteVec3(out, joint.Translation);
				WriteQuat(out, joint.Rotation);
				WriteVec3(out, joint.Scale);
				WriteMat4(out, joint.InverseBindMatrix);
			});
		}

		Result<Ref<Asset>> ReadSkeleton(BinaryReader& reader)
		{
			const std::string name = reader.ReadString();
			std::vector<SkeletonJoint> joints = ReadArray<SkeletonJoint>(reader, 4 + 4 + 40 + 64, [](BinaryReader& in) {
				SkeletonJoint joint;
				joint.Name = in.ReadString();
				joint.Parent = in.ReadI32();
				joint.Translation = ReadVec3(in);
				joint.Rotation = ReadQuat(in);
				joint.Scale = ReadVec3(in);
				joint.InverseBindMatrix = ReadMat4(in);
				return joint;
			});
			if (!reader.IsOk())
				return Error(reader.GetError());
			if (joints.size() > Skeleton::MaxJoints)
				return Error("{} joints exceed the limit of {}", joints.size(), Skeleton::MaxJoints);
			const int32_t count = static_cast<int32_t>(joints.size());
			for (int32_t index = 0; index < count; index++)
			{
				const SkeletonJoint& joint = joints[index];
				bool finite = IsFinite(joint.Translation) && IsFinite(joint.Scale) && IsUnit(joint.Rotation);
				for (int column = 0; column < 4; column++)
					finite = finite && IsFinite(glm::vec3(joint.InverseBindMatrix[column])) && std::isfinite(joint.InverseBindMatrix[column].w);
				if (!finite)
					return Error("invalid skeleton '{}': joint {} has a transform that is not finite", name, index);
				// Walking up from every joint must reach a root within `count` steps (no cycles).
				int32_t current = joints[index].Parent;
				for (int32_t steps = 0; current != -1; steps++)
				{
					if (current < -1 || current >= count || steps >= count)
						return Error("invalid skeleton '{}': joint {} has a bad parent chain", name, index);
					current = joints[current].Parent;
				}
			}
			return std::static_pointer_cast<Asset>(CreateRef<Skeleton>(std::move(joints), name));
		}

		// --- AnimationClip -----------------------------------------------------------------------------

		void WriteClip(const AnimationClip& clip, BinaryWriter& writer)
		{
			writer.WriteString(clip.GetName());
			WriteArray(writer, clip.GetChannels(), [](BinaryWriter& out, const AnimationChannel& channel) {
				WriteStrings(out, channel.TargetPath);
				out.WriteU8(static_cast<uint8_t>(channel.Property));
				out.WriteU8(static_cast<uint8_t>(channel.Interpolation));
				WriteArray(out, channel.Times, [](BinaryWriter& o, float time) { o.WriteF32(time); });
				WriteArray(out, channel.Values, WriteVec4);
			});
			WriteStrings(writer, clip.GetRootMotionPath());
			writer.WriteI32(clip.GetRootTranslationChannel());
			writer.WriteI32(clip.GetRootRotationChannel());
		}

		Result<void> ValidateChannel(const AnimationChannel& channel)
		{
			if (channel.Times.empty() || channel.TargetPath.empty() || channel.TargetPath.size() > MaxPathLength)
				return Error("a channel has no keys or no target");
			const size_t valuesPerKey = channel.Interpolation == AnimationInterpolation::CubicSpline ? 3 : 1;
			if (channel.Values.size() != channel.Times.size() * valuesPerKey)
				return Error("a channel has {} values for {} keys", channel.Values.size(), channel.Times.size());
			for (size_t i = 0; i < channel.Times.size(); i++)
			{
				const float time = channel.Times[i];
				if (!std::isfinite(time) || time < 0.0f || (i > 0 && time <= channel.Times[i - 1]))
					return Error("key times must be finite, >= 0 and increasing");
			}
			return {};
		}

		Result<Ref<Asset>> ReadClip(BinaryReader& reader)
		{
			const std::string name = reader.ReadString();
			std::vector<AnimationChannel> channels = ReadArray<AnimationChannel>(reader, 4 + 1 + 1 + 4 + 4, [](BinaryReader& in) {
				AnimationChannel channel;
				channel.TargetPath = ReadStrings(in);
				channel.Property = ReadEnum(in, AnimationProperty::Scale, "animation property");
				channel.Interpolation = ReadEnum(in, AnimationInterpolation::CubicSpline, "interpolation");
				channel.Times = ReadScalars<float>(in);
				channel.Values = ReadFloatVectors<4>(in);
				return channel;
			});
			std::vector<std::string> rootPath = ReadStrings(reader);
			const int32_t translation = reader.ReadI32();
			const int32_t rotation = reader.ReadI32();
			if (!reader.IsOk())
				return Error(reader.GetError());
			for (const AnimationChannel& channel : channels)
			{
				if (Result<void> valid = ValidateChannel(channel); valid.IsError())
					return Error("invalid clip '{}': {}", name, valid.GetError());
			}
			const int32_t channelCount = static_cast<int32_t>(channels.size());
			if (translation < AnimationClip::NoChannel || translation >= channelCount || rotation < AnimationClip::NoChannel || rotation >= channelCount || rootPath.size() > MaxPathLength)
				return Error("invalid clip '{}': root motion channels {} and {} of {}", name, translation, rotation, channelCount);

			Ref<AnimationClip> clip = CreateRef<AnimationClip>(std::move(channels), name);
			clip->SetRootMotion(std::move(rootPath), translation, rotation);
			return std::static_pointer_cast<Asset>(clip);
		}

		// --- Material ----------------------------------------------------------------------------------
		// Through the .mat serializer, so every property the material format knows is kept (handles
		// are written as numbers and need no resolver).

		void WriteMaterial(const Material& material, BinaryWriter& writer)
		{
			writer.WriteString(material.GetName());
			writer.WriteString(MaterialSerializer::Serialize(material.GetProperties()));
		}

		Result<Ref<Asset>> ReadMaterial(BinaryReader& reader)
		{
			const std::string name = reader.ReadString();
			const std::string yaml = reader.ReadString(16u << 20);
			if (!reader.IsOk())
				return Error(reader.GetError());
			std::vector<std::string> warnings;
			Result<MaterialProperties> properties = MaterialSerializer::Deserialize(yaml, nullptr, &warnings);
			if (properties.IsError())
				return Error("invalid material '{}': {}", name, properties.GetError());
			if (!warnings.empty())
				return Error("invalid material '{}': {}", name, warnings.front());
			return std::static_pointer_cast<Asset>(CreateRef<Material>(*properties, name));
		}

		// --- Font --------------------------------------------------------------------------------------

		void WriteFont(const Font& font, BinaryWriter& writer)
		{
			const Font::Metrics& metrics = font.GetMetrics();
			writer.WriteString(font.GetName());
			writer.WriteF32(metrics.Ascent);
			writer.WriteF32(metrics.Descent);
			writer.WriteF32(metrics.LineGap);
			writer.WriteU32(metrics.GlyphSize);
			writer.WriteU32(metrics.Padding);
			WriteArray(writer, font.GetGlyphs(), [](BinaryWriter& out, const FontGlyph& glyph) {
				out.WriteU32(glyph.Codepoint);
				for (int i = 0; i < 4; i++)
					out.WriteU16(glyph.AtlasRect[i]);
				WriteVec4(out, glyph.PlaneBounds);
				out.WriteF32(glyph.Advance);
			});
			// Kerning in key order, so equal fonts encode to equal bytes.
			std::vector<std::pair<uint64_t, float>> kerning(font.GetKerningPairs().begin(), font.GetKerningPairs().end());
			std::sort(kerning.begin(), kerning.end());
			writer.WriteU32(static_cast<uint32_t>(kerning.size()));
			for (const auto& [key, value] : kerning)
			{
				writer.WriteU64(key);
				writer.WriteF32(value);
			}
			writer.WriteU32(font.GetAtlasSize());
			writer.WriteBytes(font.GetAtlas());
		}

		Result<Ref<Asset>> ReadFont(BinaryReader& reader)
		{
			const std::string name = reader.ReadString();
			Font::Metrics metrics;
			metrics.Ascent = reader.ReadF32();
			metrics.Descent = reader.ReadF32();
			metrics.LineGap = reader.ReadF32();
			metrics.GlyphSize = reader.ReadU32();
			metrics.Padding = reader.ReadU32();
			std::vector<FontGlyph> glyphs = ReadArray<FontGlyph>(reader, 4 + 8 + 16 + 4, [](BinaryReader& in) {
				FontGlyph glyph;
				glyph.Codepoint = in.ReadU32();
				for (int i = 0; i < 4; i++)
					glyph.AtlasRect[i] = in.ReadU16();
				glyph.PlaneBounds = ReadVec4(in);
				glyph.Advance = in.ReadF32();
				return glyph;
			});
			const uint32_t kerningCount = reader.ReadCount(12);
			std::unordered_map<uint64_t, float> kerning;
			kerning.reserve(kerningCount);
			for (uint32_t i = 0; i < kerningCount && reader.IsOk(); i++)
			{
				const uint64_t key = reader.ReadU64();
				kerning[key] = reader.ReadF32();
			}
			const uint32_t atlasSize = reader.ReadU32();
			if (!reader.IsOk())
				return Error(reader.GetError());
			if (atlasSize > MaxTextureDimension)
				return Error("invalid font '{}': a {} pixel atlas", name, atlasSize);
			const std::span<const uint8_t> atlas = reader.ReadBytes(static_cast<uint64_t>(atlasSize) * atlasSize);
			if (!reader.IsOk())
				return Error(reader.GetError());

			for (size_t i = 0; i < glyphs.size(); i++)
			{
				const FontGlyph& glyph = glyphs[i];
				if (i > 0 && glyph.Codepoint <= glyphs[i - 1].Codepoint)
					return Error("invalid font '{}': glyphs are not sorted", name);
				if (static_cast<uint32_t>(glyph.AtlasRect.x) + glyph.AtlasRect.z > atlasSize || static_cast<uint32_t>(glyph.AtlasRect.y) + glyph.AtlasRect.w > atlasSize)
					return Error("invalid font '{}': glyph {} lies outside the atlas", name, glyph.Codepoint);
			}
			return std::static_pointer_cast<Asset>(CreateRef<Font>(name, metrics, std::move(glyphs), std::move(kerning), std::vector<uint8_t>(atlas.begin(), atlas.end()), atlasSize));
		}

		// --- EnvironmentMap ----------------------------------------------------------------------------

		void WriteEnvironment(const EnvironmentMap& environment, BinaryWriter& writer)
		{
			writer.WriteU32(environment.GetWidth());
			writer.WriteU32(environment.GetHeight());
			writer.WriteU32(environment.GetCubeSize());
			for (uint16_t half : environment.GetPixels())
				writer.WriteU16(half);
		}

		Result<Ref<Asset>> ReadEnvironment(BinaryReader& reader)
		{
			const uint32_t width = reader.ReadU32();
			const uint32_t height = reader.ReadU32();
			const uint32_t cubeSize = reader.ReadU32();
			if (!reader.IsOk())
				return Error(reader.GetError());
			if (width == 0 || height == 0 || width > MaxTextureDimension || height > MaxTextureDimension || cubeSize == 0 || cubeSize > MaxTextureDimension)
				return Error("invalid environment map: {}x{}, cube size {}", width, height, cubeSize);
			const uint64_t halves = static_cast<uint64_t>(width) * height * 4;
			if (halves * 2 > reader.GetRemaining())
				return Error("a {}x{} environment map needs {} bytes, {} are left", width, height, halves * 2, reader.GetRemaining());
			std::vector<uint16_t> pixels(static_cast<size_t>(halves));
			for (uint16_t& half : pixels)
				half = reader.ReadU16();
			if (!reader.IsOk())
				return Error(reader.GetError());
			return std::static_pointer_cast<Asset>(CreateRef<EnvironmentMap>(width, height, std::move(pixels), cubeSize));
		}

	}

	bool AssetCodecs::Supports(AssetType type)
	{
		switch (type)
		{
			case AssetType::Texture2D:
			case AssetType::Sprite:
			case AssetType::StaticMesh:
			case AssetType::Model:
			case AssetType::Skeleton:
			case AssetType::AnimationClip:
			case AssetType::Material:
			case AssetType::Font:
			case AssetType::EnvironmentMap: return true;
			default: return false;
		}
	}

	void AssetCodecs::Write(const Asset& asset, BinaryWriter& writer)
	{
		MP_PROFILE_FUNCTION();

		switch (asset.GetAssetType())
		{
			case AssetType::Texture2D: WriteTexture(static_cast<const Texture2D&>(asset), writer); return;
			case AssetType::Sprite: WriteSprite(static_cast<const Sprite&>(asset), writer); return;
			case AssetType::StaticMesh: WriteMesh(static_cast<const StaticMesh&>(asset), writer); return;
			case AssetType::Model: WriteModel(static_cast<const Model&>(asset), writer); return;
			case AssetType::Skeleton: WriteSkeleton(static_cast<const Skeleton&>(asset), writer); return;
			case AssetType::AnimationClip: WriteClip(static_cast<const AnimationClip&>(asset), writer); return;
			case AssetType::Material: WriteMaterial(static_cast<const Material&>(asset), writer); return;
			case AssetType::Font: WriteFont(static_cast<const Font&>(asset), writer); return;
			case AssetType::EnvironmentMap: WriteEnvironment(static_cast<const EnvironmentMap&>(asset), writer); return;
			default: break;
		}
		MP_CORE_ASSERT(false, "AssetCodecs::Write: {} assets have no codec", AssetTypeToString(asset.GetAssetType()));
	}

	Result<Ref<Asset>> AssetCodecs::Read(AssetType type, BinaryReader& reader)
	{
		MP_PROFILE_FUNCTION();

		switch (type)
		{
			case AssetType::Texture2D: return ReadTexture(reader);
			case AssetType::Sprite: return ReadSprite(reader);
			case AssetType::StaticMesh: return ReadMesh(reader);
			case AssetType::Model: return ReadModel(reader);
			case AssetType::Skeleton: return ReadSkeleton(reader);
			case AssetType::AnimationClip: return ReadClip(reader);
			case AssetType::Material: return ReadMaterial(reader);
			case AssetType::Font: return ReadFont(reader);
			case AssetType::EnvironmentMap: return ReadEnvironment(reader);
			default: break;
		}
		return Error("{} assets have no codec", AssetTypeToString(type));
	}

}
