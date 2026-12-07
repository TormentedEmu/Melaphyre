# Gameplay Demo

A small arena that shows Melaphyre's gameplay systems together: a red hunter that chases you along the
navmesh while it sees you and walks back to its post when it loses you, a yellow patroller walking its
route, a door on a hinge joint that a motor swings open while you stand in front of it, a chain of point
joints that keeps swinging, a pause menu whose sliders set the Music and Effects buses of the audio mixer,
and named input actions with a rebindable Jump.

![Chase](Screenshots/Chase_1280x720.png)

## Play

```sh
build/windows-msvc/bin/Debug/Melaphyre-Runtime --project Projects/GameplayDemo/GameplayDemo.mproj
```

| Action | Keyboard | Gamepad |
|--------|----------|---------|
| Move | WASD | Left stick |
| Jump (rebindable) | Space | A |
| Pause, resume | Escape | Start |

In the pause menu, Rebind Jump waits for the next key or button (Backspace cancels); the new control is
kept for the player in the user data folder. The volumes are kept with `Prefs`.

## How it is built

- **Input actions** (`GameplayDemo.mproj`, `Input`): a Player map (Move, Jump) and a Menu map (Pause).
  `Assets/Scripts/Player.lua` reads them and moves a `CharacterController`; `Game.lua` disables the Player
  map while paused and rebinds Jump with `InputActions.StartRebind`.
- **Navigation**: the Arena's `NavMeshSurface` (only its children: floor, walls, pillars) is baked into
  `Assets/Scenes/Main.navmesh` with `navigation.bake`. `Hunter.lua` checks its line of sight with
  `NavMesh.Raycast` and calls `SetDestination` four times a second; `Patrol.lua` walks the children of
  "Patrol Route". The door and the chain have Rigidbodies, so they are not baked (agents walk through the
  doorway; they are not physics bodies).
- **Joints**: the door's `HingeJoint` (limits 0 to 100 degrees, a motor driven by `DoorSensor.lua` from a
  trigger) and six `PointJoint` links under a kinematic anchor, pushed by `Swing.lua` every few seconds.
- **Audio mixer** (`GameplayDemo.mproj`, `Audio`): the music plays on the Music bus (-6 dB), jumps and the
  door on Effects; the menu's sliders call `AudioMixer.SetVolume(bus, AudioMixer.LinearToDecibels(value))`.
- The scenes were made with the editor's commands (`entity.create` with presets and components,
  `material.create`, `ui.create`, `ui.setAnchors`, `ui.setRect`, `component.set`, `lua.attach`,
  `navigation.bake`, `scene.save`). `Assets/Audio` holds the FeatureTest's generated tone and blip (CC0).

## Test

```sh
build/windows-msvc/bin/Debug/Melaphyre-Runtime --project Projects/GameplayDemo/GameplayDemo.mproj --test --headless --scene Assets/Scenes/SelfTest.scene
```

`Assets/Scenes/SelfTest.scene` is Main.scene with `Assets/Scripts/Tests/SelfTest.lua`: it drives the player
through its script (walk, jump), waits for the patroller's waypoints, lets the hunter see and lose the
player, opens and closes the door, checks the chain, moves the pause menu's sliders and the Jump binding,
and quits with the number of failures. `python Scripts/test.py` runs it in the "Sample games" suite (and
CTest as "Sample games: GameplayDemo").

## Screenshots

`Screenshots/Chase_1280x720.png` (the hunter chasing the player), `Pause_1280x720.png` (the pause menu) and
`SceneView_NavMesh.png` (the Scene view's navigation overlay: the baked navmesh's polygons).
