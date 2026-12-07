#include "Asset/AssetTestUtils.h"
#include "Input/InputTestUtils.h"

#include "Melaphyre/Input/InputActionSettings.h"

#include <doctest/doctest.h>

#include <cmath>
#include <string>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	InputBindingDefinition Path(std::string path, float deadZone = 0.0f, float scale = 1.0f, std::string modifier = {})
	{
		InputBindingDefinition binding;
		binding.Paths[0] = std::move(path);
		binding.DeadZone = deadZone;
		binding.Scale = scale;
		binding.Modifier = std::move(modifier);
		return binding;
	}

	InputBindingDefinition AxisOf(std::string negative, std::string positive)
	{
		InputBindingDefinition binding;
		binding.Composite = InputCompositeType::Axis;
		binding.Paths[0] = std::move(negative);
		binding.Paths[1] = std::move(positive);
		return binding;
	}

	InputBindingDefinition Wasd()
	{
		InputBindingDefinition binding;
		binding.Composite = InputCompositeType::Vector2;
		binding.Paths = { "Keyboard/W", "Keyboard/S", "Keyboard/A", "Keyboard/D" };
		return binding;
	}

	// A "Test" map with the given actions (and an "Other" map holding a second Jump).
	InputActionSettings MakeSettings(std::vector<InputActionDefinition> actions)
	{
		InputActionSettings settings;
		InputActionMapDefinition& map = settings.Maps.emplace_back();
		map.Name = "Test";
		map.Actions = std::move(actions);
		InputActionMapDefinition& other = settings.Maps.emplace_back();
		other.Name = "Other";
		other.Enabled = false;
		InputActionDefinition jump;
		jump.Name = "Jump";
		jump.Bindings.push_back(Path("Keyboard/J"));
		other.Actions.push_back(jump);
		REQUIRE(settings.Validate().IsOk());
		return settings;
	}

	InputActionDefinition MakeAction(std::string name, InputActionType type, std::vector<InputBindingDefinition> bindings)
	{
		InputActionDefinition action;
		action.Name = std::move(name);
		action.Type = type;
		action.Bindings = std::move(bindings);
		return action;
	}

}

TEST_SUITE("Input")
{
	TEST_CASE("InputActionSet: button actions report presses, releases and taps between frames")
	{
		ScopedInputOverrides overrides;
		InputActionSet actions;
		actions.Configure(MakeSettings({ MakeAction("Jump", InputActionType::Button, { Path("Keyboard/Space"), Path("Gamepad/A") }) }));
		InputState state;

		RunInputFrame(state, actions);
		CHECK_FALSE(ActionValue(actions, "Jump").Pressed);

		state.InjectKey(KeyCode::Space, true);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Test/Jump").Pressed);
		CHECK(ActionValue(actions, "Jump").PressedThisFrame);
		CHECK(ActionValue(actions, "Jump").Value == 1.0f);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Jump").Pressed);
		CHECK_FALSE(ActionValue(actions, "Jump").PressedThisFrame);

		// A second control of the same action keeps it pressed: no release.
		state.InjectGamepadButton(0, GamepadButton::A, true);
		state.InjectKey(KeyCode::Space, false);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Jump").Pressed);
		CHECK_FALSE(ActionValue(actions, "Jump").ReleasedThisFrame);
		state.InjectGamepadButton(0, GamepadButton::A, false);
		RunInputFrame(state, actions);
		CHECK_FALSE(ActionValue(actions, "Jump").Pressed);
		CHECK(ActionValue(actions, "Jump").ReleasedThisFrame);

		// Pressed and released before the frame: both events, never held.
		state.InjectKey(KeyCode::Space, true);
		state.InjectKey(KeyCode::Space, false);
		RunInputFrame(state, actions);
		CHECK_FALSE(ActionValue(actions, "Jump").Pressed);
		CHECK(ActionValue(actions, "Jump").PressedThisFrame);
		CHECK(ActionValue(actions, "Jump").ReleasedThisFrame);
		RunInputFrame(state, actions);
		CHECK_FALSE(ActionValue(actions, "Jump").PressedThisFrame);

		// Without an input state nothing is pressed.
		actions.Update(nullptr);
		CHECK_FALSE(ActionValue(actions, "Jump").Pressed);
	}

	TEST_CASE("InputActionSet: composites, dead zones, scale and modifiers")
	{
		ScopedInputOverrides overrides;
		InputActionSet actions;
		actions.Configure(MakeSettings({
			MakeAction("Move", InputActionType::Vector2, { Wasd(), Path("Gamepad/LeftStick", 0.2f) }),
			MakeAction("Turn", InputActionType::Value, { AxisOf("Keyboard/Q", "Keyboard/E"), Path("Gamepad/RightX", 0.5f, -2.0f) }),
			MakeAction("Throttle", InputActionType::Button, { Path("Gamepad/RightTrigger") }),
			MakeAction("Save", InputActionType::Button, { Path("Keyboard/S", 0.0f, 1.0f, "Keyboard/Control") }),
			MakeAction("Look", InputActionType::Vector2, { Path("Mouse/Delta", 0.9f, 0.5f) }),
		}));
		InputState state;

		// WASD diagonals are normalized; +Y is up.
		state.InjectKey(KeyCode::W, true);
		state.InjectKey(KeyCode::D, true);
		RunInputFrame(state, actions);
		const glm::vec2 move = ActionValue(actions, "Move").Vector;
		CHECK(move.x == doctest::Approx(std::sqrt(0.5f)));
		CHECK(move.y == doctest::Approx(std::sqrt(0.5f)));
		CHECK(ActionValue(actions, "Move").Value == doctest::Approx(1.0f));
		// S alone is no Save: the modifier is not held.
		state.InjectKey(KeyCode::W, false);
		state.InjectKey(KeyCode::D, false);
		state.InjectKey(KeyCode::S, true);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Move").Vector == glm::vec2(0.0f, -1.0f));
		CHECK_FALSE(ActionValue(actions, "Save").Pressed);
		state.InjectKey(KeyCode::LeftControl, true);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Save").Pressed);
		CHECK(ActionValue(actions, "Save").PressedThisFrame);
		state.InjectKey(KeyCode::S, false);
		state.InjectKey(KeyCode::LeftControl, false);

		// Radial dead zone of 0.2, rescaled: a stick at 0.6 reads 0.5.
		state.InjectGamepadAxis(0, GamepadAxis::LeftX, 0.6f);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Move").Vector.x == doctest::Approx(0.5f));
		state.InjectGamepadAxis(0, GamepadAxis::LeftX, 0.15f);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Move").Vector == glm::vec2(0.0f));

		// Axis composite: Q - E; the stick binding is scaled by -2 after its dead zone.
		state.InjectKey(KeyCode::E, true);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Turn").Value == 1.0f);
		state.InjectKey(KeyCode::E, false);
		state.InjectGamepadAxis(0, GamepadAxis::RightX, 0.75f);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Turn").Value == doctest::Approx(-1.0f));
		CHECK(ActionValue(actions, "Turn").Vector.x == doctest::Approx(-1.0f));

		// Triggers are analog buttons: pressed from the press point on.
		state.InjectGamepadAxis(0, GamepadAxis::RightTrigger, -0.2f);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Throttle").Value == doctest::Approx(0.4f));
		CHECK_FALSE(ActionValue(actions, "Throttle").Pressed);
		state.InjectGamepadAxis(0, GamepadAxis::RightTrigger, 0.5f);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Throttle").Pressed);

		// Mouse motion: a dead zone in pixels (not rescaled), then the scale.
		state.InjectMousePosition(glm::vec2(100.0f, 100.0f));
		RunInputFrame(state, actions);
		state.InjectMousePosition(glm::vec2(100.5f, 100.0f));
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Look").Vector == glm::vec2(0.0f));
		state.InjectMousePosition(glm::vec2(110.5f, 104.0f));
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Look").Vector.x == doctest::Approx(5.0f));
		CHECK(ActionValue(actions, "Look").Vector.y == doctest::Approx(-2.0f));
	}

	TEST_CASE("InputActionSet: the strongest binding wins, names resolve per map and disabled maps read nothing")
	{
		ScopedInputOverrides overrides;
		InputActionSet actions;
		actions.Configure(MakeSettings({
			MakeAction("Jump", InputActionType::Button, { Path("Keyboard/Space") }),
			MakeAction("Turn", InputActionType::Value, { AxisOf("Keyboard/A", "Keyboard/D"), Path("Gamepad/LeftX") }),
		}));
		InputState state;
		state.InjectKey(KeyCode::D, true);
		state.InjectGamepadAxis(0, GamepadAxis::LeftX, -0.5f);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Turn").Value == 1.0f);
		state.InjectKey(KeyCode::D, false);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Turn").Value == doctest::Approx(-0.5f));
		CHECK(ActionValue(actions, "Turn").Pressed);

		// "Jump" is Test/Jump (the first map); Other/Jump starts disabled.
		CHECK(actions.FindAction("Jump") == actions.FindAction("Test/Jump"));
		CHECK(actions.FindAction("Other/Jump") != actions.FindAction("Jump"));
		CHECK_FALSE(actions.FindAction("Nope").has_value());
		const uint32_t other = *actions.FindMap("Other");
		CHECK_FALSE(actions.IsMapEnabled(other));
		state.InjectKey(KeyCode::J, true);
		RunInputFrame(state, actions);
		CHECK_FALSE(ActionValue(actions, "Other/Jump").Pressed);
		actions.SetMapEnabled(other, true);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Other/Jump").Pressed);
		CHECK(ActionValue(actions, "Other/Jump").PressedThisFrame);

		// Disabling zeroes at once without a release event.
		const uint32_t test = *actions.FindMap("Test");
		actions.SetMapEnabled(test, false);
		CHECK(ActionValue(actions, "Turn").Value == 0.0f);
		RunInputFrame(state, actions);
		CHECK_FALSE(ActionValue(actions, "Turn").ReleasedThisFrame);
		CHECK(ActionValue(actions, "Turn").Value == 0.0f);
		// Configure restores the settings' enable flags.
		actions.Configure(actions.GetSettings());
		CHECK(actions.IsMapEnabled(test));
		CHECK_FALSE(actions.IsMapEnabled(other));
	}

	TEST_CASE("InputActionSet: overrides rebind slots, persist for the player and reset")
	{
		ScopedInputOverrides overrides;
		const InputActionSettings settings = MakeSettings({
			MakeAction("Jump", InputActionType::Button, { Path("Keyboard/Space") }),
			MakeAction("Move", InputActionType::Vector2, { Wasd(), Path("Gamepad/LeftStick") }),
		});
		InputActionSet actions;
		actions.Configure(settings);
		const uint32_t jump = *actions.FindAction("Jump");
		const uint32_t move = *actions.FindAction("Move");

		const std::vector<InputBindingSlot> slots = actions.GetBindings(move);
		REQUIRE(slots.size() == 5);
		CHECK(slots[0].Part == "Up");
		CHECK(slots[3].Path == "Keyboard/D");
		CHECK(slots[3].DisplayName == "D");
		CHECK(slots[4].Binding == 1);
		CHECK(slots[4].Composite == InputCompositeType::None);

		REQUIRE(actions.SetBindingOverride(jump, 0, "keyboard/j").IsOk());
		REQUIRE(actions.SetBindingOverride(move, 0, "Keyboard/I").IsOk());
		CHECK(actions.GetBindings(jump)[0].Path == "Keyboard/J");
		CHECK(actions.GetBindings(jump)[0].DefaultPath == "Keyboard/Space");
		CHECK(actions.GetBindings(jump)[0].Overridden);
		CHECK(InputBindingOverrides::Find("Test/Move/0") == std::optional<std::string>("Keyboard/I"));

		InputState state;
		state.InjectKey(KeyCode::Space, true);
		state.InjectKey(KeyCode::I, true);
		RunInputFrame(state, actions);
		CHECK_FALSE(ActionValue(actions, "Jump").Pressed);
		CHECK(ActionValue(actions, "Move").Vector == glm::vec2(0.0f, 1.0f));
		state.InjectKey(KeyCode::J, true);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Jump").PressedThisFrame);

		// Another set (another scene, the next run) sees the saved overrides.
		InputBindingOverrides::Reload();
		InputActionSet next;
		next.Configure(settings);
		CHECK(next.GetBindings(*next.FindAction("Jump"))[0].Path == "Keyboard/J");

		// Refused: slots that do not exist, 2D controls on button slots, unknown controls.
		CHECK(actions.SetBindingOverride(jump, 1, "Keyboard/K").GetError().find("no slot 1") != std::string::npos);
		CHECK(actions.SetBindingOverride(move, 0, "Gamepad/RightStick").GetError().find("2D control") != std::string::npos);
		CHECK(actions.SetBindingOverride(move, 4, "Gamepad/RightStick").IsOk());
		CHECK(actions.SetBindingOverride(jump, 0, "Keyboard/Nope").IsError());
		// The project's own path removes the override.
		REQUIRE(actions.SetBindingOverride(jump, 0, "Keyboard/Space").IsOk());
		CHECK_FALSE(InputBindingOverrides::Find("Test/Jump/0").has_value());
		REQUIRE(actions.RemoveBindingOverride(move, 4).IsOk());
		CHECK(actions.GetBindings(move)[4].Path == "Gamepad/LeftStick");
		CHECK(actions.RemoveBindingOverride(move, 9).IsError());

		// An override that does not fit its slot (written by hand) is ignored with a warning.
		REQUIRE(InputBindingOverrides::Set("Test/Jump/0", "Gamepad/LeftStick").IsOk());
		actions.RefreshOverrides();
		CHECK(actions.GetBindings(jump)[0].Path == "Keyboard/Space");

		actions.ResetBindingOverrides(move);
		CHECK_FALSE(InputBindingOverrides::Find("Test/Move/0").has_value());
		CHECK(InputBindingOverrides::Find("Test/Jump/0").has_value());
		// Keys of actions the game does not define survive a full reset.
		REQUIRE(InputBindingOverrides::Set("Elsewhere/Fly/0", "Keyboard/F").IsOk());
		actions.ResetBindingOverrides(std::nullopt);
		CHECK_FALSE(InputBindingOverrides::Find("Test/Jump/0").has_value());
		CHECK(InputBindingOverrides::Find("Elsewhere/Fly/0").has_value());
	}

	TEST_CASE("InputActionSet: default axes a project removed are compiled once for Input.GetAxis (regression)")
	{
		// Input.GetAxis used to compile the default action at every call, repeating its warnings each time.
		ScopedInputOverrides overrides;
		InputActionSet actions;
		actions.Configure(MakeSettings({ MakeAction("Jump", InputActionType::Button, { Path("Keyboard/Space") }) }));
		CHECK_FALSE(actions.FindAction("Horizontal").has_value());
		// An override that does not fit its slot warns when the default axis is compiled.
		REQUIRE(InputBindingOverrides::Set("Player/Horizontal/4", "Gamepad/LeftStick").IsOk());
		InputState state;
		state.InjectKey(KeyCode::D, true);
		state.BeginFrame();
		LogCapture log;
		for (int call = 0; call < 3; call++)
		{
			const std::optional<float> value = actions.ReadDefaultAxis("Horizontal", state);
			REQUIRE(value.has_value());
			CHECK(*value == 1.0f);
		}
		size_t warnings = 0;
		for (const LogEntry& entry : log.GetEntries())
			warnings += entry.Message.find("Player/Horizontal slot 4") != std::string::npos ? 1 : 0;
		CHECK(warnings == 1);
		// Names the defaults do not have as Value actions: nothing (and nothing kept for them).
		CHECK_FALSE(actions.ReadDefaultAxis("Jump", state).has_value());
		CHECK_FALSE(actions.ReadDefaultAxis("Nope", state).has_value());
		state.EndFrame();
	}

	TEST_CASE("InputActionSet: an override whose slot now holds another project control is ignored (regression)")
	{
		// Slots are numbered by position: a binding inserted before a rebound one used to hand its override to
		// the inserted binding.
		ScopedInputOverrides overrides;
		InputActionSet actions;
		actions.Configure(MakeSettings({ MakeAction("Jump", InputActionType::Button, { Path("Keyboard/Space") }) }));
		const uint32_t jump = *actions.FindAction("Jump");
		REQUIRE(actions.SetBindingOverride(jump, 0, "Keyboard/J").IsOk());
		CHECK(InputBindingOverrides::FindEntry("Test/Jump/0")->Default == "Keyboard/Space");

		LogCapture log;
		InputActionSet changed;
		changed.Configure(MakeSettings({ MakeAction("Jump", InputActionType::Button, { Path("Keyboard/E"), Path("Keyboard/Space") }) }));
		const uint32_t changedJump = *changed.FindAction("Jump");
		CHECK(changed.GetBindings(changedJump)[0].Path == "Keyboard/E");
		CHECK_FALSE(changed.GetBindings(changedJump)[0].Overridden);
		CHECK(changed.GetBindings(changedJump)[1].Path == "Keyboard/Space");
		CHECK(log.Contains("it replaced 'Keyboard/Space', and the slot is now 'Keyboard/E'"));

		// Overrides from version 1 files (no default) still apply to whatever the slot holds.
		REQUIRE(InputBindingOverrides::Set("Test/Jump/1", "Keyboard/K").IsOk());
		changed.RefreshOverrides();
		CHECK(changed.GetBindings(changedJump)[1].Path == "Keyboard/K");
	}

	TEST_CASE("InputActionSet: removing one slot's override keeps the slots whose numbers start the same (regression)")
	{
		ScopedInputOverrides overrides;
		std::vector<InputBindingDefinition> bindings;
		for (const char* key : { "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L" })
			bindings.push_back(Path(std::string("Keyboard/") + key));
		InputActionSet actions;
		actions.Configure(MakeSettings({ MakeAction("Use", InputActionType::Button, bindings) }));
		const uint32_t use = *actions.FindAction("Use");
		REQUIRE(actions.SetBindingOverride(use, 1, "Keyboard/M").IsOk());
		REQUIRE(actions.SetBindingOverride(use, 10, "Keyboard/N").IsOk());
		REQUIRE(actions.SetBindingOverride(use, 11, "Keyboard/O").IsOk());
		REQUIRE(actions.RemoveBindingOverride(use, 1).IsOk());
		CHECK_FALSE(InputBindingOverrides::Find("Test/Use/1").has_value());
		CHECK(InputBindingOverrides::Find("Test/Use/10") == std::optional<std::string>("Keyboard/N"));
		CHECK(InputBindingOverrides::Find("Test/Use/11") == std::optional<std::string>("Keyboard/O"));
		// Setting a slot back to its project control removes only that slot's override too.
		REQUIRE(actions.SetBindingOverride(use, 1, "Keyboard/P").IsOk());
		REQUIRE(actions.SetBindingOverride(use, 1, "Keyboard/B").IsOk());
		CHECK_FALSE(InputBindingOverrides::Find("Test/Use/1").has_value());
		CHECK(actions.GetBindings(use)[10].Path == "Keyboard/N");
		CHECK(actions.GetBindings(use)[11].Path == "Keyboard/O");
	}

	TEST_CASE("InputActionSet: interactive rebinding takes the next control the slot accepts")
	{
		ScopedInputOverrides overrides;
		InputActionSet actions;
		actions.Configure(MakeSettings({
			MakeAction("Jump", InputActionType::Button, { Path("Keyboard/Space") }),
			MakeAction("Move", InputActionType::Vector2, { Wasd(), Path("Gamepad/LeftStick") }),
			MakeAction("Turn", InputActionType::Value, { Path("Gamepad/LeftX") }),
		}));
		const uint32_t jump = *actions.FindAction("Jump");
		InputState state;
		CHECK(actions.GetRebindStatus() == InputRebindStatus::None);

		REQUIRE(actions.StartRebind(jump, 0, {}).IsOk());
		CHECK(actions.GetRebindStatus() == InputRebindStatus::Waiting);
		// Mouse motion and stick axes are not buttons: still waiting.
		state.InjectMousePosition(glm::vec2(50.0f, 50.0f));
		state.InjectGamepadAxis(0, GamepadAxis::LeftX, 0.9f);
		RunInputFrame(state, actions);
		CHECK(actions.GetRebindStatus() == InputRebindStatus::Waiting);
		// The old control does nothing while waiting.
		state.InjectKey(KeyCode::Space, true);
		state.InjectKey(KeyCode::Space, false);
		state.InjectGamepadAxis(0, GamepadAxis::LeftX, 0.0f);
		RunInputFrame(state, actions);
		CHECK(actions.GetRebindStatus() == InputRebindStatus::Completed);
		CHECK(actions.GetRebindPath() == "Keyboard/Space");
		REQUIRE(actions.StartRebind(jump, 0, {}).IsOk());
		state.InjectGamepadButton(0, GamepadButton::Y, true);
		RunInputFrame(state, actions);
		CHECK(actions.GetRebindStatus() == InputRebindStatus::Completed);
		CHECK(actions.GetRebindPath() == "Gamepad/Y");
		CHECK(actions.GetBindings(jump)[0].Path == "Gamepad/Y");
		CHECK(InputBindingOverrides::Find("Test/Jump/0") == std::optional<std::string>("Gamepad/Y"));
		// The press that completed the rebind does not jump; the next one does.
		CHECK_FALSE(ActionValue(actions, "Jump").Pressed);
		RunInputFrame(state, actions);
		CHECK_FALSE(ActionValue(actions, "Jump").PressedThisFrame);
		state.InjectGamepadButton(0, GamepadButton::Y, false);
		RunInputFrame(state, actions);
		state.InjectGamepadButton(0, GamepadButton::Y, true);
		RunInputFrame(state, actions);
		CHECK(ActionValue(actions, "Jump").PressedThisFrame);
		state.InjectGamepadButton(0, GamepadButton::Y, false);
		RunInputFrame(state, actions);

		// Escape cancels and never becomes the binding; CancelRebind too.
		REQUIRE(actions.StartRebind(jump, 0, {}).IsOk());
		state.InjectKey(KeyCode::Escape, true);
		RunInputFrame(state, actions);
		CHECK(actions.GetRebindStatus() == InputRebindStatus::Cancelled);
		CHECK(actions.GetBindings(jump)[0].Path == "Gamepad/Y");
		state.InjectKey(KeyCode::Escape, false);
		REQUIRE(actions.StartRebind(jump, 0, {}).IsOk());
		actions.CancelRebind();
		CHECK(actions.GetRebindStatus() == InputRebindStatus::Cancelled);

		// Composite parts take buttons; a device filter limits the candidates.
		InputRebindOptions keyboardOnly;
		keyboardOnly.Devices = { InputDevice::Keyboard };
		keyboardOnly.CancelPath.clear();
		const uint32_t move = *actions.FindAction("Move");
		REQUIRE(actions.StartRebind(move, 1, keyboardOnly).IsOk());
		state.InjectGamepadButton(0, GamepadButton::DpadDown, true);
		RunInputFrame(state, actions);
		CHECK(actions.GetRebindStatus() == InputRebindStatus::Waiting);
		state.InjectKey(KeyCode::Escape, true);
		RunInputFrame(state, actions);
		CHECK(actions.GetRebindStatus() == InputRebindStatus::Completed);
		CHECK(actions.GetBindings(move)[1].Path == "Keyboard/Escape");
		state.InjectKey(KeyCode::Escape, false);
		state.InjectGamepadButton(0, GamepadButton::DpadDown, false);
		RunInputFrame(state, actions);

		// Vector2 slots take a stick crossing halfway (one already held does not count); Value slots axes.
		REQUIRE(actions.StartRebind(move, 4, {}).IsOk());
		state.InjectGamepadAxis(0, GamepadAxis::RightY, 0.3f);
		RunInputFrame(state, actions);
		CHECK(actions.GetRebindStatus() == InputRebindStatus::Waiting);
		state.InjectGamepadAxis(0, GamepadAxis::RightY, -0.8f);
		RunInputFrame(state, actions);
		CHECK(actions.GetRebindStatus() == InputRebindStatus::Completed);
		CHECK(actions.GetRebindPath() == "Gamepad/RightStick");
		REQUIRE(actions.StartRebind(*actions.FindAction("Turn"), 0, {}).IsOk());
		state.InjectGamepadAxis(0, GamepadAxis::RightY, 0.0f);
		RunInputFrame(state, actions);
		state.InjectGamepadAxis(0, GamepadAxis::RightX, 0.9f);
		RunInputFrame(state, actions);
		CHECK(actions.GetRebindPath() == "Gamepad/RightX");

		CHECK(actions.StartRebind(jump, 5, {}).IsError());
		InputRebindOptions badCancel;
		badCancel.CancelPath = "Gamepad/LeftStick";
		CHECK(actions.StartRebind(jump, 0, badCancel).GetError().find("not a button") != std::string::npos);
		actions.ResetBindingOverrides(std::nullopt);
	}

	TEST_CASE("InputActionSet: Evaluate reads one action without a running set")
	{
		ScopedInputOverrides overrides;
		const InputActionSettings& defaults = InputActionSettings::GetDefault();
		InputState state;
		state.InjectKey(KeyCode::Left, true);
		state.BeginFrame();
		const InputActionMapDefinition* map = nullptr;
		const InputActionDefinition* horizontal = defaults.FindAction("Horizontal", &map);
		REQUIRE(horizontal);
		CHECK(InputActionSet::Evaluate(map->Name, *horizontal, state).Value == -1.0f);
		state.EndFrame();
	}
}
