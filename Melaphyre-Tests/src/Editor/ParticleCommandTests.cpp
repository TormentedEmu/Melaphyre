#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Particles/ParticleSceneSystem.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <string>

// The ParticleSystem preset and the particles.* commands through the registry (Docs/Design/Particles.md §7):
// the edit-mode preview never changes the scene or its history; play mode drives the running systems.

using namespace Melaphyre;

namespace {

	Json Fire()
	{
		return Json{ { "entities", Json::array({ "Fire" }) } };
	}

	Json State(Tests::EditorFixture& fixture)
	{
		const Json result = fixture.Call("particles.state", Fire());
		REQUIRE(result["systems"].size() == 1);
		return result["systems"][0];
	}

	size_t HistoryLength(Tests::EditorFixture& fixture)
	{
		return fixture.Call("editor.history")["entries"].size();
	}

	// An effect named Fire: 20 particles per second for 5 seconds each, seed 3.
	void CreateFire(Tests::EditorFixture& fixture)
	{
		fixture.Call("entity.create", Json::parse(R"({"name":"Fire","preset":"ParticleSystem","components":{"ParticleSystem":{"RateOverTime":20,"Seed":3}}})"));
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: the ParticleSystem preset creates an effect in one undo step")
	{
		Tests::EditorFixture fixture;
		const std::string before = fixture.SerializeScene();
		const Json created = fixture.Call("entity.create", Json{ { "preset", "ParticleSystem" } });
		CHECK(created["name"] == "Particle System");
		const Json particles = fixture.Component(created["id"].get<std::string>(), "ParticleSystem");
		CHECK(particles["Shape"] == "Cone");
		CHECK(particles["Texture"] == "Builtin/ParticleTexture");
		CHECK(particles["RateOverTime"] == 10);
		fixture.Call("editor.undo");
		CHECK(fixture.SerializeScene() == before);
		fixture.Call("editor.redo");
		CHECK(fixture.Component("Particle System", "ParticleSystem")["Duration"] == 5);
	}

	TEST_CASE("Editor: particles.* preview a system in edit mode without changing the scene or its history")
	{
		Tests::EditorFixture fixture;
		CreateFire(fixture);
		const std::string before = fixture.SerializeScene();
		const size_t history = HistoryLength(fixture);
		const bool dirty = fixture.GetEditor().IsSceneDirty();
		EditorContext& editor = fixture.GetEditor();

		Json state = State(fixture);
		CHECK(state["previewing"] == false);
		CHECK(state["playing"] == false);
		CHECK(state["particleCount"] == 0);

		// A deterministic moment: one second in, paused there; the same call gives the same particles.
		const Json restarted = fixture.Call("particles.restart", Json{ { "entities", Json::array({ "Fire" }) }, { "time", 1.0 }, { "paused", true } });
		CHECK(restarted["mode"] == "edit");
		state = restarted["systems"][0];
		CHECK(state["previewing"] == true);
		CHECK(state["playing"] == true);
		CHECK(state["paused"] == true);
		CHECK(state["particleCount"].get<int>() >= 19);
		CHECK(state["particleCount"].get<int>() <= 20);
		CHECK(state["seed"] == 3);
		REQUIRE(state.contains("bounds"));
		const Json again = fixture.Call("particles.restart", Json{ { "entities", Json::array({ "Fire" }) }, { "time", 1.0 }, { "paused", true } });
		CHECK(again["systems"][0] == state);

		// Paused: editor frames change nothing. Played: they advance it, while unselected too.
		editor.Update(Timestep(0.5f));
		CHECK(State(fixture)["particleCount"] == state["particleCount"]);
		fixture.Call("particles.play", Fire());
		editor.Update(Timestep(0.25f));
		state = State(fixture);
		CHECK(state["paused"] == false);
		CHECK(state["particleCount"].get<int>() > 20);
		fixture.Call("particles.pause", Fire());
		CHECK(State(fixture)["paused"] == true);

		// Stopping with clear ends the preview of an unselected system.
		state = fixture.Call("particles.stop", Json{ { "entities", Json::array({ "Fire" }) }, { "clear", true } })["systems"][0];
		CHECK(state["particleCount"] == 0);
		CHECK(state["playing"] == false);
		editor.Update(Timestep(0.1f));
		CHECK(State(fixture)["previewing"] == false);
		CHECK(ParticleSceneSystem::FindSimulation(editor.GetActiveScene().FindEntityByName("Fire")) == nullptr);

		CHECK(fixture.SerializeScene() == before);
		CHECK(HistoryLength(fixture) == history);
		CHECK(fixture.GetEditor().IsSceneDirty() == dirty);
	}

	TEST_CASE("Editor: particles.restart gives the same particles every time, scrolling noise included")
	{
		// The noise field's scroll used to carry on across restarts, so screenshots were not repeatable.
		Tests::EditorFixture fixture;
		fixture.Call("entity.create", Json::parse(R"({"name":"Fire","preset":"ParticleSystem","components":{"ParticleSystem":{"RateOverTime":40,"Seed":3,"NoiseEnabled":true,"NoiseStrength":3,"NoiseScrollSpeed":2}}})"));
		const Json restart = Json{ { "entities", Json::array({ "Fire" }) }, { "time", 1.0 }, { "paused", true } };
		const Json first = fixture.Call("particles.restart", restart)["systems"][0];
		REQUIRE(first["particleCount"].get<int>() > 0);
		// The preview plays on (the field scrolls), then the same restart.
		fixture.Call("particles.play", Fire());
		fixture.GetEditor().Update(Timestep(0.5f));
		CHECK(fixture.Call("particles.restart", restart)["systems"][0] == first);
	}

	TEST_CASE("Editor: selecting a particle system previews it, deselecting ends the preview")
	{
		Tests::EditorFixture fixture;
		CreateFire(fixture);
		fixture.Call("entity.create", Json{ { "name", "Sparks" }, { "preset", "ParticleSystem" }, { "parent", "Fire" } });
		EditorContext& editor = fixture.GetEditor();
		fixture.Call("editor.select", Fire());
		editor.Update(Timestep(0.5f));
		Json state = State(fixture);
		CHECK(state["previewing"] == true);
		CHECK(state["playing"] == true);
		CHECK(state["particleCount"].get<int>() > 0);
		// The effect's children preview with it.
		const Json sparks = fixture.Call("particles.state", Json{ { "entities", Json::array({ "Sparks" }) } })["systems"][0];
		CHECK(sparks["previewing"] == true);
		// Without entities the commands act on the selection.
		CHECK(fixture.Call("particles.state")["systems"].size() == 1);

		fixture.Call("editor.select", Json{ { "entities", Json::array() } });
		editor.Update(Timestep(0.1f));
		CHECK(State(fixture)["previewing"] == false);
		CHECK(State(fixture)["particleCount"] == 0);
		fixture.Fail("particles.state", Json::object(), ErrorCode::InvalidValue);

		// Play mode ends the preview; the edit scene is untouched by it.
		fixture.Call("particles.play", Fire());
		editor.Update(Timestep(0.25f));
		CHECK(State(fixture)["particleCount"].get<int>() > 0);
		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Call("play.stop");
		CHECK(State(fixture)["previewing"] == false);
	}

	TEST_CASE("Editor: particles.* drive the running systems in play mode")
	{
		Tests::EditorFixture fixture;
		CreateFire(fixture);
		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Call("play.step", Json{ { "frames", 30 } });
		Json state = State(fixture);
		CHECK(fixture.Call("particles.state", Fire())["mode"] == "play");
		CHECK(state["playing"] == true);
		CHECK(state["particleCount"].get<int>() >= 9);

		fixture.Call("particles.pause", Fire());
		CHECK(State(fixture)["paused"] == true);
		state = fixture.Call("particles.restart", Json{ { "entities", Json::array({ "Fire" }) }, { "time", 0.5 }, { "paused", true } })["systems"][0];
		CHECK(state["paused"] == true);
		CHECK(state["particleCount"].get<int>() >= 9);
		CHECK(state["particleCount"].get<int>() <= 10);
		fixture.Call("particles.play", Fire());
		CHECK(State(fixture)["paused"] == false);
		state = fixture.Call("particles.stop", Json{ { "entities", Json::array({ "Fire" }) }, { "clear", true } })["systems"][0];
		CHECK(state["particleCount"] == 0);
		CHECK(fixture.GetEditor().GetActiveScene().FindEntityByName("Fire").GetComponent<ParticleSystemComponent>().ParticleCount == 0);
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor: particles.* refuse entities without a ParticleSystem")
	{
		Tests::EditorFixture fixture;
		fixture.Call("entity.create", Json{ { "name", "Plain" } });
		const CommandError error = fixture.Fail("particles.play", Json{ { "entities", Json::array({ "Plain" }) } }, ErrorCode::ComponentMissing);
		CHECK(error.Message.find("Plain") != std::string::npos);
		fixture.Fail("particles.restart", Json{ { "entities", Json::array({ "Nobody" }) } }, ErrorCode::EntityNotFound);
		fixture.Fail("particles.restart", Json{ { "entities", Json::array({ "Plain" }) }, { "time", -1 } }, ErrorCode::InvalidParams);
	}
}
