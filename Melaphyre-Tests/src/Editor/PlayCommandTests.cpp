#include <doctest/doctest.h>

#include "Audio/AudioTestUtils.h"
#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Audio/AudioEngine.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Input/InputBindingOverrides.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/ScriptEngine.h"

#include <cstdint>
#include <vector>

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

	// Plays a short sound every `interval` seconds of game time and counts them.
	constexpr std::string_view BeeperScript = R"(local Beeper = {}
Beeper.Properties = { clip = { type = "AudioClip" }, interval = 0.1 }

function Beeper:OnStart()
	self.timer = 0
	self.played = 0
end

function Beeper:OnUpdate(dt)
	self.timer = self.timer + dt
	if self.timer >= self.interval then
		self.timer = self.timer - self.interval
		Audio.PlayOneShot(self.clip)
		self.played = self.played + 1
	end
end

return Beeper
)";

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

	TEST_CASE("Editor: play.wait and play.step say how play mode ended")
	{
		Tests::EditorFixture fixture;
		fixture.WriteAsset("Assets/Scripts/Quitter.lua", R"lua(local Quitter = {}
function Quitter:OnUpdate() if Time.frameCount >= 5 then Application.Quit(3) end end
return Quitter
)lua");
		fixture.CreateEntity(Json{ { "name", "Quitter" } });
		fixture.Call("lua.attach", Json::parse(R"({"entities":["Quitter"],"script":"Assets/Scripts/Quitter.lua"})"));

		fixture.Call("play.start", Json{ { "paused", true } });
		CHECK_FALSE(fixture.Call("play.wait", Json{ { "frames", 2 } }).contains("ended"));
		const Json waited = fixture.Call("play.wait", Json{ { "frames", 60 } });
		CHECK(waited["satisfied"] == false);
		REQUIRE(waited.contains("ended"));
		CHECK(waited["ended"]["reason"] == "quit");
		CHECK(waited["ended"]["exitCode"] == 3);
		// The game's time when it ended, not the edit mode's 0.
		CHECK(waited["time"].get<double>() == doctest::Approx(5.0 / 60.0));
		CHECK(waited["ended"]["time"] == waited["time"]);

		fixture.Call("play.start", Json{ { "paused", true } });
		CHECK_FALSE(fixture.GetEditor().GetPlayEnd());
		const Json stepped = fixture.Call("play.step", Json{ { "frames", 60 } });
		CHECK(stepped["state"] == "edit");
		CHECK(stepped["ended"]["exitCode"] == 3);

		// Stopped by somebody.
		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Call("play.stop");
		REQUIRE(fixture.GetEditor().GetPlayEnd());
		CHECK_FALSE(fixture.GetEditor().GetPlayEnd()->Quit);
		CHECK(fixture.GetEditor().GetPlayEnd()->ExitCode == 0);
	}

	TEST_CASE("Editor: play mode's saved data is the editor's own")
	{
		// Only the paths: nothing is loaded or saved.
		const std::filesystem::path previous = InputBindingOverrides::GetFile();
		InputBindingOverrides::SetFile(std::nullopt);
		{
			Tests::EditorFixture fixture;
			CHECK(ScriptEngine::GetPrefsFile().parent_path().filename() == "Editor");
			CHECK(InputBindingOverrides::GetFile().parent_path().filename() == "Editor");
			CHECK(InputBindingOverrides::GetFile().parent_path() == ScriptEngine::GetPrefsFile().parent_path());
		}
		// A player of the same project.
		CHECK(ScriptEngine::GetPrefsFile().parent_path().filename() == "Prefs");
		CHECK(InputBindingOverrides::GetFile().parent_path().filename() == "Prefs");
		InputBindingOverrides::SetFile(previous);
	}

	TEST_CASE("Editor: sounds follow game time in play.wait, play.step and running play mode")
	{
		// A 35 ms sound every 0.1 s: over 30 s of game time that is 300 one-shots, more than the voice
		// limit (256) if finished ones were never retired (they were, until the offline audio engine
		// followed the editor's game frames instead of its application frames).
		Tests::EditorFixture fixture;
		const std::filesystem::path clip = fixture.GetProjectDirectory() / "Assets" / "Audio" / "Blip.wav";
		REQUIRE(FileSystem::CreateDirectories(clip.parent_path()).IsOk());
		const std::vector<int16_t> samples(1680, 8000); // 35 ms at 48 kHz
		Tests::WriteWav16(clip, samples, 1, 48000);
		fixture.Call("project.refresh");
		fixture.WriteAsset("Assets/Scripts/Beeper.lua", BeeperScript);
		fixture.CreateEntity(Json{ { "name", "Beeper" } });
		fixture.Call("lua.attach", Json{ { "entities", Json::array({ "Beeper" }) }, { "script", "Assets/Scripts/Beeper.lua" }, { "properties", Json{ { "clip", "Assets/Audio/Blip.wav" } } } });
		REQUIRE(AudioEngine::GetMode() == AudioEngineMode::Offline);
		const Tests::LogWatcher log;

		fixture.Call("play.start", Json{ { "paused", true } });
		CHECK(fixture.Call("play.wait", Json{ { "seconds", 20 }, { "timeoutSeconds", 21 } })["satisfied"] == true);
		fixture.Call("play.step", Json{ { "frames", 300 } });
		// Running play mode: the application's frames run game frames of the fixed step (headless).
		fixture.Call("play.pause", Json{ { "paused", false } });
		for (int frame = 0; frame < 300; frame++)
			fixture.GetEditor().Update(Timestep(1.0f / 60.0f));

		const Json played = fixture.Call("lua.exec", Json{ { "code", "return Scene.FindEntityByName('Beeper'):GetScript('Beeper').played" } });
		CHECK(played["returns"][0].get<int64_t>() >= 299);
		// At most the latest one-shot is still playing; none was refused.
		CHECK(AudioEngine::GetLiveVoiceCount() <= 1);
		CHECK_FALSE(log.Contains("voices are playing"));
		fixture.Call("play.stop");
		CHECK(AudioEngine::GetLiveVoiceCount() == 0);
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

	TEST_CASE("Editor: lua.check warns about uses of the engine's API that cannot work")
	{
		Tests::EditorFixture fixture;
		// The messages of a script's warnings, as "line: message".
		const auto check = [&fixture](const std::string& code) {
			const Json result = fixture.Call("lua.check", Json{ { "code", code } });
			CHECK(result["ok"] == true);
			std::vector<std::string> lines;
			for (const Json& warning : result["warnings"])
				lines.push_back(fmt::format("{}: {}", warning["line"].get<int>(), warning["message"].get<std::string>()));
			return lines;
		};
		using Lines = std::vector<std::string>;

		// Namespaces, value types and enums.
		CHECK(check("local x = Mathf.Flor(1.5)") == Lines{ "1: Mathf has no member 'Flor' (did you mean 'Floor' or 'Log'?)" });
		CHECK(check("print(Vec3(1, 2, 3).lenght)") == Lines{ "1: Vec3 has no member 'lenght'" });
		CHECK(check("return Input.GetKey(Key.Spce)").front().starts_with("1: Key has no member 'Spce'"));
		CHECK(check("local e = Scene:FindEntityByName('A')") == Lines{ "1: Scene.FindEntityByName is a function: call it with a dot, Scene.FindEntityByName(...)" });
		CHECK(check("Time.deltaTime = 0") == Lines{ "1: Time.deltaTime is read-only" });
		CHECK(check("Time.timeScale = 0\nlocal t = Time.deltaTime == 0").empty());
		// A script's own names hide the engine's.
		CHECK(check("local Mathf = {}\nMathf.Flor = 1").empty());
		CHECK(check("local function f(Input) return Input.whatever end").empty());
		CHECK(check("return { Input = 1, Key = Key.Space }").empty());

		// Component names.
		CHECK(check("local M = {}\nfunction M:OnStart()\n\tself.entity:GetComponent('RigidBody')\nend\nreturn M") == Lines{ "3: there is no component 'RigidBody' (did you mean 'Rigidbody'?)" });
		CHECK(check("local M = {}\nfunction M:OnStart(e, n)\n\te:GetComponent('RigidBody')\n\tself.entity:GetComponent(n)\n\tself.entity:HasComponent('Light')\nend").empty()); // e may be anything

		// Objects whose type is plain from the script.
		const std::string body = "local M = {}\nfunction M:OnStart()\n\tself.body = self.entity:GetComponent(\"Rigidbody\")\n\tlocal light = Scene.FindEntityByName('Lamp'):GetComponent('Light')\n";
		CHECK(check(body + "\tlight.intensty = 2\nend") == Lines{ "5: Light has no member 'intensty' (did you mean 'intensity'?)" });
		CHECK(check(body + "\tself.body:AddForse(Vec3.up)\nend\nfunction M:OnUpdate()\n\tself.body.AddForce(Vec3.up)\nend") == Lines{ "5: Rigidbody has no member 'AddForse' (did you mean 'AddForce'?)", "8: Rigidbody.AddForce is a method: call it with a colon, Rigidbody:AddForce(...)" });
		CHECK(check("local M = {}\nfunction M:OnUpdate()\n\tlocal p = self.transform.positon\n\tself.entity.transform.position.w = 1\nend") == Lines{ "3: Transform has no member 'positon' (did you mean 'position'?)", "4: Vec3 has no member 'w' (did you mean 'x' or 'y'?)" });
		// A name with several types, or fields a table was made with, says nothing.
		CHECK(check(body + "\tlight = {}\n\tlight.intensty = 2\nend").empty());
		CHECK(check("local light = Camera.main:GetComponent('Light')\nfor _, light in ipairs({}) do light.anything = 1 end").empty());
		CHECK(check("local M = {}\nfunction M.New(e) return setmetatable({ entity = e }, M) end\nfunction M:Go() return self.entity.anything end").empty());
		CHECK(check("local x = Vec3(1, 2, 3) * 2\nprint(x.anything)").empty()); // an expression, not only a call
		CHECK(check("-- Mathf.Flor()\nlocal s = \"Mathf.Flor\" .. [[ Mathf.Flor ]] --[==[ Mathf.Flor ]==]").empty());

		// A syntax error is all that is said; scripts are checked too.
		CHECK(fixture.Call("lua.check", Json{ { "code", "local = Mathf.Flor" } })["warnings"].empty());
		fixture.WriteAsset("Assets/Scripts/Typo.lua", "local Typo = {}\nfunction Typo:OnUpdate(dt)\n\tself.angle = Mathf.Lerpp(0, 1, dt)\nend\nreturn Typo\n");
		const Json script = fixture.Call("lua.check", Json{ { "script", "Assets/Scripts/Typo.lua" } });
		CHECK(script["ok"] == true);
		REQUIRE(script["warnings"].size() == 1);
		CHECK(script["warnings"][0]["line"] == 3);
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
		const Json broken = fixture.Call("lua.check", Json{ { "script", "Assets/Scripts/Broken.lua" } });
		CHECK(broken["ok"] == false);
		CHECK_FALSE(broken.contains("kind"));
		SetUpMover(fixture);

		// What a script is: a behaviour, or a module for require (any value; only tables attach).
		const Json mover = fixture.Call("lua.check", Json{ { "script", "Assets/Scripts/Mover.lua" } });
		CHECK(mover["ok"] == true);
		CHECK(mover["kind"] == "behaviour");
		CHECK(mover["attachable"] == true);
		CHECK(mover["properties"][0]["name"] == "speed");
		fixture.WriteAsset("Assets/Scripts/Lerp.lua", "return function(a, b, t) return a + (b - a) * t end\n");
		const Json lerp = fixture.Call("lua.check", Json{ { "script", "Assets/Scripts/Lerp.lua" } });
		CHECK(lerp["ok"] == true);
		CHECK(lerp["errors"].empty());
		CHECK(lerp["kind"] == "module");
		CHECK(lerp["returns"] == "function");
		CHECK(lerp["attachable"] == false);
		CHECK(lerp["hint"].get<std::string>().find("returns a function") != std::string::npos);
		fixture.WriteAsset("Assets/Scripts/Tables.lua", "local T = {}\nfunction T.Sum(a, b) return a + b end\nreturn T\n");
		const Json tables = fixture.Call("lua.check", Json{ { "script", "Assets/Scripts/Tables.lua" } });
		CHECK(tables["kind"] == "module");
		CHECK(tables["returns"] == "table");
		CHECK(tables["attachable"] == true);
		fixture.WriteAsset("Assets/Scripts/Nothing.lua", "local unused = 1\n");
		CHECK(fixture.Call("lua.check", Json{ { "script", "Assets/Scripts/Nothing.lua" } })["hint"].get<std::string>().find("returns nothing") != std::string::npos);
		// Only attaching needs a behaviour table.
		const CommandError notBehaviour = fixture.Fail("lua.attach", Json{ { "entities", Json::array({ "Mover" }) }, { "script", "Assets/Scripts/Lerp.lua" } }, ErrorCode::TypeMismatch);
		CHECK(notBehaviour.Data["actual"] == "function");
		CHECK(notBehaviour.Message.find("is a module for require") != std::string::npos);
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
