---
name: editor-ui
description: Change the Melaphyre editor's windowed UI (Melaphyre-Editor/src/UI, Panels, Inspector, Viewport) - add a panel, an inspector field widget, a shortcut, a menu item or a UI-only command, keep every edit on the command layer, test with the headless UI harness, check the look with editor.screenshot, and reproduce bugs reported from the window with real mouse input (Scripts/drive_window.py). Use whenever the editor's ImGui UI changes or someone reports that something in the editor does not work.
---

# Editor UI

Design: `Docs/Design/Editor.md` (layout, theme, panels, shortcuts, test plan). Contract:
`Docs/Architecture.md` §4.14 ("As built"). Commands: the `editor-control` skill.

## Rules

1. **Every change to project, scene, asset or settings state is a command.** Panels never write to the
   `Scene`, components, asset files or project settings. They call `EditorUI::Enqueue(name, params,
   mergeKey)` (runs after every panel drew, in order) or `Execute`/`Run` (selection, view state; at once).
   A missing operation means a missing command: add it (`Commands/Builtin/*Commands.cpp`, schema, docs,
   tests) instead of writing state from the UI.
2. Continuous widgets (drags, colour pickers, gizmo drags) use one merge session per activation:
   `key = ui.BeginMergeSession()` on activation, pass `key` with every enqueued edit, `ui.EndMergeSession(key)`
   on deactivation (or send one command when the gesture ends, as Project Settings does, and only when
   the value really changed). One drag = one undo entry. `FieldDrawer` does this, and its ImGui drag
   widgets also revert on Escape, which then leaves no entry; ImGuizmo drags have no Escape revert.
   Call `FieldDrawer::EndFrame()` after drawing so sessions of widgets that went away end.
   Number fields behave like Unity's: a click without moving types into a drag field (the value selected;
   Enter, Tab or a click elsewhere applies, Escape cancels; `EditorUI::ConfigureImGui` sets
   `io.ConfigDragClickToInputText` for the editor's context). Use `Widgets::SliderField` for value sliders
   (slider plus number; pass `ImGuiSliderFlags_AlwaysClamp` when typed numbers must stay in the slider's
   range) and `Widgets::InputNumber` for float text fields (applied on Enter, Tab or focus loss, only when
   something was typed); never `EnterReturnsTrue` on a number, which drops Tab and focus-loss edits.
   FieldDrawer's mixed number and text fields ignore Enter without typing (`Widgets::TrackTyping`, called
   after the widget every frame). A typed number arrives as one change (one undo entry). A text field must still be drawn in the frame its typing ends, or the text is lost: keep its target
   for that frame (the Inspector's `m_TypingTarget`) or commit what was typed yourself.
3. Pure view state (tools, snapping, camera, open windows, filters) lives in `EditorState` (per project,
   `Library/EditorState.yaml`) or `EditorPreferences` (per user); never undoable.
4. Logic goes into a model with unit tests (`Panels/Models/*`, `Viewport/GizmoMath`, `EditorCamera`);
   the panel only draws it.
5. Style: tokens from `UI/Theme.h` (no literal colours), icons from `UI/Icons.h` (never the ASCII-mapped
   `ICON_FA_PLUS`), widgets from `UI/Widgets.h`, sizes multiplied by `ImGui::GetStyle().FontScaleDpi`.
6. Windows get a fixed ID: `EditorPanel(ui, "MyPanel", "My Panel", Icons::...)` builds `"<icon>  My
   Panel###MyPanel"`; layouts and the ini only see the ID.
7. Widgets that show a changing target (the inspected entity or asset) live under `PushID` of the target:
   ImGui applies a text field's typed buffer to whichever item has its ID in the next frame.
8. `OnNotDrawn()` runs on every frame the panel is not drawn (closed, collapsed, a hidden tab): end
   drags, merge sessions, held (throttled) commands, input ownership and cursor captures there.
9. Cursor capture goes through `EditorUI::SetCursorCapture(client, captured)` (Scene camera, game lock),
   never `IEditorUiHost::SetCursorCaptured` directly; the viewport service owns the Scene view options and
   the Game resolution (panels read them from it and write only what the user changed).

## Add a panel

1. `Panels/MyPanel.h/.cpp`: `class MyPanel final : public EditorPanel` with `OnDraw()`; override
   `GetWindowFlags()`/`HasPadding()` for viewports. Read state through `GetUI().GetEditor()`; submit edits
   with `GetUI().Enqueue(...)`.
2. Register it in `EditorUI::EditorUI` (`m_Panels.push_back(CreateScope<MyPanel>(*this))`), add a Window
   menu item, and add its ID to `GetEditorWindowIds()` (`Editor/EditorUiService.cpp`) so
   `editor.openWindow` reaches it; regenerate `Docs/EditorCommands.md`.
   A panel that no layout preset docks opens floating: override `GetDefaultFloatingSize()` (its first
   size, cascaded from the centre; the layout ini keeps where the user moves it) and
   `GetMinimumFloatingSize()` (the smallest size that shows its contents), in unscaled pixels. Without
   them it opens at ImGui's (60, 60), auto-fitted, which is tiny for panels with child regions.
3. Shortcuts that only apply inside it: a `ShortcutScope` value and `GetUI().GetShortcuts().ProcessScope(...)`
   called from the panel's own window (not a child window: focus routing would miss it).
4. Test it with the harness (`Editor/EditorUiHarness.h`; cases in `EditorUiTests.cpp`, `EditorShellTests.cpp`,
   `EditorPanelTests.cpp`, `EditorViewportUiTests.cpp`): open it, `SweepMouse()` over it (ImGui only
   reports ID conflicts for the item under the mouse) and add interaction cases.

## Add an inspector field widget

`Inspector/FieldDrawer` draws every `ValueType` from reflection metadata (`FieldInfo`: type, range,
step, enum names, asset filter, flags) and returns a `FieldEdit { Pointer, Value, MergeKey }` (wire JSON,
`ValueJson` conventions). Callers turn it into `component.setField` (pointer `Field/1` for one axis),
`lua.setProperty` or `material.set`. For a new value type: add a `Draw<Type>` branch in `DrawValue`, use
`MixedScope` for multi-selection, `TrackSession()` after continuous widgets, and test it through the
harness (see the float drag case). Prefer reflection metadata over per-component code.
A widget that opens a popup people leave open while they work elsewhere (the colour picker) calls
`EditorUI::SetClickThroughPopup(id)` in every frame it is open: ImGui spends a press outside a popup on
closing it, so the first drag or click after it did nothing. Push `ImGuiItemFlags_LiveEditOnInputScalar` for
its fields: the popup closes before it draws again, so a typed number must apply as it is typed. Then
Escape re-applies the text from before the typing, rounded: restore the exact value yourself, per field, as
`FieldDrawer::DrawColor` does.
A widget too wide for the value column can take a row of its own across both columns
(`Widgets::BeginFullRow` / `EndFullRow`, only for the row's own value: vectors do it when their numbers
would be cut, `InspectorModel::GetVectorFieldLayout`); check values like -1234.567 at the default
Inspector width.

## Drag and drop

- Payloads hold IDs only (`UI/DragDropPayloads.h`); targets accept with `AcceptBeforeDelivery |
  AcceptNoDrawDefaultRect`, draw their own marker (accent when the drop does something, `Theme::Error` when it
  is refused) and act only on `payload->IsDelivery()`. A refused drop does nothing on release: no command, no
  undo entry, no notification.
- What dropping **assets** does is `Panels/Models/AssetDropModel` (Docs/Design/Editor.md §14.1), shared by the
  Scene view and the Hierarchy: describe the target (`DescribeEntity`, `FindAnimatorEntity`, slot under the
  cursor) and the context, `Plan`, then `ui.SetDropFeedback(plan)` while hovering and `ui.EnqueueDrop(plan)`
  on delivery (one command, or one atomic `editor.batch`: one undo entry). A new kind of drop goes into the
  model with a pure test in `EditorModelTests.cpp`, never into one panel.
- The label by the cursor: targets call `EditorUI::SetDropFeedback` each frame they are hovered, drag sources
  call `EditorUI::DrawDropFeedback()` inside `BeginDragDropSource` (the Project browser, a model's Contents
  in the Inspector, Hierarchy rows). Never `SetTooltip` from a target: a source drawn later in the frame
  replaces that tooltip.
- A plain press on a Hierarchy row or a Project browser entry is decided on release, selected or not: a press
  that selects at once collapses a multi-selection before a drag can carry it, and swaps the Inspector away from
  the entity whose field the drag is heading for. Test drags onto Inspector fields with the target entity
  selected and the Inspector unlocked, as people do (`AssetDropUiTests.cpp`).
- Scene view drops find the entity under the cursor with asynchronous picks (`RequestPickResult`, a frame or
  two late, through `Panels/Models/HoverPick`); on release they use that answer when it is of the release
  point and the current scene, camera and game frame (what the label and the preview showed), else pick
  there in the view as shown (`PickAsShown`, blocking, with the preview). In edit mode keep terms that change
  every frame without end (a playing animation preview) out of the hover's version: it would pick again
  every frame for as long as that runs. Play mode shows no preview and counts its game frame; a camera
  glide's quarter second is fine. The
  material preview is render-only state in the viewport service (`SetMaterialPreview`), ended in
  `OnNotDrawn` and whenever no payload hovers the view.
- Tests drive real drags: press on a Project browser tile (`GetEntryRect`) or an Inspector row, move in steps,
  read `GetDropFeedback()` while holding, release (with modifiers) or press Escape (`AssetDropUiTests.cpp`'s
  `HeldDrag`). GPU tests wait for picks with `gpu.GetDevice().WaitIdle()` between frames, in bounded loops.

## Add a shortcut or menu item

`EditorUI::RegisterShortcuts`: `add("Family/Action", "Display Name", scopes, { ImGuiMod_Ctrl | ImGuiKey_X },
[this] { ... })`. Global actions route with `RouteGlobal` (Play, Pause and Step add `OverFocused` so they
work over the Game view); panel scopes with `RouteFocused`. Menus show `m_Shortcuts.GetLabel(id)`. Users
rebind in Preferences > Keys (saved as text: "Ctrl+Shift+Z"; only keys `ShortcutRegistry::IsBindableKey`
names). A harness case checks that the editor's own table has no conflicting chords. Global shortcuts do
not run while a modal popup is open or a chord is being captured.

A menu item must never silently do nothing. An item whose action is already done (a component every
selected entity has) is shown checked and disabled with a tooltip that says why
(`InspectorModel::HasEverywhere`, which stops at the first target without it, through `ComponentPresenceCache`:
refreshed by the targets, the state and undo versions, or after half a second; a click that finds nothing
left to add queues nothing and refreshes it; the counts of `GetComponentPresence`/`GetPresenceTooltip` only
for the hovered item); commands get the targets they change,
with `ifMissing` so one that changed before the queue ran does not fail the rest. Work that loads assets
(a model's clips) belongs in the command, which runs between frames, never in a panel's draw. Every Create menu lists
`ProjectBrowserModel::GetCreateKinds()`: a new kind of asset goes there (and into `asset.create`), never
into one menu only. One user action that needs several commands is one undo entry: an atomic
`editor.batch` (pass names from files or entities through `JsonUtils::EscapeBatchReferences`, or a `${` in
them reads as a reference; the Animator's Create Controller does this) or one merge session
(`BeginMergeSession`, as Scene view drops do).

## Test

- Pure models: `EditorModelTests.cpp`, `EditorCameraTests.cpp` (no ImGui, no GPU).
- UI harness (`Editor/EditorUiHarness.h`): an ImGui context of 1600 x 900 without a window, the real
  fonts, a null texture backend, optionally a GPU-less `EditorViewportService`; inject input with `Click`,
  `RightClick`, `DoubleClick`, `Drag`, `PressKey`, `TypeText` over frames. Each frame fails on an ImGui ID
  conflict, which ImGui only detects for the hovered item: `SweepMouse()` moves the mouse over the
  display. Panels expose small test hooks (for example `HierarchyPanel::GetRowRect`).
- Harness timing: two presses at the same point within 0.30 s (18 frames) are a double-click; a new
  auto-sized window (a toast) moves after its first frame, so read its rectangles a frame later; tabs that
  share a dock node with another panel may be hidden: `Focus()` them first.
- Main menu items: `EditorUI::GetMenuItem("Component/Animation/Animator")` gives the rectangle, whether
  it was enabled and checked, and its tooltip (the Assets and Component menus only, items of open menus
  drawn in the last frame; record more with `RecordMenuItem` when a test needs them). A Component item's
  tooltip is worked out only once the mouse rested on it: move there and wait about 30 frames
  (`HoveredTooltip`). Click "Component", then the submenu, then the item (`EditorMenuUiTests.cpp`). An
  active text field takes the first Escape, so closing a popup from its search field takes two presses.
- Commands the UI uses: through the registry (`EditorFixture`), with undo/redo.
- GPU: `ViewportCommandTests.cpp` (`TEST_SUITE("GPU")`, `--test-suite=GPU`) renders through
  `EditorViewportService`.
- After adding or changing a command: `Melaphyre-Editor --dump-commands-md Docs/EditorCommands.md`.

## Look at it

```sh
build/windows-msvc/bin/Debug/Melaphyre-Editor --new-project build/ui-sample/Demo   # windowed
python Scripts/melaphyre.py call editor.screenshot path=Screenshots/ui.png returnData=false --project build/ui-sample/Demo --no-start
```

Then open the PNG (agents: the Read tool). `editor.screenshot` re-renders the last frame offscreen
(`ImGuiLayer::CaptureLastFrame`), so it shows exactly what the window showed, popups included. Drive the
UI state with commands (`editor.select`, `editor.openWindow`, `editor.setLayout`, `view.setOptions`,
`play.start`) between captures. Compare against Unity 6's dark skin: muted greys, one accent colour,
compact rows, no debug-looking widgets.

## Use it like a person (reported bugs)

A harness test starts from the state the test sets up; a person's session does not (the colour picker was
still open, the dragged asset was not the selected thing, the list was empty). When someone reports that
something in the editor "does nothing", repeat their steps in the real window first, on a copy of their
project, with `Scripts/drive_window.py` (Windows; real mouse and keyboard input through `SendInput`):

```sh
cp -r "<their project>" build/ui-sample/Repro && rm -f build/ui-sample/Repro/Library/EditorLock
build/windows-msvc/bin/Release/Melaphyre-Editor --project build/ui-sample/Repro &
python Scripts/melaphyre.py call editor.screenshot path=Screenshots/1.png returnData=false --project build/ui-sample/Repro --no-start
python Scripts/drive_window.py --project build/ui-sample/Repro "click 265 540" "drag 265 540 800 310"
python Scripts/melaphyre.py call component.get entity=Cube component=MeshRenderer --project build/ui-sample/Repro --no-start
python Scripts/melaphyre.py call editor.quit save=none force=true --project build/ui-sample/Repro --no-start
```

- Coordinates are the screenshot's pixels (the window's client area): read the PNG, pick the points, act,
  capture again. Steps: `click`, `dclick`, `rclick`, `drag`, `m X Y [steps]`, `d`/`u`, `k ENTER`, `kd CTRL`/`ku CTRL`,
  `t text`, `w ms` (the file's header lists them). `--keep-held` leaves the button down so a screenshot
  shows a drag in flight (its label and preview); finish with a second call that starts with `u`.
- The real cursor moves for a few seconds per call, and presses are refused unless the editor's window is in
  front and under the cursor. Set the scene up with commands (`entity.create`, `editor.openWindow`), do only
  the reported gesture with the mouse, and read the result back with commands, never from the picture alone.
- Run the same steps on the build that has the bug and on the fix: the first must fail the way the report
  says. Then write the harness test from the state that made it fail (a regression test must fail without
  the fix).
- In Git Bash an entity path such as `/Casual/Body` is rewritten to a Windows path: use names or ids.

## Telling people what their setup will do

A setup the engine accepts and that is rarely meant (a Rigidbody without a collider falls through the
floor) must be said where the person looks while setting it up: the component's card. The Inspector draws
`GetPhysicsSetupNotes(entity)` under each card's header (`InspectorPanel::DrawSetupNotes`,
`GetShownSetupNotes()` for tests). Add a rule there (engine side, next to the code that decides it, with a
test against the simulation) rather than a special case in the panel. The Scene view outlines the
selection's colliders (`ColliderGizmos::AddSelection`); bool vectors draw as X, Y and Z checkboxes
(`FieldPresentation::AxisToggles`, rectangles `Rigidbody/FreezeRotation/Y`).
