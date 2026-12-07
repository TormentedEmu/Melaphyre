#include "Asset/AssetTestUtils.h"
#include "Input/InputTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Input/InputActionSettings.h"
#include "Melaphyre/Input/InputControl.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Reflection/ValueSerialization.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <string>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	InputControl Control(std::string_view path)
	{
		Result<InputControl> control = InputControl::Parse(path);
		REQUIRE_MESSAGE(control.IsOk(), path << ": " << (control.IsError() ? control.GetError() : std::string()));
		return *control;
	}

	std::string ParseError(std::string_view path)
	{
		Result<InputControl> control = InputControl::Parse(path);
		REQUIRE_MESSAGE(control.IsError(), path << " parsed");
		return control.GetError();
	}

	// FromValue of JSON text: the error message, or "" when the settings are valid.
	std::string SettingsError(std::string_view json)
	{
		Result<Value> value = ValueFromJson(nlohmann::json::parse(json));
		REQUIRE(value.IsOk());
		Result<InputActionSettings> settings = InputActionSettings::FromValue(*value);
		return settings.IsError() ? settings.GetError() : std::string();
	}

	bool Contains(const std::string& text, std::string_view fragment)
	{
		return text.find(fragment) != std::string::npos;
	}

}

TEST_SUITE("Input")
{
	TEST_CASE("InputControl: paths parse into controls and back to canonical paths")
	{
		CHECK(Control("Keyboard/W").GetPath() == "Keyboard/W");
		CHECK(Control("keyboard/space").GetPath() == "Keyboard/Space");
		CHECK(Control("Keyboard/Shift").Type == InputControlType::AnyShift);
		CHECK(Control("Keyboard/control").GetPath() == "Keyboard/Control");
		CHECK(Control("Mouse/Button0").GetPath() == "Mouse/Left");
		CHECK(Control("Mouse/DeltaY").GetValueKind() == InputValueKind::Axis);
		CHECK(Control("Mouse/Scroll").GetValueKind() == InputValueKind::Vector2);
		CHECK(Control("Gamepad/A").GetDevice() == InputDevice::Gamepad);
		CHECK(Control("Gamepad/LeftStick").GetValueKind() == InputValueKind::Vector2);
		CHECK(Control("Gamepad/RightStick").GetPath() == "Gamepad/RightStick");
		CHECK(Control("Gamepad/LeftTrigger").GetValueKind() == InputValueKind::Button);
		CHECK(Control("Gamepad/RightY").GetValueKind() == InputValueKind::Axis);
		CHECK(Control("Keyboard/LeftShift").GetDevice() == InputDevice::Keyboard);
		CHECK(Control("Mouse/Middle").GetDevice() == InputDevice::Mouse);

		CHECK(Control("Keyboard/W").GetDisplayName() == "W");
		CHECK(Control("Keyboard/LeftShift").GetDisplayName() == "Left Shift");
		CHECK(Control("Keyboard/D1").GetDisplayName() == "1");
		CHECK(Control("Keyboard/KP5").GetDisplayName() == "Numpad 5");
		CHECK(Control("Keyboard/F12").GetDisplayName() == "F12");
		CHECK(Control("Mouse/Left").GetDisplayName() == "Mouse Left");
		CHECK(Control("Mouse/Button3").GetDisplayName() == "Mouse Button 3");
		CHECK(Control("Mouse/DeltaY").GetDisplayName() == "Mouse Delta Y");
		CHECK(Control("Gamepad/LeftStick").GetDisplayName() == "Gamepad Left Stick");
		CHECK(Control("Gamepad/DpadUp").GetDisplayName() == "Gamepad Dpad Up");
	}

	TEST_CASE("InputControl: invalid paths name what is wrong")
	{
		CHECK(Contains(ParseError(""), "empty"));
		CHECK(Contains(ParseError("Space"), "not a control path"));
		CHECK(Contains(ParseError("Joystick/A"), "unknown device 'Joystick'"));
		CHECK(Contains(ParseError("Keyboard/Spcae"), "unknown key 'Spcae'"));
		CHECK(Contains(ParseError("Keyboard/"), "unknown key ''"));
		CHECK(Contains(ParseError("Mouse/Wheel"), "unknown mouse control 'Wheel'"));
		CHECK(Contains(ParseError("Gamepad/Z"), "unknown gamepad control 'Z'"));
		CHECK(Contains(ParseError(std::string(80, 'K')), "longer than"));
	}

	TEST_CASE("InputControl: reads keys, mouse motion and every connected gamepad")
	{
		InputState state;
		state.InjectKey(KeyCode::RightShift, true);
		state.InjectMousePosition(glm::vec2(10.0f, 10.0f));
		state.BeginFrame();
		state.EndFrame();
		state.InjectMousePosition(glm::vec2(13.0f, 6.0f));
		state.InjectGamepadAxis(0, GamepadAxis::LeftY, -0.25f);
		state.InjectGamepadAxis(2, GamepadAxis::LeftY, 0.75f);
		state.InjectGamepadAxis(0, GamepadAxis::RightTrigger, 0.0f);
		state.InjectGamepadButton(2, GamepadButton::X, true);
		state.BeginFrame();
		CHECK(Control("Keyboard/Shift").Read(state).x == 1.0f);
		CHECK(Control("Keyboard/Control").Read(state).x == 0.0f);
		CHECK(Control("Mouse/Delta").Read(state) == glm::vec2(3.0f, 4.0f));
		// Screen Y grows downwards; actions read +Y up.
		CHECK(Control("Mouse/DeltaY").Read(state).x == 4.0f);
		// The pad with the largest deflection wins; +Y is up.
		CHECK(Control("Gamepad/LeftY").Read(state).x == doctest::Approx(-0.75f));
		CHECK(Control("Gamepad/LeftStick").Read(state).y == doctest::Approx(-0.75f));
		// Triggers read 0 (released) to 1: -1..1 from GLFW.
		CHECK(Control("Gamepad/RightTrigger").Read(state).x == doctest::Approx(0.5f));
		CHECK(Control("Gamepad/LeftTrigger").Read(state).x == 0.0f);
		CHECK(Control("Gamepad/X").Read(state).x == 1.0f);
		CHECK(Control("Gamepad/X").WasPressedThisFrame(state));
		CHECK(Control("Keyboard/Shift").WasPressedThisFrame(state) == false);
		state.EndFrame();
	}

	TEST_CASE("InputActionSettings: the defaults are valid and round-trip through values and JSON")
	{
		const InputActionSettings defaults = InputActionSettings::MakeDefault();
		CHECK(defaults.Validate().IsOk());
		REQUIRE(defaults.Maps.size() == 1);
		CHECK(defaults.Maps[0].Name == "Player");
		for (const char* action : { "Move", "Look", "Jump", "Fire", "Horizontal", "Vertical" })
		{
			INFO(action);
			CHECK(defaults.FindAction(action) != nullptr);
		}
		CHECK(defaults.FindAction("Player/Jump") == defaults.FindAction("Jump"));
		CHECK(defaults.FindAction("Other/Jump") == nullptr);
		CHECK(defaults.FindAction("Horizontal")->GetSlotCount() == 5);

		Result<InputActionSettings> fromValue = InputActionSettings::FromValue(defaults.ToValue());
		REQUIRE(fromValue.IsOk());
		CHECK(*fromValue == defaults);
		Result<Value> fromJson = ValueFromJson(ValueToJson(defaults.ToValue()));
		REQUIRE(fromJson.IsOk());
		Result<InputActionSettings> throughJson = InputActionSettings::FromValue(*fromJson);
		REQUIRE(throughJson.IsOk());
		CHECK(*throughJson == defaults);
	}

	TEST_CASE("InputActionSettings: invalid settings name the map, action, binding and field")
	{
		CHECK(SettingsError(R"({"Maps": []})").empty());
		CHECK(Contains(SettingsError(R"([])"), "Input: expected a map"));
		CHECK(Contains(SettingsError(R"({"Mapz": []})"), "Input: unknown key 'Mapz'"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Actions": []}]})"), "Input.Maps[0]: 'Name' is missing"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "A/B"}]})"), "Input.Maps[0] 'A/B': the name must be"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P"}, {"Name": "P"}]})"), "Input.Maps[1] 'P': another map has the same name"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Enabled": 3}]})"), "Input.Maps[0] 'P'.Enabled: expected true or false"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Jump", "Type": "Trigger"}]}]})"), "Input.Maps[0] 'P'.Actions[0] 'Jump'.Type: unknown action type 'Trigger'"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "J"}, {"Name": "J"}]}]})"), "Actions[1] 'J': another action of 'P' has the same name"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Jump", "Bindings": [{"Path": "Keyboard/Spcae"}]}]}]})"),
			"Input.Maps[0] 'P'.Actions[0] 'Jump'.Bindings[0].Path: unknown key 'Spcae'"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Jump", "Bindings": [{"Pth": "Keyboard/Space"}]}]}]})"), "Bindings[0]: unknown key 'Pth'"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Jump", "Bindings": [{"Path": "Gamepad/LeftStick"}]}]}]})"), "is a 2D control; bind it to a Vector2 action"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Move", "Type": "Value", "Bindings": [{"Composite": "Vector2", "Up": "Keyboard/W", "Down": "Keyboard/S", "Left": "Keyboard/A", "Right": "Keyboard/D"}]}]}]})"),
			"a Vector2 composite needs a Vector2 action"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Turn", "Type": "Value", "Bindings": [{"Composite": "Axis", "Negative": "Keyboard/A"}]}]}]})"), "Bindings[0]: 'Positive' is missing"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Turn", "Type": "Value", "Bindings": [{"Composite": "Axis", "Negative": "Gamepad/LeftStick", "Positive": "Keyboard/D"}]}]}]})"), "Negative: 'Gamepad/LeftStick' is a 2D control"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Turn", "Bindings": [{"Composite": "Circle"}]}]}]})"), "Composite: unknown composite 'Circle'"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Jump", "Bindings": [{"Path": "Keyboard/Space", "Modifier": "Gamepad/LeftX"}]}]}]})"), "Modifier: 'Gamepad/LeftX' is not a button"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Jump", "Bindings": [{"Path": "Keyboard/Space", "DeadZone": 1.5}]}]}]})"), "DeadZone: must be 0 to 0.95"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Jump", "Bindings": [{"Path": "Keyboard/Space", "Scale": 1e9}]}]}]})"), "Scale: must be a finite number"));
		// Past the float range: reported, never cast (a cast of such a double is undefined).
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Jump", "Bindings": [{"Path": "Keyboard/Space", "Scale": -1e300}]}]}]})"), "Scale: must be a finite number"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Jump", "Bindings": [{"Path": "Keyboard/Space", "DeadZone": 1e300}]}]}]})"), "DeadZone: must be 0 to 0.95"));
		CHECK(Contains(SettingsError(R"({"Maps": [{"Name": "P", "Actions": [{"Name": "Jump", "Bindings": [{"Path": 5}]}]}]})"), "Bindings[0].Path: expected a string"));

		// Limits on counts come before any element is read.
		nlohmann::json many = { { "Maps", nlohmann::json::array() } };
		for (size_t i = 0; i <= InputActionSettings::MaxMaps; i++)
			many["Maps"].push_back({ { "Name", "M" + std::to_string(i) } });
		CHECK(Contains(SettingsError(many.dump()), "at most 64 entries"));
	}

	TEST_CASE("Project: the Input section round-trips and an invalid one refuses the file")
	{
		ProjectSettings settings;
		settings.Name = "InputProject";
		InputActionMapDefinition& map = settings.Input.Maps.emplace_back();
		map.Name = "Menu";
		map.Enabled = false;
		InputActionDefinition& submit = map.Actions.emplace_back();
		submit.Name = "Submit";
		InputBindingDefinition binding;
		binding.Paths[0] = "Keyboard/Enter";
		binding.Modifier = "Keyboard/Control";
		binding.DeadZone = 0.25f;
		binding.Scale = -2.0f;
		submit.Bindings.push_back(binding);

		const std::string text = ProjectSerializer::Serialize(settings);
		CHECK(Contains(text, "Input:"));
		Result<ProjectSettings> loaded = ProjectSerializer::Deserialize(text);
		REQUIRE_MESSAGE(loaded.IsOk(), (loaded.IsError() ? loaded.GetError() : std::string()));
		CHECK(loaded->Input == settings.Input);

		// A project without an Input section gets the defaults.
		Result<ProjectSettings> old = ProjectSerializer::Deserialize("Project:\n  Name: Old\n");
		REQUIRE(old.IsOk());
		CHECK(old->Input == InputActionSettings::MakeDefault());

		Result<ProjectSettings> broken = ProjectSerializer::Deserialize("Project:\n  Name: Broken\nInput:\n  Maps:\n    - Name: Player\n      Actions:\n        - Name: Jump\n          Bindings:\n            - Path: Keyboard/Jump\n");
		REQUIRE(broken.IsError());
		CHECK(Contains(broken.GetError(), "Input.Maps[0] 'Player'.Actions[0] 'Jump'.Bindings[0].Path: unknown key 'Jump'"));
	}

	TEST_CASE("InputBindingOverrides: the file is validated entry by entry")
	{
		ScopedInputOverrides scope;
		CHECK(InputBindingOverrides::GetAll().empty());
		CHECK(InputBindingOverrides::Set("Player/Jump/0", "keyboard/j", "keyboard/space").IsOk());
		CHECK(InputBindingOverrides::Find("Player/Jump/0") == std::optional<std::string>("Keyboard/J"));
		CHECK(InputBindingOverrides::FindEntry("Player/Jump/0")->Default == "Keyboard/Space");
		// Saved at once, canonical, with the slot's project control.
		Result<std::string> text = FileSystem::ReadText(scope.GetFile());
		REQUIRE(text.IsOk());
		INFO(*text);
		CHECK(Contains(*text, "FileVersion: 2"));
		CHECK(Contains(*text, "Player/Jump/0: {Path: Keyboard/J, Default: Keyboard/Space}"));
		InputBindingOverrides::Reload();
		CHECK(InputBindingOverrides::Find("Player/Jump/0") == std::optional<std::string>("Keyboard/J"));
		CHECK(InputBindingOverrides::FindEntry("Player/Jump/0")->Default == "Keyboard/Space");
		CHECK(Contains(InputBindingOverrides::Set("Player/Jump/0", "Keyboard/J", "Keyboard/Nope").GetError(), "default: "));

		CHECK(Contains(InputBindingOverrides::Set("Jump/0", "Keyboard/J").GetError(), "not an override key"));
		CHECK(Contains(InputBindingOverrides::Set("Player/Jump/x", "Keyboard/J").GetError(), "no valid slot"));
		CHECK(Contains(InputBindingOverrides::Set("Player/Jump/999", "Keyboard/J").GetError(), "no valid slot"));
		CHECK(Contains(InputBindingOverrides::Set("Player/Jump/0", "Keyboard/Jump").GetError(), "unknown key 'Jump'"));

		const uint64_t version = InputBindingOverrides::GetVersion();
		InputBindingOverrides::Remove("Player/");
		CHECK(InputBindingOverrides::GetAll().empty());
		CHECK(InputBindingOverrides::GetVersion() > version);

		// Version 1 files (a path per key, no default) still load.
		Result<InputBindingOverrides::ParsedFile> legacy = InputBindingOverrides::Deserialize("FileVersion: 1\nOverrides:\n  P/A/1: Gamepad/B\n");
		REQUIRE(legacy.IsOk());
		CHECK(legacy->Entries.at("P/A/1") == InputBindingOverride{ "Gamepad/B", "" });
		CHECK(Contains(InputBindingOverrides::Deserialize("FileVersion: 9\n").GetError(), "newer engine"));
		CHECK(Contains(InputBindingOverrides::Deserialize("Overrides: {}\n").GetError(), "FileVersion"));
		CHECK(Contains(InputBindingOverrides::Deserialize("FileVersion: 1\nOverrides: [1, 2]\n").GetError(), "must map slots"));
		CHECK(Contains(InputBindingOverrides::Deserialize("FileVersion: 1\nOverrides: {a: [\n").GetError(), "invalid YAML"));
		// Bad entries are skipped one by one; the others stay (regression: one bad entry emptied the file).
		Result<InputBindingOverrides::ParsedFile> mixed = InputBindingOverrides::Deserialize(
			"FileVersion: 2\nOverrides:\n  P/A/0: Keyboard/Nope\n  P/A/1: {Path: Keyboard/K, Default: Keyboard/L}\n  P/A/2: [1]\n  P/A/3: {Path: Keyboard/M, Default: Keyboard/Nah}\n  Bad: Keyboard/N\n");
		REQUIRE(mixed.IsOk());
		CHECK(mixed->Entries.size() == 1);
		CHECK(mixed->Entries.at("P/A/1") == InputBindingOverride{ "Keyboard/K", "Keyboard/L" });
		REQUIRE(mixed->Skipped.size() == 4);
		CHECK(Contains(mixed->Skipped[0], "'P/A/0': "));
		CHECK(Contains(mixed->Skipped[0], "unknown key 'Nope'"));
		CHECK(Contains(mixed->Skipped[1], "'P/A/2': expected a control path"));
		CHECK(Contains(mixed->Skipped[2], "'P/A/3': default: "));
		CHECK(Contains(mixed->Skipped[3], "'Bad' is not an override key"));

		// A file with a bad entry: the entry is reported and skipped, the rest is used.
		LogCapture log;
		REQUIRE(FileSystem::WriteTextAtomic(scope.GetFile(), "FileVersion: 1\nOverrides:\n  P/A/0: Keyboard/Nope\n  P/A/1: Keyboard/K\n").IsOk());
		InputBindingOverrides::Reload();
		CHECK(InputBindingOverrides::GetAll().size() == 1);
		CHECK(InputBindingOverrides::Find("P/A/1") == std::optional<std::string>("Keyboard/K"));
		CHECK(log.Contains("skipping 'P/A/0'"));
	}

	TEST_CASE("InputBindingOverrides: files that cannot be read or are newer are never overwritten, unparseable ones are kept (regression)")
	{
		// The store used to start empty and write that over the player's file at the next change.
		ScopedInputOverrides scope;
		LogCapture log;

		const std::string newer = "FileVersion: 99\nOverrides:\n  P/A/0: {Path: Keyboard/K}\n";
		REQUIRE(FileSystem::WriteTextAtomic(scope.GetFile(), newer).IsOk());
		InputBindingOverrides::Reload();
		CHECK(InputBindingOverrides::GetAll().empty());
		CHECK_FALSE(InputBindingOverrides::CanSave());
		REQUIRE(InputBindingOverrides::Set("P/A/1", "Keyboard/L").IsOk());
		// Applies for the session, the file stays as it was.
		CHECK(InputBindingOverrides::Find("P/A/1") == std::optional<std::string>("Keyboard/L"));
		CHECK(*FileSystem::ReadText(scope.GetFile()) == newer);
		CHECK(log.Contains("written by a newer engine"));
		CHECK(log.Contains("are not saved"));

		// A file that cannot be read (here a folder in its place) is left alone too.
		REQUIRE(std::filesystem::remove(scope.GetFile()));
		REQUIRE(FileSystem::CreateDirectories(scope.GetFile()).IsOk());
		InputBindingOverrides::Reload();
		CHECK_FALSE(InputBindingOverrides::CanSave());
		REQUIRE(InputBindingOverrides::Set("P/A/1", "Keyboard/L").IsOk());
		CHECK(std::filesystem::is_directory(scope.GetFile()));
		REQUIRE(std::filesystem::remove(scope.GetFile()));

		// Unparseable: kept as .corrupt at the first save, then the new overrides are written.
		const std::string broken = "FileVersion: 2\nOverrides: {P/A/0: [\n";
		REQUIRE(FileSystem::WriteTextAtomic(scope.GetFile(), broken).IsOk());
		InputBindingOverrides::Reload();
		CHECK(InputBindingOverrides::GetAll().empty());
		CHECK(InputBindingOverrides::CanSave());
		REQUIRE(InputBindingOverrides::Set("P/A/2", "Keyboard/M").IsOk());
		const std::filesystem::path kept = std::filesystem::path(scope.GetFile()).concat(".corrupt");
		REQUIRE(FileSystem::Exists(kept));
		CHECK(*FileSystem::ReadText(kept) == broken);
		InputBindingOverrides::Reload();
		CHECK(InputBindingOverrides::Find("P/A/2") == std::optional<std::string>("Keyboard/M"));
	}
}
