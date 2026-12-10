---
name: game-ui
description: Build game UI and 2D sprites in Melaphyre - canvases, RectTransform anchors, images, text, buttons, toggles, sliders, scroll views, layout groups, keyboard and gamepad navigation, UI events in Lua, HUDs, menus and pause screens, sprite sheets and SpriteRenderers - with the editor's ui.* commands, and test it at several resolutions. Use whenever a game needs a HUD, a menu, any on-screen UI, or 2D sprites, or when the UI module (Melaphyre/src/Melaphyre/UI) or Renderer2D changes.
---

# Game UI and sprites

Design: `Docs/Design/UI.md`. Contract: `Docs/Architecture.md` §4.18 (UI) and §4.8 (Renderer2D). Lua:
`Docs/ScriptingAPI.md` "Game UI". Example: `Projects/UIDemo` (menu, settings, HUD, pause, sprites,
self-test).

## The model in five lines

- A **canvas** (`Canvas` + `RectTransform` on a root entity) is the screen. Its children are UI
  elements, each with a `RectTransform`; entities without one end the UI below them.
- `ScaleWithScreenSize` (default; reference 1920 x 1080, `matchWidthOrHeight` 0.5) scales every unit
  with the screen; `ConstantPixelSize` uses `scaleFactor` pixels per unit. Higher `sortOrder` draws on top.
- **Coordinates are y down**: anchors and pivots (0, 0) are the top-left; `anchoredPosition.y` grows
  downwards. Anchors that meet place the element at a point (position + size); anchors apart stretch it
  (the edges' distances: Left/Top/Right/Bottom).
- Elements: `Image` (sprite or texture; `Simple`, `Sliced`, `Filled`), `TextRenderer` (in its rect:
  `alignment`, `verticalAlignment`, `wrap`), `Button`, `Toggle`, `Slider`, `ScrollRect`, `RectMask`,
  `Horizontal/Vertical/GridLayoutGroup`, `LayoutElement`.
- Events reach the element's behaviours (`OnClick`, `OnValueChanged(value)`, `OnCancel`, ...) and
  `UI.AddListener` listeners, before `OnUpdate`, on unscaled time.

## Build it with commands

```jsonc
ui.create {"kind": "Canvas", "name": "HUD"}                                    // fills the screen
ui.create {"kind": "Panel", "parent": "HUD", "name": "Health Panel"}           // stretched: fills HUD
ui.setAnchors {"entities": ["Health Panel"], "preset": "TopLeft", "setPivot": true, "setPosition": true}
ui.setRect {"entities": ["Health Panel"], "x": 32, "y": 32, "width": 520, "height": 96}
ui.create {"kind": "Image", "parent": "Health Panel", "name": "Health Bar", "sprite": "Builtin/Square"}
component.set {"entities": ["Health Bar"], "component": "Image", "values": {"Type": "Filled", "FillMethod": "Horizontal", "FillAmount": 1}}
ui.create {"kind": "Button", "parent": "Menu", "name": "Play Button", "text": "Play"}
ui.create {"kind": "Button", "parent": "HUD", "name": "Pause", "text": "", "texture": "Assets/UI/Pause.png"}  // a picture, no label
component.add {"entities": ["Menu"], "component": "VerticalLayoutGroup", "values": {"Padding": [40, 40, 40, 40], "Spacing": 24, "ControlChildWidth": true, "ControlChildHeight": true, "ChildForceExpandWidth": true}}
component.set {"entities": ["Menu Canvas"], "component": "Canvas", "values": {"FirstSelected": "Play Button"}}
entity.setActive {"entities": ["Settings Panel"], "active": false}             // screens shown by scripts
ui.layout {"width": 1024, "height": 768}                                       // every rect at 4:3
```

- Presets: `TopLeft` ... `BottomRight`, `TopStretch`, `MiddleStretch`, `BottomStretch`, `StretchLeft`,
  `StretchCenter`, `StretchRight`, `StretchAll`. `setPivot` (Shift in the Inspector) moves the pivot
  to the preset's point; `setPosition` (Alt) snaps onto the anchors. Without them the rect stays.
- `ui.create` without a parent uses the scene's first canvas and makes one if needed.
- From a right or bottom anchor with the matching pivot, `x`/`y` inward are negative:
  `{"preset": "TopRight", ...}` then `ui.setRect {"x": -32, "y": 32}`; `BottomCenter` then `"y": -48`.
- Children of a layout group are placed by it; set their size with `LayoutElement` (`PreferredSize`,
  `-1` = unset) instead of `ui.setRect`.
- Names must be unique to be used as references (and for `Scene.FindEntityByName` in scripts).

## Script it

```lua
local Menu = {}

function Menu:OnCreate()
	self.play = Scene.FindEntityByName("Play Button")
	self.volume = Scene.FindEntityByName("Volume Slider")
	UI.AddListener(self.play, "Click", function() self:StartGame() end)
	self.volume:GetComponent("Slider"):SetValueWithoutNotify(Audio.masterVolume)   -- no ValueChanged
	UI.AddListener(self.volume, "ValueChanged", function(_, value) Audio.masterVolume = value end)
end

function Menu:OnStart()
	UI.focused = self.play                       -- keyboard and gamepad start here
end
```

- Show and hide screens with `entity.active`; set `UI.focused` to the screen's first selectable each
  time (an inactive element loses the focus).
- Pause: `Time.timeScale = 0`; the UI and `Time.unscaledDeltaTime` keep going.
- Back buttons: Escape and gamepad B send `Cancel` to the focused element and its ancestors (a script
  on the panel gets `OnCancel`). A key that opens a screen must not reopen it in the frame `OnCancel`
  closed it: see the pause menu in the `write-lua-scripts` skill.
- HUD values: `image.fillAmount` (0 to 1) for bars, `text.text` for counters; tint with `image.color`.
- Gameplay clicks: ignore them while `UI.IsPointerOverUI()`.
- `rect:GetScreenRect()` and `canvas:GetScaleFactor()` answer layout questions at the current screen size.

## Sprites

- A texture becomes sprites with its import settings: `asset.setImportSettings {"asset":
  "Assets/Textures/Sheet.png", "settings": {"SpriteMode": "Grid", "PixelsPerUnit": 64, "GridCellWidth": 64,
  "GridCellHeight": 64}}` gives `Assets/Textures/Sheet.png#Sprite0`, `#Sprite1`, ... (`Single` gives
  `#Sprite`). Borders (`SpriteBorderLeft` ...) make 9-sliced sprites.
- `entity.create {"preset": "Sprite", "components": {"SpriteRenderer": {"Sprite": "Assets/Textures/Sheet.png#Sprite0", "OrderInLayer": 10}}}`;
  `FlipX`/`FlipY`, `Color`, `DrawMode` (`Simple` or `Sliced` with `Size` in world units),
  `SortingLayer` then `OrderInLayer` decide what is in front (depth only between equal keys).
- 2D camera: an orthographic camera on +Z looking down -Z (`OrthographicSize` = half the visible
  height). The Scene view's 2D mode (`view.setOptions {"mode2D": true}`) looks the same way.
- Built-in sprites: `Builtin/Square`, `Builtin/RoundedRect` (9-sliced), `Builtin/Circle`,
  `Builtin/Checkmark`. Give art transparent texels the colour of their edges, or bilinear filtering
  darkens magnified sprites' borders.

## Check it

1. `ui.layout` at the target sizes (1280 x 720, 3840 x 2160, a 4:3 size): every important rect
   inside the screen, `visible` true.
2. Screenshots: `view.setGameResolution` then `view.screenshot {"width": 3840, "height": 2160, "path":
   "Screenshots/Menu_4K.png"}`; in play mode drive menus with `input.key {"key": "Down", "action": "tap"}`
   and `play.wait`. Open the PNGs (agents: the Read tool).
3. A self-test scene (a copy of the game scene plus a test behaviour) that calls the screen methods,
   sets `slider.value` / `toggle.isOn`, checks `UI.focused`, `GetScreenRect()` against `Screen.width/
   height`, and quits with the failure count; add it to `Scripts/test.py`'s `SAMPLE_GAMES` for sample
   projects (`Projects/UIDemo/Assets/Scripts/Tests/SelfTest.lua`).

## Engine work on the UI

- Map: `UI/RectLayout` (pure maths), `UI/UILayout` (canvases → elements, at a screen size),
  `UI/UIGeometry` + `UI/UIDrawList` (quads, batching order), `UI/UIEventSystem` (pointer, focus,
  values; device-independent), `UI/UISystem` (the scene system), `UI/UIFactory`, `UI/UIMethods`,
  `Renderer/Renderer2D` (sprites and UI quads, `shaders/2D`), `Scripting/ScriptUIBridge`,
  `Scripting/Lua/Bindings/UIBindings.cpp`, `Melaphyre-Editor/src/Inspector/RectTransformDrawer`,
  `Melaphyre-Editor/src/Commands/Builtin/UICommands.cpp`.
- Tests: `Melaphyre-Tests/src/UI/*` (layout maths, draw lists, events with synthetic input, the
  system, factory, methods), `Renderer/GpuSpriteTests.cpp` and `GpuUITests.cpp` (pixels under Vulkan
  validation), `Melaphyre-Tests/Lua/UI/UI.test.lua`, `Editor/UICommandTests.cpp`, the FeatureTest
  `Suites/UI.lua` (every field and Lua member), the UIDemo self-test.
- New UI components follow the `add-component` skill; register them in `UI/UIComponentRegistration.cpp`.
