#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Navigation/NavMeshData.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Scene/Scene.h"

#include <string>

// navigation.* (Docs/Design/Navigation.md §6): baking a surface into a .navmesh asset next to the scene, with
// undo of the assignment, and the play scene's navmesh and agents.

using namespace Melaphyre;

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
}
