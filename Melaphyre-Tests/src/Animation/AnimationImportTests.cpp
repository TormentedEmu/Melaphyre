#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/AnimationClip.h"
#include "Melaphyre/Asset/Importers/RootMotionSettings.h"
#include "Melaphyre/Asset/Mesh/MeshProcessing.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/ModelInstantiator.h"
#include "Melaphyre/Asset/Skeleton.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Core/Base64.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/gtc/epsilon.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	bool Near(const glm::vec4& a, const glm::vec4& b, float tolerance = 1e-5f)
	{
		return glm::all(glm::epsilonEqual(a, b, tolerance));
	}

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-5f)
	{
		return glm::all(glm::epsilonEqual(a, b, tolerance));
	}

	std::vector<std::string> Keys(const std::vector<SubAssetEntry>& entries)
	{
		std::vector<std::string> keys;
		for (const SubAssetEntry& entry : entries)
			keys.push_back(entry.Key);
		return keys;
	}

	const SubAssetEntry* FindEntry(const std::vector<SubAssetEntry>& entries, std::string_view key)
	{
		for (const SubAssetEntry& entry : entries)
		{
			if (entry.Key == key)
				return &entry;
		}
		return nullptr;
	}

	// The index of the first vertex at `position`.
	std::optional<size_t> FindVertex(const MeshData& mesh, const glm::vec3& position)
	{
		for (size_t i = 0; i < mesh.Positions.size(); i++)
		{
			if (Near(mesh.Positions[i], position))
				return i;
		}
		return std::nullopt;
	}

	std::filesystem::path GetSampleModel(std::string_view name)
	{
		return FileSystem::FromUTF8(MP_SOURCE_DIR) / "Projects" / "AnimationDemo" / "Assets" / "Models" / FileSystem::FromUTF8(name);
	}

}

TEST_SUITE("Animation")
{
	TEST_CASE("glTF skins: sub-assets, skeleton, skinned mesh and model skins")
	{
		DirectImport import(GetSyntheticGltf("skinned.gltf"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		CHECK(Keys(import.GetSubAssets()) == std::vector<std::string>{ "Animation0", "Animation1", "Animation2", "Mesh0", "Skeleton0" });
		CHECK(FindEntry(import.GetSubAssets(), "Skeleton0")->Name == "BarSkin");
		CHECK(FindEntry(import.GetSubAssets(), "Skeleton0")->Type == AssetType::Skeleton);
		CHECK(FindEntry(import.GetSubAssets(), "Animation0")->Name == "Bend");
		CHECK(FindEntry(import.GetSubAssets(), "Animation0")->Type == AssetType::AnimationClip);

		Ref<Skeleton> skeleton = import.ImportAs<Skeleton>("Skeleton0");
		REQUIRE(skeleton);
		REQUIRE(skeleton->GetJointCount() == 2);
		const SkeletonJoint& root = skeleton->GetJoints()[0];
		const SkeletonJoint& tip = skeleton->GetJoints()[1];
		CHECK(root.Name == "Root");
		CHECK(root.Parent == -1);
		CHECK(tip.Name == "Tip");
		CHECK(tip.Parent == 0);
		CHECK(Near(tip.Translation, glm::vec3(0, 1, 0)));
		CHECK(root.InverseBindMatrix == glm::mat4(1.0f));
		CHECK(Near(glm::vec3(tip.InverseBindMatrix[3]), glm::vec3(0, -1, 0)));
		CHECK(skeleton->FindJoint("Tip") == 1u);
		CHECK_FALSE(skeleton->FindJoint("Nope"));

		Ref<StaticMesh> mesh = import.ImportAs<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		const MeshData& data = mesh->GetMeshData();
		REQUIRE(data.IsSkinned());
		CHECK(data.Validate().IsOk());
		CHECK(data.GetJointCount() == 2);
		const std::optional<size_t> bottom = FindVertex(data, glm::vec3(-0.1f, 0, 0));
		const std::optional<size_t> middle = FindVertex(data, glm::vec3(-0.1f, 1, 0));
		const std::optional<size_t> top = FindVertex(data, glm::vec3(0.1f, 2, 0));
		REQUIRE(bottom);
		REQUIRE(middle);
		REQUIRE(top);
		CHECK(data.Joints[*bottom].x == 0);
		CHECK(Near(data.Weights[*bottom], glm::vec4(1, 0, 0, 0)));
		CHECK(Near(data.Weights[*middle], glm::vec4(0.5f, 0.5f, 0, 0)));
		CHECK(data.Joints[*top].x == 1);
		// Joint bounds: Root influences y in [0, 1], Tip y in [1, 2].
		CHECK(Near(data.JointBounds[0].Min, glm::vec3(-0.1f, 0, 0)));
		CHECK(Near(data.JointBounds[0].Max, glm::vec3(0.1f, 1, 0)));
		CHECK(Near(data.JointBounds[1].Min, glm::vec3(-0.1f, 1, 0)));
		CHECK(Near(data.JointBounds[1].Max, glm::vec3(0.1f, 2, 0)));

		Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);
		const ModelDescription& description = model->GetDescription();
		REQUIRE(description.Skins.size() == 1);
		CHECK(description.Skins[0].Skeleton == import.GetHandle("Skeleton0"));
		REQUIRE(description.Skins[0].JointNodes.size() == 2);
		CHECK(description.Nodes[static_cast<size_t>(description.Skins[0].JointNodes[0])].Name == "Root");
		CHECK(description.Nodes[static_cast<size_t>(description.Skins[0].JointNodes[1])].Name == "Tip");
		CHECK(description.Animations == std::vector<AssetHandle>{ import.GetHandle("Animation0"), import.GetHandle("Animation1"), import.GetHandle("Animation2") });
		const auto bar = std::find_if(description.Nodes.begin(), description.Nodes.end(), [](const ModelNode& node) { return node.Name == "Bar"; });
		REQUIRE(bar != description.Nodes.end());
		CHECK(bar->Skin == 0);
		CHECK(bar->Mesh == import.GetHandle("Mesh0"));
	}

	TEST_CASE("glTF import: FlipFacing turns meshes, skeletons, nodes and clips half a turn about +Y")
	{
		const glm::mat4 turn = glm::rotate(glm::mat4(1.0f), glm::pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
		const auto turned = [&turn](const glm::vec3& vector) { return glm::vec3(turn * glm::vec4(vector, 0.0f)); };
		const auto same = [](const glm::mat4& a, const glm::mat4& b) {
			for (int column = 0; column < 4; column++)
			{
				if (!Near(a[column], b[column], 1e-4f))
					return false;
			}
			return true;
		};
		const auto matrix = [](const ModelNode& node) { return glm::translate(glm::mat4(1.0f), node.Translation) * glm::mat4_cast(node.Rotation) * glm::scale(glm::mat4(1.0f), node.Scale); };

		for (const std::filesystem::path& file : { GetSyntheticGltf("skinned.gltf"), GetSyntheticGltf("quantized.gltf"), GetSyntheticGltf("hierarchy.gltf"), GetKhronosModel("NegativeScaleTest/glTF-Binary/NegativeScaleTest.glb"),
				 GetKhronosModel("NormalTangentMirrorTest/glTF-Binary/NormalTangentMirrorTest.glb"), GetSampleModel("UAL1_Standard.glb") })
		{
			INFO(FileSystem::ToUTF8(file));
			if (!FileSystem::Exists(file))
				continue;
			DirectImport import(file);
			REQUIRE(import.UpdateSubAssets().IsOk());
			DirectImport flipped(file);
			flipped.GetSettings().Set("FlipFacing", Value::Bool(true));
			REQUIRE(flipped.UpdateSubAssets().IsOk());

			size_t wrong = 0;
			size_t compared = 0;
			for (const SubAssetEntry& entry : import.GetSubAssets())
			{
				if (entry.Type == AssetType::StaticMesh)
				{
					const Ref<StaticMesh> original = import.ImportAs<StaticMesh>(entry.Key);
					REQUIRE(original);
					const MeshData& a = original->GetMeshData();
					const Ref<StaticMesh> mirrored = flipped.ImportAs<StaticMesh>(entry.Key);
					REQUIRE(mirrored);
					const MeshData& b = mirrored->GetMeshData();
					REQUIRE(a.Positions.size() == b.Positions.size());
					CHECK(a.Indices == b.Indices);
					for (size_t i = 0; i < a.Positions.size(); i++)
					{
						compared++;
						wrong += Near(turned(a.Positions[i]), b.Positions[i], 1e-4f) && Near(turned(a.Normals[i]), b.Normals[i], 1e-3f) ? 0 : 1;
					}
				}
				else if (entry.Type == AssetType::Skeleton)
				{
					const Ref<Skeleton> original = import.ImportAs<Skeleton>(entry.Key);
					REQUIRE(original);
					const std::vector<SkeletonJoint>& a = original->GetJoints();
					const Ref<Skeleton> mirrored = flipped.ImportAs<Skeleton>(entry.Key);
					REQUIRE(mirrored);
					const std::vector<SkeletonJoint>& b = mirrored->GetJoints();
					for (size_t i = 0; i < a.size(); i++)
					{
						compared++;
						wrong += same(turn * a[i].InverseBindMatrix * glm::transpose(turn), b[i].InverseBindMatrix) && Near(turned(a[i].Translation), b[i].Translation, 1e-4f) ? 0 : 1;
					}
				}
				else if (entry.Type == AssetType::AnimationClip)
				{
					const Ref<AnimationClip> original = import.ImportAs<AnimationClip>(entry.Key);
					REQUIRE(original);
					const std::vector<AnimationChannel>& a = original->GetChannels();
					const Ref<AnimationClip> mirrored = flipped.ImportAs<AnimationClip>(entry.Key);
					REQUIRE(mirrored);
					const std::vector<AnimationChannel>& b = mirrored->GetChannels();
					REQUIRE(a.size() == b.size());
					for (size_t c = 0; c < a.size(); c++)
					{
						for (size_t i = 0; i < a[c].Values.size(); i++)
						{
							const glm::vec4& value = a[c].Values[i];
							glm::vec4 expected = value;
							if (a[c].Property == AnimationProperty::Translation)
								expected = glm::vec4(turned(glm::vec3(value)), value.w);
							else if (a[c].Property == AnimationProperty::Rotation && a[c].Interpolation != AnimationInterpolation::CubicSpline)
							{
								const glm::quat rotation(value.w, value.x, value.y, value.z);
								const glm::quat about = glm::quat_cast(turn);
								const glm::quat result = about * rotation * glm::inverse(about);
								expected = glm::vec4(result.x, result.y, result.z, result.w);
							}
							else if (a[c].Property == AnimationProperty::Rotation)
								continue;
							compared++;
							wrong += Near(expected, b[c].Values[i], 1e-4f) ? 0 : 1;
						}
					}
				}
			}
			const Ref<Model> model = import.ImportAs<Model>();
			REQUIRE(model);
			const std::vector<ModelNode>& a = model->GetDescription().Nodes;
			const Ref<Model> flippedModel = flipped.ImportAs<Model>();
			REQUIRE(flippedModel);
			const std::vector<ModelNode>& b = flippedModel->GetDescription().Nodes;
			REQUIRE(a.size() == b.size());
			for (size_t i = 0; i < a.size(); i++)
			{
				compared++;
				wrong += same(turn * matrix(a[i]) * glm::transpose(turn), matrix(b[i])) ? 0 : 1;
			}
			CHECK(compared > 0);
			CHECK(wrong == 0);
		}
	}

	TEST_CASE("glTF import: cameras and lights of a flipped model still look where they did relative to it")
	{
		const auto worldForward = [](const std::vector<ModelNode>& nodes, size_t index) {
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			for (int32_t i = static_cast<int32_t>(index); i >= 0; i = nodes[static_cast<size_t>(i)].Parent)
				rotation = nodes[static_cast<size_t>(i)].Rotation * rotation;
			return rotation * glm::vec3(0.0f, 0.0f, -1.0f);
		};
		DirectImport import(GetSyntheticGltf("hierarchy.gltf"));
		DirectImport flipped(GetSyntheticGltf("hierarchy.gltf"));
		for (DirectImport* file : { &import, &flipped })
		{
			file->GetSettings().Set("ImportCameras", Value::Bool(true));
			file->GetSettings().Set("ImportLights", Value::Bool(true));
		}
		flipped.GetSettings().Set("FlipFacing", Value::Bool(true));
		REQUIRE(import.UpdateSubAssets().IsOk());
		REQUIRE(flipped.UpdateSubAssets().IsOk());
		const Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);
		const std::vector<ModelNode>& a = model->GetDescription().Nodes;
		const Ref<Model> flippedModel = flipped.ImportAs<Model>();
		REQUIRE(flippedModel);
		const std::vector<ModelNode>& b = flippedModel->GetDescription().Nodes;
		size_t found = 0;
		for (size_t i = 0; i < a.size(); i++)
		{
			if ((!a[i].Camera && !a[i].Light) || a[i].Mesh != 0 || !a[i].Children.empty())
				continue;
			found++;
			const glm::vec3 forward = worldForward(a, i);
			CHECK(Near(worldForward(b, i), glm::vec3(-forward.x, forward.y, -forward.z), 1e-4f));
		}
		CHECK(found > 0);
	}

	TEST_CASE("glTF animations: channels, interpolation, timing and root motion")
	{
		DirectImport import(GetSyntheticGltf("skinned.gltf"));
		REQUIRE(import.UpdateSubAssets().IsOk());

		Ref<AnimationClip> bend = import.ImportAs<AnimationClip>("Animation0");
		REQUIRE(bend);
		CHECK(bend->GetName() == "Bend");
		CHECK(bend->GetDuration() == doctest::Approx(1.0f));
		REQUIRE(bend->GetChannels().size() == 3);
		const AnimationChannel& rotation = bend->GetChannels()[0];
		CHECK(rotation.TargetPath == std::vector<std::string>{ "Rig", "Root", "Tip" });
		CHECK(rotation.Property == AnimationProperty::Rotation);
		CHECK(rotation.Interpolation == AnimationInterpolation::Linear);
		CHECK(rotation.Times == std::vector<float>{ 0.0f, 1.0f });
		CHECK(Near(rotation.Values[1], glm::vec4(0, 0, 0.7071068f, 0.7071068f)));
		const AnimationChannel& scale = bend->GetChannels()[2];
		CHECK(scale.Property == AnimationProperty::Scale);
		CHECK(scale.Interpolation == AnimationInterpolation::Step);
		// The root motion node is the skin's root joint; Bend moves it, without rotation.
		CHECK(bend->GetRootMotionPath() == std::vector<std::string>{ "Rig", "Root" });
		CHECK(bend->GetRootTranslationChannel() == 1);
		CHECK(bend->GetRootRotationChannel() == AnimationClip::NoChannel);

		Ref<AnimationClip> cubic = import.ImportAs<AnimationClip>("Animation1");
		REQUIRE(cubic);
		CHECK(cubic->GetDuration() == doctest::Approx(2.0f));
		REQUIRE(cubic->GetChannels().size() == 2);
		CHECK(cubic->GetChannels()[0].Interpolation == AnimationInterpolation::CubicSpline);
		CHECK(cubic->GetChannels()[0].Values.size() == 6); // in-tangent, value, out-tangent per key
		// Cubic spline quaternion values are normalized, tangents are not.
		CHECK(Near(cubic->GetChannels()[1].Values[1], glm::vec4(0, 0, 0, 1)));
		CHECK(Near(cubic->GetChannels()[1].Values[2], glm::vec4(0, 0, 0, 0)));

		Ref<AnimationClip> late = import.ImportAs<AnimationClip>("Animation2");
		REQUIRE(late);
		CHECK(late->GetDuration() == doctest::Approx(1.5f));
		CHECK(late->GetChannels()[0].Times.front() == doctest::Approx(0.5f));
	}

	TEST_CASE("glTF skins: quantized joints and weights, and extra influence sets merged")
	{
		DirectImport import(GetSyntheticGltf("skinned_quantized.gltf"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		Ref<StaticMesh> mesh = import.ImportAs<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		const MeshData& data = mesh->GetMeshData();
		REQUIRE(data.IsSkinned());
		CHECK(data.Validate().IsOk());
		// Vertex 0: joint 0 with weight 1 (JOINTS_0) plus joint 1 with 0.25 (JOINTS_1): 0.8 / 0.2.
		const std::optional<size_t> first = FindVertex(data, glm::vec3(-0.1f, 0, 0));
		REQUIRE(first);
		CHECK(data.Joints[*first] == glm::u16vec4(0, 1, 0, 0));
		CHECK(Near(data.Weights[*first], glm::vec4(0.8f, 0.2f, 0, 0)));
		// Normalized u8 weights 128/127 renormalize to sum 1.
		const std::optional<size_t> middle = FindVertex(data, glm::vec3(-0.1f, 1, 0));
		REQUIRE(middle);
		const glm::vec4 weights = data.Weights[*middle];
		CHECK(weights.x + weights.y + weights.z + weights.w == doctest::Approx(1.0f));
		CHECK(weights.x == doctest::Approx(128.0f / 255.0f).epsilon(0.01));
	}

	TEST_CASE("glTF skins: malformed skins fail cleanly")
	{
		{
			DirectImport import(GetSyntheticGltf("skin_bad_joint.gltf"));
			REQUIRE(import.UpdateSubAssets().IsOk());
			// The primitive fails; the mesh keeps an empty submesh for its material slot.
			const Result<Ref<Asset>> mesh = import.Import("Mesh0");
			CHECK(import.HasMessage(ImportMessageSeverity::Error, "joint index 5 exceeds the skin's 2 joints"));
			CHECK((mesh.IsError() || std::static_pointer_cast<StaticMesh>(*mesh)->GetMeshData().GetIndexCount() == 0));
		}
		{
			DirectImport import(GetSyntheticGltf("skin_ibm_count.gltf"));
			REQUIRE(import.UpdateSubAssets().IsOk());
			Result<Ref<Asset>> skeleton = import.Import("Skeleton0");
			REQUIRE(skeleton.IsError());
			CHECK(skeleton.GetError().find("1 inverse bind matrices for 2 joints") != std::string::npos);
		}
	}

	TEST_CASE("glTF animations: malformed channels fail cleanly")
	{
		DirectImport import(GetSyntheticGltf("anim_malformed.gltf"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		const auto expectFailure = [&](std::string_view key, std::string_view message) {
			Result<Ref<Asset>> clip = import.Import(key);
			CHECK(clip.IsError());
			CHECK_MESSAGE(import.HasMessage(ImportMessageSeverity::Error, message), message);
		};
		expectFailure("Animation0", "not strictly increasing at key 2");
		expectFailure("Animation1", "NaN or infinite");
		expectFailure("Animation2", "must be VEC3 floats");
		expectFailure("Animation3", "zero rotation quaternion");

		// A duplicate target: the first channel imports, the second is reported.
		Ref<AnimationClip> duplicate = import.ImportAs<AnimationClip>("Animation4");
		REQUIRE(duplicate);
		REQUIRE(duplicate->GetChannels().size() == 1);
		CHECK(Near(duplicate->GetChannels()[0].Values[1], glm::vec4(1, 0, 0, 0)));
		CHECK(import.HasMessage(ImportMessageSeverity::Error, "already animated by another channel"));

		// A key count that does not match the values fails cgltf's validation: the file is refused.
		DirectImport mismatch(GetSyntheticGltf("anim_count_mismatch.gltf"));
		CHECK(mismatch.UpdateSubAssets().IsError());
	}

	TEST_CASE("glTF skins and animations: decoded sizes and node depths are bounded before decoding")
	{
		{
			// Nine JOINTS_n / WEIGHTS_n sets: refused (the limit is eight).
			DirectImport import(GetSyntheticGltf("skin_many_sets.gltf"));
			REQUIRE(import.UpdateSubAssets().IsOk());
			const Result<Ref<Asset>> mesh = import.Import("Mesh0");
			CHECK(import.HasMessage(ImportMessageSeverity::Error, "more than 8 JOINTS_n / WEIGHTS_n sets"));
			CHECK((mesh.IsError() || std::static_pointer_cast<StaticMesh>(*mesh)->GetMeshData().GetIndexCount() == 0));
		}
		{
			// 12 million skinned vertices without buffers: the skin data counts against the mesh limit.
			DirectImport import(GetSyntheticGltf("skin_huge_bufferless.gltf"));
			REQUIRE(import.UpdateSubAssets().IsOk());
			const Result<Ref<Asset>> mesh = import.Import("Mesh0");
			CHECK((mesh.IsError() || std::static_pointer_cast<StaticMesh>(*mesh)->GetMeshData().GetVertexCount() == 0));
			CHECK(import.HasMessage(ImportMessageSeverity::Error, "12000000 vertices exceed the limit"));
		}
		{
			// Channels sharing a 16-million-key sampler: the clip's total is checked before each channel
			// is read (the first three fail on their key times, the fourth exceeds 1 GiB).
			DirectImport import(GetSyntheticGltf("anim_shared_huge_sampler.gltf"));
			REQUIRE(import.UpdateSubAssets().IsOk());
			const Result<Ref<Asset>> clip = import.Import("Animation0");
			REQUIRE(clip.IsError());
			CHECK(clip.GetError().find("needs more than 1024 MiB for its keys (at channel 3)") != std::string::npos);
		}
		{
			// A 1,100-node chain: its deepest node is beyond the 1,024 levels a channel may target.
			DirectImport import(GetSyntheticGltf("anim_deep_chain.gltf"));
			REQUIRE(import.UpdateSubAssets().IsOk());
			Ref<AnimationClip> clip = import.ImportAs<AnimationClip>("Animation0");
			REQUIRE(clip);
			REQUIRE(clip->GetChannels().size() == 1);
			CHECK(clip->GetChannels()[0].TargetPath == std::vector<std::string>{ "N0", "N1" });
			CHECK(import.HasMessage(ImportMessageSeverity::Error, "its node \"N1099\" is 1100 levels deep, more than the limit of 1024"));
		}
	}

	TEST_CASE("glTF animations: morph-target weights are skipped, other channels import")
	{
		DirectImport import(GetSyntheticGltf("morph.gltf"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		Ref<AnimationClip> clip = import.ImportAs<AnimationClip>("Animation0");
		REQUIRE(clip);
		REQUIRE(clip->GetChannels().size() == 1);
		CHECK(clip->GetChannels()[0].Property == AnimationProperty::Translation);
		CHECK(import.HasMessage(ImportMessageSeverity::Info, "morph-target weight channels were skipped"));
		CHECK(import.ImportAs<Model>());
		CHECK(import.HasMessage(ImportMessageSeverity::Info, "morph targets are not supported"));
		// Without a skin the clip has no root motion.
		CHECK(clip->GetRootMotionPath().empty());
	}

	TEST_CASE("glTF skins: ImportSkins and ImportAnimations off keep the static import")
	{
		DirectImport import(GetSyntheticGltf("skinned.gltf"));
		import.GetSettings().Set("ImportSkins", Value::Bool(false));
		import.GetSettings().Set("ImportAnimations", Value::Bool(false));
		REQUIRE(import.UpdateSubAssets().IsOk());
		CHECK(Keys(import.GetSubAssets()) == std::vector<std::string>{ "Mesh0" });
		Ref<StaticMesh> mesh = import.ImportAs<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		CHECK_FALSE(mesh->GetMeshData().IsSkinned());
		Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);
		CHECK(model->GetDescription().Skins.empty());
		CHECK(model->GetDescription().Animations.empty());
		CHECK(import.HasMessage(ImportMessageSeverity::Info, "ImportSkins is off"));
	}

	TEST_CASE("glTF animations: RootMotionNode picks the root-motion node by name")
	{
		DirectImport import(GetSyntheticGltf("skinned.gltf"));
		import.GetSettings().Set("RootMotionNode", Value::String("Tip"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		Ref<AnimationClip> bend = import.ImportAs<AnimationClip>("Animation0");
		REQUIRE(bend);
		CHECK(bend->GetRootMotionPath() == std::vector<std::string>{ "Rig", "Root", "Tip" });
		CHECK(bend->GetRootTranslationChannel() == AnimationClip::NoChannel);
		CHECK(bend->GetRootRotationChannel() == 0);

		DirectImport missing(GetSyntheticGltf("skinned.gltf"));
		missing.GetSettings().Set("RootMotionNode", Value::String("Nowhere"));
		REQUIRE(missing.UpdateSubAssets().IsOk());
		Ref<AnimationClip> clip = missing.ImportAs<AnimationClip>("Animation0");
		REQUIRE(clip);
		CHECK(clip->GetRootMotionPath().empty());
		CHECK(missing.HasMessage(ImportMessageSeverity::Warning, "RootMotionNode 'Nowhere' is not a node"));
	}

	TEST_CASE("glTF animations: VerticalRootMotion Drop keeps the root node at its resting height")
	{
		// "Hips" in a Z-up rig (Rig lies on its back): its local Z is the model's height. Rests at height 1, moves
		// to (1, 2, 3) within a second.
		const std::array<float, 8> data = { 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 2.0f, 3.0f };
		const std::string buffer = Base64::Encode(std::string_view(reinterpret_cast<const char*>(data.data()), sizeof(data)));
		TemporaryDirectory directory("MelaphyreRootMotion");
		const std::filesystem::path file = directory / "ZUp.gltf";
		const std::string text = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
"nodes":[{"name":"Rig","children":[1],"rotation":[-0.70710678,0,0,0.70710678]},{"name":"Hips","translation":[0,0,1]}],
"animations":[{"name":"Hop","channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}],"samplers":[{"input":0,"output":1}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[1]},{"bufferView":1,"componentType":5126,"count":2,"type":"VEC3"}],
"bufferViews":[{"buffer":0,"byteLength":8},{"buffer":0,"byteOffset":8,"byteLength":24}],
"buffers":[{"byteLength":32,"uri":"data:application/octet-stream;base64,)" +
			buffer + R"("}]})";
		REQUIRE(FileSystem::WriteText(file, text).IsOk());
		const auto keys = [&file](std::string_view vertical) {
			DirectImport import(file);
			import.GetSettings().Set("RootMotionNode", Value::String("Hips"));
			import.GetSettings().Set("VerticalRootMotion", Value::String(std::string(vertical)));
			REQUIRE(import.UpdateSubAssets().IsOk());
			const Ref<AnimationClip> clip = import.ImportAs<AnimationClip>("Animation0");
			REQUIRE(clip);
			REQUIRE(clip->GetRootTranslationChannel() == 0);
			return clip->GetChannels()[0].Values;
		};
		const std::vector<glm::vec4> kept = keys("Keep");
		CHECK(Near(glm::vec3(kept[1]), glm::vec3(1.0f, 2.0f, 3.0f)));
		const std::vector<glm::vec4> dropped = keys("Drop");
		REQUIRE(dropped.size() == 2);
		CHECK(Near(glm::vec3(dropped[0]), glm::vec3(0.0f, 0.0f, 1.0f)));
		CHECK(Near(glm::vec3(dropped[1]), glm::vec3(1.0f, 2.0f, 1.0f)));
	}

	TEST_CASE("RootMotionSettings: cubic keys, scaled rigs and rigs without a height")
	{
		RootMotionSettings settings;
		AnimationChannel channel;
		channel.Interpolation = AnimationInterpolation::CubicSpline;
		channel.Times = { 0.0f };
		// In-tangent, value, out-tangent.
		channel.Values = { glm::vec4(1.0f, 2.0f, 3.0f, 0.0f), glm::vec4(4.0f, 5.0f, 6.0f, 0.0f), glm::vec4(7.0f, 8.0f, 9.0f, 0.0f) };
		const std::vector<glm::vec4> before = channel.Values;
		settings.Apply(channel, glm::mat3(2.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		CHECK(channel.Values == before); // Keep

		settings.DropVertical = true;
		settings.Apply(channel, glm::mat3(0.0f), glm::vec3(0.0f));
		CHECK(channel.Values == before); // no height in a rig squashed flat
		settings.Apply(channel, glm::mat3(2.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		CHECK(Near(glm::vec3(channel.Values[0]), glm::vec3(1.0f, 0.0f, 3.0f)));
		CHECK(Near(glm::vec3(channel.Values[1]), glm::vec3(4.0f, 1.0f, 6.0f)));
		CHECK(Near(glm::vec3(channel.Values[2]), glm::vec3(7.0f, 0.0f, 9.0f)));
	}

	TEST_CASE("ModelInstantiator: skinned meshes get their bones, the root an Animator")
	{
		DirectImport import(GetSyntheticGltf("skinned.gltf"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);

		Scene scene("Test");
		Entity root = ModelInstantiator::Instantiate(scene, *model);
		REQUIRE(root);
		CHECK(root.HasComponent<AnimatorComponent>());
		CHECK(static_cast<uint64_t>(root.GetComponent<AnimatorComponent>().Controller) == 0);

		Entity bar = scene.FindEntityByName("Bar");
		REQUIRE(bar);
		CHECK_FALSE(bar.HasComponent<MeshRendererComponent>());
		REQUIRE(bar.HasComponent<SkinnedMeshRendererComponent>());
		const SkinnedMeshRendererComponent& renderer = bar.GetComponent<SkinnedMeshRendererComponent>();
		CHECK(renderer.Mesh == import.GetHandle("Mesh0"));
		CHECK(renderer.Skeleton == import.GetHandle("Skeleton0"));
		CHECK(renderer.Bones == std::vector<UUID>{ scene.FindEntityByName("Root").GetUUID(), scene.FindEntityByName("Tip").GetUUID() });

		// Duplicating the model remaps the bones to the copies.
		Entity copy = scene.DuplicateEntity(root);
		REQUIRE(copy);
		Entity copiedBar;
		for (UUID child : copy.GetComponent<RelationshipComponent>().Children)
		{
			Entity rig = scene.GetEntityByUUID(child);
			for (UUID grandChild : rig.GetComponent<RelationshipComponent>().Children)
			{
				if (scene.GetEntityByUUID(grandChild).GetName() == "Bar")
					copiedBar = scene.GetEntityByUUID(grandChild);
			}
		}
		REQUIRE(copiedBar);
		const std::vector<UUID>& copiedBones = copiedBar.GetComponent<SkinnedMeshRendererComponent>().Bones;
		REQUIRE(copiedBones.size() == 2);
		CHECK(copiedBones[0] != renderer.Bones[0]);
		CHECK(scene.IsDescendantOf(scene.GetEntityByUUID(copiedBones[1]), copy));
	}

	TEST_CASE("Skinned meshes: welding and appending keep the skin data")
	{
		MeshData part;
		part.Positions = { glm::vec3(0), glm::vec3(1, 0, 0), glm::vec3(0, 1, 0), glm::vec3(0) };
		part.Joints = { glm::u16vec4(0), glm::u16vec4(1, 0, 0, 0), glm::u16vec4(1, 0, 0, 0), glm::u16vec4(2, 0, 0, 0) };
		part.Weights = { glm::vec4(1, 0, 0, 0), glm::vec4(1, 0, 0, 0), glm::vec4(1, 0, 0, 0), glm::vec4(1, 0, 0, 0) };
		part.Indices = { 0, 1, 2, 3, 1, 2 };
		MeshProcessing::WeldVertices(part);
		// Vertices 0 and 3 share every attribute but their joint: both stay.
		CHECK(part.GetVertexCount() == 4);
		CHECK(part.Joints.size() == 4);

		MeshData mesh;
		MeshData plain;
		plain.Positions = { glm::vec3(0), glm::vec3(1, 0, 0), glm::vec3(0, 1, 0) };
		plain.Indices = { 0, 1, 2 };
		plain.FillMissingAttributes();
		MeshProcessing::AppendPart(mesh, plain, "Plain", 0);
		MeshProcessing::AppendPart(mesh, part, "Skinned", 0);
		REQUIRE(mesh.IsSkinned());
		REQUIRE(mesh.Joints.size() == 7);
		// The unskinned part follows joint 0.
		CHECK(mesh.Joints[0] == glm::u16vec4(0));
		CHECK(mesh.Weights[0] == glm::vec4(1, 0, 0, 0));
		CHECK(mesh.Joints[6] == glm::u16vec4(2, 0, 0, 0));
		mesh.ComputeJointBounds();
		CHECK(mesh.GetJointCount() == 3);
		CHECK(mesh.Validate().IsOk());

		mesh.Weights[1] = glm::vec4(0.5f, 0, 0, 0);
		CHECK(mesh.Validate().IsError());
		mesh.Weights[1] = glm::vec4(1, 0, 0, 0);
		mesh.Joints[1] = glm::u16vec4(7, 0, 0, 0);
		CHECK(mesh.Validate().IsError()); // joint 7 has no bounds
	}

	TEST_CASE("glTF skins: the UAL humanoid and its root-motion variant")
	{
		DirectImport import(GetSampleModel("UAL1_Standard.glb"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		size_t clips = 0;
		for (const SubAssetEntry& entry : import.GetSubAssets())
			clips += entry.Type == AssetType::AnimationClip ? 1 : 0;
		CHECK(clips == 43);

		Ref<Skeleton> skeleton = import.ImportAs<Skeleton>("Skeleton0");
		REQUIRE(skeleton);
		CHECK(skeleton->GetJointCount() == 65);
		CHECK(skeleton->GetJoints()[0].Name == "root");
		CHECK(skeleton->GetJoints()[0].Parent == -1);
		const std::optional<uint32_t> hand = skeleton->FindJoint("hand_r");
		REQUIRE(hand);
		CHECK(skeleton->GetJoints()[*hand].Parent >= 0);

		Ref<StaticMesh> mesh = import.ImportAs<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		CHECK(mesh->GetMeshData().IsSkinned());
		CHECK(mesh->GetMeshData().GetJointCount() <= 65);
		CHECK(mesh->GetSubmeshes().size() == 2);
		CHECK(import.CountMessages(ImportMessageSeverity::Error) == 0);

		const SubAssetEntry* walkEntry = nullptr;
		for (const SubAssetEntry& entry : import.GetSubAssets())
		{
			if (entry.Name == "Walk_Loop")
				walkEntry = &entry;
		}
		REQUIRE(walkEntry);
		Ref<AnimationClip> walk = import.ImportAs<AnimationClip>(walkEntry->Key);
		REQUIRE(walk);
		CHECK(walk->GetDuration() == doctest::Approx(4.0f / 3.0f).epsilon(1e-3));
		CHECK(walk->GetChannels().size() == 195);
		CHECK(walk->GetRootMotionPath() == std::vector<std::string>{ "Armature", "root" });
		REQUIRE(walk->GetRootTranslationChannel() >= 0);

		// The _RM file moves the root joint forward 1.3 m per walk cycle (along +Z in its parent).
		DirectImport rootMotion(GetSampleModel("UAL1_Standard_RM.glb"));
		REQUIRE(rootMotion.UpdateSubAssets().IsOk());
		Ref<AnimationClip> walkRM = rootMotion.ImportAs<AnimationClip>(walkEntry->Key);
		REQUIRE(walkRM);
		const AnimationChannel& channel = walkRM->GetChannels()[static_cast<size_t>(walkRM->GetRootTranslationChannel())];
		CHECK(channel.Values.back().z == doctest::Approx(1.3f).epsilon(1e-3));
		CHECK(channel.Values.front().z == doctest::Approx(0.0f));
	}
}
