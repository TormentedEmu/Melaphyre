#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Scene/Scene.h"

// play.*, input.*, lua.* and log.*: play mode restores the edit scene exactly, injected input reaches
// scripts frame-accurately, Lua runs in the edit and play contexts, and the log is readable.

using namespace Melaphyre;

namespace {

	constexpr std::string_view MoverScript = R"(local Mover = {}
Mover.Properties = { speed = 1.0 }

function Mover:OnUpdate(dt)
	if Input.GetKeyDown(Key.Space) then
		self.entity.name = "Jumped"
	end
	if Input.GetKey(Key.D) then
		local p = self.transform.position
		self.transform.position = Vec3(p.x + self.speed, p.y, p.z)
	end
	if Input.GetKeyDown(Key.Q) then
		Application.Quit()
	end
end

return Mover
)";

	void SetUpMover(Tests::EditorFixture& fixture)
	{
		fixture.WriteAsset("Assets/Scripts/Mover.lua", MoverScript);
		fixture.CreateEntity(Json{ { "name", "Mover" }, { "preset", "Cube" } });
		fixture.Call("lua.attach", Json{ { "entities", Json::array({ "Mover" }) }, { "script", "Assets/Scripts/Mover.lua" }, { "properties", Json{ { "speed", 2 } } } });
	}

	double PositionX(Tests::EditorFixture& fixture, std::string_view entity)
	{
		return fixture.Call("entity.get", Json{ { "entity", std::string(entity) } })["world"]["position"][0].get<double>();
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: play mode runs a copy and play.stop restores the edit scene exactly")
	{
		Tests::EditorFixture fixture;
		SetUpMover(fixture);
		fixture.Call("scene.save");
		const std::string before = fixture.SerializeScene();

		Json state = fixture.Call("play.start", Json{ { "paused", true } });
		CHECK(state["state"] == "paused");
		CHECK(state["frame"] == 0);
		fixture.Fail("play.start", Json::object(), ErrorCode::WrongPlayMode);
		fixture.Fail("scene.save", Json::object(), ErrorCode::WrongPlayMode);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Player":{"Width":640}}})"), ErrorCode::WrongPlayMode);

		state = fixture.Call("play.step", Json{ { "frames", 3 } });
		CHECK(state["frame"] == 3);
		CHECK(std::abs(state["time"].get<double>() - 3.0 / 60.0) < 1e-6);

		// Edits in play mode are transient and have their own undo history.
		const Json created = fixture.Call("entity.create", Json{ { "name", "Temporary" } });
		CHECK(created["transient"] == true);
		fixture.Call("component.set", Json::parse(R"({"entities":["Mover"],"component":"Transform","values":{"Scale":[3,3,3]}})"));
		fixture.Call("editor.undo");
		CHECK(fixture.Component("Mover", "Transform")["Scale"] == Json::array({ 1, 1, 1 }));
		fixture.Call("input.key", Json{ { "key", "D" }, { "action", "press" } });
		fixture.Call("play.step", Json{ { "frames", 2 } });
		CHECK(PositionX(fixture, "Mover") == 4.0); // speed 2 per frame, two frames

		state = fixture.Call("play.stop");
		CHECK(state["state"] == "edit");
		CHECK(fixture.SerializeScene() == before);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Temporary" } })["total"] == 0);
		CHECK(fixture.Call("scene.info")["dirty"] == false);
		CHECK(fixture.GetEditor().GetUndo().CanUndo()); // the edit history (create, attach) is intact
	}

	TEST_CASE("Editor: injected input reaches scripts frame by frame")
	{
		Tests::EditorFixture fixture;
		SetUpMover(fixture);
		fixture.Fail("input.key", Json{ { "key", "Space" } }, ErrorCode::WrongPlayMode);
		fixture.Call("play.start", Json{ { "paused", true } });

		// A tap applies at the next frame and releases one frame later.
		const Json tap = fixture.Call("input.key", Json{ { "key", "Space" } });
		CHECK(tap["applyAtFrame"] == 0);
		CHECK(tap["releaseAtFrame"] == 1);
		fixture.Call("play.step");
		CHECK(fixture.Call("entity.find", Json{ { "name", "Jumped" } })["total"] == 1);
		CHECK(fixture.Call("input.state")["keys"] == Json::array({ "Space" }));
		fixture.Call("play.step");
		CHECK(fixture.Call("input.state")["keys"].empty());

		// A sequence: hold D for 3 frames starting 2 frames from now, and run them.
		const Json sequence = fixture.Call("input.sequence", Json::parse(R"({"events":[{"frame":2,"type":"key","key":"D","action":"press"},{"frame":5,"type":"key","key":"D","action":"release"},{"frame":0,"type":"mouseMove","x":100,"y":50}],"step":true})"));
		CHECK(sequence["lastFrame"] == 7);
		CHECK(sequence["state"]["frame"] == 8);
		CHECK(PositionX(fixture, "Jumped") == 6.0); // three frames at speed 2
		CHECK(fixture.Call("input.state")["mouse"] == Json::array({ 100, 50 }));
		fixture.Fail("input.key", Json{ { "key", "Spcae" } }, ErrorCode::InvalidParams);
		fixture.Fail("input.sequence", Json::parse(R"({"events":[{"frame":0,"type":"key"}]})"), ErrorCode::InvalidParams);
		fixture.Fail("input.gamepad", Json{ { "axis", "LeftX" } }, ErrorCode::InvalidValue);

		fixture.Call("input.gamepad", Json{ { "axis", "LeftX" }, { "value", 0.5 } });
		fixture.Call("input.gamepad", Json{ { "button", "A" }, { "action", "press" } });
		fixture.Call("play.step");
		const Json gamepads = fixture.Call("input.state")["gamepads"];
		REQUIRE(gamepads.size() == 1);
		CHECK(gamepads[0]["buttons"] == Json::array({ "A" }));
		CHECK(gamepads[0]["axes"]["LeftX"] == 0.5);
		fixture.Call("input.clear");
		fixture.Call("play.step");
		CHECK(fixture.Call("input.state")["gamepads"].empty());

		// Application.Quit() stops play mode after the frame.
		fixture.Call("input.key", Json{ { "key", "Q" } });
		fixture.Call("play.step");
		CHECK(fixture.Call("play.state")["state"] == "edit");
	}

	TEST_CASE("Editor: play.wait runs until frames, game time or a Lua condition")
	{
		Tests::EditorFixture fixture;
		SetUpMover(fixture);
		fixture.Call("play.start", Json{ { "paused", true } });
		CHECK(fixture.Call("play.wait", Json{ { "frames", 10 } })["frames"] == 10);
		Json waited = fixture.Call("play.wait", Json{ { "seconds", 0.5 } });
		CHECK(waited["satisfied"] == true);
		CHECK(waited["frames"] == 30);

		fixture.Call("input.key", Json{ { "key", "D" }, { "action", "press" } });
		waited = fixture.Call("play.wait", Json{ { "until", "Scene.FindEntityByName('Mover').transform.position.x >= 7" } });
		CHECK(waited["satisfied"] == true);
		CHECK(waited["frames"] == 4);
		CHECK(waited["value"] == true);
		waited = fixture.Call("play.wait", Json{ { "until", "false" }, { "timeoutSeconds", 0.1 } });
		CHECK(waited["satisfied"] == false);
		CHECK(waited["frames"] == 6);
		fixture.Fail("play.wait", Json{ { "until", "nil +" } }, ErrorCode::LuaError);
		fixture.Fail("play.wait", Json::object(), ErrorCode::InvalidParams);
		CHECK(fixture.Call("play.state")["state"] == "paused");

		// Running (not paused) play mode advances with Update; pause and resume.
		fixture.Call("play.pause", Json{ { "paused", false } });
		const uint64_t frame = fixture.GetEditor().GetPlayFrame();
		fixture.GetEditor().Update(Timestep(1.0f / 60.0f));
		CHECK(fixture.GetEditor().GetPlayFrame() == frame + 1);
		CHECK(fixture.Call("play.pause")["state"] == "paused");
		fixture.GetEditor().Update(Timestep(1.0f / 60.0f));
		CHECK(fixture.GetEditor().GetPlayFrame() == frame + 1);
		fixture.Call("play.stop");

		// Simulate mode runs physics without scripts.
		CHECK(fixture.Call("play.start", Json{ { "mode", "simulate" }, { "paused", true } })["state"] == "simulatingPaused");
		fixture.Fail("lua.exec", Json{ { "code", "return 1" }, { "context", "play" } }, ErrorCode::Unsupported);
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor: lua.exec returns values and output, reports errors, and is undoable in edit mode")
	{
		Tests::EditorFixture fixture;
		const std::string before = fixture.SerializeScene();
		const Json result = fixture.Call("lua.exec", Json{ { "code", "local e = Scene.CreateEntity('FromLua')\nprint('made', e.name)\nreturn e.name, 42, 1.5, { a = 1 }, nil" } });
		CHECK(result["returns"][0] == "FromLua");
		CHECK(result["returns"][1] == 42);
		CHECK(result["returns"][2] == 1.5);
		CHECK(result["returns"][3] == Json{ { "a", 1 } });
		bool printed = false;
		for (const Json& line : result["output"])
			printed = printed || line.get<std::string>().find("made\tFromLua") != std::string::npos;
		CHECK(printed);
		CHECK(fixture.Call("entity.find", Json{ { "name", "FromLua" } })["total"] == 1);
		fixture.Call("editor.undo");
		CHECK(fixture.SerializeScene() == before);

		const CommandError error = fixture.Fail("lua.exec", Json{ { "code", "local x = 1\nerror('boom')" }, { "chunkName", "probe" } }, ErrorCode::LuaError);
		CHECK(error.Message.find("boom") != std::string::npos);
		CHECK(error.Data["line"] == 2);
		fixture.Fail("lua.exec", Json{ { "code", "return 1 +" } }, ErrorCode::LuaError);
		fixture.Fail("lua.exec", Json{ { "code", "while true do end" }, { "timeoutMs", 20 } }, ErrorCode::LuaTimeout);
		fixture.Fail("lua.exec", Json{ { "code", "return 1" }, { "context", "play" } }, ErrorCode::WrongPlayMode);
		// A failed chunk changes nothing (its partial work is rolled back).
		fixture.Fail("lua.exec", Json{ { "code", "Scene.CreateEntity('Half')\nerror('stop')" } }, ErrorCode::LuaError);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Half" } })["total"] == 0);

		// Play context: the running scene's state.
		SetUpMover(fixture);
		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Call("play.step");
		const Json play = fixture.Call("lua.exec", Json{ { "code", "return Scene.FindEntityByName('Mover').name" } });
		CHECK(play["returns"][0] == "Mover");
		CHECK(play["transient"] == true);
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor: lua.check, attach, setProperty and detach")
	{
		Tests::EditorFixture fixture;
		CHECK(fixture.Call("lua.check", Json{ { "code", "return {}" } })["ok"] == true);
		const Json syntax = fixture.Call("lua.check", Json{ { "code", "local = 1" } });
		CHECK(syntax["ok"] == false);
		CHECK(syntax["errors"][0]["line"] == 1);
		fixture.Fail("lua.check", Json::object(), ErrorCode::InvalidParams);

		fixture.WriteAsset("Assets/Scripts/Broken.lua", "error('top level')\n");
		CHECK(fixture.Call("lua.check", Json{ { "script", "Assets/Scripts/Broken.lua" } })["ok"] == false);
		SetUpMover(fixture);
		fixture.Fail("lua.attach", Json{ { "entities", Json::array({ "Mover" }) }, { "script", "Assets/Scripts/Broken.lua" } }, ErrorCode::LuaError);
		CHECK(fixture.Fail("lua.attach", Json{ { "entities", Json::array({ "Mover" }) }, { "script", "Assets/Scripts/Mover.lua" }, { "properties", Json{ { "sped", 1 } } } }, ErrorCode::FieldNotFound).Data["suggestions"][0] == "speed");
		fixture.Fail("lua.attach", Json{ { "entities", Json::array({ "Mover" }) }, { "script", "Assets/Scenes/Main.scene" } }, ErrorCode::TypeMismatch);

		Json scripts = fixture.Component("Mover", "Script")["Scripts"];
		REQUIRE(scripts.size() == 1);
		CHECK(scripts[0]["Script"] == "Assets/Scripts/Mover.lua");
		CHECK(scripts[0]["Properties"]["speed"] == 2);

		fixture.Call("lua.setProperty", Json{ { "entities", Json::array({ "Mover" }) }, { "script", "Assets/Scripts/Mover.lua" }, { "property", "speed" }, { "value", 5 } });
		CHECK(fixture.Component("Mover", "Script")["Scripts"][0]["Properties"]["speed"] == 5);
		fixture.Fail("lua.setProperty", Json{ { "entities", Json::array({ "Mover" }) }, { "script", "Assets/Scripts/Mover.lua" }, { "property", "speed" }, { "value", "fast" } }, ErrorCode::TypeMismatch);
		fixture.Call("lua.detach", Json{ { "entities", Json::array({ "Mover" }) }, { "script", "Assets/Scripts/Mover.lua" } });
		CHECK(fixture.Component("Mover", "Script")["Scripts"].empty());
		fixture.Fail("lua.detach", Json{ { "entities", Json::array({ "Mover" }) }, { "script", "Assets/Scripts/Mover.lua" } }, ErrorCode::NotFound);
		fixture.Call("editor.undo", Json{ { "steps", 2 } });
		CHECK(fixture.Component("Mover", "Script")["Scripts"][0]["Properties"]["speed"] == 2);

		const Json api = fixture.Call("lua.api", Json{ { "namespace", "Input" } });
		CHECK(api["text"].get<std::string>().find("GetKeyDown") != std::string::npos);
		CHECK(fixture.Fail("lua.api", Json{ { "namespace", "Inptu" } }, ErrorCode::NotFound).Data["name"] == "Inptu");
	}

	TEST_CASE("Editor: log.read returns new entries by sequence, level and text; log.clear empties it")
	{
		Tests::EditorFixture fixture;
		const uint64_t start = fixture.Call("log.read", Json{ { "limit", 1 }, { "since", 0 } })["nextSeq"].get<uint64_t>();
		uint64_t since = fixture.Call("log.clear")["nextSeq"].get<uint64_t>();
		CHECK(since >= start);
		fixture.Call("editor.notify", Json{ { "message", "probe warning" }, { "severity", "warning" } });
		fixture.Call("editor.notify", Json{ { "message", "probe info" } });

		Json read = fixture.Call("log.read", Json{ { "since", since } });
		CHECK(read["entries"].size() >= 2);
		CHECK(read["dropped"] == false);
		// Filtered by text too: another thread (physics, assets) may log a warning meanwhile.
		read = fixture.Call("log.read", Json{ { "since", since }, { "levels", Json::array({ "warn" }) }, { "search", "probe" } });
		REQUIRE(read["entries"].size() == 1);
		CHECK(read["entries"][0]["message"] == "probe warning");
		CHECK(read["entries"][0]["level"] == "warn");
		CHECK(read["counts"]["warn"] == 1);
		CHECK(fixture.Call("log.read", Json{ { "since", since }, { "search", "PROBE INFO" } })["entries"].size() == 1);
		since = fixture.Call("log.read", Json{ { "since", since } })["nextSeq"].get<uint64_t>();
		CHECK(fixture.Call("log.read", Json{ { "since", since }, { "search", "probe" } })["entries"].empty());

		// latestSeq marks "now" without reading everything: only later entries come back.
		const uint64_t now = fixture.Call("log.read", Json{ { "limit", 1 } })["latestSeq"].get<uint64_t>();
		CHECK(now >= since);
		fixture.Call("editor.notify", Json{ { "message", "after the mark" } });
		read = fixture.Call("log.read", Json{ { "since", now } });
		bool marked = false;
		for (const Json& entry : read["entries"])
		{
			CHECK(entry["seq"].get<uint64_t>() > now);
			marked = marked || entry["message"] == "after the mark";
		}
		CHECK(marked);
	}
}
