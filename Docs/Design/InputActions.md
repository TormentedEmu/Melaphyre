# Input actions design

Design of Melaphyre's named input actions: action maps in the project settings, bindings to keys, mouse
buttons and motion, gamepad buttons, axes and sticks, composites (WASD as a vector), dead zones, scales and
modifiers, the per-scene evaluation, the player's binding overrides with interactive rebinding, and their
Lua, C#, editor and command surfaces. Contract: Architecture §4.22. Raw input (`Input.GetKey`, injection)
stays as it is (Architecture §4.1).

Contents: 1 Scope · 2 Data model · 3 Evaluation · 4 Overrides · 5 Rebinding · 6 Scripting · 7 Editor and
commands · 8 C# · 9 Errors and limits · 10 Test plan · 11 Rejected alternatives

---

## 1. Scope

Goals (an independent review: "raw keys, mouse and gamepad plus a fixed `Input.GetAxis`; no named actions or
rebinding, which players expect"):

- Named actions grouped in action maps, defined once per project. Each action is a **Button**, a **Value**
  (one axis) or a **Vector2**, and has any number of bindings.
- Bindings to every control the engine reads: keys (and either Shift, Control, Alt or Super), mouse buttons,
  mouse motion and scrolling, gamepad buttons, stick axes, triggers and whole sticks.
- Composite bindings made of buttons: Axis (negative, positive) and Vector2 (up, down, left, right). Per
  binding: a dead zone, a scale (inverting an axis, mouse sensitivity) and a modifier button (Shift+S).
- Scripts read `IsPressed`, `WasPressedThisFrame`, `WasReleasedThisFrame`, `ReadValue` and `ReadVector2`,
  and enable or disable maps; Lua and C#.
- Players rebind controls in the game: an interactive rebind waits for the next input; overrides are saved
  for the player and loaded at the next start. The project's own bindings never change.
- `Input.GetAxis` keeps working: "Horizontal" and "Vertical" are default actions.
- Editing in Project Settings ▸ Input, and through commands (`inputActions.*`, `project.setSettings`).
- Deterministic: values depend on the input state of the frame only; tests and agents drive actions by
  injecting input.

Non-goals for 1.0 (Roadmap "Known gaps"): per-player device assignment (local multiplayer with one pad
each: gamepad controls read every pad), interactions (hold, double tap, slow tap), processors beyond dead
zone and scale (normalize, invert per axis, curves), touch and pen, control schemes, action callbacks
(scripts poll), and a separate input actions asset type.

## 2. Data model

### 2.1 Controls (`Input/InputControl`)

A control is read from the application's `InputState` (Architecture §4.1). Its text form is a **path**,
`<Device>/<Control>`, matched without case and written back in canonical case:

| Path | Kind | Value |
|------|------|-------|
| `Keyboard/<Key>` (`Keyboard/W`, `Keyboard/LeftShift`) | button | 0 or 1; `KeyCode` names |
| `Keyboard/Shift`, `Control`, `Alt`, `Super` | button | either side's key |
| `Mouse/Left`, `Right`, `Middle`, `Button3` … `Button7` | button | |
| `Mouse/Delta`, `Mouse/Scroll` | vector | pixels since the last frame (+Y up), scroll steps (+Y up) |
| `Mouse/DeltaX`, `DeltaY`, `ScrollX`, `ScrollY` | axis | one component |
| `Gamepad/<Button>` (`Gamepad/A`, `Gamepad/DpadUp`) | button | `GamepadButton` names |
| `Gamepad/LeftX`, `LeftY`, `RightX`, `RightY` | axis | -1 to 1, **+Y up** |
| `Gamepad/LeftTrigger`, `RightTrigger` | button | 0 (released) to 1 (GLFW's -1 to 1 remapped) |
| `Gamepad/LeftStick`, `RightStick` | vector | +Y up |

Gamepad controls read **every connected pad**: a button counts when any pad holds it; axes and sticks take
the pad with the largest deflection (the lowest index on ties). Actions read +Y up everywhere (sticks, mouse
motion), as Unity's Input System does; the raw `Input.GetGamepadAxis` keeps GLFW's +Y down. Display names
for menus come from the control: "W", "Left Shift", "1", "Numpad 5", "Mouse Left", "Gamepad Left Stick".

### 2.2 Actions and bindings (`Input/InputActionSettings`)

```
InputActionSettings { Maps: [InputActionMapDefinition] }
InputActionMapDefinition { Name, Enabled (when a scene starts), Actions: [InputActionDefinition] }
InputActionDefinition { Name, Type: Button | Value | Vector2, Bindings: [InputBindingDefinition] }
InputBindingDefinition { Composite: None | Axis | Vector2, Paths[4], Modifier, DeadZone, Scale }
```

A binding's **parts** are its control paths: one for a single control, `Negative`/`Positive` for an Axis
composite, `Up`/`Down`/`Left`/`Right` for a Vector2 composite. The parts of an action's bindings, in order,
are its **slots**: the units of rebinding (a WASD composite plus a stick is five slots). Rules:

- Names are 1 to 64 characters without `/` or control characters; map names are unique, action names
  unique within their map. Actions are named `Map/Action`, or `Action` for the first map that has one.
- Composite parts and the bindings of Button and Value actions read one-dimensional controls; only Vector2
  actions take a 2D control (a stick, mouse delta). Vector2 composites need a Vector2 action. A modifier is
  a button.
- `DeadZone` 0 to 0.95 (§3), `Scale` finite, -1000 to 1000.

**Defaults** (`InputActionSettings::MakeDefault`, also what a project without an `Input` section gets): map
`Player` with `Move` (Vector2: WASD, the arrows, the left stick with dead zone 0.125), `Look` (Vector2: mouse
delta, the right stick), `Jump` (Space, A), `Fire` (left mouse button, right trigger), `Horizontal` and
`Vertical` (Value: A/D and S/W, the arrows, the left stick's axes, no dead zone: Unity's default axes).

### 2.3 The project file

The settings are the `Input` section of the `.mproj` file (Architecture §4.13), written after `Network`.
Keys of a binding are only those it uses (defaults are omitted):

```yaml
Input:
  Maps:
    - Name: Player
      Enabled: true
      Actions:
        - Name: Move
          Type: Vector2
          Bindings:
            - Composite: Vector2
              Up: Keyboard/W
              Down: Keyboard/S
              Left: Keyboard/A
              Right: Keyboard/D
            - Path: Gamepad/LeftStick
              DeadZone: 0.15
        - Name: Sprint
          Type: Button
          Bindings:
            - Path: Keyboard/W
              Modifier: Keyboard/Shift
```

One reader validates every source (`InputActionSettings::FromValue` over the reflection `Value` tree: YAML
through `ReadValue`, JSON through `ValueFromJson`), so the file, `project.setSettings` and `inputActions.*`
share their checks and messages.

## 3. Evaluation (`Input/InputActionSet`, `Input/InputActionSystem`)

`InputActionSet` compiles the settings (paths parsed once, overrides applied) and evaluates them; the
`InputActionSystem` (`ISceneSystem` "Input", order -300, not in Simulate mode) owns one per running scene:
it configures it from the active project's settings at `OnRuntimeStart` and updates it in `OnBeginFrame`
from `Input::GetActiveState()`: the window's input in the player, the Play mode's own input (with its
injected events) in the editor. Scripts (order -100) therefore read this frame's actions, also in
`OnFixedUpdate`, and every query answers the same until the next frame. Paused scenes do not advance, so
their actions keep the last frame's values; a time scale of 0 still updates them (pause menus).

Per binding, after its modifier (a binding whose modifier is not held contributes nothing):

- **Single control**: its value; the dead zone applies to the magnitude: values below read 0. Bounded
  controls (keys, buttons, gamepad axes, sticks) are rescaled so the remaining range starts at 0
  (`(|v| - dz) / (1 - dz)`, sticks radially with their length capped at 1); mouse motion is unbounded and
  only cut, never rescaled.
- **Axis composite**: `Positive - Negative`, each part read as a button (0 to 1).
- **Vector2 composite**: `(Right - Left, Up - Down)`, normalized when longer than 1 (diagonals are length
  1, Unity's "digital normalized"), then the radial dead zone.
- Then `Scale`.

Per action, the binding with the **largest magnitude** wins (Unity's disambiguation; ties: the first). A
Button action's value is that magnitude (0 to 1, triggers analog), a Value action's the winning axis
(signed), a Vector2 action's the winning vector (one-dimensional bindings give `(x, 0)`). **Pressed** means
a magnitude of at least the press point, 0.5. `WasPressedThisFrame`/`WasReleasedThisFrame` are the
transitions since the previous update; a press and release of a key or button between two frames (no
update saw it held) reports **both** in that frame (a "tap"), so quick presses are never lost.

Disabled maps read zero. `DisableMap` zeroes its actions at once without release events; `EnableMap`
reads them from the next update (a control already held then reports a press). Map flags belong to the
scene: each scene starts with the settings' `Enabled` values.

## 4. Overrides (`Input/InputBindingOverrides`)

The player's rebound controls: a map from `"<Map>/<Action>/<slot>"` (slots from 0) to a canonical control
path and the project control the slot had when it was rebound, shared by every scene of the process and saved
after every change to `<user data>/Prefs/<project>.input.yaml` (in the editor `Prefs/Editor/<project>.input.yaml`: controls
rebound while testing are not the player's; next to the Prefs; `FileVersion` 2, written
atomically):

```yaml
FileVersion: 2
Overrides:
  Player/Jump/0: {Path: Keyboard/J, Default: Keyboard/Space}
  Player/Move/4: {Path: Gamepad/RightStick, Default: Gamepad/LeftStick}
```

- Slots are numbered by position. An override whose `Default` is not the slot's project control any more
  (a binding inserted before it, another default) is ignored with a warning instead of landing on the wrong
  binding; the player rebinds that slot again. Version 1 files (`Player/Jump/0: Keyboard/J`, no default)
  still load; their overrides apply to whatever the slot holds until it is rebound.

- Loaded lazily, and again when another project becomes active (`Engine::OpenProjectAssets` reloads) or
  the file changes (`SetFile`); `GetVersion` counts changes so each scene's set recompiles at its next frame.
- Setting a slot to the project's own path removes the override. `ResetBindingOverrides()` removes the
  overrides of the game's actions only; keys of actions the settings no longer define stay in the file
  (harmless, ignored) until a reset of everything (`Remove("")`).
- The file is the player's: an invalid entry is skipped with a warning and the others are used; a file that
  cannot be read (another program holds it) or that a newer engine wrote counts as empty and is **never
  overwritten** (`CanSave()` is false; changes apply for the session); a file that is not YAML or not an
  overrides file is renamed to `<file>.corrupt` before the next save. An override that does not fit its slot
  (a 2D control on a button slot) is ignored with a warning; a file that cannot be written is a warning (the
  override still applies for the session). Limits: 4096 entries, keys of two valid names and a slot below
  128, paths that parse. The Prefs file (`ScriptPrefs`) follows the same rules.
- Test runs of the game player (`--test`) use a temporary file deleted at the end (like the Prefs), and the
  unit tests one per process (and per `ScriptingFixture`), so tests never read or change the player's.

## 5. Rebinding

`StartRebind(action, slot, options)` puts the set into **Waiting**: each update, before the actions are
evaluated, it looks for the next control the slot accepts, in a fixed order (keys by code, mouse buttons,
gamepad buttons, then gamepad axes), so simultaneous inputs give the same result every time:

| Slot | Accepts |
|------|---------|
| composite part, Button action | buttons pressed this frame (keys, mouse buttons, gamepad buttons) and triggers crossing 0.5 |
| Value action | the same, and stick axes crossing 0.5 (`Gamepad/LeftX`, …) |
| Vector2 action | a stick axis crossing 0.5 gives the whole stick (`Gamepad/LeftStick`) |

Mouse motion is never accepted (the cursor always moves). Axes must **cross** the threshold during the
rebind, so a stick already held when it starts does not bind. `options.cancel` (default `Keyboard/Escape`;
empty: none) cancels and can never become the binding; `options.devices` limits the devices. A found
control becomes the slot's override (saved) and the status **Completed** (`GetRebindPath`); `CancelRebind`
or the cancel control give **Cancelled**. One rebind per scene: starting another cancels the first. The
rebound action reads nothing while waiting and afterwards until all its controls are released, so the press
that chose the control does not act.

## 6. Scripting

Lua (`Scripting/Lua/Bindings/InputActionBindings.cpp`, ScriptingAPI.md "Input actions"): the
`InputActions` namespace (`IsPressed`, `WasPressedThisFrame`, `WasReleasedThisFrame`, `ReadValue`,
`ReadVector2`, `EnableMap`, `DisableMap`, `IsMapEnabled`, `GetMaps`, `GetActions`, `GetActionType`,
`GetBindings` → `InputBinding` tables, `SetBindingOverride`, `RemoveBindingOverride`,
`ResetBindingOverrides`, `StartRebind`, `CancelRebind`, `rebindStatus`, `rebindPath`). Slots are 1-based in
Lua (like material slots), 0-based in C++, C# and commands. Unknown actions raise with a suggestion
("did you mean 'Player/Jump'?").

`Input.GetAxis(name)` reads the **Value action** called `name` from the running scene's set. Without one
(edit-mode Lua) it evaluates the action from the current input state (`InputActionSet::Evaluate`). Projects
that removed `Horizontal` or `Vertical` get the default definitions, so old scripts keep working; names that
are no Value action raise "unknown axis".

## 7. Editor and commands

- **Project Settings ▸ Input**: pick, add, rename and remove maps, set "Enabled at Start", and edit the
  actions (name, type) and their bindings (paths with a menu of every control per device, composite parts,
  modifier, dead zone, scale). Every edit is one `project.setSettings` patch: saved at once, one undo step.
- **Commands** (`Docs/EditorCommands.md`): `inputActions.get` (maps and the player's overrides),
  `inputActions.setAction` (add or replace one action, creating its map), `inputActions.removeAction`
  (an action or a whole map), `inputActions.setMap` (create, rename, enabled at start) — undoable, edit
  mode; `inputActions.override` (a player override, any mode); `inputActions.state` and
  `inputActions.control` (play mode: live values, map flags, starting and cancelling a rebind, which then
  completes with input injected by `input.key`/`input.gamepad`). `project.getSettings`/`setSettings` carry
  the whole `Input` section; `{"Input": null}` restores the defaults.

## 8. C#

`Melaphyre.InputActions` (ScriptCore) mirrors the Lua namespace (`IsPressed`, …, `GetBindings` →
`InputBindingSlot` records, `StartRebind(action, slot, cancelPath, params devices)`, `RebindStatus`,
`RebindPath`). It calls the engine through the generic `NativeApi::InvokeEngineJson("InputActions.<name>",
argumentsJson)` (interop version 3; `Plugins/PluginEngineFunctions.cpp` validates every argument), which
the audio mixer and navigation use too, so a new service needs no new interop entry.

## 9. Errors and limits

| Input | Handling |
|-------|----------|
| Invalid `Input` section in a `.mproj` | the project fails to load with the element named (`Input.Maps[0] 'Player'.Actions[2] 'Jump'.Bindings[1].Path: unknown key 'Spcae'`); nothing half-applies |
| Invalid action through commands | `InvalidValue` with the same message; the settings stay unchanged |
| Counts | 64 maps, 256 actions per map, 32 bindings per action (checked before elements are read), names ≤ 64, paths ≤ 64 characters |
| Overrides file | invalid entry → skipped with a warning; unreadable or newer → empty, never overwritten; unparseable → kept as `.corrupt`; stale or unfitting entry → ignored with a warning; unwritable → warning |
| Scripts | unknown actions, maps, slots, devices or cancel paths raise Lua errors naming the call |

Per frame the evaluation allocates nothing; one action costs its bindings' control reads.

## 10. Test plan

- `Melaphyre-Tests/src/Input/InputSettingsTests.cpp`: path parsing and display names, reading every control
  kind (any gamepad, +Y up, triggers), defaults round-trip through values and JSON, every validation error
  names its element (numbers past the float range too), the project file round-trips and an invalid section
  refuses it, the overrides file format (version 1 and 2, bad entries skipped one by one), and files that
  cannot be read or are newer (never overwritten) or unparseable (kept as `.corrupt`).
- `InputActionSetTests.cpp`: presses, releases and taps; composites, dead zones (radial, rescaled; mouse cut),
  scale and modifiers; disambiguation, map names and flags; overrides (persist, refuse, reset, unfitting
  entries, entries whose slot now holds another project control); default axes for `Input.GetAxis` compiled
  once; interactive rebinding (buttons, devices, cancel, sticks crossing, suppression until release).
- `Melaphyre-Tests/Lua/Core/InputActions.test.lua`: every Lua member with injected input.
- `Editor/InputActionCommandTests.cpp` (commands, undo, `project.setSettings`, play-mode state and a rebind by
  injected input), `Editor/InputActionUiTests.cpp` (the Input page through the UI harness).
- `Plugins/PluginLifecycleTests.cpp`: the C# class in a playing scene, a rebind completed by injected input.
- `Projects/FeatureTest` (`Suites/InputActions.lua`, maps in `FeatureTest.mproj`): the API in the game
  player, which has no input.

## 11. Rejected alternatives

- **An input actions asset type** (Unity's `.inputactions`): a new asset type, importer and references for
  data every game has exactly one of. The project settings already hold per-game configuration and travel
  with exports; the settings types are plain data, so an asset could wrap them later.
- **Action callbacks** (`performed`, `canceled`): delegates from C++ into Lua and C# with lifetimes tied to
  behaviours; polling per frame is deterministic, cheap and matches how scripts already read `Input`.
- **One global action state**: the editor runs Play mode frames in batches and tests run several scenes; a
  global state would be updated once per scene per frame, breaking the "this frame" transitions. Overrides
  are global (they are the player's); evaluation and map flags are per scene.
- **Rebinding by device-specific scans in scripts**: duplicated in every game and easy to get wrong
  (accidental mouse motion, held sticks); the engine owns the candidate rules.
