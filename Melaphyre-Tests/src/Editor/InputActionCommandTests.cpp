#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Input/InputTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Input/InputBindingOverrides.h"
#include "Melaphyre/Project/Project.h"

#include <string>

// inputActions.* and the Input section of project.getSettings / setSettings (Docs/Design/InputActions.md §7):
// actions edited one at a time with undo, the player's overrides, and the play scene's live actions driven by
// injected input.

using namespace Melaphyre;

namespace {

	const Json* FindAction(const Json& state, std::string_view name)
	{
		for (const Json& action : state["actions"])
		{
			if (action["name"] == name)
				return &action;
		}
		return nullptr;
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: inputActions commands edit the project's actions with undo")
	{
		Tests::ScopedInputOverrides overrides;
		Tests::EditorFixture fixture;
		Json actions = fixture.Call("inputActions.get");
		REQUIRE(actions["maps"].size() == 1);
		CHECK(actions["maps"][0]["Name"] == "Player");
		CHECK(actions["overrides"].empty());
		fixture.Fail("inputActions.get", Json{ { "map", "Menu" } }, ErrorCode::NotFound);

		const Json submit = Json::parse(R"({"Name": "Submit", "Type": "Button", "Bindings": [{"Path": "Keyboard/Enter"}, {"Path": "Gamepad/A"}]})");
		Json result = fixture.Call("inputActions.setAction", Json{ { "map", "Menu" }, { "action", submit } });
		CHECK(result["created"] == true);
		CHECK(result["action"]["Bindings"][1]["Path"] == "Gamepad/A");
		const InputActionSettings& settings = fixture.GetEditor().GetProject()->GetSettings().Input;
		REQUIRE(settings.FindAction("Menu/Submit"));
		// Saved to the .mproj at once.
		Result<Ref<Project>> reloaded = Project::Load(fixture.GetEditor().GetProject()->GetProjectFile());
		REQUIRE(reloaded.IsOk());
		CHECK((*reloaded)->GetSettings().Input.FindAction("Menu/Submit") != nullptr);

		// Replacing keeps the place; index places new actions.
		Json cancel = Json::parse(R"({"Name": "Cancel", "Bindings": [{"Path": "Keyboard/Escape"}]})");
		fixture.Call("inputActions.setAction", Json{ { "map", "Menu" }, { "action", cancel }, { "index", 0 } });
		CHECK(settings.FindMap("Menu")->Actions[0].Name == "Cancel");
		Json changed = submit;
		changed["Bindings"] = Json::parse(R"([{"Path": "Keyboard/Space"}])");
		result = fixture.Call("inputActions.setAction", Json{ { "map", "Menu" }, { "action", changed } });
		CHECK(result["created"] == false);
		CHECK(settings.FindMap("Menu")->Actions[1].Bindings[0].Paths[0] == "Keyboard/Space");

		// Validation errors name the element.
		CommandError error = fixture.Fail("inputActions.setAction", Json{ { "map", "Menu" }, { "action", Json::parse(R"({"Name": "Bad", "Bindings": [{"Path": "Keyboard/Nope"}]})") } }, ErrorCode::InvalidValue);
		CHECK(error.Message.find("Bindings[0].Path: unknown key 'Nope'") != std::string::npos);
		fixture.Fail("inputActions.setAction", Json{ { "map", "A/B" }, { "action", cancel } }, ErrorCode::InvalidValue);

		result = fixture.Call("inputActions.setMap", Json{ { "map", "Menu" }, { "enabled", false } });
		CHECK(result["created"] == false);
		CHECK(result["map"]["Enabled"] == false);
		fixture.Call("inputActions.setMap", Json{ { "map", "Menu" }, { "rename", "Interface" } });
		CHECK(settings.FindMap("Interface") != nullptr);
		fixture.Fail("inputActions.setMap", Json{ { "map", "Interface" }, { "rename", "Player" } }, ErrorCode::InvalidValue);

		fixture.Call("inputActions.removeAction", Json{ { "map", "Interface" }, { "action", "Cancel" } });
		CHECK(settings.FindAction("Interface/Cancel") == nullptr);
		fixture.Fail("inputActions.removeAction", Json{ { "map", "Interface" }, { "action", "Cancel" } }, ErrorCode::NotFound);
		fixture.Call("inputActions.removeAction", Json{ { "map", "Interface" } });
		CHECK(settings.FindMap("Interface") == nullptr);
		fixture.Fail("inputActions.removeAction", Json{ { "map", "Interface" } }, ErrorCode::NotFound);

		// Undo walks back through every edit.
		fixture.Call("editor.undo");
		CHECK(settings.FindMap("Interface") != nullptr);
		fixture.Call("editor.undo");
		CHECK(settings.FindAction("Interface/Cancel") != nullptr);

		// project.setSettings carries the whole section; null restores the defaults.
		Json input = fixture.Call("project.getSettings", Json{ { "section", "Input" } })["settings"]["Input"];
		CHECK(input["Maps"].size() == 2);
		fixture.Call("project.setSettings", Json{ { "settings", Json{ { "Input", Json{ { "Maps", Json::array() } } } } } });
		CHECK(settings.Maps.empty());
		error = fixture.Fail("project.setSettings", Json{ { "settings", Json{ { "Input", Json::parse(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "J", "Type": "Jump"}]}]})") } } } }, ErrorCode::InvalidValue);
		CHECK(error.Message.find("Input.Maps[0] 'P'.Actions[0] 'J'.Type") != std::string::npos);
		fixture.Call("project.setSettings", Json{ { "settings", Json{ { "Input", nullptr } } } });
		CHECK(settings == InputActionSettings::MakeDefault());
	}

	TEST_CASE("Editor: inputActions commands drive the play scene's actions and the player's overrides")
	{
		Tests::ScopedInputOverrides overrides;
		Tests::EditorFixture fixture;
		fixture.Fail("inputActions.state", Json::object(), ErrorCode::WrongPlayMode);
		fixture.Fail("inputActions.control", Json::object(), ErrorCode::WrongPlayMode);

		// Overrides work in edit mode too.
		Json result = fixture.Call("inputActions.override", Json{ { "action", "Player/Jump" }, { "slot", 0 }, { "path", "Keyboard/J" } });
		CHECK(result["bindings"][0]["path"] == "Keyboard/J");
		CHECK(result["overrides"]["Player/Jump/0"] == "Keyboard/J");
		fixture.Fail("inputActions.override", Json{ { "action", "Player/Jmup" }, { "slot", 0 }, { "path", "Keyboard/J" } }, ErrorCode::NotFound);
		fixture.Fail("inputActions.override", Json{ { "action", "Jump" }, { "slot", 5 }, { "path", "Keyboard/J" } }, ErrorCode::InvalidValue);
		result = fixture.Call("inputActions.override", Json{ { "action", "Jump" }, { "slot", 0 }, { "path", nullptr } });
		CHECK(result["overrides"].empty());

		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Call("input.key", Json{ { "key", "Space" }, { "action", "press" } });
		fixture.Call("play.step", Json{ { "frames", 1 } });
		Json state = fixture.Call("inputActions.state");
		const Json* jump = FindAction(state, "Player/Jump");
		REQUIRE(jump);
		CHECK((*jump)["pressed"] == true);
		CHECK((*jump)["pressedThisFrame"] == true);
		CHECK(state["maps"]["Player"] == true);
		CHECK(state["rebind"]["status"] == "None");
		fixture.Call("input.key", Json{ { "key", "Space" }, { "action", "release" } });

		state = fixture.Call("inputActions.control", Json{ { "disableMaps", Json::array({ "Player" }) } });
		CHECK(state["maps"]["Player"] == false);
		fixture.Fail("inputActions.control", Json{ { "enableMaps", Json::array({ "Menu" }) } }, ErrorCode::NotFound);
		// A bad name later in the request changes nothing (regression: earlier maps were already applied).
		fixture.Fail("inputActions.control", Json{ { "enableMaps", Json::array({ "Player", "Bogus" }) } }, ErrorCode::NotFound);
		CHECK(fixture.Call("inputActions.state")["maps"]["Player"] == false);
		fixture.Fail("inputActions.control", Json{ { "enableMaps", Json::array({ "Player" }) }, { "rebind", Json{ { "action", "Jump" }, { "slot", 99 } } } }, ErrorCode::InvalidValue);
		CHECK(fixture.Call("inputActions.state")["maps"]["Player"] == false);
		fixture.Call("inputActions.control", Json{ { "enableMaps", Json::array({ "Player" }) } });

		// An interactive rebind completes with the next injected button.
		state = fixture.Call("inputActions.control", Json{ { "rebind", Json{ { "action", "Jump" }, { "slot", 0 }, { "devices", Json::array({ "Keyboard" }) } } } });
		CHECK(state["rebind"]["status"] == "Waiting");
		CHECK(state["rebind"]["action"] == "Player/Jump");
		fixture.Call("input.key", Json{ { "key", "K" }, { "action", "press" } });
		fixture.Call("play.step", Json{ { "frames", 1 } });
		state = fixture.Call("inputActions.state");
		CHECK(state["rebind"]["status"] == "Completed");
		CHECK(state["rebind"]["path"] == "Keyboard/K");
		CHECK(InputBindingOverrides::Find("Player/Jump/0") == std::optional<std::string>("Keyboard/K"));
		fixture.Call("input.key", Json{ { "key", "K" }, { "action", "release" } });
		fixture.Call("inputActions.control", Json{ { "rebind", Json{ { "action", "Jump" }, { "slot", 0 } } }, { "cancelRebind", false } });
		state = fixture.Call("inputActions.control", Json{ { "cancelRebind", true } });
		CHECK(state["rebind"]["status"] == "Cancelled");
		fixture.Fail("inputActions.control", Json{ { "rebind", Json{ { "action", "Jump" }, { "slot", 0 }, { "cancel", "Gamepad/LeftStick" } } } }, ErrorCode::InvalidValue);
		fixture.Call("play.stop");
		InputBindingOverrides::Remove("");
	}
}
