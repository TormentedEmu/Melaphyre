#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Navigation/NavMeshBuilder.h"
#include "Melaphyre/Navigation/NavMeshData.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Navigation/NavigationSystem.h"
#include "Melaphyre/Scene/Scene.h"

#include <chrono>
#include <string>
#include <vector>

// navigation.* (Docs/Design/Navigation.md §6): baking a surface into a .navmesh asset next to the scene, with
// undo of the assignment, and the play scene's navmesh and agents.

using namespace Melaphyre;

namespace {

	// A 20 x 20 m floor and a NavMeshSurface on "Level".
	Json MakeLevel(Tests::EditorFixture& fixture)
	{
		const Json floor = fixture.Call("entity.create", Json{ { "name", "Floor" }, { "position", Json::array({ 0, -0.5, 0 }) } });
		fixture.Call("component.add", Json{ { "entities", Json::array({ floor["id"] }) }, { "component", "BoxCollider" }, { "values", Json{ { "Size", Json::array({ 20, 1, 20 }) } } } });
		const Json level = fixture.Call("entity.create", Json{ { "name", "Level" } });
		fixture.Call("component.add", Json{ { "entities", Json::array({ level["id"] }) }, { "component", "NavMeshSurface" } });
		return level;
	}

	void SetAgentRadius(Tests::EditorFixture& fixture, const Json& level, double radius)
	{
		fixture.Call("component.set", Json{ { "entities", Json::array({ level["id"] }) }, { "component", "NavMeshSurface" }, { "values", Json{ { "AgentRadius", radius } } } });
	}

	float BakedRadius(AssetHandle handle)
	{
		Ref<NavMeshData> data = AssetManager::GetAsset<NavMeshData>(handle);
		return data ? data->GetSettings().AgentRadius : -1.0f;
	}

	std::vector<uint8_t> ReadBytes(const std::filesystem::path& file)
	{
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(file);
		REQUIRE(bytes.IsOk());
		return std::vector<uint8_t>(bytes->Data(), bytes->Data() + bytes->Size());
	}

	// Restores the headless default (no import workers) at the end of a test.
	struct ScopedImportThreads
	{
		explicit ScopedImportThreads(uint32_t count) { AssetManager::GetActive().SetImportThreads(count); }
		~ScopedImportThreads() { AssetManager::GetActive().SetImportThreads(0); }
		ScopedImportThreads(const ScopedImportThreads&) = delete;
		ScopedImportThreads& operator=(const ScopedImportThreads&) = delete;
	};

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: navigation.bake writes a navmesh asset and agents walk on it in play mode")
	{
		Tests::EditorFixture fixture;
		fixture.Fail("navigation.bake", Json::object(), ErrorCode::ComponentMissing);

		const Json floor = fixture.Call("entity.create", Json{ { "name", "Floor" }, { "position", Json::array({ 0, -0.5, 0 }) } });
		fixture.Call("component.add", Json{ { "entities", Json::array({ floor["id"] }) }, { "component", "BoxCollider" }, { "values", Json{ { "Size", Json::array({ 20, 1, 20 }) } } } });
		const Json level = fixture.Call("entity.create", Json{ { "name", "Level" } });
		fixture.Call("component.add", Json{ { "entities", Json::array({ level["id"] }) }, { "component", "NavMeshSurface" } });

		const Json baked = fixture.Call("navigation.bake");
		CHECK(baked["entity"]["name"] == "Level");
		CHECK(baked["polygons"].get<int>() > 0);
		CHECK(baked["sources"] == 1);
		const std::string path = baked["path"].get<std::string>();
		CHECK(path.ends_with(".navmesh"));
		CHECK(FileSystem::Exists(AssetPath::ToAbsolute(fixture.GetProjectDirectory(), path)));
		Scene& scene = fixture.GetEditor().GetActiveScene();
		Entity surface = scene.FindEntityByName("Level");
		REQUIRE(surface);
		const AssetHandle handle = surface.GetComponent<NavMeshSurfaceComponent>().NavMeshData;
		CHECK(std::to_string(static_cast<uint64_t>(handle)) == baked["handle"].get<std::string>());
		Ref<NavMeshData> data = AssetManager::GetAsset<NavMeshData>(handle);
		REQUIRE(data);
		CHECK(data->GetPolygonCount() == baked["polygons"].get<uint32_t>());

		// Re-baking overwrites the same file and keeps the handle; undo takes the assignment back.
		fixture.Call("component.set", Json{ { "entities", Json::array({ level["id"] }) }, { "component", "NavMeshSurface" }, { "values", Json{ { "AgentRadius", 1.0 } } } });
		const Json again = fixture.Call("navigation.bake", Json{ { "entity", "Level" } });
		CHECK(again["path"] == path);
		CHECK(again["handle"] == baked["handle"]);
		fixture.Call("component.set", Json{ { "entities", Json::array({ level["id"] }) }, { "component", "NavMeshSurface" }, { "values", Json{ { "NavMeshData", nullptr } } } });
		CHECK(static_cast<uint64_t>(surface.GetComponent<NavMeshSurfaceComponent>().NavMeshData) == 0);
		fixture.Call("editor.undo");
		CHECK(surface.GetComponent<NavMeshSurfaceComponent>().NavMeshData == handle);

		const Json info = fixture.Call("navigation.info");
		REQUIRE(info["surfaces"].size() == 1);
		CHECK(info["surfaces"][0]["baked"] == true);
		CHECK(info["surfaces"][0]["polygons"].get<int>() > 0);
		CHECK(info["agents"].empty());
		fixture.Fail("navigation.findPath", Json{ { "from", Json::array({ 0, 0, 0 }) }, { "to", Json::array({ 1, 0, 0 }) } }, ErrorCode::WrongPlayMode);
		fixture.Fail("navigation.bake", Json{ { "entity", "Floor" } }, ErrorCode::ComponentMissing);

		// Nothing walkable: an error that names the surface, and nothing changes.
		fixture.Call("component.set", Json{ { "entities", Json::array({ level["id"] }) }, { "component", "NavMeshSurface" }, { "values", Json{ { "IncludeLayers", 0 } } } });
		const CommandError empty = fixture.Fail("navigation.bake", Json::object(), ErrorCode::InvalidValue);
		CHECK(empty.Message.find("'Level' could not be baked") != std::string::npos);
		CHECK(surface.GetComponent<NavMeshSurfaceComponent>().NavMeshData == handle);
		fixture.Call("component.set", Json{ { "entities", Json::array({ level["id"] }) }, { "component", "NavMeshSurface" }, { "values", Json{ { "IncludeLayers", -1 } } } });

		const Json agent = fixture.Call("entity.create", Json{ { "name", "Walker" }, { "position", Json::array({ -4, 0, 0 }) } });
		fixture.Call("component.add", Json{ { "entities", Json::array({ agent["id"] }) }, { "component", "NavMeshAgent" } });
		fixture.Call("play.start");
		fixture.Fail("navigation.bake", Json::object(), ErrorCode::WrongPlayMode);
		// Numbers past the float range are refused, not cast (undefined behaviour).
		fixture.Fail("navigation.findPath", Json{ { "from", Json::array({ 1e300, 0, 0 }) }, { "to", Json::array({ 4, 0, 4 }) } }, ErrorCode::InvalidValue);
		const Json path2 = fixture.Call("navigation.findPath", Json{ { "from", Json::array({ -4, 0, 0 }) }, { "to", Json::array({ 4, 0, 4 }) } });
		CHECK(path2["found"] == true);
		CHECK(path2["complete"] == true);
		CHECK(path2["points"].size() >= 2);
		fixture.Call("component.call", Json{ { "entity", "Walker" }, { "component", "NavMeshAgent" }, { "method", "SetDestination" }, { "args", Json::array({ Json::array({ 4, 0, 4 }) }) } });
		fixture.Call("play.wait", Json{ { "frames", 300 } });
		const Json playing = fixture.Call("navigation.info");
		REQUIRE(playing["agents"].size() == 1);
		CHECK(playing["agents"][0]["hasPath"] == false);
		CHECK(playing["agents"][0]["position"][0].get<double>() == doctest::Approx(4.0).epsilon(0.05));
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor: navigation.bake with import workers loads the new navmesh at once, and play scenes follow re-imports (regression)")
	{
		Tests::EditorFixture fixture;
		ScopedImportThreads workers(2);
		const Json level = MakeLevel(fixture);
		const Json baked = fixture.Call("navigation.bake");
		const AssetHandle handle(std::stoull(baked["handle"].get<std::string>()));
		CHECK(BakedRadius(handle) == 0.5f);
		// A re-bake used to queue the re-import on a worker: the old navmesh stayed until a later frame.
		SetAgentRadius(fixture, level, 1.0);
		CHECK(fixture.Call("navigation.bake")["handle"] == baked["handle"]);
		CHECK(BakedRadius(handle) == 1.0f);

		// In play, a re-import keeps the handle and bumps the version: the play scene's navigation loads it
		// again (it used to keep the navmesh it started with).
		fixture.Call("play.start");
		NavigationSystem* navigation = NavigationSystem::Get(fixture.GetEditor().GetActiveScene());
		REQUIRE(navigation);
		REQUIRE(navigation->GetNavMeshData());
		CHECK(navigation->GetNavMeshData()->GetSettings().AgentRadius == 1.0f);
		Entity surface = fixture.GetEditor().GetActiveScene().FindEntityByName("Level");
		REQUIRE(surface);
		NavMeshSurfaceComponent settings = surface.GetComponent<NavMeshSurfaceComponent>();
		settings.AgentRadius = 0.75f;
		Result<Ref<NavMeshData>> other = BakeNavMesh(CollectNavMeshGeometry(surface, {}), MakeNavMeshBakeSettings(settings));
		REQUIRE(other.IsOk());
		const std::filesystem::path file = AssetPath::ToAbsolute(fixture.GetProjectDirectory(), baked["path"].get<std::string>());
		REQUIRE(FileSystem::WriteBinaryAtomic(file, (*other)->Serialize()).IsOk());
		EditorAssetManager* assets = fixture.GetEditor().GetAssetManager();
		REQUIRE(assets);
		REQUIRE(assets->ReimportAsset(handle).IsOk());
		CHECK(assets->WaitForImports(std::chrono::seconds(60)));
		CHECK(BakedRadius(handle) == 0.75f);
		REQUIRE(navigation->GetNavMeshData());
		CHECK(navigation->GetNavMeshData()->GetSettings().AgentRadius == 0.75f);
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor: navigation.bake of a scene saved under another name writes its own file (regression)")
	{
		// The copy's surface still points at the first scene's navmesh: re-baking it used to overwrite that file.
		Tests::EditorFixture fixture;
		const Json level = MakeLevel(fixture);
		fixture.Call("scene.save", Json{ { "path", "Assets/Scenes/Level1.scene" } });
		const Json first = fixture.Call("navigation.bake");
		CHECK(first["path"] == "Assets/Scenes/Level1.navmesh");
		fixture.Call("scene.save");
		const std::filesystem::path firstFile = AssetPath::ToAbsolute(fixture.GetProjectDirectory(), "Assets/Scenes/Level1.navmesh");
		const std::vector<uint8_t> firstBytes = ReadBytes(firstFile);
		const AssetHandle firstHandle(std::stoull(first["handle"].get<std::string>()));

		fixture.Call("scene.save", Json{ { "path", "Assets/Scenes/Level2.scene" } });
		SetAgentRadius(fixture, level, 1.0);
		const Json second = fixture.Call("navigation.bake");
		CHECK(second["path"] == "Assets/Scenes/Level2.navmesh");
		CHECK(second["handle"] != first["handle"]);
		CHECK(ReadBytes(firstFile) == firstBytes);
		CHECK(BakedRadius(firstHandle) == 0.5f);
		// Baking again keeps the scene's own file.
		CHECK(fixture.Call("navigation.bake")["path"] == "Assets/Scenes/Level2.navmesh");

		// A second surface: each gets "<scene>-<entity id>"; the first surface's file of this scene is kept.
		const Json extra = fixture.Call("entity.create", Json{ { "name", "Upstairs" } });
		fixture.Call("component.add", Json{ { "entities", Json::array({ extra["id"] }) }, { "component", "NavMeshSurface" } });
		CHECK(fixture.Call("navigation.bake", Json{ { "entity", "Level" } })["path"] == "Assets/Scenes/Level2.navmesh");
		const std::string extraPath = fixture.Call("navigation.bake", Json{ { "entity", "Upstairs" } })["path"].get<std::string>();
		CHECK(extraPath == "Assets/Scenes/Level2-" + extra["id"].get<std::string>() + ".navmesh");
	}
}
