#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Audio/AudioTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Audio/AudioClip.h"
#include "Melaphyre/Audio/AudioClipImporter.h"
#include "Melaphyre/Physics/PhysicsAssets.h"
#include "Melaphyre/Scene/Entity.h"

// The asset system connected to the modules that consume assets (Engine::Initialize wires them):
// audio clips imported as assets, and mesh colliders built from mesh assets.

using namespace Melaphyre;

namespace {

	// Makes `manager` the active asset manager for the duration of a test.
	class ScopedActiveAssetManager
	{
	public:
		explicit ScopedActiveAssetManager(Ref<AssetManagerBase> manager) { AssetManager::SetActive(std::move(manager)); }
		~ScopedActiveAssetManager() { AssetManager::SetActive(nullptr); }

		ScopedActiveAssetManager(const ScopedActiveAssetManager&) = delete;
		ScopedActiveAssetManager& operator=(const ScopedActiveAssetManager&) = delete;
	};

}

TEST_SUITE("Integration")
{
	TEST_CASE("Assets: audio files import as AudioClip assets and feed the audio provider")
	{
		Tests::TestProject project;
		const std::vector<int16_t> samples = Tests::MakeSine16(4410, 1, 44100);
		std::filesystem::create_directories(project.GetPath("Assets/Sounds"));
		Tests::WriteWav16(project.GetPath("Assets/Sounds/Beep.wav"), samples, 1, 44100);

		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		Result<AssetHandle> handle = manager->ImportAsset("Assets/Sounds/Beep.wav");
		REQUIRE_MESSAGE(handle.IsOk(), (handle.IsOk() ? "" : handle.GetError()));
		CHECK(manager->GetAssetType(*handle) == AssetType::AudioClip);

		ScopedActiveAssetManager active(manager);
		AssetAudioClipProvider provider;
		Ref<AudioClip> clip = provider.GetAudioClip(*handle);
		REQUIRE(clip);
		CHECK(clip->GetChannels() == 1);
		CHECK(clip->GetSampleRate() == 44100);
		CHECK(clip->GetLengthInFrames() == 4410);
		CHECK(clip->GetHandle() == *handle);
		CHECK(provider.GetAudioClip(*handle) == clip); // cached by the asset manager
		CHECK_FALSE(provider.GetAudioClip(AssetHandle(0)));
		CHECK_FALSE(provider.GetAudioClip(BuiltinAssets::Cube)); // not a clip
	}

	TEST_CASE("Assets: audio import settings choose the load type")
	{
		const AudioClipImporter importer;
		const ImportSettingsSchema& schema = importer.GetSettingsSchema();
		REQUIRE(schema.size() == 1);
		CHECK(schema[0].Name == "LoadType");
		CHECK(schema[0].Choices.size() == 3);
		CHECK(importer.GetExtensions().size() == 4);
	}

	TEST_CASE("Assets: built-in meshes become mesh-collider triangles")
	{
		Result<MeshColliderData> cube = LoadMeshColliderFromAssets(BuiltinAssets::Cube);
		REQUIRE_MESSAGE(cube.IsOk(), (cube.IsOk() ? "" : cube.GetError()));
		CHECK(cube->Indices.size() % 3 == 0);
		CHECK(cube->Indices.size() / 3 >= 12);
		for (uint32_t index : cube->Indices)
			REQUIRE(index < cube->Positions.size());

		CHECK(LoadMeshColliderFromAssets(AssetHandle(0)).IsError());
		CHECK(LoadMeshColliderFromAssets(BuiltinAssets::White).IsError());
	}

	TEST_CASE("Assets: meshes with bad indices are refused for colliders")
	{
		MeshData data;
		data.Positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
		data.Indices = { 0, 1, 5 };
		Submesh submesh;
		submesh.IndexCount = 3;
		submesh.VertexCount = 3;
		data.Submeshes.push_back(submesh);
		const StaticMesh mesh(std::move(data), "Broken");
		CHECK(MakeMeshColliderData(mesh).IsError());
	}

	TEST_CASE("Assets: a body lands on a mesh collider built from the built-in plane")
	{
		Scene scene("MeshColliderLanding");
		scene.SetFixedTimestep(1.0f / 60.0f);

		Entity ground = scene.CreateEntity("Ground");
		ground.GetTransform().Scale = { 20.0f, 1.0f, 20.0f };
		ground.AddComponent<MeshColliderComponent>().Mesh = BuiltinAssets::Plane;

		Entity box = scene.CreateEntity("Box");
		box.GetTransform().Translation = { 0.0f, 3.0f, 0.0f };
		box.AddComponent<BoxColliderComponent>();
		box.AddComponent<RigidbodyComponent>();

		scene.OnRuntimeStart();
		for (int frame = 0; frame < 180; frame++)
			scene.OnUpdateRuntime(1.0f / 60.0f);
		const float height = scene.GetWorldTransform(box)[3].y;
		scene.OnRuntimeStop();

		CHECK(height == doctest::Approx(0.5f).epsilon(0.05));
	}
}
