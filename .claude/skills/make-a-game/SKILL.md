---
name: make-a-game
description: Build a complete game (Tetris, Breakout, a dodger, a platformer, ...) with Melaphyre using only the editor's tools - project setup, scenes, materials, prefabs, sprites, Lua gameplay scripts, HUDs and menus on canvases, settings, deterministic play-testing with injected input and logs, and iteration. Use when asked to make or extend a game.
---

# Make a game

You drive the editor through its commands (the `editor-control` skill: MCP tools such as
`entity_create`, or `python Scripts/melaphyre.py call entity.create ...`). Write gameplay in Lua (the
`write-lua-scripts` skill; `lua.api` returns the exact API of this build). The examples below use
command names; with MCP replace `.` by `_`.

## 0. Plan

Before any command, write down: the rules, the win/lose conditions, the controls, the entities
(camera, player, pieces, walls, UI text), which scripts own which behaviour, what is a prefab (anything
spawned more than once), and a test plan (input sequences and the state each should produce). Keep
the plan in the project's `README.md` (`asset.write {"path": "README.md", ...}`) and update it.

## 1. Project and scene

```jsonc
project.create {"path": "Games/Dodger", "template": "3DStarter"}   // camera, light, sky, post-processing
// CLI: python Scripts/melaphyre.py new Games/Dodger   (no --project needed; later calls add --project Games/Dodger)
project.setSettings {"settings": {"Player": {"WindowTitle": "Dodger", "Width": 1280, "Height": 720},
                                  "Physics": {"Gravity": [0, -9.81, 0]},
                                  "Tags": ["Untagged", "MainCamera", "Player", "Hazard"]}}
scene.get {}                                                       // what the template made
```

For a 3D platformer, or any game with a character that runs and jumps, start from `"template": "3DPlatformer"`: a
playable level whose `PlatformerCharacter.lua` (runs, turns and jumps a CharacterController, coyote time and jump
buffer, double jumps, drives an Animator) and `FollowCamera.lua` work with any model in place of its capsule.

- A 2D-style game: put the camera on +Z looking at -Z (`entity.setTransform {"entity": "Main Camera",
  "position": [0, 5, 18]}`), optionally orthographic
  (`component.set {"entities": ["Main Camera"], "component": "Camera", "values": {"Projection": "Orthographic", "OrthographicSize": 8}}`).
- Levels are scenes: `scene.save {"path": "Assets/Scenes/Level1.scene"}`; set the first one as
  `Project.StartScene` with `project.setSettings`.

## 2. Content

```jsonc
material.create {"path": "Assets/Materials/Player.mat", "values": {"BaseColor": "#3080FF", "Roughness": 0.4}}
material.create {"path": "Assets/Materials/Hazard.mat", "values": {"BaseColor": "#FF4020", "Emissive": [1, 0.2, 0.1], "EmissiveIntensity": 2}}
entity.create {"name": "Ground", "preset": "Cube", "position": [0, -0.5, 0], "scale": [16, 1, 4]}
entity.create {"name": "Player", "preset": "Cube", "position": [0, 0.5, 0], "tag": "Player",
               "components": {"Rigidbody": {"IsKinematic": true}}}
material.assign {"entities": ["Player"], "material": "Assets/Materials/Player.mat"}
entity.create {"name": "Hazard", "preset": "Sphere", "position": [0, 12, 0], "scale": [0.8, 0.8, 0.8], "tag": "Hazard",
               "components": {"Rigidbody": {"Mass": 1}}}
material.assign {"entities": ["Hazard"], "material": "Assets/Materials/Hazard.mat"}
prefab.create {"entity": "Hazard", "path": "Assets/Prefabs/Hazard.prefab", "replaceWithInstance": false}
entity.destroy {"entities": ["Hazard"]}                            // spawned at run time instead
entity.create {"name": "Score", "preset": "TextScreen", "components": {"TextRenderer": {"Text": "Score: 0", "FontSize": 40, "Offset": [24, 24]}}}
```

HUDs and menus belong on a **canvas** (the `game-ui` skill): it scales with the resolution, anchors keep
elements in corners or centred at every aspect ratio, and buttons, toggles and sliders work with the
mouse, the keyboard and gamepads. A screen text (`TextScreen`) is enough for a single score line.

```jsonc
ui.create {"kind": "Canvas", "name": "HUD"}
ui.create {"kind": "Text", "parent": "HUD", "name": "Score", "text": "0"}
ui.setAnchors {"entities": ["Score"], "preset": "TopRight", "setPivot": true, "setPosition": true}
ui.setRect {"entities": ["Score"], "x": -32, "y": 24, "width": 300, "height": 80}
ui.create {"kind": "Button", "parent": "Menu", "name": "Play Button", "text": "Play"}  // menus: panels of buttons
```

Models that are too detailed (generated or scanned ones often are) and big textures are reduced at import:
`asset.setImportSettings {"folder": "Assets/Models", "settings": {"MaxTriangles": 20000, "LODLevels": 2,
"TextureMaxSize": 1024}}`; `build.export`'s `assets.largest` shows what takes the space of the game.

2D games use sprites: `asset.setImportSettings {"asset": "Assets/Textures/Sheet.png", "settings":
{"SpriteMode": "Grid", "PixelsPerUnit": 64, "GridCellWidth": 64, "GridCellHeight": 64}}`, then
`entity.create {"preset": "Sprite", "components": {"SpriteRenderer": {"Sprite": "Assets/Textures/Sheet.png#Sprite0"}}}`
under an orthographic camera.

Models, textures and sounds made elsewhere: `asset.import {"source": "C:/art/ship.glb", "folder": "Assets/Models"}`,
then `prefab.instantiate {"prefab": "Assets/Models/ship.glb"}`. Skies: `hdri.search {"query": "sunset"}`
and `hdri.apply {"id": ...}`.

Animated characters (glTF/GLB with skins and clips): the instantiated model's root has an `Animator`.
Build its controller with `animation.createController` (`"fromModel": "Assets/Models/Model.glb"` gives a
state per clip; or states from `Model.glb#Animation:<clip>`),
set `Animator` `{"Controller": ..., "RootMotion": "Manual"}`, add a `CharacterController`, check poses
with `animation.preview` and drive it from a script (`animator:SetFloat`, `SetTrigger`, root motion in
`OnLateUpdate`). Props attached to bones must lose the colliders their presets bring. Recipes: the
`animation` skill; a complete example: `Projects/AnimationDemo`.

Effects (fire, smoke, sparks, explosions, trails) are `ParticleSystem`s: `entity.create {"preset":
"ParticleSystem", "components": {"ParticleSystem": {...}}}`, one system per look (an explosion's sparks and its
smoke are two entities). Additive blending with `Intensity` above 1 glows under bloom; smoke is alpha-blended.
One-shots (`Looping: false`, `PlayOnAwake: false`, a burst at time 0) are set off from scripts with
`ps:Restart()`; prefab instances clean up after themselves with `StopAction: Destroy`. Trails: `SimulationSpace:
World` with `RateOverDistance` on a moving entity. Check them with `particles.restart {"time": 1, "paused": true}`
before `view.screenshot`, and give tested effects a `Seed`. Recipes: the `particles` skill; a complete example:
`Projects/EffectsDemo`.

## Materials and custom looks

Unlit looks (UI-like props, toon worlds, emissive signs): `material.create` with `{"ShadingModel":
"Unlit"}`. Effects (dissolve, holograms, scrolling water, rim light, toon ramps): a surface shader through
`asset.create {"type": "SurfaceShader", ...}`, check `result.shader.errors`, then a material with
`"Shader"` and `"Parameters"`; animate parameters from Lua with `renderer:SetMaterialParameter`. Recipes and
rules: the `materials` skill; a working example: `Projects/ShaderShowcase`.

## 3. Gameplay scripts

Write each behaviour with `asset.write`, check it with `lua.check`, attach it with `lua.attach`
(property values per entity). A minimal set for the dodger:

```lua
-- Assets/Scripts/PlayerController.lua
local PlayerController = {}
PlayerController.Properties = { speed = 8.0, limit = 7.0 }

function PlayerController:OnUpdate(dt)
	-- "Horizontal" is a default input action (A/D, the arrows, the left stick); see the input skill.
	local move = InputActions.ReadValue("Horizontal")
	local p = self.transform.position
	local x = Mathf.Clamp(p.x + move * self.speed * dt, -self.limit, self.limit)
	self.transform.position = Vec3(x, p.y, p.z)
end

function PlayerController:OnCollisionEnter(collision)
	if collision.entity.tag == "Hazard" then
		Debug.Log("Game over")
		local game = Scene.FindEntityByName("Game")
		if game then game:SendMessage("GameOver") end
	end
end

return PlayerController
```

```lua
-- Assets/Scripts/GameManager.lua (on an empty "Game" entity)
local GameManager = {}
GameManager.Properties = { hazard = { type = "Prefab" }, interval = 0.8, width = 7.0 }

function GameManager:OnStart()
	self.score = 0
	self.over = false
	self.timer = 0
	self.text = Scene.FindEntityByName("Score"):GetComponent("TextRenderer")
end

function GameManager:OnUpdate(dt)
	if self.over then return end
	self.timer = self.timer + dt
	if self.timer >= self.interval then
		self.timer = 0
		local x = (math.random() * 2 - 1) * self.width
		local hazard = Scene.Instantiate(self.hazard, Vec3(x, 12, 0))
		hazard:Destroy(4.0)
		self.score = self.score + 1
		self.text.text = "Score: " .. self.score
	end
end

function GameManager:GameOver()
	self.over = true
	self.text.text = "Game over - score " .. self.score
end

return GameManager
```

```jsonc
asset.write {"path": "Assets/Scripts/PlayerController.lua", "content": "..."}
lua.check {"script": "Assets/Scripts/PlayerController.lua"}       // ok, errors (line), kind: "behaviour", properties
lua.attach {"entities": ["Player"], "script": "Assets/Scripts/PlayerController.lua", "properties": {"speed": 9}}
entity.create {"name": "Game"}
lua.attach {"entities": ["Game"], "script": "Assets/Scripts/GameManager.lua", "properties": {"hazard": "Assets/Prefabs/Hazard.prefab"}}
scene.save {}
```

Rules of thumb: per-instance state in `self`; find other entities in `OnStart`; assign whole vectors
(`self.transform.position = v`); spawn with `Scene.Instantiate` and clean up with `entity:Destroy(t)`;
talk between behaviours with `SendMessage` or `GetScript`; randomness is seeded per play (the seed is
logged) and `math.randomseed(n)` makes runs repeatable for tests.

## 4. Play-test loop

Test every rule with injected input, deterministically:

```jsonc
log.read {"limit": 1}                               // remember latestSeq (where the log is now)
play.start {"paused": true}                         // OnCreate/OnEnable ran; no frame yet
play.step {"frames": 2}                             // OnStart ran (first frame): fields it sets now exist
input.sequence {"events": [{"frame": 0, "type": "key", "key": "Right", "action": "press"},
                           {"frame": 30, "type": "key", "key": "Right", "action": "release"}], "step": true}
entity.get {"entity": "Player"}                     // world.position.x = 4.5 (30 frames of 1/60 s at speed 9)
play.wait {"until": "Scene.FindEntityByName('Game'):GetScript('GameManager').over", "timeoutSeconds": 30}
lua.exec {"code": "return Scene.FindEntityByName('Game'):GetScript('GameManager').score"}
log.read {"since": <latestSeq>, "levels": ["warn", "error"]} // must be empty
play.stop
```

- Read game state only after a frame ran: `play.start` runs `OnCreate`/`OnEnable`, `OnStart` runs in
  the first frame. Straight after `play.start {"paused": true}` fields set in `OnStart` are still nil
  (`lua.exec` comparing them fails: "attempt to compare number with nil"); `play.step` first.
- Fix every script error the log reports (file:line, traceback) after `play.stop` (files are edited
  in edit mode only: `asset.write` answers `WrongPlayMode` while playing), then run the same
  sequence again.
- `Debug.Log`/`print` lines come back as `"Assets/Scripts/PlayerController.lua:15: Game over"`:
  find them with `log.read {"since": <latestSeq>, "search": "Game over"}`.
- Check the boundaries: limits (`limit`), game over, restart, scores.
- Speed up iteration with `editor.batch` setups and `lua.exec` probes; undo experiments with
  `editor.undo`.
- `view.screenshot` shows the result once the scene renderer is available
  (`editor.info.viewport.available`); until then verify through entity state, component values and logs.
- Too slow? `profiler.capture {"frames": 120}` in Play mode, then `profiler.getSummary` (CPU- or GPU-bound,
  slowest scopes and passes) and `profiler.getScripts` (which script on which entity): the `profiling` skill.

## 5. Polish

Lights and sky (`hdri.apply`, `component.set` on `Light`), post-processing (`PostProcess` fields),
audio (`asset.import` a sound, `entity.create {"preset": "AudioSource", "components": {"AudioSource": {"Clip": "Assets/Audio/hit.wav"}}}`),
the HUD and menus (canvases, the `game-ui` skill: check them with `ui.layout` and screenshots at
1280 x 720, 3840 x 2160 and a 4:3 size), juice in scripts (scale pulses, coroutines). Keep
`log.read {"levels": ["warn", "error"]}` empty.

Screen text placement (`TextScreen`, without a canvas; `Docs/ScriptingAPI.md`, "Screen text"): the text is one block. `Anchor` puts
the same point of the screen and of the block together (it is also the block's pivot), then `Offset`
moves it by screen pixels, **+x right, +y down, whatever the anchor**; `Alignment` only aligns lines
inside the block. A 20 px margin in each corner:

```jsonc
component.set {"entities": ["Score"], "component": "TextRenderer", "values": {"Anchor": "TopLeft", "Offset": [20, 20], "Alignment": "Left"}}
component.set {"entities": ["Lives"], "component": "TextRenderer", "values": {"Anchor": "TopRight", "Offset": [-20, 20], "Alignment": "Right"}}
component.set {"entities": ["Help"], "component": "TextRenderer", "values": {"Anchor": "BottomLeft", "Offset": [20, -20], "Alignment": "Left"}}
component.set {"entities": ["Level"], "component": "TextRenderer", "values": {"Anchor": "BottomRight", "Offset": [-20, -20], "Alignment": "Right"}}
```

`BottomRight` with `[20, 20]` puts the text off the screen: inward from a right or bottom anchor is
negative.

## 6. Ship

Save everything (`scene.save`, `project.save`), make sure the start scene is set
(`project.getSettings {"section": "Project"}`), and write how to play into README.md. Then export the
standalone game and check that it runs:

```jsonc
build.export {"outputDir": "D:/Builds/Dodger", "verifyFrames": 300}  // Dist; absolute, outside the project
build.run {"wait": true, "args": ["--headless", "--frames", "600"]}   // the last export again; its log in "log"
build.run {"wait": true, "args": ["--test", "--headless", "--scene", "Assets/Scenes/SelfTest.scene"]}  // exit code = failures
```

- Read the evidence, not only `passed`: `verification.report.startScene.loaded`, `framesRun` equal to
  `frames`, `scriptFaults` and `engineErrors` 0, and your game's own lines (`Debug.Log` at start) in
  `verification.log`. A Dist game prints nothing: its log is the only output.
- `BuildFailed` about the build identity: the runtime was built from other sources than the editor.
  Run the command in `data.hint` (`python Scripts/build.py --config Dist --target Melaphyre-Runtime`)
  and export again; if the editor is the stale build, rebuild it and restart it (`melaphyre stop`).
- `BuildVerificationFailed`: `data.problems` says why (a start scene that did not load, script faults,
  "ran 40 of 300 frames: it called Application.Quit(0)"); `data.log` has the details.
- Players find their log in `%LOCALAPPDATA%\Melaphyre\Logs\<Game>.log` (Windows),
  `~/.local/state/Melaphyre/Logs/<Game>.log` (Linux) or `~/Library/Logs/Melaphyre/<Game>.log` (macOS).

## 7. Multiplayer

The server decides; clients send what their players want (the `networking` skill; a complete example
with a README: `Projects/NetArena`).

```jsonc
project.setSettings {"settings": {"Network": {"MaxClients": 8}}}   // BindAddress 127.0.0.1 (default); "0.0.0.0" lets other machines join
entity.create {"name": "Player", "preset": "Capsule", "tag": "Player",
               "components": {"NetworkIdentity": {"DestroyWithOwner": true}, "NetworkTransform": {}}}
prefab.create {"entity": "Player", "path": "Assets/Prefabs/Player.prefab", "replaceWithInstance": false}
```

- The server spawns a player for each client in `OnPeerConnected(peer)`:
  `Network.Spawn(self.player, position, nil, peer)`; destroying a networked entity on the server
  despawns it everywhere, and `DestroyWithOwner` removes a leaving client's player.
- The owner sends its input (`identity:SendToServer("Move", {x = .., y = ..}, false)`, at most once per
  fixed step); the server gets it in the player's `OnNetworkEntityMessage` (only the owner's arrive there;
  `OnNetworkMessage` is scene-wide, from any client), checks the values (`type(...)`, clamp) and moves the
  player; the
  `NetworkTransform` shows it on the clients. Scores and other shared state go out with
  `Network.Broadcast`. Branch on `Network.isServer` / `Network.isClient` in shared scripts.
- Play-test in the editor: `play.start {"paused": true}`, `network.start {"mode": "host", "port": 0,
  "address": "127.0.0.1"}` (the play scene is a player too: drive it with `input.sequence`),
  `network.launchClient {}` for a second, headless player, `play.wait {"until": "#Network.GetPeers() ==
  2", "timeoutSeconds": 3600}`, then `lua.exec`, `log.read`, `play.stop`.
- A self-test that needs a server and a client runs two game players (`--server --port P` and
  `--connect 127.0.0.1:P --quit-on-disconnect`, both `--test --no-graphics --frame-rate 60`): the
  client reports to the server, which quits with all failures (`Projects/NetArena/README.md`).

## Checklist

- [ ] Plan written; every rule has a test sequence.
- [ ] Every script passes `lua.check`; the log has no warnings or errors after a full play-through.
- [ ] Controls, scoring, win and lose verified with `input.sequence` + `entity.get` / `lua.exec`.
- [ ] Repeated things are prefabs; materials are assets, not per-entity tweaks. To change them all, change one
      instance and `prefab.apply` it.
- [ ] Scenes saved; start scene set; README explains the controls.
- [ ] `build.export` passed with evidence: the report's start scene loaded, `framesRun` = `frames`, the
      game's own log lines in `verification.log`.
