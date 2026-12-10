---
name: input
description: Work with Melaphyre's input - named input actions (action maps, Button/Value/Vector2 actions, bindings to keys, mouse and gamepads, Axis and Vector2 composites, dead zones, scales, modifiers), the player's binding overrides and interactive rebinding, Input.GetAxis, the InputActions Lua and C# APIs, Project Settings ▸ Input and the inputActions.* commands - and test them with injected input. Use when a game needs controls or a controls menu, or when changing anything under Melaphyre/src/Melaphyre/Input or Core's InputState.
---

# Input and input actions

Contract: `Docs/Architecture.md` §4.1 (raw input, injection) and §4.22 (actions). Design:
`Docs/Design/InputActions.md`. Script reference: `Docs/ScriptingAPI.md` "Input actions".

## Map

| File | What |
|------|------|
| `Core/InputState.h`, `Core/Input.h` | Raw keys, mouse, gamepads per frame; injection |
| `Input/InputControl.*` | Control paths (`Keyboard/W`, `Mouse/Delta`, `Gamepad/LeftStick`), reading, display names |
| `Input/InputActionSettings.*` | Maps → actions → bindings; defaults; validation; `Value` reader/writer (project file, JSON) |
| `Input/InputActionSet.*` | Compiled actions: per-frame values, map flags, overrides, interactive rebinding |
| `Input/InputBindingOverrides.*` | The player's overrides (`<user data>/Prefs/<project>.input.yaml`; the editor's in `Prefs/Editor/`) |
| `Input/InputActionSystem.*` | `ISceneSystem` "Input" (order -300): one set per running scene, updated in `OnBeginFrame` |
| `Scripting/Lua/Bindings/InputActionBindings.cpp`, `InputBindings.cpp` | Lua `InputActions`, `Input.GetAxis` |
| `Plugins/PluginEngineFunctions.cpp`, `Melaphyre-ScriptCore/Source/InputActions.cs` | C# |
| `Melaphyre-Editor/src/Commands/Builtin/InputActionCommands.cpp`, `Panels/ProjectSettingsPanel.cpp` (Input page) | Editor |

## Give a game controls

1. Define the actions (or keep the defaults: `Player` map with `Move`, `Look`, `Jump`, `Fire`,
   `Horizontal`, `Vertical`):

```json
{"method": "inputActions.setAction", "params": {"map": "Player", "action": {
  "Name": "Dash", "Type": "Button",
  "Bindings": [{"Path": "Keyboard/LeftShift"}, {"Path": "Gamepad/B"}]}}}
{"method": "inputActions.setAction", "params": {"map": "Player", "action": {
  "Name": "Steer", "Type": "Value",
  "Bindings": [{"Composite": "Axis", "Negative": "Keyboard/A", "Positive": "Keyboard/D"},
               {"Path": "Gamepad/LeftX", "DeadZone": 0.15}]}}}
{"method": "inputActions.setMap", "params": {"map": "Menu", "enabled": false}}
```

2. Read them in scripts (every running scene evaluates them at the start of each frame):

```lua
local move = InputActions.ReadVector2("Move")             -- +Y up; composites at most length 1
if InputActions.WasPressedThisFrame("Dash") then self:Dash() end
local steer = InputActions.ReadValue("Steer")
InputActions.DisableMap("Player"); InputActions.EnableMap("Menu")   -- while a menu is open
```

3. A controls menu: list `InputActions.GetBindings(action)` (slot, part, displayName, overridden),
   `InputActions.StartRebind(action, slot, { devices = { "Keyboard", "Mouse" } })`, poll
   `InputActions.rebindStatus` (`"Waiting"` → `"Completed"`/`"Cancelled"`), `ResetBindingOverrides()`.
   Overrides save themselves for the player.

## Rules worth knowing

- Paths: `Keyboard/<KeyCode name>`, `Keyboard/Shift|Control|Alt|Super` (either side), `Mouse/Left|Right|
  Middle|Button3..7|Delta|DeltaX|DeltaY|Scroll|ScrollX|ScrollY`, `Gamepad/<GamepadButton name>|LeftX|LeftY|
  RightX|RightY|LeftTrigger|RightTrigger|LeftStick|RightStick`. Case-insensitive in, canonical out.
- **+Y is up** in actions (sticks, mouse delta); raw `Input.GetGamepadAxis` keeps GLFW's +Y down. Triggers
  read 0 to 1 in actions, -1 to 1 raw.
- Gamepad controls read **every** connected pad (largest deflection wins).
- Several bindings: the largest magnitude wins. Pressed = magnitude ≥ 0.5. A tap between two frames
  reports both `WasPressedThisFrame` and `WasReleasedThisFrame`.
- Slots are the bindings' parts in order (a WASD composite is 4 slots): **1-based in Lua**, 0-based in
  C++, C# and commands.
- Only Vector2 actions take 2D controls; composite parts are buttons; a Vector2 composite needs a Vector2
  action. Validation errors name `Input.Maps[i] 'Map'.Actions[j] 'Action'.Bindings[k].Field`.
- `Input.GetAxis(name)` reads the Value action `name`; "Horizontal"/"Vertical" fall back to the defaults
  when a project removed them.

## Testing

- C++: `InputState` + `InputActionSet` directly; `ScopedInputOverrides` (`Melaphyre-Tests/src/Input/
  InputTestUtils.h`) points the overrides at a temporary file, `RunInputFrame(state, actions)` runs one
  frame (inject first: injection shows at the next `BeginFrame`).
- Lua (`Melaphyre-Tests/Lua/Core/InputActions.test.lua`): `Test.InjectKey`/`InjectGamepadButton`/
  `InjectGamepadAxis`, then `Test.StepFrames(1)`; values stay readable after the step (they belong to the
  frame that ran). The unit tests run without a project: the default actions.
- Editor: `input.key {key, action: "press"}` + `play.step` + `inputActions.state`; rebinds through
  `inputActions.control {rebind}`.
- The game player has no input injection: the FeatureTest (`Suites/InputActions.lua`) covers the API with
  no input (values 0, rebinds wait); test runs use a temporary overrides file.
- Never let a test touch the player's overrides file: the test main and `ScriptingFixture` redirect it;
  new fixtures that set overrides use `ScopedInputOverrides` and remove what they set.
