# Game UI and 2D sprites design

Implementation design for 2D sprites (`Sprite` assets, `SpriteRenderer`, the batched 2D renderer) and
the game UI system (canvases, rect layout, elements, the event system and its Lua API). Contract:
`Docs/Architecture.md` §4.6 (components), §4.8 (renderer), §4.18 (UI). Recipe: the `game-ui` skill.

Contents: 1 Scope · 2 Conventions · 3 Module layout · 4 Sprites · 5 Canvas and rect layout ·
6 Layout groups · 7 Elements · 8 Draw lists and batching · 9 Rendering · 10 Event system ·
11 Scripting · 12 Editor · 13 Exported games and hosts · 14 Test plan · 15 Gaps

---

## 1. Scope

A review found that the only game UI was one `TextRenderer` placed by pixel offsets: no images,
buttons, layout, focus or gamepad navigation, and no sprites at all. This design adds:

- **Sprites**: a `Sprite` asset (texture region, pivot, 9-slice border, pixels per unit) made by the
  texture importer (`SpriteMode` Single or Grid sheets), built-in sprites for UI without art, and a
  `SpriteRenderer` component drawn in world space with sorting layers and orders, batched by texture.
- **UI**: screen-space `Canvas` (reference resolution, three scale modes, sort order), `RectTransform`
  (Unity's anchors, pivot, anchored position and size delta, resolved every frame from the parent
  rect), elements (`Image` simple/sliced/filled, `TextRenderer` laid out in its rect with alignment
  and wrapping, `Button`, `Toggle`, `Slider`, `ScrollRect`, `RectMask`), layout groups (horizontal,
  vertical, grid, `LayoutElement`), and an event system (pointer hover/press/click/drag, keyboard and
  gamepad focus navigation with automatic or explicit neighbours, submit/cancel, colour transitions).
- **Scripting**: the Lua `UI` namespace (focus, hover, listeners, element factories), behaviour
  callbacks (`OnClick`, `OnValueChanged`, `OnSelect`, ...), component methods, `Screen.fullScreen`.
- **Editor**: Inspector support (a RectTransform anchor/pivot editor), `ui.*` commands, canvases in the
  Scene view, a 2D Scene view mode, and UI/sprite picking.

Non-goals (§15): world-space canvases, nested canvas sorting, input fields (text entry), dropdowns,
toggle groups, rich text, lit sprites, sprite animation, a packing sprite atlas.

## 2. Conventions

- **Screen and canvas space: origin at the top-left, +x right, +y down**, like `Input.mousePosition`,
  `Screen` and the legacy screen text. Anchor and pivot (0, 0) are the parent's / element's top-left
  corner, (1, 1) the bottom-right. `AnchoredPosition.y` > 0 moves an element down. (Unity's y points
  up; here everything screen-related points down, so mouse positions hit-test without conversion.)
- **Canvas units** are reference pixels: the canvas rect is `screen size / scale factor` (§5.2).
- **Sprite pixels** are texture pixels from the top-left (stb_image order, glTF UVs, the GPU: nothing is
  ever flipped). A sprite's pivot is in the same space: (0.5, 1) is the bottom centre ("feet").
- **World space** keeps +Y up: a sprite's quad lies in its entity's local XY plane, facing +Z, so a
  camera on +Z looking down −Z (the 2D setup) sees it unmirrored. One unit = `PixelsPerUnit` pixels.
- **Rotation** of a `RectTransform` is in degrees, clockwise on screen (y down; like CSS `rotate`).
- **Colours** are sRGB with straight alpha, like every colour field (Architecture §5). Screen UI blends
  in display space (like screen text and ImGui); world sprites are converted to linear and blended in
  the HDR target.

## 3. Module layout

```
Melaphyre/src/Melaphyre/
├─ Asset/Sprite.h/.cpp                    Sprite asset (CPU), SpriteGeometry (9-slice maths)
├─ Asset/Importers/TextureImporter        SpriteMode settings → Sprite sub-assets of textures
├─ Asset/BuiltinAssets                    built-in sprite textures and sprites (generated)
├─ Scene/Components.h                     SpriteRendererComponent (Rendering)
├─ UI/                                    the UI module (no Renderer, no Scripting includes)
│  ├─ UIComponents.h                      Canvas, RectTransform, Image, Button, Toggle, Slider,
│  │                                      ScrollRect, RectMask, layout groups, LayoutElement
│  ├─ UIComponentRegistration.cpp         reflection + component methods
│  ├─ RectLayout.h/.cpp                   pure maths: rect resolution, canvas scaling, layout groups
│  ├─ UILayout.h/.cpp                     resolves every canvas of a scene for a screen size
│  ├─ UIGeometry.h/.cpp                   image quads: simple, sliced, filled, preserve aspect
│  ├─ UIDrawList.h/.cpp                   draw commands in paint order + batch ordering
│  ├─ UINavigation.h/.cpp                 automatic/explicit neighbour search
│  ├─ UIEventSystem.h/.cpp                pointer, keys, gamepad → focus, presses, drags, events
│  ├─ UISystem.h/.cpp                     ISceneSystem "UI": runs the event system while playing
│  └─ UIFactory.h/.cpp                    standard element hierarchies (Button = Image + Button + Text)
├─ Renderer/Renderer2D.h/.cpp             batched quads: world sprites, screen and Scene-view UI
├─ Scripting/ScriptUIBridge.h/.cpp        UI events → behaviour methods and Lua listeners
└─ Scripting/Lua/Bindings/UIBindings.cpp  the `UI` namespace
Melaphyre/shaders/2D/Sprite.hlsl, UI.hlsl
Melaphyre-Editor/src/Commands/Builtin/UICommands.cpp, Inspector/RectTransformDrawer
```

Module map: `UI → Scene, Asset, Core (Input)`; `Renderer → UI` (draw lists); `Scripting → UI`;
Engine wires the UI host services (screen size). The UI module never includes Renderer or
Scripting headers: it hands the renderer draw commands and the scripting bridge events.

## 4. Sprites

### 4.1 The Sprite asset

`class Sprite : public Asset` (`AssetType::Sprite`, CPU only):

| Member | Meaning |
|--------|---------|
| `Texture` | the Texture2D it samples (a handle) |
| `TextureSize` | the source image size in pixels (UVs are `Rect / TextureSize`, so `MaxSize` downsampling never moves them) |
| `Rect` | x, y, width, height in source pixels from the top-left |
| `Pivot` | 0..1 within `Rect`, (0, 0) top-left |
| `Border` | left, top, right, bottom in pixels: the 9-slice insets |
| `PixelsPerUnit` | world size = `Rect.size / PixelsPerUnit` |

### 4.2 Textures as sprites

The texture importer gains settings (schema order, defaults keep existing textures unchanged):

| Setting | Values | Meaning |
|---------|--------|---------|
| `SpriteMode` | `None` \| `Single` \| `Grid` | `Single`: the whole image is one sprite; `Grid`: a sheet cut into cells |
| `PixelsPerUnit` | 100 (0.01–10000) | |
| `SpritePivotX`, `SpritePivotY` | 0.5 (0–1) | pivot of every sprite of the file |
| `SpriteBorderLeft/Top/Right/Bottom` | 0 | 9-slice border in pixels (every sprite of the file) |
| `GridCellWidth`, `GridCellHeight` | 64 | cell size in pixels |
| `GridOffsetX`, `GridOffsetY` | 0 | top-left of the first cell |
| `GridSpacingX`, `GridSpacingY` | 0 | gap between cells |

Sprites are **sub-assets of the texture** (`HasSubAssets()`), so they keep stable handles in the
texture's `.meta`: `Single` → key `Sprite` (name = file stem); `Grid` → keys `Sprite0..N-1`, row-major
from the top-left, names `<stem>_<i>`; only whole cells inside the image count. `UpdateSubAssets`
reads only the image header (`stbi_info_from_memory`). References: `Assets/Art/Hero.png` (its only
sprite, for a Sprite field), `Assets/Art/Sheet.png#Sprite3` (key), `Assets/Art/Sheet.png#Sprite:Sheet_3`
(name). Invalid settings (a cell larger than the image, borders wider than the rect) produce warnings
and clamped values, never failures.

### 4.3 Built-in sprites

Generated in memory (`BuiltinAssets`), so UI looks finished without art: `Builtin/Square` (the white
1×1 texture at 1 pixel per unit: a 1×1 unit square), `Builtin/RoundedRect` (64×64, radius 16, border
20: the default panel and button), `Builtin/Circle` (64×64 disc: slider knobs), `Builtin/Checkmark`
(64×64). Their textures are `Builtin/RoundedRectTexture`, `CircleTexture`, `CheckmarkTexture`
(anti-aliased white with alpha, `ReadWrite` so the pixels survive GPU uploads).

### 4.4 SpriteRenderer

| Field | Default | Meaning |
|-------|---------|---------|
| `Sprite` | none | nothing is drawn without one |
| `Color` | (1, 1, 1, 1) | tint (sRGB) |
| `FlipX`, `FlipY` | false | mirror the image (not the pivot's position) |
| `DrawMode` | `Simple` | `Sliced`: 9-slice to `Size` |
| `Size` | (1, 1) | world size for `Sliced` |
| `SortingLayer` | 0 | lower layers draw first |
| `OrderInLayer` | 0 | within a layer, lower orders draw first |

### 4.5 Drawing and sorting

Sprites are unlit and alpha-blended. They are extracted with the scene (`RenderScene`, hierarchy order,
inactive subtrees skipped, frustum-culled by their world bounds) and drawn **after the transparent
meshes** into the HDR target with the depth test on and depth writes off, so opaque geometry hides
them and post-processing applies to them. Order: `SortingLayer`, `OrderInLayer`, view depth (back to
front), texture, hierarchy order. Texture comes before hierarchy order so sprites that tie on
everything visible batch together (an orthographic 2D scene puts every sprite at one depth).

For exact 2D colours use a `PostProcess` with `Tonemapper: None`, `Exposure: 0`, bloom off: an unlit
white sprite then stays white.

### 4.6 Batching

Each sprite becomes one instance (a 3×4 world matrix for a unit quad, a UV rect, a packed colour); a
sliced sprite becomes nine. Instances live in one structured buffer per renderer, written once per
frame. Consecutive instances with the same texture form a batch: one `draw(6, count)` with the first
instance in push constants (like text glyphs). Stats: `Renderer2DStats::{Sprites, SpriteBatches}`.

## 5. Canvas and rect layout

### 5.1 RectTransform

| Field | Default | Meaning |
|-------|---------|---------|
| `AnchorMin`, `AnchorMax` | (0.5, 0.5) | fractions of the parent rect; equal = a point, different = stretch |
| `Pivot` | (0.5, 0.5) | fraction of the element's own rect: where it is placed, rotated and scaled |
| `AnchoredPosition` | (0, 0) | the pivot's offset from the anchor reference point (canvas units) |
| `SizeDelta` | (100, 100) | size minus the anchors' size: the size itself when the anchors meet |
| `Rotation` | 0 | degrees, clockwise, about the pivot |
| `Scale` | (1, 1) | about the pivot; visual only (layout ignores it) |

Resolution (Unity's maths, per axis, `P` = parent rect):

```
anchorMin  = P.min + AnchorMin × P.size          anchorMax = P.min + AnchorMax × P.size
size       = (anchorMax − anchorMin) + SizeDelta
reference  = anchorMin + (anchorMax − anchorMin) × Pivot
pivotPoint = reference + AnchoredPosition
rect.min   = pivotPoint − size × Pivot           rect.max  = rect.min + size
```

Derived offsets (`OffsetMin = rect.min − anchorMin`, `OffsetMax = rect.max − anchorMax`) are what the
Inspector shows as Left/Top/Right/Bottom for stretched axes; setting them changes `AnchoredPosition`
and `SizeDelta` (`RectLayout::SetOffsets`). Each element's transform to the screen is
`parent × T(pivotPoint) × R(Rotation) × S(Scale) × T(−pivotPoint)` (a 2×3 affine), so children rotate
and scale with their parents. The entity's `TransformComponent` is not used by UI elements (the
Inspector hides it).

### 5.2 Canvas

| Field | Default | Meaning |
|-------|---------|---------|
| `SortOrder` | 0 | canvases draw in ascending order (higher on top) and are hit-tested from the top |
| `ScaleMode` | `ScaleWithScreenSize` | or `ConstantPixelSize` |
| `ReferenceResolution` | (1920, 1080) | the resolution the layout was designed for |
| `ScreenMatchMode` | `MatchWidthOrHeight` | or `Expand`, `Shrink` |
| `MatchWidthOrHeight` | 0.5 | 0 = follow the width, 1 = the height (logarithmic blend) |
| `ScaleFactor` | 1 | `ConstantPixelSize`: canvas units per screen pixel inverse |
| `FirstSelected` | none | focused when keyboard/gamepad navigation starts with nothing focused |

Scale factor `s` (screen pixels per canvas unit):

```
ConstantPixelSize:        s = ScaleFactor
MatchWidthOrHeight:       s = 2^lerp(log2(W / refW), log2(H / refH), match)
Expand:                   s = min(W / refW, H / refH)
Shrink:                   s = max(W / refW, H / refH)
```

The canvas rect is `(0, 0) – (W, H) / s`; the canvas entity's own `RectTransform` is driven by it.
Only canvases without a canvas ancestor are canvases (a nested `Canvas` is an ordinary element). A
child without a `RectTransform` ends the UI subtree below it.

### 5.3 Resolution

`UILayout::Resolve(scene, screenSize)` visits the canvases (a view over `CanvasComponent`, sorted by
`SortOrder`, then hierarchy position) and walks each active subtree parents first, producing a flat
`UIElement` list in paint order: entity, canvas index, local rect (canvas units), screen affine, screen
clip rect, and flags (raycast target, selectable, scroll rect, ...). Layout groups place their children
before the children resolve their own subtrees (§6). Driven rects: a slider's fill and handle (§7.6).
Masks intersect the clip rect of their subtree (§7.8). Resolution is a pure function of the scene and
the screen size, so the renderer (any mode, also outside Play), the event system and the editor all
see the same rects. A scene with N UI elements resolves in O(N) (a canvas walk, no allocations after
the first frame: containers keep their capacity).

## 6. Layout groups

`HorizontalLayoutGroup` / `VerticalLayoutGroup` (`Padding` left/top/right/bottom, `Spacing`,
`ChildAlignment` (nine positions), `ControlChildWidth/Height`, `ChildForceExpandWidth/Height`,
`ReverseArrangement`) and `GridLayoutGroup` (`Padding`, `CellSize`, `Spacing`, `StartCorner`,
`StartAxis`, `ChildAlignment`, `Constraint` Flexible/FixedColumnCount/FixedRowCount,
`ConstraintCount`). Children: active children with a `RectTransform`, in sibling order, without
`LayoutElement.IgnoreLayout`.

Each child has per axis `min`, `preferred` and `flexible` sizes: from its `LayoutElement` where set
(≥ 0), else min 0, preferred = its own resolved size (from `SizeDelta`), flexible 0
(`ChildForceExpand` raises flexible to at least 1). Along the main axis of a horizontal/vertical group
(Unity's algorithm):

```
available = rect size − padding − spacing × (n − 1)
if ControlChildSize:
    if available < Σ preferred: size_i = lerp(min_i, preferred_i, clamp((available − Σmin) / (Σpreferred − Σmin)))
    else:                        size_i = preferred_i + (available − Σpreferred) × flexible_i / Σflexible  (Σflexible > 0)
else: size_i = the child's own size; with ChildForceExpand the free space is shared as extra spacing
leftover space (no flexible sizes) is placed by ChildAlignment
```

Cross axis: controlled → `available` when force-expanding, else `clamp(preferred, min, available)`;
not controlled → the child's own size, aligned by `ChildAlignment`. A group's children are placed
with their pivot honoured (their anchors are ignored). The grid fills cells of `CellSize` in
`StartAxis` order from `StartCorner`; with `Flexible` the column count is as many as fit.

## 7. Elements

### 7.1 Image

`Sprite`, `Texture` (used when `Sprite` is empty: the whole texture), `Color`, `Type`
(`Simple` | `Sliced` | `Filled`), `PreserveAspect` (Simple, Filled: letterboxed inside the rect),
`FillCenter` (Sliced), `FillMethod` (`Horizontal` | `Vertical` | `Radial360`), `FillOrigin` (`Left` |
`Right` | `Top` | `Bottom`; horizontal fills use Left/Right, vertical Top/Bottom, radial starts at the
named edge), `FillAmount` (0–1), `FillClockwise`, `RaycastTarget`. Without a sprite or texture an image
is a solid rectangle. Geometry (`UIGeometry`, unit-tested): sliced images are up to nine quads whose
borders shrink proportionally when the rect is smaller than the borders; linear fills cut the quad and
its UVs; radial fills are drawn by the shader (per-instance fill parameters, a hard edge).

### 7.2 Text

A `TextRenderer` on an entity with a `RectTransform` is UI text: laid out inside its rect, drawn by its
canvas in paint order, never by the legacy screen-text pass. New fields (UI text only):
`VerticalAlignment` (`Top` | `Middle` | `Bottom`) and `Wrap` (word wrap at the rect width; words longer
than a line break between characters). `Alignment` aligns lines in the rect; `FontSize` is in canvas
units, so text scales with the canvas. `Space`, `Anchor` and `Offset` keep their meaning for text
without a `RectTransform`, so existing scenes render exactly as before. Layout happens at the final
pixel size (`FontSize × s`, snapped to pixels when the element is not rotated) through `TextLayout`
(which gains `MaxWidth` for wrapping).

### 7.3 Selectables (Button, Toggle, Slider)

Shared fields: `Interactable`, `TargetGraphic` (the image or text tinted; empty = the element's own),
`NormalColor`, `HighlightedColor`, `PressedColor`, `SelectedColor`, `DisabledColor`, `FadeDuration`
(seconds of unscaled time), `Navigation` (`Automatic` | `Horizontal` | `Vertical` | `Explicit` |
`None`), `SelectOnUp/Down/Left/Right` (Explicit). Visual state priority: Disabled, Pressed,
Highlighted (pointer over it), Selected (focused), Normal. The tint multiplies the target graphic's
own colour; outside Play the state is Normal (or Disabled), so the Game view shows the resting look.

### 7.4 Button

Click = press and release over the same button (or Submit while focused) → `Click`.

### 7.5 Toggle

`IsOn`, `Graphic` (shown while on: its alpha follows `IsOn`, faded in Play). A click or Submit flips
`IsOn` → `ValueChanged(isOn)`.

### 7.6 Slider

`Value`, `MinValue`, `MaxValue`, `WholeNumbers`, `Direction` (`LeftToRight` | `RightToLeft` |
`BottomToTop` | `TopToBottom`), `FillRect`, `HandleRect`. The fill's anchors along the axis become
`[0, t]` (from the start edge) and the handle's `[t, t]` with `t = (Value − Min) / (Max − Min)`
during resolution, so the bar is right in every mode; their other fields still apply. Dragging maps
the pointer onto the handle's parent rect (else the fill's parent, else the slider's own rect); arrow
keys/D-pad along the slider's axis change the value by a tenth of the range (1 for whole numbers),
across it they navigate. Values are clamped (and rounded) by the event system.

### 7.7 ScrollRect

`Content`, `Viewport` (empty = self), `Horizontal`, `Vertical`, `Inertia`, `DecelerationRate`,
`ScrollSensitivity`. Dragging (past a threshold, also when the press started on a button inside: that
press then never clicks) and the mouse wheel move the content's `AnchoredPosition`, clamped so the
content covers the viewport (aligned to the top-left when smaller). Methods get and set the normalized
position.

### 7.8 RectMask

Clips its subtree (drawing and hit-testing) to its rect inset by `Padding`, as the screen-space
bounding box of the rotated rect, intersected with outer masks. Clipping is per instance in the
shader, so masks never break batches.

## 8. Draw lists and batching

`UIDrawList::Build(scene, layout, visualStates)` turns the resolved elements into commands in paint
order: image quads (element-local canvas units, UV rect, colour after tint, texture handle, fill
parameters) and text runs (font, text, size, colour, rect, alignment, wrap). Hidden toggle graphics
and zero-alpha colours produce nothing.

Batch ordering (`UIDrawList::ComputeBatchOrder`, unit-tested) is Unity's canvas algorithm: in paint
order, each command gets `depth = max over earlier overlapping commands of (their depth + (same
texture ? 0 : 1))` (screen-space bounding boxes), then commands sort by (canvas, depth, texture,
paint order). Overlapping commands keep their relative order; non-overlapping ones group by texture.
A menu with one sprite sheet and one font draws in two or three batches.

## 9. Rendering

`Renderer2D` (owned by each `SceneRenderer`, `Renderer/Renderer2D.h`) has two pipelines from
`Melaphyre/shaders/2D`:

- `Sprite.hlsl`: instances `{ float4 Row0..2 (world 3×4), UVRect, Color }`, linear colour, HDR target
  with depth test (reversed Z, no write).
- `UI.hlsl`: instances `{ float4 Rect, UVRect, float2x3 affine as 2 float4, ClipRect, Color, Flags,
  Fill }`; flags select SDF text (atlas `.r`) or colour sampling and the radial fill. Screen mode maps
  pixels to NDC; world mode (the editor's Scene view) maps canvas units through a canvas-to-world matrix
  and the camera with the depth test on. Clipping discards outside `ClipRect`.

Per frame: `Prepare` (CPU: sprites from `RenderScene`, UI layout at `UIScreenSize`, else the viewport
size, text layout with a per-entity cache, batch ordering, instance arrays), `Upload` (in
`UploadFrameData`, before any render pass), `RenderSprites` (after the transparent pass), `RenderUI` (in
the overlay pass after legacy screen text, canvases in sort order). Binding sets are cached per texture
and dropped when the instance buffer grows or the texture is unused for 120 frames.
`SceneRendererOptions::UI` selects `Screen` (Game view, runtime: the layout stretched over the viewport;
the runtime lays out at its window's screen coordinates, the units of `Input.mousePosition`, so a HiDPI
back buffer magnifies the UI instead of moving it away from the pointer), `World` (Scene view: canvases
at the origin, 1 canvas unit = 0.01 world units) or `None`. A scene without a camera still draws its
screen canvases (on black), since the UI takes input for them. Batch ordering covers up to 1024 commands
per canvas; larger canvases keep their paint order. Values that would overflow (anchors, positions,
spacings, scales of 1e30 and more) are clamped or leave their element out of the layout.

## 10. Event system

`UISystem` (an `ISceneSystem` named "UI", order −200: before scripts; not in Simulate) owns a
`UIEventSystem`. Each frame in `OnUpdate`: resolve the layout at the host's screen size, then:

1. **Pointer.** Nothing while the host's cursor is locked (mouse look): hover ends, a press ends without
   a click, and the pointer counts again once it moves. Otherwise hit-test the mouse position: canvases from the highest sort order, elements in reverse
   paint order, inside the clip rect and the inverse-transformed rect; candidates are raycast-target
   images, selectables and scroll rects. The handler is the nearest selectable/scroll rect at or above
   the hit (events bubble like Unity's). Hover changes send `PointerExit`/`PointerEnter`. Left press:
   `PointerDown`, focus moves to the selectable, a slider jumps to the pointer and starts dragging.
   Moving past 10 pixels starts a drag on the nearest drag handler (slider or scroll rect); a drag on a
   different handler cancels the click. Release: `PointerUp`, then `Click` (button) or a flip (toggle)
   when released over the pressed element. The wheel scrolls the scroll rect under the pointer.
2. **Navigation.** Arrows, the D-pad and the left stick (threshold 0.5) move focus, with a 0.5 s repeat
   delay and 0.1 s repeat interval (unscaled time: pause menus work at `timeScale` 0). Submit: Enter,
   keypad Enter, Space, gamepad A. Cancel: Escape, gamepad B. With nothing focused, the first move or
   submit focuses the top canvas's `FirstSelected`, else its first interactable selectable. Explicit
   neighbours are used as set; automatic ones use Unity's search (from the current rect's edge point
   in the move direction, candidates in the same canvas whose centre lies ahead, score =
   dot / distance², best wins; `Horizontal`/`Vertical` restrict the axes).
3. **Transitions** run in `OnPostUpdate` (after scripts changed things): target state per selectable,
   colour faded over `FadeDuration`; focus on an element that became inactive, non-interactable or was
   destroyed is cleared.
4. **Values.** Slider values and toggle states are compared with the last ones the system saw every
   frame: any change (input, scripts, the editor) sends one `ValueChanged`; `SetValueWithoutNotify` /
   `SetIsOnWithoutNotify` update the record too.

Events are collected while processing and dispatched afterwards, in order, to the registered
`IUIEventHandler`s (the scripting bridge): each event goes to the handlers registered when its delivery
starts that are still registered at their turn, and each dispatch re-checks that the entity still
exists. Listeners may destroy elements (destruction waits for the end of the frame), add or remove
listeners (an added one hears the next event) and load scenes (after the frame).

Component methods answer from `UISystem::GetCurrentLayout()`: the layout as the scene is now, resolved
again only after a scene notification, the event system's own changes or `InvalidateLayout`.

## 11. Scripting

- Behaviour methods on the element's own scripts: `OnClick()`, `OnValueChanged(value)`, `OnSelect()`,
  `OnDeselect()`, `OnSubmit()`, `OnCancel()`, `OnPointerEnter()`, `OnPointerExit()`, `OnPointerDown()`,
  `OnPointerUp()`. `OnCancel` also reaches the focused element's ancestors (a menu panel can close).
- `UI` namespace: `focused` (get/set; only Buttons, Toggles and Sliders take the focus), `hovered`,
  `IsPointerOverUI()`, `AddListener(entity, event, fn)` → id (`fn(entity, value)`), `RemoveListener(id)`,
  factories `CreateCanvas(sortOrder?)`, `CreatePanel(parent)`, `CreateImage(parent, sprite?)`,
  `CreateText(parent, text?)`, `CreateButton(parent, text?)`, `CreateToggle(parent, text?, isOn?)`,
  `CreateSlider(parent, min?, max?, value?)`, `CreateScrollView(parent)`. Elements other than canvases
  need a canvas or UI element as parent (`UIFactory::CheckParent`). Names are set afterwards
  (`entity.name`). The events reach the behaviours first, then the listeners in the order they were
  added; a listener that raises an error is logged (an engine error) and removed; listeners of destroyed
  entities are dropped. `ScriptUIBridge` implements this as the `ScriptSystem`'s `IUIEventHandler`.
- Component methods: `RectTransform:GetScreenRect()`, `RectTransform:ContainsScreenPoint(p)`,
  `Canvas:GetScaleFactor()`, `Canvas:GetSize()`, `Slider:SetValueWithoutNotify(v)`,
  `Toggle:SetIsOnWithoutNotify(b)`, `ScrollRect:GetNormalizedPosition()`,
  `ScrollRect:SetNormalizedPosition(p)` (also RPC and C# through reflection).
- `Screen.fullScreen` (host service): the runtime switches the window, the editor and headless runs
  record the request.
- C#: plugins read and write every UI field and call the component methods through `ComponentProxy`
  (reflection); a managed `UI` class (focus, listeners, factories) is not built (Roadmap, Known gaps).

## 12. Editor

- Inspector (`Inspector/RectTransformDrawer`, maths in `Panels/Models/RectTransformModel`): the anchor
  preset grid (Shift = also the pivot, Alt = also the position), Pos X/Y + Width/Height per axis, or
  Left/Top/Right/Bottom when every target stretches along it, Anchor Min/Max and Pivot (changed keeping
  the rect), Rotation and Scale; values that depend on the parent are read at the Game view's
  resolution; position and size are read-only for children of layout groups. Every other UI component
  uses the generic drawers; the Transform card is hidden when every target is a UI element.
- Commands: `ui.create` (Canvas, Panel, Image, Text, Button, Toggle, Slider, ScrollView; without a
  parent the scene's first canvas, created when there is none), `ui.setAnchors` (a preset with
  `setPivot`/`setPosition`, or anchors and pivot, one axis or both, keeping the rect unless `keepRect`
  is false), `ui.setRect` (x, y, width, height, left, top, right, bottom), `ui.layout` (canvas scales
  and element rects at the Game view's or a given resolution). All but `ui.layout` are undoable; every
  Inspector edit goes through them or `component.setField`. `entity.create` has a `Sprite` preset.
- Menus (main Entity menu and Hierarchy): "2D Object ▸ Sprite" and "UI ▸ Canvas, Panel, Image, Text,
  Button, Toggle, Slider, Scroll View", plus the canvas-less screen and world text.
- Scene view: canvases drawn in world space (§9) at the Game view's resolution, with each canvas's
  screen outlined and the selected elements' rects in blue (`ui` option); a "2D" toggle (`mode2D`:
  orthographic, looking down −Z, every drag pans, the orientation gizmo hidden; turning it off gives the
  3D angle and projection back). Picking in the Scene view still uses the GPU ID buffer, which sprites
  and UI quads do not write: select them in the Hierarchy (Roadmap, Known gaps).
- Game view: the SceneRenderer lays out canvases at the Game view's resolution in every mode, so it
  shows screen UI correctly outside Play too.

## 13. Exported games and hosts

The runtime and the editor's Play mode set the UI host's screen size (Engine wires it to
`ScriptEngine::GetScreenSize`), so hit-testing and rendering use the same pixels as
`Input.mousePosition`. Sprites, sheets and built-in sprites need nothing special in exports (texture
sub-assets are in `AssetRegistry.yaml`).

## 14. Test plan

- Unit: rect resolution (every anchor combination, pivots, rotation, scale), canvas scale modes, layout
  groups (padding, spacing, alignment, control/expand, flexible, grid constraints), image geometry
  (slices, borders larger than the rect, fills, preserve aspect), batch ordering, text wrapping,
  navigation (automatic and explicit, modes, canvas restriction), event routing (hover, click, drag
  threshold, slider drag, scroll, submit/cancel, repeat timing), sprite import (Single, Grid, invalid
  settings), serialization and reflection of every component.
- GPU (validation on): sprite colour and position, flip, sorting, depth against meshes, batch counts for
  10,000 sprites (timed), UI images (simple, sliced, filled), text in rects, masks, canvases at several
  resolutions, Scene-view canvases.
- Lua: every binding and method; behaviour callbacks and listeners with injected input.
- FeatureTest: every component in the scene and every Lua member in a `UI` suite.
- Editor: the RectTransform model, the ui.* commands with undo and redo, the Inspector card in the UI
  harness, the Scene view's 2D mode.
- Sample: `Projects/UIDemo` (main menu, settings, HUD, pause menu, a 2D sprite scene) with its
  self-test scene in "Sample games" and CTest; Game-view screenshots at 1280 x 720, 3840 x 2160 and
  1024 x 768 in `Projects/UIDemo/Screenshots`.

## 15. Gaps

See `Docs/Roadmap.md` (Known gaps: "2D sprites", "UI", "UI events", "UI editing", "UI scripting").
