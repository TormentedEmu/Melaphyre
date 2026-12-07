#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Renderer/SceneRendererTestUtils.h"

#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Renderer/Renderer.h"

#include <cmath>
#include <string>

// The lod.* commands and the project's Rendering settings through the registry (Docs/Design/Instancing.md
// §5.5, §6): setting groups up from _LOD<n> children or explicit levels in one undo step, bounds, the level
// the main camera shows, and the quality settings every view starts from.

using namespace Melaphyre;

namespace {

	// A Tree with two unit cubes, Tree_LOD0 at the origin and Tree_LOD1 one unit up, and the main camera at
	// z = 10 (60 degree field of view).
	void CreateTree(Tests::EditorFixture& fixture)
	{
		fixture.CreateEntity(Json{ { "name", "Tree" } });
		fixture.CreateEntity(Json{ { "name", "Tree_LOD0" }, { "preset", "Cube" }, { "parent", "Tree" } });
		fixture.CreateEntity(Json{ { "name", "Tree_LOD1" }, { "preset", "Cube" }, { "parent", "Tree" }, { "position", Json::array({ 0, 1, 0 }) } });
		fixture.CreateEntity(Json{ { "name", "Label" }, { "parent", "Tree" } });
		fixture.CreateEntity(Json::parse(R"({"name":"Main Camera","preset":"Camera","position":[0,0,10],"components":{"Camera":{"FieldOfView":60}}})"));
	}

	int64_t LevelOf(Tests::EditorFixture& fixture, std::string_view entity)
	{
		const Json state = fixture.Call("lod.state", Json{ { "entities", Json::array({ entity }) } });
		REQUIRE(state["groups"].size() == 1);
		return state["groups"][0]["level"].get<int64_t>();
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: lod.setup makes a LOD group from children named _LOD<n> in one undo step")
	{
		Tests::EditorFixture fixture;
		Tests::ScopedRenderSettings settings;
		CreateTree(fixture);
		const std::string before = fixture.SerializeScene();

		const Json group = fixture.Call("lod.setup", Json{ { "entity", "Tree" } });
		REQUIRE(group["levels"].size() == 2);
		CHECK(group["levels"][0]["renderers"][0]["name"] == "Tree_LOD0");
		CHECK(group["levels"][1]["renderers"][0]["name"] == "Tree_LOD1");
		CHECK(group["levels"][0]["screenRelativeHeight"] == 0.5);
		CHECK(group["levels"][1]["screenRelativeHeight"] == 0.01);
		// Bounds: cubes from y = -0.5 to 1.5.
		CHECK(group["size"] == 2);
		CHECK(group["localReferencePoint"] == Json::array({ 0, 0.5, 0 }));
		CHECK(group["forceLOD"] == -1);
		const Json component = fixture.Component("Tree", "LODGroup");
		CHECK(component["Levels"].size() == 2);
		CHECK(component["Size"] == 2);

		fixture.Call("editor.undo");
		CHECK(fixture.SerializeScene() == before);
		fixture.Call("editor.redo");
		CHECK(fixture.Component("Tree", "LODGroup")["Levels"].size() == 2);

		// One _LOD child is not a group; neither is an entity without any.
		fixture.Call("entity.destroy", Json{ { "entities", Json::array({ "Tree_LOD1" }) } });
		fixture.Fail("lod.setup", Json{ { "entity", "Tree" } }, ErrorCode::InvalidValue);
		fixture.Fail("lod.setup", Json{ { "entity", "Label" } }, ErrorCode::InvalidValue);
		fixture.Fail("lod.setup", Json{ { "entity", "Nobody" } }, ErrorCode::EntityNotFound);
	}

	TEST_CASE("Editor: lod.setup takes explicit levels of renderers, which must render something")
	{
		Tests::EditorFixture fixture;
		Tests::ScopedRenderSettings settings;
		CreateTree(fixture);
		const Json group = fixture.Call("lod.setup", Json::parse(R"({"entity":"Tree","levels":[{"renderers":["Tree_LOD1"],"screenRelativeHeight":0.3},{"renderers":["Tree_LOD0"]},{"renderers":[]}]})"));
		REQUIRE(group["levels"].size() == 3);
		CHECK(group["levels"][0]["renderers"][0]["name"] == "Tree_LOD1");
		CHECK(group["levels"][0]["screenRelativeHeight"].get<double>() == doctest::Approx(0.3));
		// Defaults for three levels: 0.5, 0.25, and the last 0.01.
		CHECK(group["levels"][1]["screenRelativeHeight"] == 0.25);
		CHECK(group["levels"][2]["screenRelativeHeight"] == 0.01);
		CHECK(group["levels"][2]["renderers"].empty());

		CHECK(fixture.Fail("lod.setup", Json::parse(R"({"entity":"Tree","levels":[{"renderers":["Label"]}]})"), ErrorCode::InvalidValue).Message.find("Label") != std::string::npos);
		fixture.Fail("lod.setup", Json::parse(R"({"entity":"Tree","levels":[{"renderers":["Tree_LOD0"],"screenRelativeHeight":2}]})"), ErrorCode::InvalidParams);
		fixture.Fail("lod.setup", Json::parse(R"({"entity":"Tree","levels":[]})"), ErrorCode::InvalidParams);
	}

	TEST_CASE("Editor: lod.setup lists nested LOD groups instead of their levels")
	{
		Tests::EditorFixture fixture;
		Tests::ScopedRenderSettings settings;
		// Forest_LOD0 holds an oak (a group of its own) and a rock; Forest_LOD1 is one cube.
		fixture.CreateEntity(Json{ { "name", "Forest" } });
		fixture.CreateEntity(Json{ { "name", "Forest_LOD0" }, { "parent", "Forest" } });
		fixture.CreateEntity(Json{ { "name", "Oak" }, { "parent", "Forest_LOD0" } });
		fixture.CreateEntity(Json{ { "name", "Oak_LOD0" }, { "preset", "Cube" }, { "parent", "Oak" } });
		fixture.CreateEntity(Json{ { "name", "Oak_LOD1" }, { "preset", "Cube" }, { "parent", "Oak" } });
		fixture.CreateEntity(Json{ { "name", "Rock" }, { "preset", "Cube" }, { "parent", "Forest_LOD0" } });
		fixture.CreateEntity(Json{ { "name", "Forest_LOD1" }, { "preset", "Cube" }, { "parent", "Forest" } });
		fixture.CreateEntity(Json::parse(R"({"name":"Main Camera","preset":"Camera","position":[0,0,3]})"));

		// The oak is listed whether it is a group already or only has _LOD children.
		Json group = fixture.Call("lod.setup", Json{ { "entity", "Forest" } });
		REQUIRE(group["levels"][0]["renderers"].size() == 2);
		CHECK(group["levels"][0]["renderers"][0]["name"] == "Oak");
		CHECK(group["levels"][0]["renderers"][1]["name"] == "Rock");
		fixture.Call("lod.setup", Json{ { "entity", "Oak" } });
		group = fixture.Call("lod.setup", Json{ { "entity", "Forest" } });
		CHECK(group["levels"][0]["renderers"][0]["name"] == "Oak");
		CHECK(group["levels"][1]["renderers"][0]["name"] == "Forest_LOD1");

		// Far away the forest shows its coarse level, and the oak, listed in the hidden level, shows none.
		fixture.Call("component.set", Json::parse(R"({"entities":["Main Camera"],"component":"Transform","values":{"Translation":[0,0,30]}})"));
		const Json state = fixture.Call("lod.state", Json{ { "entities", Json::array({ "Forest", "Oak" }) } });
		CHECK(state["groups"][0]["level"] == 1);
		CHECK(state["groups"][1]["level"] == -1);

		// Explicit levels may list a group; a group may not list itself.
		fixture.Call("lod.setup", Json::parse(R"({"entity":"Forest","levels":[{"renderers":["Oak","Rock"]},{"renderers":["Forest_LOD1"]}]})"));
		fixture.Fail("lod.setup", Json::parse(R"({"entity":"Forest","levels":[{"renderers":["Forest"]}]})"), ErrorCode::InvalidValue);
	}

	TEST_CASE("Editor: lod.recalculateBounds follows the meshes and lod.state reports the level the main camera shows")
	{
		Tests::EditorFixture fixture;
		Tests::ScopedRenderSettings settings;
		CreateTree(fixture);
		fixture.Call("lod.setup", Json::parse(R"({"entity":"Tree","levels":[{"renderers":["Tree_LOD0"],"screenRelativeHeight":0.5},{"renderers":["Tree_LOD1"],"screenRelativeHeight":0.1}]})"));

		// Distance 10.01 from the centre (0, 0.5, 0): 2 / (2 * 10.01 * tan 30°) = 0.17, LOD 1.
		Json state = fixture.Call("lod.state");
		CHECK(state["camera"]["name"] == "Main Camera");
		CHECK(state["lodBias"] == 1);
		REQUIRE(state["groups"].size() == 1);
		CHECK(state["groups"][0]["entity"]["name"] == "Tree");
		CHECK(state["groups"][0]["level"] == 1);
		CHECK(state["groups"][0]["screenRelativeHeight"].get<double>() == doctest::Approx(2.0 / (2.0 * std::sqrt(100.25) * std::tan(3.14159265358979 / 6.0))).epsilon(1e-4));

		// Larger meshes make a larger group: LOD 0.
		fixture.Call("component.set", Json::parse(R"({"entities":["Tree_LOD0"],"component":"Transform","values":{"Scale":[8,8,8]}})"));
		const Json bounds = fixture.Call("lod.recalculateBounds", Json{ { "entities", Json::array({ "Tree" }) } });
		CHECK(bounds["groups"][0]["size"] == 8);
		CHECK(LevelOf(fixture, "Tree") == 0);
		fixture.Call("editor.undo");
		CHECK(fixture.Component("Tree", "LODGroup")["Size"] == 2);

		// ForceLOD, the bias and the culled level.
		fixture.Call("component.set", Json::parse(R"({"entities":["Tree"],"component":"LODGroup","values":{"ForceLOD":0}})"));
		CHECK(LevelOf(fixture, "Tree") == 0);
		fixture.Call("component.set", Json::parse(R"({"entities":["Tree"],"component":"LODGroup","values":{"ForceLOD":-1}})"));
		fixture.Call("component.set", Json::parse(R"({"entities":["Main Camera"],"component":"Transform","values":{"Translation":[0,0.5,100]}})"));
		CHECK(LevelOf(fixture, "Tree") == -1);
		fixture.Call("project.setSettings", Json::parse(R"({"settings":{"Rendering":{"LODBias":10}}})"));
		CHECK(fixture.Call("lod.state")["lodBias"] == 10);
		CHECK(LevelOf(fixture, "Tree") == 1);

		// No main camera: no level.
		fixture.Call("entity.destroy", Json{ { "entities", Json::array({ "Main Camera" }) } });
		state = fixture.Call("lod.state");
		CHECK(state["camera"].is_null());
		CHECK(state["groups"][0]["level"] == -1);

		fixture.Fail("lod.state", Json{ { "entities", Json::array({ "Label" }) } }, ErrorCode::ComponentMissing);
		fixture.Fail("lod.recalculateBounds", Json{ { "entities", Json::array({ "Label" }) } }, ErrorCode::ComponentMissing);
		// A group whose renderers have no mesh has no bounds.
		fixture.Call("component.remove", Json::parse(R"({"entities":["Tree_LOD0","Tree_LOD1"],"component":"MeshRenderer"})"));
		fixture.Fail("lod.recalculateBounds", Json{ { "entities", Json::array({ "Tree" }) } }, ErrorCode::InvalidValue);
	}

	TEST_CASE("Editor: the project's Rendering settings are validated, saved and applied to every view")
	{
		Tests::EditorFixture fixture;
		Tests::ScopedRenderSettings settings;
		Json rendering = fixture.Call("project.getSettings", Json{ { "section", "Rendering" } })["settings"]["Rendering"];
		CHECK(rendering == Json::parse(R"({"Instancing":true,"LODBias":1,"MaximumLODLevel":0})"));

		rendering = fixture.Call("project.setSettings", Json::parse(R"({"settings":{"Rendering":{"Instancing":false,"LODBias":2.5,"MaximumLODLevel":2}}})"))["settings"]["Rendering"];
		CHECK(rendering["LODBias"] == 2.5);
		CHECK(Renderer::GetRenderSettings().Instancing == false);
		CHECK(Renderer::GetRenderSettings().LODBias == 2.5f);
		CHECK(Renderer::GetRenderSettings().MaximumLODLevel == 2);
		Result<Ref<Project>> reloaded = Project::Load(fixture.GetProjectDirectory());
		REQUIRE(reloaded.IsOk());
		CHECK((*reloaded)->GetSettings().Rendering.Instancing == false);
		CHECK((*reloaded)->GetSettings().Rendering.LODBias == 2.5f);
		CHECK((*reloaded)->GetSettings().Rendering.MaximumLODLevel == 2);

		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Rendering":{"LODBias":0}}})"), ErrorCode::InvalidValue);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Rendering":{"LODBias":1000}}})"), ErrorCode::InvalidValue);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Rendering":{"MaximumLODLevel":8}}})"), ErrorCode::InvalidValue);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Rendering":{"Instancing":1}}})"), ErrorCode::InvalidValue);
		CHECK(fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Rendering":{"LodBias":2}}})"), ErrorCode::FieldNotFound).Data["suggestions"][0] == "LODBias");

		// Scripts change the settings at run time (Graphics.*); stopping play mode puts the project's back.
		fixture.Call("play.start", Json{ { "paused", true } });
		RenderSettings changed = Renderer::GetRenderSettings();
		changed.LODBias = 7.0f;
		changed.Instancing = true;
		Renderer::SetRenderSettings(changed);
		fixture.Call("play.stop");
		CHECK(Renderer::GetRenderSettings().LODBias == 2.5f);
		CHECK(Renderer::GetRenderSettings().Instancing == false);

		// Undo applies the settings it restores.
		fixture.Call("editor.undo");
		CHECK(Renderer::GetRenderSettings().LODBias == 1.0f);
		CHECK(Renderer::GetRenderSettings().Instancing == true);
		CHECK(Renderer::GetRenderSettings().MaximumLODLevel == 0);
	}
}
