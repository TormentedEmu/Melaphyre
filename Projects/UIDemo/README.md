# UI Demo

A small game that shows Melaphyre's game UI: a main menu (Play, Settings, Quit), a settings screen
whose slider and toggle change the master volume and the fullscreen mode, an in-game HUD with images
and a health bar, and a pause menu. Every screen is a canvas in `Assets/Scenes/Main.scene`; keyboard
and gamepad navigate all of them. The world is made of sprites from one sprite sheet under an
orthographic camera. `Assets/Scenes/Sprites.scene` is a tiny 2D scene on its own: sheet cells, flips,
tints, sorting order and a 9-sliced sprite.

## Play

```sh
build/windows-msvc/bin/Debug/Melaphyre-Runtime --project Projects/UIDemo/UIDemo.mproj
```

| Action | Keyboard | Gamepad |
|--------|----------|---------|
| Move the focus / fly | Arrows (WASD flies too) | D-pad or left stick |
| Select | Enter or Space | A |
| Back, pause, resume | Escape | B or Start |

Collect coins before the health bar runs out. The settings (master volume) and the best score are
kept with `Prefs`.

## How it is built

- `Assets/Scripts/Game.lua` finds the canvases and buttons by name and wires them with
  `UI.AddListener`; `UI.focused` puts the keyboard and gamepad focus on the first button of each screen;
  `Slider:SetValueWithoutNotify` and `Toggle:SetIsOnWithoutNotify` show the stored settings without
  sending `ValueChanged`. Pausing sets `Time.timeScale` to 0; the UI keeps running on unscaled time.
- The canvases scale from a 1920 x 1080 reference resolution (matching width and height halfway), and
  the anchors keep the HUD in the corners and the menus in the middle at every size and aspect ratio:
  see `Screenshots/` (1280 x 720, 3840 x 2160 and 4:3).
- The scenes were made with the editor's commands (`ui.create`, `ui.setAnchors`, `ui.setRect`,
  `component.set`, `entity.create` with the `Sprite` preset, `lua.attach`, `scene.save`); the art in
  `Assets/Textures` is generated for this project.

## Test

```sh
build/windows-msvc/bin/Debug/Melaphyre-Runtime --project Projects/UIDemo/UIDemo.mproj --test --headless --scene Assets/Scenes/SelfTest.scene
```

`SelfTest.scene` is `Main.scene` with `Assets/Scripts/Tests/SelfTest.lua`, which drives the menus,
checks the layout at the screen's size, the settings, the HUD and the pause menu, and quits with the
number of failures. `python Scripts/test.py` runs it in its "Sample games" suite.
