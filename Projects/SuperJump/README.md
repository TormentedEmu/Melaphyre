# Super Jump

A small 3D platformer made with the Melaphyre engine, written as a **tutorial project**: every script,
tool and plugin is commented for someone who opens the engine for the first time. Run, jump from island
to island, ride moving platforms, dodge spikes, saws and spike blobs, bounce up to the high island and
reach the golden ring.

![Moving platforms](Screenshots/04_moving_platforms.jpg)

| | |
|---|---|
| Start scene | `Assets/Scenes/MainMenu.scene` |
| The level | `Assets/Scenes/Level1.scene` |
| Gameplay code | Lua, `Assets/Scripts/` (14 behaviours and a self-test) |
| Plugin | C#, `Plugins/SuperJumpTools/` |
| Asset and level tools | Python, `Tools/` |
| Exported game | made with File > Build Settings..., see [Exporting](#exporting) |

## How to play

| Action | Keyboard | Gamepad |
|--------|----------|---------|
| Run | W A S D or the arrow keys | left stick |
| Jump (hold for a higher jump) | Space | A |
| Pause | Escape or P | Start |
| Menus | arrow keys, Enter, Escape | D-pad, A, B |

- Three hearts. Touching a hazard or falling off costs one and puts you back at the last checkpoint flag.
- 42 coins and 3 gems are spread over the level; the gems sit off the main path.
- Stars on the result screen: one for finishing, one for all three gems, one for finishing under 80 seconds.
- The best time is kept between runs.

Run it from the editor (open the project, press Play) or from the sources
(`Melaphyre-Runtime --project "Projects/SuperJump/Super Jump.mproj"`), or export it and start the game.

| | |
|---|---|
| ![Main menu](Screenshots/01_main_menu.jpg) | ![The hazard walkway](Screenshots/05_hazard_walkway.jpg) |
| ![The high island](Screenshots/06_high_island.jpg) | ![Level complete](Screenshots/09_level_complete.jpg) |

## What to read first

Read the scripts in this order; each one introduces a few engine ideas.

| File | What it teaches |
|------|-----------------|
| `Assets/Scripts/Spinner.lua` | The smallest behaviour: a class table, `Properties`, `OnUpdate(dt)` |
| `Assets/Scripts/Mover.lua` | Moving an entity by its transform, kinematic platforms, easing |
| `Assets/Scripts/Pendulum.lua` | Local rotation, parent and child entities |
| `Assets/Scripts/Hazard.lua` | Trigger colliders, `OnTriggerEnter`, calling another entity's script |
| `Assets/Scripts/Collectible.lua` | `OnStart`, finding entities, sounds, spawning a prefab, destroying an entity |
| `Assets/Scripts/BouncePad.lua` | Tweens, 3D sounds, Entity properties |
| `Assets/Scripts/Checkpoint.lua`, `Goal.lua` | Chained tweens, particle systems, `SendMessage` |
| `Assets/Scripts/PlayerController.lua` | Input actions, the Character Controller, gravity and jumping (coyote time, jump buffer, variable height), camera-relative movement, animator parameters |
| `Assets/Scripts/FollowCamera.lua` | `OnLateUpdate`, `Vec3.SmoothDamp` |
| `Assets/Scripts/GameManager.lua` | Game state, checkpoints, win and lose, pausing with `Time.timeScale`, saving with `Prefs`, switching scenes |
| `Assets/Scripts/Hud.lua`, `GameMenus.lua`, `MainMenu.lua` | Canvases, images and text, buttons and focus, UI events, calling a C# plugin |
| `Assets/Scripts/Tests/SelfTest.lua` | Coroutines, and a bot that plays the level as an automated test |
| `Plugins/SuperJumpTools/SuperJumpTools.cs` | A C# plugin: lifecycle, a function Lua calls, an editor command |
| `Tools/*.py` | Preparing art (Blender), synthesizing sounds, laying out a level through editor commands |

## How the scenes are built

`Level1.scene`:

| Entity | Components and scripts | Role |
|--------|------------------------|------|
| Main Camera | Camera, AudioListener, `FollowCamera` | Follows the player from behind and above |
| Directional Light, Sky Light, Post-processing | | Sun with shadows, a Poly Haven sky (CC0, see `Assets/HDRI/Credits.txt`), bloom and SSAO |
| Player (prefab) | CharacterController, `PlayerController`; child `Model` is `heroine.glb` with an Animator (`Assets/Animations/Heroine.controller`: Idle, Run, Jump) | The heroine |
| Level / Platforms | `PlatformGrass`, `PlatformStone`, `PlatformWood`, `PlatformMetal`, `MovingPlatform` prefabs | Each is an empty root with a BoxCollider and a scaled model child; the root's position is the surface you stand on |
| Level / Pickups | `Coin`, `Gem` prefabs (`Collectible`, sphere trigger) | 42 coins, 3 gems |
| Level / Hazards | `SpikeTrap`, `SawBlade` (`Mover`, `Spinner`), `SpikedBall` (`Pendulum`), `SpikeBlob` (`Mover`), all with `Hazard` and a trigger | |
| Level / Gameplay | `Checkpoint` x 2, `BouncePad`, `Goal`, `Crate` | |
| Level / Scenery | trees and rocks straight from the models | No colliders |
| Game | `GameManager`, AudioSource (music) | Rules and state |
| HUD (canvas) | `Hud` | Hearts, clock, coins, gems |
| Menus (canvas) | `GameMenus` | Pause panel, result screen |
| Self Test | `Tests/SelfTest` | Idle unless a test run asks for it |

Three engine facts shaped the project; the scripts explain each where it matters:

- **glTF models face +Z, the engine's forward is -Z.** The `Model` child of the player (and of the spike
  blob) is turned 180 degrees about Y. (The model's import setting Flip Facing does the same for a whole file.)
- **A Character Controller rides moving floors by itself** (its Ride Moving Ground setting), so the player's
  script has no line about platforms.
- **The Jump clip must not lift the character**, because the script already moves her through the air:
  `Tools/prepare_assets.py` removes that channel from the clip. (The model's import setting Vertical Root
  Motion: Drop does that without a tool.)

## Tools

The files under `Assets/` are ready to use; the tools show where they came from.

```sh
python Tools/prepare_assets.py --source <art kit>  # art kit -> Assets/Models, Assets/UI (needs Blender 4.2+, Pillow)
python Tools/make_sounds.py                        # synthesizes Assets/Audio/*.wav (needs numpy)
python Tools/build_level.py --run                  # lays out the "Level" entity of the open scene through editor commands
```

`prepare_assets.py` reduces the props from 10-60 thousand triangles and 2048 px textures to a triangle
budget and 1024 px (195 MB of source art became 28 MB in `Assets/`; the art kit itself is not in the
repository). The engine can do most of that at import now (the models' Max Triangles and Texture Max Size
settings); doing it before keeps the files in the repository small, too. `build_level.py` holds the level as tables of
positions; edit a table, delete the `Level` entity, run it and save the scene, or move things in the
editor by hand.

The C# plugin adds an editor command that checks a level's layout:

```sh
python Scripts/melaphyre.py call plugin.superJumpTools.levelReport --project Projects/SuperJump
# {"Coins": 42, "Gems": 3, "Checkpoints": 2, "CourseLength": 152.9, "LongestStretchWithoutCheckpoint": 69.8, "Problems": []}
```

## Testing

`Assets/Scenes/SelfTest.scene` starts a bot (`Assets/Scripts/Tests/SelfTest.lua`) that plays Level1 from
the first island to the goal, collects the three gems, and checks what happened on the way: checkpoints,
riding the platforms, the bounce pad, the result screen, the saved best time, the plugin's statistics.
The process exit code is the number of failures.

```sh
# from the sources
build/windows-msvc/bin/Release/Melaphyre-Runtime --project "Projects/SuperJump/Super Jump.mproj" --test --headless --scene Assets/Scenes/SelfTest.scene
# the exported game
"<your export folder>/Super Jump.exe" --test --headless --scene Assets/Scenes/SelfTest.scene
```

## Exporting

In the editor: File > Build Settings... (Ctrl+Shift+B), or through the command layer:

```sh
python Scripts/melaphyre.py call build.export outputDir=D:/Games/SuperJump --project Projects/SuperJump
```

The export needs a `Dist` build of the game player made from the same sources as the editor
(`python Scripts/build.py --config Dist --target Melaphyre-Runtime`). The game has a C# plugin: tick Bundle .NET
Runtime (`bundleDotNet=true`) for players who have not installed .NET.

## Credits

- Models, textures, user interface art and concept art: the Super Jump art kit (generated locally, see
  `Tools/prepare_assets.py`).
- Sky: "Kloofendal 48d Partly Cloudy (Pure Sky)" by Greg Zaal and Jarod Guest, Poly Haven, CC0.
- Sounds and music: synthesized by `Tools/make_sounds.py`.
