#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/AssetFileWatcher.h"
#include "Melaphyre/Asset/AssetMeta.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/LuaScript.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/RuntimeAssetManager.h"
#include "Melaphyre/Asset/SceneAsset.h"
#include "Melaphyre/Asset/Sprite.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/SceneSerializer.h"

#include <map>
#include <string>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	AssetHandle ReadMetaHandle(const TestProject& project, std::string_view assetPath)
	{
		Result<AssetRecord> record = AssetMetaSerializer::Deserialize(project.ReadText(std::string(assetPath) + ".meta"));
		return record ? record->Handle : AssetHandle(0);
	}

	// A small project: a texture, a material referencing it, a model with external buffers, a script,
	// a prefab and a file no importer handles.
	void FillProject(const TestProject& project)
	{
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/Textures/Wood.png");
		project.WriteText("Assets/Materials/Red.mat", "FileVersion: 1\nMaterial:\n  BaseColor: [1, 0, 0, 1]\n  BaseColorMap: Assets/Textures/Wood.png\n");
		project.Copy(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTest.gltf"), "Assets/Models/Coords.gltf");
		project.Copy(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTest.bin"), "Assets/Models/TextureCoordinateTest.bin");
		project.Copy(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTemplate.png"), "Assets/Models/TextureCoordinateTemplate.png");
		project.Copy(GetKhronosModel("Box/glTF-Binary/Box.glb"), "Assets/Models/Box.glb");
		project.WriteText("Assets/Scripts/Spin.lua", "\xEF\xBB\xBFlocal Spin = {}\nreturn Spin\n");
		project.WriteText("Assets/Notes.txt", "not an asset");
	}

	// Two polls make the watcher report a change (it waits for a stable size and time).
	void ProcessChanges(EditorAssetManager& manager)
	{
		manager.PollFileChanges();
		manager.PollFileChanges();
		manager.Update();
	}

	std::map<std::string, std::string> ReadAllMetas(const TestProject& project)
	{
		std::map<std::string, std::string> metas;
		for (const auto& entry : std::filesystem::recursive_directory_iterator(project.GetPath("Assets")))
		{
			if (entry.path().extension() != ".meta")
				continue;
			const std::string path = AssetPath::ToGenericUTF8(entry.path().lexically_relative(project.GetDirectory()));
			metas[path] = project.ReadText(path);
		}
		return metas;
	}

}

TEST_SUITE("Asset")
{
	TEST_CASE("EditorAssetManager: the first scan creates .meta files; rescans keep them unchanged")
	{
		TestProject project;
		FillProject(project);
		Ref<EditorAssetManager> manager = project.CreateManager();
		const LogCapture log;
		const AssetScanResult first = manager->Scan();
		INFO(log.Describe());
		CHECK(log.Count(LogLevel::Warning) == 0);
		CHECK(first.Registered == 6);
		CHECK(first.CreatedMetas == 6);
		CHECK(first.Skipped == 2); // Notes.txt and the model's .bin
		CHECK(project.Exists("Assets/Textures/Wood.png.meta"));
		CHECK_FALSE(project.Exists("Assets/Notes.txt.meta"));

		const std::string textureMeta = project.ReadText("Assets/Textures/Wood.png.meta");
		CHECK(textureMeta.find("Type: Texture2D\nImporter:\n  Name: Texture\n  Version: 2\nSettings:\n  Usage: Color\n") != std::string::npos);
		const std::string modelMeta = project.ReadText("Assets/Models/Coords.gltf.meta");
		CHECK(modelMeta.find("Key: Mesh0") != std::string::npos);
		CHECK(modelMeta.find("Key: Texture0") != std::string::npos);

		const std::map<std::string, std::string> before = ReadAllMetas(project);
		const AssetHandle texture = ReadMetaHandle(project, "Assets/Textures/Wood.png");
		CHECK(IsPersistentAssetHandle(texture));
		CHECK(manager->GetAssetType(texture) == AssetType::Texture2D);

		// Same files, same seed: byte-identical .meta files (deterministic output).
		TestProject twin;
		FillProject(twin);
		twin.CreateManager()->Scan();
		CHECK(ReadAllMetas(twin).size() == before.size());
		for (const auto& [path, text] : ReadAllMetas(twin))
			CHECK(before.at(path) == text);

		// A rescan (and a new manager with another seed) changes nothing.
		const AssetScanResult second = manager->Scan();
		CHECK(second.CreatedMetas == 0);
		CHECK(second.RewrittenMetas == 0);
		Ref<EditorAssetManager> reopened = project.CreateManager(99);
		const AssetScanResult third = reopened->Scan();
		CHECK(third.CreatedMetas == 0);
		CHECK(third.RewrittenMetas == 0);
		CHECK(ReadAllMetas(project) == before);
		CHECK(reopened->GetAssetType(texture) == AssetType::Texture2D);
	}

	TEST_CASE("EditorAssetManager: loading assets, sub-assets and text references")
	{
		TestProject project;
		FillProject(project);
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		const LogCapture loading;

		const AssetHandle wood = *manager->ResolveReference("Assets/Textures/Wood.png");
		Ref<Texture2D> texture = manager->GetAsset<Texture2D>(wood);
		REQUIRE(texture);
		CHECK(texture->GetWidth() == 4);
		CHECK(manager->GetAssetVersion(wood) == 1);
		CHECK(manager->GetAsset<Texture2D>(wood) == texture);

		Ref<Material> red = manager->GetAsset<Material>(*manager->ResolveReference("Assets/Materials/Red.mat"));
		REQUIRE(red);
		CHECK(red->GetProperties().BaseColorMap == wood);

		const AssetHandle model = *manager->ResolveReference("Assets/Models/Coords.gltf");
		const AssetHandle mesh0 = *manager->ResolveReference("Assets/Models/Coords.gltf#Mesh0");
		CHECK(manager->GetMetadata(mesh0)->Parent == model);
		CHECK(manager->GetReferenceText(mesh0) == "Assets/Models/Coords.gltf#Mesh0");
		CHECK(manager->GetAsset<StaticMesh>(mesh0));
		CHECK(manager->GetAsset<Model>(model)->GetDescription().Nodes.size() == 5);
		INFO(loading.Describe());
		CHECK(loading.Count(LogLevel::Warning) == 0);
		const AssetHandle byName = *manager->ResolveReference("Assets/Models/Coords.gltf#Material:TopLeftMat");
		CHECK(manager->GetAssetType(byName) == AssetType::Material);

		// A model file used for a mesh field resolves to its only mesh.
		CHECK(*manager->ResolveReference("Assets/Models/Box.glb", AssetType::StaticMesh) == *manager->ResolveReference("Assets/Models/Box.glb#Mesh0"));
		CHECK(manager->ResolveReference("Assets/Models/Coords.gltf", AssetType::StaticMesh).IsError()); // five meshes
		CHECK(manager->ResolveReference("Assets/Models/Coords.gltf#Mesh9").IsError());
		CHECK(manager->ResolveReference("Assets/Textures/Wood.png", AssetType::Material).IsError());
		CHECK(manager->ResolveReference("../Assets/Textures/Wood.png").IsError());

		LogCapture log;
		CHECK(*manager->ResolveReference("assets/textures/WOOD.png") == wood);
		CHECK(log.Contains("Path case mismatch"));

		Ref<LuaScript> script = manager->GetAsset<LuaScript>(*manager->ResolveReference("Assets/Scripts/Spin.lua"));
		REQUIRE(script);
		CHECK(script->GetSource() == "local Spin = {}\nreturn Spin\n");
		CHECK(script->GetName() == "Assets/Scripts/Spin.lua");

		CHECK(manager->GetAllAssets(AssetType::Model).size() == 2);
		CHECK(manager->GetAllAssets(AssetType::StaticMesh).size() == 6);
		// Importing the model's texture recorded the image file it read as a dependency.
		CHECK(manager->GetAsset<Texture2D>(*manager->ResolveReference("Assets/Models/Coords.gltf#Texture0")));
		CHECK(manager->GetDependents(*manager->ResolveReference("Assets/Models/TextureCoordinateTemplate.png")) == std::vector<AssetHandle>{ model });
	}

	TEST_CASE("EditorAssetManager: scenes and prefabs resolve text references through the manager")
	{
		TestProject project;
		FillProject(project);
		project.WriteText("Assets/Scenes/Main.scene", R"(FileVersion: 1
Scene: Main
Entities:
  - Entity: 100
    EntityInfo: { Name: Crate }
    Transform: { Translation: [0, 0.5, 0] }
    MeshRenderer: { Mesh: Assets/Models/Box.glb#Mesh0, Materials: [Assets/Materials/Red.mat, Builtin/DefaultMaterial] }
  - Entity: 101
    EntityInfo: { Name: Ball }
    MeshRenderer: { Mesh: Builtin/Sphere, Materials: [Assets/Materials/Missing.mat] }
)");
		project.WriteText("Assets/Prefabs/Box.prefab", R"(FileVersion: 1
Prefab: Box
Entities:
  - Entity: 7
    EntityInfo: { Name: Box }
    MeshRenderer: { Mesh: Assets/Models/Box.glb }
)");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();

		const AssetHandle sceneHandle = *manager->ResolveReference("Assets/Scenes/Main.scene");
		Ref<SceneAsset> sceneAsset = manager->GetAsset<SceneAsset>(sceneHandle);
		REQUIRE(sceneAsset);
		std::vector<std::string> warnings;
		Result<Ref<Scene>> scene = sceneAsset->Load(manager.get(), &warnings);
		REQUIRE(scene.IsOk());
		const MeshRendererComponent& crate = (*scene)->FindEntityByName("Crate").GetComponent<MeshRendererComponent>();
		CHECK(crate.Mesh == *manager->ResolveReference("Assets/Models/Box.glb#Mesh0"));
		CHECK(crate.Materials == std::vector<AssetHandle>{ *manager->ResolveReference("Assets/Materials/Red.mat"), BuiltinAssets::DefaultMaterial });
		const MeshRendererComponent& ball = (*scene)->FindEntityByName("Ball").GetComponent<MeshRendererComponent>();
		CHECK(ball.Mesh == BuiltinAssets::Sphere);
		CHECK(ball.Materials == std::vector<AssetHandle>{ AssetHandle(0) });
		CHECK(warnings.size() == 1); // the missing material

		Ref<Prefab> prefab = manager->GetAsset<Prefab>(*manager->ResolveReference("Assets/Prefabs/Box.prefab"));
		REQUIRE(prefab);
		CHECK(prefab->GetHandle() == *manager->ResolveReference("Assets/Prefabs/Box.prefab"));
		CHECK(prefab->GetRootEntity().GetComponent<MeshRendererComponent>().Mesh == *manager->ResolveReference("Assets/Models/Box.glb#Mesh0"));

		// A file written after the scan resolves at once (registered on demand).
		project.WriteText("Assets/Materials/Late.mat", "FileVersion: 1\nMaterial: { Roughness: 0.2 }\n");
		Result<Ref<Scene>> late = SceneSerializer::Deserialize("FileVersion: 1\nScene: Late\nEntities:\n  - Entity: 5\n    MeshRenderer: { Mesh: Builtin/Cube, Materials: [Assets/Materials/Late.mat] }\n", { manager.get(), nullptr });
		REQUIRE(late.IsOk());
		const AssetHandle lateHandle = (*late)->GetEntityByUUID(5).GetComponent<MeshRendererComponent>().Materials.at(0);
		CHECK(IsPersistentAssetHandle(lateHandle));
		CHECK(project.Exists("Assets/Materials/Late.mat.meta"));
		CHECK(manager->GetAsset<Material>(lateHandle)->GetProperties().Roughness == doctest::Approx(0.2f));
	}

	TEST_CASE("EditorAssetManager: renames with the .meta keep handles; orphans, corrupt and newer .meta files")
	{
		TestProject project;
		FillProject(project);
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		const AssetHandle wood = ReadMetaHandle(project, "Assets/Textures/Wood.png");
		const AssetHandle box = ReadMetaHandle(project, "Assets/Models/Box.glb");

		// Moved outside the editor with the .meta: same handle at the new path.
		project.Rename("Assets/Textures/Wood.png", "Assets/Art/Oak.png");
		project.Rename("Assets/Textures/Wood.png.meta", "Assets/Art/Oak.png.meta");
		// The model's .meta is left behind as an orphan, the model itself deleted.
		project.Remove("Assets/Models/Box.glb");
		// A corrupt .meta and one from a newer engine.
		project.WriteText("Assets/Scripts/Spin.lua.meta", "FileVersion: 1\nHandle: [oops\n");
		project.WriteText("Assets/Future.lua", "return 1\n");
		const std::string future = "FileVersion: 7\nHandle: 31337\nType: LuaScript\n";
		project.WriteText("Assets/Future.lua.meta", future);

		const AssetScanResult scan = manager->Scan();
		CHECK(scan.RemovedOrphanMetas == 1);
		CHECK(scan.CorruptMetas == 1);
		CHECK(scan.Failed == 1);
		CHECK(*manager->ResolveReference("Assets/Art/Oak.png") == wood);
		CHECK_FALSE(manager->IsAssetHandleValid(box));
		CHECK_FALSE(project.Exists("Assets/Models/Box.glb.meta"));
		CHECK(project.Exists("Assets/Scripts/Spin.lua.meta.corrupt"));
		CHECK(IsPersistentAssetHandle(ReadMetaHandle(project, "Assets/Scripts/Spin.lua")));
		CHECK(project.ReadText("Assets/Future.lua.meta") == future);
		CHECK(manager->ResolveReference("Assets/Future.lua").IsError());
	}

	TEST_CASE("EditorAssetManager: copies with the .meta get new handles (older .meta keeps its handle)")
	{
		TestProject project;
		FillProject(project);
		project.CreateManager()->Scan();
		const AssetHandle box = ReadMetaHandle(project, "Assets/Models/Box.glb");
		const std::string boxMeta = project.ReadText("Assets/Models/Box.glb.meta");
		project.Copy(project.GetPath("Assets/Models/Box.glb"), "Assets/Models/Copy.glb");
		project.WriteText("Assets/Models/Copy.glb.meta", boxMeta);
		// The original's .meta must be older for the rule to pick it.
		std::filesystem::last_write_time(project.GetPath("Assets/Models/Box.glb.meta"), std::filesystem::last_write_time(project.GetPath("Assets/Models/Copy.glb.meta")) - std::chrono::hours(1));

		Ref<EditorAssetManager> manager = project.CreateManager(7);
		const AssetScanResult scan = manager->Scan();
		CHECK(scan.DuplicateHandles == 1);
		CHECK(ReadMetaHandle(project, "Assets/Models/Box.glb") == box);
		const AssetHandle copy = ReadMetaHandle(project, "Assets/Models/Copy.glb");
		CHECK(copy != box);
		CHECK(IsPersistentAssetHandle(copy));
		// Sub-assets were duplicated too and got fresh handles.
		const AssetHandle originalMesh = *manager->ResolveReference("Assets/Models/Box.glb#Mesh0");
		const AssetHandle copiedMesh = *manager->ResolveReference("Assets/Models/Copy.glb#Mesh0");
		CHECK(originalMesh != copiedMesh);
		CHECK(manager->GetAsset<StaticMesh>(copiedMesh));
	}

	TEST_CASE("EditorAssetManager: model sub-asset tables follow file changes made while closed")
	{
		TestProject project;
		project.WriteText("Assets/Models/Set.gltf", R"({"asset": {"version": "2.0"}, "materials": [{"name": "Red"}, {"name": "Green"}]})");
		project.CreateManager()->Scan();
		Ref<EditorAssetManager> first = project.CreateManager();
		first->Scan();
		const AssetHandle green = *first->ResolveReference("Assets/Models/Set.gltf#Material:Green");

		project.WriteText("Assets/Models/Set.gltf", R"({"asset": {"version": "2.0"}, "materials": [{"name": "Green"}, {"name": "Blue"}, {"name": "Red"}]})");
		Ref<EditorAssetManager> second = project.CreateManager(5);
		const AssetScanResult scan = second->Scan();
		CHECK(scan.RewrittenMetas == 1);
		CHECK(*second->ResolveReference("Assets/Models/Set.gltf#Material0") == green);
		CHECK(second->ResolveReference("Assets/Models/Set.gltf#Material:Blue").IsOk());
		CHECK(project.ReadText("Assets/Models/Set.gltf.meta").find("Material2") != std::string::npos);
	}

	TEST_CASE("EditorAssetManager: hot reload of modified files, dependencies and edited .meta files")
	{
		TestProject project;
		FillProject(project);
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		std::vector<std::pair<AssetEvent, AssetHandle>> events;
		manager->AddListener([&](AssetEvent event, AssetHandle handle) { events.emplace_back(event, handle); });
		const LogCapture log;

		const AssetHandle wood = *manager->ResolveReference("Assets/Textures/Wood.png");
		Ref<Texture2D> before = manager->GetAsset<Texture2D>(wood);
		REQUIRE(before);
		CHECK(before->GetWidth() == 4);

		// Nothing changed: nothing happens.
		ProcessChanges(*manager);
		CHECK(events.empty());

		project.Copy(GetSyntheticImage("rgb8.png"), "Assets/Textures/Wood.png");
		ProcessChanges(*manager);
		Ref<Texture2D> after = manager->GetAsset<Texture2D>(wood);
		REQUIRE(after);
		CHECK(after != before);
		CHECK(after->GetWidth() == 3);
		CHECK(manager->GetAssetVersion(wood) == 2);
		CHECK(events == std::vector<std::pair<AssetEvent, AssetHandle>>{ { AssetEvent::Reloaded, wood } });

		// A changed image of a .gltf re-imports the model's loaded sub-assets.
		const AssetHandle texture0 = *manager->ResolveReference("Assets/Models/Coords.gltf#Texture0");
		Ref<Texture2D> template0 = manager->GetAsset<Texture2D>(texture0);
		REQUIRE(template0);
		events.clear();
		project.Copy(GetSyntheticImage("gradient64.png"), "Assets/Models/TextureCoordinateTemplate.png");
		ProcessChanges(*manager);
		CHECK(manager->GetAsset<Texture2D>(texture0)->GetWidth() == 64);
		CHECK(std::find(events.begin(), events.end(), std::pair(AssetEvent::Reloaded, texture0)) != events.end());

		// Editing the .meta by hand changes the settings and re-imports; our own writes do not.
		events.clear();
		std::string meta = project.ReadText("Assets/Textures/Wood.png.meta");
		meta.replace(meta.find("Usage: Color"), std::string("Usage: Color").size(), "Usage: Linear");
		project.WriteText("Assets/Textures/Wood.png.meta", meta);
		ProcessChanges(*manager);
		CHECK(manager->GetAsset<Texture2D>(wood)->GetFormat() == TextureFormat::RGBA8_UNORM);
		CHECK(events.size() == 1);
		events.clear();
		ProcessChanges(*manager);
		CHECK(events.empty());

		// SetImportSettings writes the .meta (not reported back as an edit) and re-imports.
		ImportSettings settings = manager->GetRegistry().FindRecord(wood)->Settings;
		settings.Set("MaxSize", Value::Int(32));
		settings.Set("Usage", Value::String("Color"));
		REQUIRE(manager->SetImportSettings(wood, settings).IsOk());
		CHECK(project.ReadText("Assets/Textures/Wood.png.meta").find("Usage: Color") != std::string::npos);
		CHECK(manager->GetAsset<Texture2D>(wood)->GetFormat() == TextureFormat::RGBA8_SRGB);
		events.clear();
		ProcessChanges(*manager);
		CHECK(events.empty());
		INFO(log.Describe());
		CHECK(log.Count(LogLevel::Error) == 0);
	}

	TEST_CASE("EditorAssetManager: hot reload of additions, moves, deletions and restored files")
	{
		TestProject project;
		FillProject(project);
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		std::vector<std::pair<AssetEvent, AssetHandle>> events;
		manager->AddListener([&](AssetEvent event, AssetHandle handle) { events.emplace_back(event, handle); });

		// A new file gets a .meta and a handle.
		project.Copy(GetSyntheticImage("grey.png"), "Assets/Textures/New.png");
		ProcessChanges(*manager);
		CHECK(project.Exists("Assets/Textures/New.png.meta"));
		const AssetHandle added = *manager->ResolveReference("Assets/Textures/New.png");
		CHECK(manager->GetAsset<Texture2D>(added));

		// Moved together with its .meta.
		const AssetHandle wood = *manager->ResolveReference("Assets/Textures/Wood.png");
		Ref<Texture2D> loaded = manager->GetAsset<Texture2D>(wood);
		project.Rename("Assets/Textures/Wood.png", "Assets/Moved/Wood.png");
		project.Rename("Assets/Textures/Wood.png.meta", "Assets/Moved/Wood.png.meta");
		ProcessChanges(*manager);
		CHECK(*manager->ResolveReference("Assets/Moved/Wood.png") == wood);
		CHECK(manager->ResolveReference("Assets/Textures/Wood.png").IsError());
		CHECK(manager->GetAsset<Texture2D>(wood) == loaded);

		// Moved without its .meta (a tool that does not know about .meta files): matched by content.
		const AssetHandle script = *manager->ResolveReference("Assets/Scripts/Spin.lua");
		project.Rename("Assets/Scripts/Spin.lua", "Assets/Scripts/Spinner.lua");
		ProcessChanges(*manager);
		CHECK(*manager->ResolveReference("Assets/Scripts/Spinner.lua") == script);
		CHECK(project.Exists("Assets/Scripts/Spinner.lua.meta"));
		CHECK_FALSE(project.Exists("Assets/Scripts/Spin.lua.meta"));

		// Deleted: missing (a Removed event), the entry stays until the next scan.
		events.clear();
		project.Remove("Assets/Textures/New.png");
		ProcessChanges(*manager);
		CHECK(manager->GetAssetState(added) == AssetState::Missing);
		CHECK_FALSE(manager->GetAsset(added));
		CHECK(events == std::vector<std::pair<AssetEvent, AssetHandle>>{ { AssetEvent::Removed, added } });

		// Restored (an undone deletion): usable again with the same handle.
		project.Copy(GetSyntheticImage("grey.png"), "Assets/Textures/New.png");
		ProcessChanges(*manager);
		CHECK(manager->GetAsset<Texture2D>(added));

		// A deleted .meta is written again with the same handle.
		project.Remove("Assets/Moved/Wood.png.meta");
		ProcessChanges(*manager);
		CHECK(ReadMetaHandle(project, "Assets/Moved/Wood.png") == wood);

		// The next scan forgets files that stayed deleted.
		project.Remove("Assets/Textures/New.png");
		manager->Scan();
		CHECK_FALSE(manager->IsAssetHandleValid(added));
		CHECK_FALSE(project.Exists("Assets/Textures/New.png.meta"));
	}

	TEST_CASE("EditorAssetManager: create, move, duplicate and delete through the API")
	{
		TestProject project;
		FillProject(project);
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();

		Result<AssetHandle> created = manager->CreateAsset("Assets/Materials/Blue.mat", MaterialSerializer::Serialize(MaterialProperties()));
		REQUIRE(created.IsOk());
		CHECK(manager->GetAsset<Material>(*created));
		CHECK(manager->CreateAsset("Assets/Materials/Blue.mat", "").IsError());
		CHECK(manager->CreateAsset("Library/Outside.mat", "").IsError());
		CHECK(manager->CreateAsset("Assets/../Outside.mat", "").IsError());

		REQUIRE(manager->MoveAsset("Assets/Materials/Blue.mat", "Assets/Materials/Navy.mat").IsOk());
		CHECK(*manager->ResolveReference("Assets/Materials/Navy.mat") == *created);
		CHECK(project.Exists("Assets/Materials/Navy.mat.meta"));
		CHECK_FALSE(project.Exists("Assets/Materials/Blue.mat"));
		CHECK(manager->MoveAsset("Assets/Materials/Navy.mat", "Assets/Materials/Navy.png").IsError());
		CHECK(manager->MoveAsset("Assets/Materials/Nothing.mat", "Assets/Materials/X.mat").IsError());

		Result<AssetHandle> copy = manager->DuplicateAsset("Assets/Models/Box.glb", "Assets/Models/Box2.glb");
		REQUIRE(copy.IsOk());
		CHECK(*copy != *manager->ResolveReference("Assets/Models/Box.glb"));
		CHECK(*manager->ResolveReference("Assets/Models/Box2.glb#Mesh0") != *manager->ResolveReference("Assets/Models/Box.glb#Mesh0"));

		std::vector<std::pair<AssetEvent, AssetHandle>> events;
		manager->AddListener([&](AssetEvent event, AssetHandle handle) { events.emplace_back(event, handle); });
		REQUIRE(manager->DeleteAsset("Assets/Models/Box2.glb").IsOk());
		CHECK_FALSE(project.Exists("Assets/Models/Box2.glb.meta"));
		CHECK_FALSE(manager->IsAssetHandleValid(*copy));
		CHECK(events.size() == 3); // the model and its two sub-assets

		// None of this is reported back by the watcher as a change.
		events.clear();
		ProcessChanges(*manager);
		CHECK(events.empty());
		CHECK(*manager->ResolveReference("Assets/Materials/Navy.mat") == *created);
	}

	TEST_CASE("AssetManager: an asset asked for as another type is reported once, not every time")
	{
		// Renderers and the UI resolve their handles every frame: a texture where a sprite belongs logs once.
		TestProject project;
		Ref<EditorAssetManager> manager = project.CreateManager();
		LogCapture log;
		for (int frame = 0; frame < 5; frame++)
		{
			CHECK(manager->GetAsset<Sprite>(BuiltinAssets::White) == nullptr);
			CHECK(manager->GetAsset<Texture2D>(BuiltinAssets::White) != nullptr);
		}
		CHECK(manager->GetAsset<StaticMesh>(BuiltinAssets::White) == nullptr);
		size_t sprite = 0;
		size_t mesh = 0;
		for (const LogEntry& entry : log.GetEntries(LogLevel::Error))
		{
			sprite += entry.Message.find("expected a Sprite") != std::string::npos ? 1 : 0;
			mesh += entry.Message.find("expected a StaticMesh") != std::string::npos ? 1 : 0;
		}
		CHECK(sprite == 1);
		CHECK(mesh == 1);
	}

	TEST_CASE("RuntimeAssetManager: the exported registry loads the same assets and nothing is written")
	{
		TestProject project;
		FillProject(project);
		Ref<EditorAssetManager> editor = project.CreateManager();
		editor->Scan();
		REQUIRE(editor->WriteRegistry(project.GetPath(RuntimeAssetManager::RegistryFileName)).IsOk());

		// The exported game has no .meta files.
		for (const auto& [path, text] : ReadAllMetas(project))
			project.Remove(path);
		const auto snapshot = AssetFileWatcher::SnapshotDirectory(project.GetDirectory());

		Result<Ref<RuntimeAssetManager>> runtime = RuntimeAssetManager::Open(project.GetDirectory());
		REQUIRE(runtime.IsOk());
		RuntimeAssetManager& manager = **runtime;
		CHECK(manager.IsReadOnly());
		const AssetHandle wood = *editor->ResolveReference("Assets/Textures/Wood.png");
		CHECK(*manager.ResolveReference("Assets/Textures/Wood.png") == wood);
		CHECK(manager.GetAsset<Texture2D>(wood)->GetWidth() == 4);
		const AssetHandle mesh = *editor->ResolveReference("Assets/Models/Coords.gltf#Mesh3");
		CHECK(manager.GetAsset<StaticMesh>(mesh));
		CHECK(manager.GetAsset<Model>(*editor->ResolveReference("Assets/Models/Coords.gltf")));
		CHECK(manager.GetAsset<Material>(*editor->ResolveReference("Assets/Materials/Red.mat"))->GetProperties().BaseColorMap == wood);
		manager.Update();
		CHECK(AssetFileWatcher::SnapshotDirectory(project.GetDirectory()) == snapshot);

		CHECK(RuntimeAssetManager::Open(project.GetPath("Assets")).IsError());
	}

	TEST_CASE("AssetFileWatcher: debounce and move reporting with a synthetic snapshot")
	{
		FileSnapshot files = { { "a.png", { 10, 1 } } };
		AssetFileWatcher watcher([&] { return files; });
		watcher.Reset();
		watcher.Poll();
		CHECK(watcher.TakeChanges().empty());

		// Half-written: the stamp changes between polls, nothing is reported until it is stable.
		files["b.png"] = { 5, 2 };
		watcher.Poll();
		files["b.png"] = { 9, 3 };
		watcher.Poll();
		CHECK(watcher.TakeChanges().empty());
		watcher.Poll();
		CHECK(watcher.TakeChanges() == std::vector<FileChange>{ { FileChangeType::Added, "b.png" } });

		// A move: the removal and the addition arrive together.
		files.erase("a.png");
		files["c.png"] = { 10, 1 };
		watcher.Poll();
		CHECK(watcher.TakeChanges().empty());
		watcher.Poll();
		const std::vector<FileChange> moved = watcher.TakeChanges();
		CHECK(moved.size() == 2);
		CHECK(std::find(moved.begin(), moved.end(), FileChange{ FileChangeType::Added, "c.png" }) != moved.end());
		CHECK(std::find(moved.begin(), moved.end(), FileChange{ FileChangeType::Removed, "a.png" }) != moved.end());

		files["c.png"] = { 11, 4 };
		watcher.Poll();
		watcher.Poll();
		CHECK(watcher.TakeChanges() == std::vector<FileChange>{ { FileChangeType::Modified, "c.png" } });

		// A file that appears for one poll only is never reported.
		files["flash.tmp"] = { 1, 1 };
		watcher.Poll();
		files.erase("flash.tmp");
		watcher.Poll();
		watcher.Poll();
		CHECK(watcher.TakeChanges().empty());
	}
}
