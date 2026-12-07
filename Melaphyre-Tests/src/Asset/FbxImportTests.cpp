#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/AnimationClip.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/ModelInstantiator.h"
#include "Melaphyre/Asset/Skeleton.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Asset/Cache/ImportArtifactCache.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <optional>
#include <set>
#include <string>

// FBX import through ufbx (Docs/Design/AssetPipeline.md §6): synthetic ASCII files from
// Assets/Synthetic/generate.py, and the Universal Animation Library character (CC0, Quaternius) when
// MP_TEST_UAL_FBX names it.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	std::filesystem::path GetSyntheticFbx(std::string_view name)
	{
		return GetTestAssetsDirectory() / "Synthetic" / "FBX" / FileSystem::FromUTF8(name);
	}

	// Two polls make the watcher report a change (it waits for a stable size and time).
	void ApplyFileChanges(EditorAssetManager& manager)
	{
		manager.PollFileChanges();
		manager.PollFileChanges();
		manager.Update();
	}

	const SubAssetEntry* FindEntry(const DirectImport& import, std::string_view key)
	{
		for (const SubAssetEntry& entry : import.GetSubAssets())
		{
			if (entry.Key == key)
				return &entry;
		}
		return nullptr;
	}

	// The mesh's bounds once its node places it (the axis conversion may live in the node's transform).
	AABB PlacedBounds(const StaticMesh& mesh, const ModelNode& node)
	{
		const glm::mat4 transform = glm::translate(glm::mat4(1.0f), node.Translation) * glm::mat4_cast(node.Rotation) * glm::scale(glm::mat4(1.0f), node.Scale);
		AABB bounds;
		for (const glm::vec3& position : mesh.GetMeshData().Positions)
			bounds.Expand(glm::vec3(transform * glm::vec4(position, 1.0f)));
		return bounds;
	}

	glm::vec3 PlacedSize(const StaticMesh& mesh, const ModelNode& node, bool* topFacesUp = nullptr)
	{
		const glm::mat4 transform = glm::translate(glm::mat4(1.0f), node.Translation) * glm::mat4_cast(node.Rotation) * glm::scale(glm::mat4(1.0f), node.Scale);
		AABB bounds;
		const MeshData& data = mesh.GetMeshData();
		for (const glm::vec3& position : data.Positions)
			bounds.Expand(glm::vec3(transform * glm::vec4(position, 1.0f)));
		if (topFacesUp)
		{
			*topFacesUp = false;
			for (size_t i = 0; i < data.Positions.size(); i++)
			{
				const glm::vec3 position = glm::vec3(transform * glm::vec4(data.Positions[i], 1.0f));
				const glm::vec3 normal = glm::normalize(glm::mat3(transform) * data.Normals[i]);
				*topFacesUp = *topFacesUp || (position.y > bounds.Max.y - 0.01f && normal.y > 0.99f);
			}
		}
		return bounds.GetSize();
	}

	// The Universal Animation Library's Unity FBX (23.7 MB, CC0, Quaternius) is not in the repository: the
	// tests that use it read its path from MP_TEST_UAL_FBX and skip without it.
	std::optional<std::filesystem::path> GetUalFbx()
	{
		const std::optional<std::string> path = Platform::GetEnv("MP_TEST_UAL_FBX");
		if (!path || path->empty())
		{
			MESSAGE("skipped: set MP_TEST_UAL_FBX to the path of UAL1_Standard.fbx (Universal Animation Library [Standard], Unity folder) to run this test");
			return std::nullopt;
		}
		return FileSystem::FromUTF8(*path);
	}

	const AnimationChannel* FindChannel(const AnimationClip& clip, std::string_view node, AnimationProperty property)
	{
		for (const AnimationChannel& channel : clip.GetChannels())
		{
			if (!channel.TargetPath.empty() && channel.TargetPath.back() == node && channel.Property == property)
				return &channel;
		}
		return nullptr;
	}

}

TEST_SUITE("Asset")
{
	TEST_CASE("FBX import: a Z-up centimetre box arrives Y-up in metres with its material")
	{
		DirectImport import(GetSyntheticFbx("cube_zup_cm.fbx"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		REQUIRE(FindEntry(import, "Mesh0"));
		REQUIRE(FindEntry(import, "Material0"));
		CHECK(FindEntry(import, "Material0")->Name == "Red");

		Ref<StaticMesh> mesh = import.ImportAs<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);
		REQUIRE(model->GetDescription().Nodes.size() == 1);
		const ModelNode& node = model->GetDescription().Nodes[0];
		// 200 x 400 x 600 cm, Z up: 2 m wide, 6 m tall, 4 m deep once placed; the top face's outward
		// normal points up.
		bool up = false;
		const glm::vec3 size = PlacedSize(*mesh, node, &up);
		CHECK(size.x == doctest::Approx(2.0f));
		CHECK(size.y == doctest::Approx(6.0f));
		CHECK(size.z == doctest::Approx(4.0f));
		CHECK(up);
		CHECK(mesh->GetMeshData().GetTriangleCount() == 12);
		CHECK(mesh->GetMeshData().GetVertexCount() == 24); // a normal per face: corners split
		REQUIRE(mesh->GetSubmeshes().size() == 1);
		CHECK(mesh->GetSubmeshes()[0].DefaultMaterial == import.GetHandle("Material0"));

		Ref<Material> material = import.ImportAs<Material>("Material0");
		REQUIRE(material);
		CHECK(material->GetProperties().BaseColor.r == doctest::Approx(1.0f));
		CHECK(material->GetProperties().BaseColor.g == doctest::Approx(0.0f));

		CHECK(node.Name == "Cube");
		CHECK(node.Mesh == import.GetHandle("Mesh0"));
		CHECK(node.Materials == std::vector<AssetHandle>{ import.GetHandle("Material0") });
		CHECK(import.CountMessages(ImportMessageSeverity::Error) == 0);

		// Placed 1 m along +X and 0.5 m up; FlipFacing turns the frame about +Y (X and Z change sign).
		const AABB placed = PlacedBounds(*mesh, node);
		CHECK(placed.GetCenter().x == doctest::Approx(1.0f));
		CHECK(placed.GetCenter().y == doctest::Approx(0.5f));
		DirectImport flipped(GetSyntheticFbx("cube_zup_cm.fbx"));
		flipped.GetSettings().Set("FlipFacing", Value::Bool(true));
		REQUIRE(flipped.UpdateSubAssets().IsOk());
		const AABB turned = PlacedBounds(*flipped.ImportAs<StaticMesh>("Mesh0"), flipped.ImportAs<Model>()->GetDescription().Nodes[0]);
		CHECK(turned.GetCenter().x == doctest::Approx(-1.0f));
		CHECK(turned.GetCenter().y == doctest::Approx(0.5f));
		CHECK(turned.GetSize().y == doctest::Approx(6.0f));

		// ImportScale applies after the conversion to metres.
		DirectImport scaled(GetSyntheticFbx("cube_zup_cm.fbx"));
		scaled.GetSettings().Set("ImportScale", Value::Float(0.5));
		REQUIRE(scaled.UpdateSubAssets().IsOk());
		CHECK(PlacedSize(*scaled.ImportAs<StaticMesh>("Mesh0"), scaled.ImportAs<Model>()->GetDescription().Nodes[0]).y == doctest::Approx(3.0f));
	}

	TEST_CASE("FBX import: a skinned bar with its skeleton and two baked clips")
	{
		DirectImport import(GetSyntheticFbx("skinned.fbx"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		for (std::string_view key : { "Mesh0", "Material0", "Skeleton0", "Animation0", "Animation1" })
		{
			INFO(key);
			CHECK(FindEntry(import, key));
		}

		Ref<Skeleton> skeleton = import.ImportAs<Skeleton>("Skeleton0");
		REQUIRE(skeleton);
		REQUIRE(skeleton->GetJointCount() == 2);
		CHECK(skeleton->GetJoints()[0].Name == "Root");
		CHECK(skeleton->GetJoints()[0].Parent == -1);
		CHECK(skeleton->GetJoints()[1].Name == "Tip");
		CHECK(skeleton->GetJoints()[1].Parent == 0);
		// The Tip's inverse bind matrix moves the bind pose 1 m down.
		CHECK(skeleton->GetJoints()[1].InverseBindMatrix[3].y == doctest::Approx(-1.0f));

		Ref<StaticMesh> mesh = import.ImportAs<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		const MeshData& data = mesh->GetMeshData();
		REQUIRE(data.IsSkinned());
		CHECK(data.GetJointCount() == 2);
		CHECK(data.Bounds.GetSize().y == doctest::Approx(2.0f));
		for (size_t i = 0; i < data.Positions.size(); i++)
		{
			// The lowest row follows Root alone, the highest Tip alone.
			if (data.Positions[i].y < 0.01f)
				CHECK(data.Weights[i][static_cast<int>(std::find(&data.Joints[i][0], &data.Joints[i][0] + 4, 0) - &data.Joints[i][0]) % 4] == doctest::Approx(1.0f));
			if (data.Positions[i].y > 1.99f)
				CHECK(data.Weights[i][static_cast<int>(std::find(&data.Joints[i][0], &data.Joints[i][0] + 4, 1) - &data.Joints[i][0]) % 4] == doctest::Approx(1.0f));
		}

		std::set<std::string> names;
		for (std::string_view key : { "Animation0", "Animation1" })
		{
			Ref<AnimationClip> clip = import.ImportAs<AnimationClip>(key);
			REQUIRE(clip);
			names.insert(clip->GetName());
			if (clip->GetName() == "Bend")
			{
				CHECK(clip->GetDuration() == doctest::Approx(1.0f).epsilon(0.01));
				const AnimationChannel* rotation = FindChannel(*clip, "Tip", AnimationProperty::Rotation);
				REQUIRE(rotation);
				CHECK(rotation->TargetPath == std::vector<std::string>{ "Root", "Tip" });
				const glm::vec4 last = rotation->Values.back();
				const glm::quat expected = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
				CHECK(std::abs(glm::dot(glm::quat(last.w, last.x, last.y, last.z), expected)) == doctest::Approx(1.0f).epsilon(0.001));
				// Root motion comes from the skeleton's root joint.
				CHECK(clip->GetRootMotionPath() == std::vector<std::string>{ "Root" });
			}
			else
			{
				CHECK(clip->GetDuration() == doctest::Approx(0.5f).epsilon(0.01));
				const AnimationChannel* translation = FindChannel(*clip, "Root", AnimationProperty::Translation);
				REQUIRE(translation);
				CHECK(translation->Values.back().y == doctest::Approx(1.0f).epsilon(0.001));
				CHECK(clip->GetRootTranslationChannel() != AnimationClip::NoChannel);
			}
		}
		CHECK(names == std::set<std::string>{ "Bend", "Lift" });

		// The model binds the skinned mesh to the joints' nodes.
		Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);
		const ModelDescription& description = model->GetDescription();
		REQUIRE(description.Skins.size() == 1);
		CHECK(description.Skins[0].Skeleton == import.GetHandle("Skeleton0"));
		REQUIRE(description.Skins[0].JointNodes.size() == 2);
		CHECK(description.Nodes[static_cast<size_t>(description.Skins[0].JointNodes[1])].Name == "Tip");
		CHECK(description.Animations.size() == 2);
		const auto bar = std::find_if(description.Nodes.begin(), description.Nodes.end(), [](const ModelNode& node) { return node.Name == "Bar"; });
		REQUIRE(bar != description.Nodes.end());
		CHECK(bar->Skin == 0);
	}

	TEST_CASE("FBX import: settings leave out materials, skins and animations")
	{
		DirectImport import(GetSyntheticFbx("skinned.fbx"));
		import.GetSettings().Set("ImportMaterials", Value::Bool(false));
		import.GetSettings().Set("ImportSkins", Value::Bool(false));
		import.GetSettings().Set("ImportAnimations", Value::Bool(false));
		REQUIRE(import.UpdateSubAssets().IsOk());
		REQUIRE(import.GetSubAssets().size() == 1);
		CHECK(import.GetSubAssets()[0].Key == "Mesh0");
		Ref<StaticMesh> mesh = import.ImportAs<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		CHECK_FALSE(mesh->GetMeshData().IsSkinned());
		Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);
		CHECK(model->GetDescription().Skins.empty());
		CHECK(model->GetDescription().Animations.empty());
	}

	TEST_CASE("FBX import: non-finite transforms and singular bind matrices are refused")
	{
		// 1e400 parses as infinity and 1e300 does not fit a float: ufbx keeps both (its own parser, the same
		// everywhere), and the model and the skeleton refuse them.
		for (std::string_view file : { "infinite_joint.fbx", "huge_joint.fbx" })
		{
			INFO(file);
			DirectImport import(GetSyntheticFbx(file));
			REQUIRE(import.UpdateSubAssets().IsOk());
			Result<Ref<Asset>> model = import.Import();
			REQUIRE(model.IsError());
			CHECK(model.GetError().find("not finite") != std::string::npos);
			Result<Ref<Asset>> skeleton = import.Import("Skeleton0");
			REQUIRE(skeleton.IsError());
			CHECK(skeleton.GetError().find("not finite") != std::string::npos);
		}

		DirectImport singular(GetSyntheticFbx("singular_bind.fbx"));
		REQUIRE(singular.UpdateSubAssets().IsOk());
		Result<Ref<Asset>> skeleton = singular.Import("Skeleton0");
		REQUIRE(skeleton.IsError());
		CHECK(skeleton.GetError().find("singular") != std::string::npos);
	}

	TEST_CASE("FBX import: malformed files are errors, never crashes")
	{
		for (std::string_view name : { "not_fbx.fbx", "bad_binary.fbx", "truncated.fbx" })
		{
			INFO(name);
			DirectImport import(GetSyntheticFbx(name));
			Result<void> table = import.UpdateSubAssets();
			Result<Ref<Asset>> model = import.Import();
			const bool failed = table.IsError() || model.IsError();
			CHECK(failed);
		}
		DirectImport import(GetSyntheticFbx("skinned.fbx"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		CHECK(import.Import("Mesh7").IsError());
		CHECK(import.Import("Animation9").IsError());
		CHECK(import.Import("Bogus0").IsError());
	}

	TEST_CASE("FBX import: the Universal Animation Library character imports, binds and animates")
	{
		const std::optional<std::filesystem::path> file = GetUalFbx();
		if (!file)
			return;
		REQUIRE_MESSAGE(FileSystem::Exists(*file), "MP_TEST_UAL_FBX names a missing file: ", FileSystem::ToUTF8(*file));
		DirectImport import(*file);
		// Exported for Unity: in a right-handed frame the character faces -Z, the glTF version +Z.
		import.GetSettings().Set("FlipFacing", Value::Bool(true));
		REQUIRE(import.UpdateSubAssets().IsOk());
		size_t clips = 0;
		for (const SubAssetEntry& entry : import.GetSubAssets())
			clips += entry.Type == AssetType::AnimationClip ? 1 : 0;
		CHECK(clips >= 40);

		Ref<Model> model = import.ImportAs<Model>();
		REQUIRE(model);
		const ModelDescription& description = model->GetDescription();
		REQUIRE(description.Skins.size() >= 1);
		Ref<Skeleton> skeleton = import.ImportAs<Skeleton>("Skeleton0");
		REQUIRE(skeleton);
		CHECK(skeleton->GetJointCount() > 40);

		// A human in metres, standing on +Y, arms out (T pose: as wide as tall, shallow).
		AssetHandle meshHandle = 0;
		for (const ModelNode& node : description.Nodes)
		{
			if (node.Mesh != 0 && node.Skin >= 0)
				meshHandle = node.Mesh;
		}
		REQUIRE(meshHandle != 0);
		std::string meshKey;
		for (const SubAssetEntry& entry : import.GetSubAssets())
		{
			if (entry.Handle == meshHandle)
				meshKey = entry.Key;
		}
		Ref<StaticMesh> mesh = import.ImportAs<StaticMesh>(meshKey);
		REQUIRE(mesh);
		CHECK(mesh->GetMeshData().IsSkinned());
		CHECK(mesh->GetMeshData().GetJointCount() <= skeleton->GetJointCount());
		const glm::vec3 size = mesh->GetBounds().GetSize();
		CHECK(size.y > 1.4f);
		CHECK(size.y < 2.2f);
		CHECK(size.y > 3.0f * size.z);

		// The same character from the glTF pipeline (Projects/AnimationDemo): every joint the two share
		// stands in the same place at bind time, so units, axes and bind matrices agree.
		DirectImport gltf(FileSystem::FromUTF8(MP_SOURCE_DIR) / "Projects" / "AnimationDemo" / "Assets" / "Models" / "UAL1_Standard.glb");
		REQUIRE(gltf.UpdateSubAssets().IsOk());
		Ref<Skeleton> reference = gltf.ImportAs<Skeleton>("Skeleton0");
		REQUIRE(reference);
		size_t shared = 0;
		float largest = 0.0f;
		for (const SkeletonJoint& joint : skeleton->GetJoints())
		{
			const std::optional<uint32_t> other = reference->FindJoint(joint.Name);
			if (!other)
				continue;
			const glm::vec3 position = glm::vec3(glm::inverse(joint.InverseBindMatrix)[3]);
			const glm::vec3 expected = glm::vec3(glm::inverse(reference->GetJoints()[*other].InverseBindMatrix)[3]);
			largest = std::max(largest, glm::length(position - expected));
			shared++;
		}
		INFO("joints shared with the glTF rig: ", shared, ", largest distance ", largest, " m");
		CHECK(shared > 40);
		CHECK(largest < 0.02f);

		// A clip animates the skeleton's joints by their node paths.
		Ref<AnimationClip> clip = import.ImportAs<AnimationClip>("Animation0");
		REQUIRE(clip);
		CHECK(clip->GetDuration() > 0.1f);
		size_t matched = 0;
		for (const AnimationChannel& channel : clip->GetChannels())
			matched += skeleton->FindJoint(channel.TargetPath.back()).has_value() ? 1 : 0;
		CHECK(matched > 20);

		// The instantiated model has a skinned renderer bound to bone entities and an Animator.
		Scene scene("UAL");
		Entity root = ModelInstantiator::Instantiate(scene, *model);
		REQUIRE(root);
		CHECK(root.HasComponent<AnimatorComponent>());
		bool bound = false;
		for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
		{
			if (entity.HasComponent<SkinnedMeshRendererComponent>())
				bound = bound || entity.GetComponent<SkinnedMeshRendererComponent>().Bones.size() == skeleton->GetJointCount();
		}
		CHECK(bound);
		CHECK(import.CountMessages(ImportMessageSeverity::Error) == 0);
	}

	TEST_CASE("FBX import: an image put where the texture search looks first makes the texture stale")
	{
		TestProject project;
		project.Copy(GetSyntheticFbx("textured_cube.fbx"), "Assets/Models/Textured.fbx");
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/Models/Wood.png");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		const AssetHandle texture = *manager->ResolveReference("Assets/Models/Textured.fbx#Texture0");
		const Ref<Texture2D> first = manager->GetAsset<Texture2D>(texture);
		REQUIRE(first);
		CHECK(first->GetWidth() == 4); // found by the absolute file name's name, next to the model
		CHECK(manager->GetArtifactCache()->GetStatistics().Writes == 1);

		// The search looked for Textures/Wood.png first. An image there now: the stored artifact, made
		// while that file was missing, is stale for a new session...
		project.Copy(GetSyntheticImage("gradient64.png"), "Assets/Models/Textures/Wood.png");
		{
			Ref<EditorAssetManager> reopened = project.CreateManager();
			reopened->Scan();
			const Ref<Texture2D> found = reopened->GetAsset<Texture2D>(texture);
			REQUIRE(found);
			CHECK(found->GetWidth() == 64);
			CHECK(reopened->GetArtifactCache()->GetStatistics().Hits == 0);
		}
		// ...and the open editor imports the texture again.
		ApplyFileChanges(*manager);
		const Ref<Texture2D> again = manager->GetAsset<Texture2D>(texture);
		REQUIRE(again);
		CHECK(again->GetWidth() == 64);
	}

	TEST_CASE("FBX import: texture names written with backslashes are found, cached and cooked on every OS")
	{
		// Beside its RelativeFilename (Textures\Wood.png), and next to the model by its FileName's name
		// (C:\Art\Wood.png). Every probe has a name an artifact can hold, so both cache and cook.
		for (const char* location : { "Assets/Models/Textures/Wood.png", "Assets/Models/Wood.png" })
		{
			INFO(location);
			TestProject project;
			project.Copy(GetSyntheticFbx("textured_cube_windows.fbx"), "Assets/Models/Windows.fbx");
			project.Copy(GetSyntheticImage("rgba8.png"), location);
			Ref<EditorAssetManager> manager = project.CreateManager();
			manager->Scan();
			const AssetHandle texture = *manager->ResolveReference("Assets/Models/Windows.fbx#Texture0");
			const Ref<Texture2D> loaded = manager->GetAsset<Texture2D>(texture);
			REQUIRE(loaded);
			CHECK(loaded->GetWidth() == 4);
			const ImportArtifactCache::Statistics statistics = manager->GetArtifactCache()->GetStatistics();
			CHECK(statistics.Writes == 1);
			CHECK(statistics.Uncacheable == 0);
			CHECK(manager->CookAsset(texture).IsOk());
			CHECK(manager->CookAsset(*manager->ResolveReference("Assets/Models/Windows.fbx")).IsOk());
		}
	}
}
