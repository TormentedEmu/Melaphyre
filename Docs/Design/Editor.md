# Editor design: Unity 6-style editor on Dear ImGui

Status: implementation-ready design for Phase 4 (editor UI) and the editor half of Phase 3 (command
layer core, undo/redo). Module: `Melaphyre-Editor`. Companion document:
[RemoteControl.md](RemoteControl.md) (command catalogue, JSON-RPC, headless editor, CLI, MCP).
Binding contracts: [Architecture.md](../Architecture.md) §4.14 and §4.15, [AGENTS.md](../../AGENTS.md).

Verification legend used throughout:

- **[V]** verified on 2026-12-04 against the vendored sources, by a throwaway MSVC 14.52 build in
  `build/research/editor/` (deleted afterwards), or by a live request to the public service.
- **[U]** not verified; the implementer must confirm before relying on it.

---

## 0. Decisions at a glance

| Topic | Decision |
|-------|----------|
| UI toolkit | Dear ImGui 1.93.1 docking branch, ImGuizmo master, Font Awesome 6 via IconFontCppHeaders. No multi-viewport (Architecture §1 non-goal). |
| Mutation rule | Every change to project, scene, asset or editor-session state goes through the `CommandRegistry`. Panels **enqueue** scene/asset commands; the queue is flushed once per frame after all panels drew. Selection changes execute immediately (they never invalidate iteration). |
| Undo/redo | Snapshot transactions: reflection `Value` snapshots of touched entities, byte snapshots or a disk stash for asset files, settings snapshots. Merge keys coalesce continuous drags. Entries whose before == after are dropped. A separate stack exists in play mode and is discarded on Stop. |
| Gizmos | `ImGuizmo::Manipulate` fed with a **separate conventional projection** (right-handed, depth 0..1, finite far, +Y up). The engine's reversed-Z projection breaks ImGuizmo's behind-camera culling and ray picking **[V]**. Orientation widget is our own (no `ViewManipulate`). |
| Fonts | Inter 14 px (Regular, SemiBold), JetBrains Mono 13 px for the console, Font Awesome 6 Solid merged into each with `GlyphExcludeRanges` on the text font. Inter 4.1 has 745 Private Use Area glyphs that otherwise shadow icons **[V]**. |
| Layout | `DockSpaceOverViewport` below a menu bar, a toolbar side bar and a status bar side bar. Default layout built with `DockBuilder*` **[V]**. Current layout persisted per project in `Library/EditorLayout.ini`; named layouts stored as our own YAML tree description. |
| File dialogs | ImGui modal built on `std::filesystem`, listing on a worker thread. No OS dialogs. |
| Poly Haven | Public API v1 (`api.polyhaven.com`) **[V]**, thumbnails from the CDN with `format=jpg` because the API hands out WebP URLs and stb_image has no WebP decoder **[V]**. HTTPS via a new Platform `Http` service. |
| Tests | Pure models (hierarchy, project browser, console, gizmo math, camera, undo) tested without ImGui; panels tested in a headless ImGui context with a null texture backend and injected input; GPU tests for picking and gizmo drags. |

---

## 1. Vendored versions and verified facts

| Library | Version (vendor/README.md) | Facts this design relies on |
|---------|----------------------------|-----------------------------|
| Dear ImGui | 1.93.1-docking (`IMGUI_VERSION_NUM 19310`), commit `144727fad6de` | Dynamic fonts: `PushFont(font, size)` needs a size; `ImFontConfig::GlyphExcludeRanges`; font data must outlive the atlas since 1.92 **[V]**. `ImGuiItemFlags_MixedValue` (1.93.0), `ImGuiItemFlags_LiveEditOnInputText` (default on) and `..._LiveEditOnInputScalar` (default **off** since 1.92.9) **[V]**. Drags/sliders can be cancelled with right-click or Escape and revert to the initial value (1.93.0) **[V]**. `BeginPopupContextItem()` default flags are `0` = right button (1.92.6) **[V]**. `"###"` IDs hash identically to the suffix (1.92.6) **[V]**. `ImDrawList::AddRect(p0, p1, col, rounding, thickness, flags)` argument order (1.92.8) and the 1.93.0 stroke rules **[V]**. Drag-drop payload type ≤ 32 characters, `_` prefix reserved, Escape cancels a drag **[V]**. |
| ImGuizmo | master `5b473bc30438` (header banner "v1.92.5 WIP", history "2026/05/03 v1.9") | See §15.4: projection handling, `CanActivate()`, hover test, `IsOver()` latency, `ComputeMouseRay()` **[V]**. Compiles with `IMGUI_DISABLE_OBSOLETE_FUNCTIONS` **[V]**. |
| IconFontCppHeaders | `210b5a399a64`, `IconsFontAwesome6.h` | `ICON_MIN_FA 0xe005`, `ICON_MAX_16_FA 0xf8ff` (fits 16-bit `ImWchar`) **[V]**. Some macros map to ASCII (`ICON_FA_PLUS` is `"+"`, `ICON_FA_EXCLAMATION` is `"!"`, letters and digits) and therefore render with the text font **[V]**. |
| Font Awesome Free | 6.7.2 Solid (`fa-solid-900.ttf`) | 1,976 code points, 1,435 in the Private Use Area **[V]**. |
| Inter | 4.1 (Regular, Medium, SemiBold, Bold) | 2,852 code points, **745 in U+E000–U+F8FF** (overlaps Font Awesome) **[V]**. Has ⌘ (U+2318) and ⇧ (U+21E7) **[V]**. |
| JetBrains Mono | 2.304 Regular | 7 PUA code points (U+E0A0–U+E0B3, powerline) **[V]**. |
| GLFW | 3.5.1 | `glfwGetWindowContentScale`, `glfwSetDropCallback`, `GLFW_CURSOR_DISABLED`, `GLFW_CURSOR_CAPTURED`, `GLFW_RAW_MOUSE_MOTION` exist **[V]**. |
| stb_image / stb_image_write | 2.34 / 1.19 | JPEG baseline and progressive, PNG, HDR; **no WebP**. `stbi_write_jpg_to_func(func, ctx, w, h, comp, data, quality)`: the usage comment in the header lists `quality` before `data`, the declaration does not **[V]**. |
| nlohmann/json | 3.12.0 | Used by the command layer; see RemoteControl.md §3 for the pitfalls verified there. |

---

## 2. Principles

1. **Every mutation goes through the command layer.** Panels never write to the `Scene`, components,
   asset files, `.meta` files or project settings directly. They read state and submit commands
   (§5). This is what makes undo complete and what makes the UI and AI agents equivalent.
2. **Editor state is separate from ImGui.** `EditorContext` (selection, play state, undo, scene
   camera, tasks, preferences) has no ImGui dependency, so the headless editor and the tests use
   it without a window.
3. **Panels are thin.** Each panel owns a pure, unit-testable *model* (rows, filters, sort orders,
   hit tests) and an ImGui *view*. Logic lives in the model.
4. **Main thread only** for scene, editor, ImGui and command execution (AGENTS.md "Threads").
   Workers (thumbnails, downloads, directory listing, export) never touch editor state; they hand
   results back through `Application::SubmitToMainThread` or the task manager.
5. **No OS dependencies in the editor.** File dialogs are ImGui; opening URLs, revealing files and
   HTTPS go through `Melaphyre/Core/Platform.h` services implemented under `src/Platform/`.
6. **Robust to bad input.** Missing assets, malformed files, script errors and invalid remote
   parameters produce log entries and notifications, never assertions or crashes.

---

## 3. Source layout (`Melaphyre-Editor/src`)

All types live in namespace `Melaphyre`. Paths are rooted at `src/` and are case-exact.

```text
EditorApp.cpp                       entry point: argument parsing, CreateApplication()
EditorApplication.h/.cpp            Application subclass; pushes EditorLayer or HeadlessEditorLayer
EditorLayer.h/.cpp                  GUI frame orchestration: host window, menus, toolbar, status bar, panels
HeadlessEditorLayer.h/.cpp          headless loop: RPC pump, batch runner, offscreen views (RemoteControl.md §7)
EditorContext.h/.cpp                editor state and services shared by GUI, headless mode and commands
PlayMode/PlayModeController.h/.cpp  Edit/Play/Pause/Simulate state machine (§8)
Selection/EditorSelection.h/.cpp    global selection (entities or assets), active item, ping
Commands/                           CommandRegistry, CommandQueue, CommandContext, JsonSchema, refs (§5)
Commands/Builtin/*.cpp              one file per command family (RemoteControl.md §5)
Undo/UndoSystem.h/.cpp              edit and play stacks, merging, dirty tracking (§6)
Undo/UndoTransaction.h/.cpp         touch/capture/commit/rollback
Undo/Snapshots.h/.cpp               EntitySnapshot, AssetSnapshot, SettingsSnapshot, stash
Commands/SceneMutator.h/.cpp        the only code that mutates scenes for commands (auto-touches the transaction)
UI/Theme.h/.cpp                     palette tokens, ImGuiStyle construction, DPI scaling (§9)
UI/EditorFonts.h/.cpp               font loading and roles (§9.4)
UI/Icons.h                          semantic icon aliases over IconsFontAwesome6.h
UI/Widgets.h/.cpp                   ObjectField, SearchField, ToggleButton, ToolbarButton, LabeledRow
UI/DragDropPayloads.h/.cpp          payload type names and encode/decode (§14)
UI/ShortcutRegistry.h/.cpp          actions, chords, scopes, persistence (§17)
UI/LayoutManager.h/.cpp             default layout, presets, capture/apply, ini persistence (§10)
UI/FileDialog.h/.cpp                ImGui file dialog (§18)
UI/NotificationCenter.h/.cpp        toasts (§19)
UI/ModalPrompts.h/.cpp              "save changes?" and confirmation prompts
Panels/HierarchyPanel.h/.cpp        + Panels/Models/HierarchyModel.h/.cpp
Panels/InspectorPanel.h/.cpp        + Inspector/ (FieldDrawers, ComponentCard, AddComponentPopup, AssetInspectors/*)
Panels/ProjectBrowserPanel.h/.cpp   + Panels/Models/ProjectBrowserModel.h/.cpp
Panels/ConsolePanel.h/.cpp          + Panels/Models/ConsoleModel.h/.cpp
Panels/SceneViewPanel.h/.cpp        + Viewport/ (EditorCamera, SceneGizmo, TransformGizmo, GizmoMath, Picking)
Panels/GameViewPanel.h/.cpp         + Viewport/GameViewInputRouter.h/.cpp
Panels/LightingPanel.h/.cpp
Panels/ProjectSettingsPanel.h/.cpp
Panels/BuildPanel.h/.cpp
Panels/PolyHavenPanel.h/.cpp        + PolyHaven/PolyHavenClient.h/.cpp, PolyHaven/PolyHavenCatalog.h/.cpp
Panels/PreferencesPanel.h/.cpp      + Preferences/EditorPreferences.h/.cpp
Panels/UndoHistoryPanel.h/.cpp
Panels/ProjectLauncherPanel.h/.cpp  shown when no project is open
Panels/StatusBar.h/.cpp
Thumbnails/ThumbnailCache.h/.cpp
Tasks/EditorTaskManager.h/.cpp
State/EditorStateStore.h/.cpp       Library/EditorState.yaml
Remote/                             RpcServer and friends (RemoteControl.md §6)
Export/                             build.export implementation (Architecture §4.16)
```

`Melaphyre-EditorLib` contains everything except `EditorApp.cpp`, so `Melaphyre-Tests` links it.

---

## 4. Runtime structure, frame order and threading

### 4.1 Objects

```cpp
namespace Melaphyre {

	struct EditorContextSpecification
	{
		bool Headless = false;
		bool EnableGpu = true;                       // false with --no-gpu or when no Vulkan device exists
		std::filesystem::path PreferencesFile;       // <user data>/Melaphyre/Preferences.yaml
	};

	class EditorContext
	{
	public:
		explicit EditorContext(const EditorContextSpecification& specification);
		~EditorContext();

		Result<void> OpenProject(const std::filesystem::path& projectDirectory);
		Result<void> CreateProject(const std::filesystem::path& projectDirectory, const ProjectTemplate& projectTemplate);
		void CloseProject();
		bool HasProject() const { return m_Project != nullptr; }

		Scene& GetActiveScene();                     // runtime scene while playing or simulating
		Scene& GetEditScene();
		CommandRegistry& GetCommands() { return *m_Commands; }
		CommandQueue& GetCommandQueue() { return *m_CommandQueue; }
		UndoSystem& GetUndo() { return *m_Undo; }
		EditorSelection& GetSelection() { return *m_Selection; }
		PlayModeController& GetPlayMode() { return *m_PlayMode; }
		EditorCamera& GetSceneCamera() { return *m_SceneCamera; }
		EditorTaskManager& GetTasks() { return *m_Tasks; }
		NotificationCenter& GetNotifications() { return *m_Notifications; }
		ViewportService& GetViewports() { return *m_Viewports; }   // offscreen Scene/Game renderers
		EditorPreferences& GetPreferences() { return *m_Preferences; }
		EditorStateStore& GetStateStore() { return *m_StateStore; }
		bool IsHeadless() const { return m_Specification.Headless; }

		void Update(Timestep ts);                    // play mode, hot reload, tasks, recovery autosave
	private:
		EditorContextSpecification m_Specification;
		Ref<Project> m_Project;
		Scope<CommandRegistry> m_Commands;
		Scope<CommandQueue> m_CommandQueue;
		Scope<UndoSystem> m_Undo;
		Scope<EditorSelection> m_Selection;
		Scope<PlayModeController> m_PlayMode;
		Scope<EditorCamera> m_SceneCamera;
		Scope<EditorTaskManager> m_Tasks;
		Scope<NotificationCenter> m_Notifications;
		Scope<ViewportService> m_Viewports;
		Scope<EditorPreferences> m_Preferences;
		Scope<EditorStateStore> m_StateStore;
	};

}
```

`EditorLayer` (GUI) and `HeadlessEditorLayer` each own an `EditorContext` and an `RpcServer`.

### 4.2 GUI frame order

1. Events (`EditorLayer::OnEvent`): window close (routes through the unsaved-changes prompt),
   content-scale change (rebuild style and fonts, §9.5), file drops (`asset.import` into the Project
   browser's current folder), and, while the Game view owns input, forwarding to `Input` (§16.2).
2. `EditorLayer::OnUpdate(ts)`:
   1. `RpcServer::Pump(budget = 4 ms)`: remote commands run here, between frames.
   2. `EditorTaskManager::Update()`: deliver completions (may enqueue commands).
   3. `EditorContext::Update(ts)`: play-mode tick or `Scene::OnUpdateEditor`, asset hot reload,
      recovery autosave, notification timers.
   4. Flush the command queue (commands enqueued by task completions).
   5. Render viewports at the sizes recorded last frame: Scene view, Game view, camera preview,
      material previews, and at most two thumbnail renders.
3. `ImGuiLayer::Begin()`, then `ImGuizmo::BeginFrame()` (must follow `NewFrame()`, see §15.4).
4. `EditorLayer::OnImGuiRender()`:
   1. Host: main menu bar, toolbar side bar, status bar side bar, `DockSpaceOverViewport` (§10.1).
   2. Default layout build or preset switch when requested (§10.2).
   3. Global shortcuts (§17).
   4. Panels; each may enqueue commands and process its scoped shortcuts inside its `Begin/End`.
   5. Modal prompts, file dialog, popups, notifications.
   6. `CommandQueue::Flush()`: executes this frame's UI commands in submission order.
5. `ImGuiLayer::End()` renders and presents.

The one-frame delay between a UI edit and its visible effect is invisible at interactive rates and
removes every "entity destroyed while iterating" hazard.

### 4.3 Threads

| Thread | Work | Hand-off |
|--------|------|----------|
| Main | events, scene, scripts, commands, ImGui, render submission | — |
| Task workers (`min(4, hardware_concurrency / 2)` `std::jthread`s) | thumbnail CPU decode, HTTP requests and downloads, directory listing, export copying | `EditorTaskManager` completion queue, `Application::SubmitToMainThread` |
| RPC acceptor + 2 per connection | socket I/O only | inbound/outbound queues (RemoteControl.md §6.6) |
| Asset file watcher (Asset module) | change notifications | queue drained on the main thread |
| Jolt, miniaudio | their own | Architecture §4.9/§4.10 |

ImGui and its font atlas are main-thread only: since 1.92, `CalcTextSize()` may load glyphs and is
not thread-safe **[V]** (CHANGELOG 1.92.0 "Thread Safety").

---

## 5. Command layer, editor side

The command catalogue, schemas and wire protocol are in RemoteControl.md. This section defines the
core types and how the UI uses them.

### 5.1 Core types

```cpp
namespace Melaphyre {

	using Json = nlohmann::ordered_json;   // insertion-ordered keys: reflection order, readable docs

	enum class CommandSource { UI = 0, Remote, Batch, Plugin, Script, Test };

	struct CommandOptions
	{
		CommandSource Source = CommandSource::UI;
		std::string MergeKey;      // non-empty: coalesce with the open undo entry of the same key (§6.4)
		std::string UndoName;      // overrides the spec's title in the undo history
	};

	class CommandRegistry
	{
	public:
		void Register(CommandSpec specification, CommandHandler handler);   // asserts on invalid or duplicate names (programmer error)
		bool Unregister(std::string_view name);                             // C# plugin hot reload
		const CommandSpec* Find(std::string_view name) const;
		std::vector<const CommandSpec*> GetCommands() const;                // sorted by name
		uint64_t GetVersion() const { return m_Version; }                   // bumps on register/unregister

		// Synchronous dispatch on the main thread. Async commands return CommandResult::Pending.
		CommandResult Execute(std::string_view name, const Json& params, const CommandOptions& options = {});
	private:
		std::vector<CommandEntry> m_Commands;      // sorted; binary search by name
		uint64_t m_Version = 0;
	};

	class CommandQueue
	{
	public:
		void Enqueue(std::string name, Json params, CommandOptions options = {});
		void Flush(CommandRegistry& registry);   // executes in order; failures are logged and notified
	};

}
```

`CommandSpec`, `CommandHandler`, `CommandResult`, `CommandError` and the schema builder are
specified in RemoteControl.md §2.

### 5.2 Dispatch pipeline (shared by UI, RPC, batch, plugins, tests)

1. Look up the spec (unknown: error with "did you mean" suggestions).
2. Validate `params` against the spec's schema.
3. Check preconditions: project open, play-mode policy, exclusivity (build, project switch).
4. If the spec is `Undoable` and no transaction is open, open one (nested calls join the outer one).
5. Run the handler. Handlers mutate only through `SceneMutator` and the asset/settings helpers,
   which touch the transaction *before* mutating.
6. Failure: roll the transaction back (restores every touched object), return the error.
7. Success: commit (capture after-snapshots, drop no-ops, push or merge), bump dirty state, raise
   change events, log remote commands (`[rpc] entity.create`, Info for mutating commands, Debug for
   read-only ones), return the result.

### 5.3 How panels submit edits

Scene and asset mutations from panels are **enqueued**. Selection changes call `Execute` directly.
Continuous widgets use a merge key that lives for one activation of the widget:

```cpp
// Inside the inspector's float drawer.
float value = currentValue;
ImGui::DragFloat("##Intensity", &value, step, min, max, "%.3f", ImGuiSliderFlags_AlwaysClamp);
if (ImGui::IsItemActivated())
	m_DragSession = m_Editor.GetUndo().BeginMergeSession();        // unique key, e.g. "ui:17"
if (ImGui::IsItemEdited())
	m_Editor.GetCommandQueue().Enqueue("component.set",
		Json{ { "entities", EntityRefsOf(m_Targets) }, { "component", "Light" }, { "values", { { "Intensity", value } } } },
		CommandOptions{ .MergeKey = m_DragSession.GetKey() });
if (ImGui::IsItemDeactivated())
	m_DragSession.Close();                                          // later edits open a new undo entry
```

Notes for ImGui 1.93.1:

- A drag cancelled with right-click or Escape writes the initial value back and reports an edit
  **[V]** (1.93.0). The enqueued `component.set` restores the original value inside the same merge
  session; on close the entry has before == after and is dropped (§6.4). No special casing.
- `LiveEditOnInputScalar` is off by default **[V]**: a number typed into a drag field (a click without
  moving the mouse starts it, see "Number fields type on a click" in §13.2) applies on Enter, Tab or focus
  loss, so typed numbers create exactly one entry. The colour picker turns it on for its channels
  (`FieldDrawer::DrawColor`): a press outside closes the picker before it draws again
  (`EditorUI::SetClickThroughPopup`), so a typed number must apply as it is typed. Its edits stay in the
  picker's one merge session. Escape puts the channel's text back, rounded to three decimals: the picker
  restores that channel's exact value from when its typing started instead (with one target the session then
  ends where it began and is dropped; with several it gives them all the first one's colour, as every
  picker edit does).
- Text fields push `ImGuiItemFlags_LiveEditOnInputText = false` so names and string fields apply
  once on validation. This is also what `ImGuiItemFlags_MixedValue` requires for reliable
  multi-object editing (imgui.h comment on MixedValue) **[V]**. The Project browser's rename field keeps
  live editing: its own buffer then holds what was typed even when the field is not drawn again (another
  folder shown, its tree node folded), and the browser applies that.

### 5.4 Change tracking

Panels cache derived data (hierarchy rows, browser entries) keyed by monotonic version counters
instead of subscribing to events:

| Counter | Owner | Bumped by |
|---------|-------|-----------|
| `Scene::GetStructureVersion()` | Scene | create, destroy, reparent, reorder, rename, active toggle, component add/remove |
| `Scene::GetDataVersion()` | Scene | any reflected field write through the reflection setters |
| `AssetManager::GetVersion()` | Asset | import, rename, move, delete, meta change |
| `EditorSelection::GetVersion()` | Editor | selection change |
| `UndoSystem::GetVersion()` | Editor | push, merge, undo, redo, clear |
| `CommandRegistry::GetVersion()` | Editor | register/unregister |

These counters are cross-module requirements (§26).

### 5.5 Enforcing the rule

- Panels receive `const Scene&` and read components through `const` accessors. `SceneMutator`
  is only reachable from `CommandContext`.
- Debug builds install a mutation guard: `Scene::SetMutationGuard(true)` while panels draw; the
  structural mutation APIs (`CreateEntity`, `DestroyEntity`, `SetParent`, component add/remove,
  reflection setters) assert `MP_CORE_ASSERT(!m_MutationGuard, ...)` with the call site. Raw member
  writes cannot be guarded; code review rule: no `GetComponent<T>()` non-const in `Panels/`.
- Test: the headless UI harness (§25.3) drives every panel interaction and asserts that
  `Scene::GetDataVersion()` changes only inside `CommandQueue::Flush()`.

Exempt (pure view state, persisted in `EditorState.yaml` or preferences, never undoable): scroll
positions, splitter sizes, tree expansion, zoom, console filters, preference edits, and opening or
closing windows from the UI. Anything an agent may need (selection, scene camera, layout preset,
open window) still has a command (RemoteControl.md §5.1).

---

## 6. Undo and redo (snapshot-based)

### 6.1 Model

```cpp
namespace Melaphyre {

	struct EntitySnapshot
	{
		UUID ID = 0;
		bool Exists = false;
		UUID Parent = 0;
		uint32_t SiblingIndex = 0;
		std::vector<std::pair<std::string, Value>> Components;   // reflection order; each Value is a Map of fields
	};

	enum class AssetStorage { InMemory = 0, Stashed, Absent };

	struct AssetSnapshot
	{
		std::filesystem::path RelativePath;      // project-relative, '/' separators
		AssetStorage Storage = AssetStorage::Absent;
		Buffer Contents;                         // InMemory: file bytes (<= 4 MiB)
		Buffer Meta;                             // .meta bytes (always in memory)
		std::filesystem::path StashPath;         // Stashed: Library/UndoStash/<entry>/<n>
	};

	struct UndoEntry
	{
		uint64_t ID = 0;
		std::string Name;                        // "Set Light.Intensity", "Create Cube", ...
		std::string MergeKey;
		CommandSource Source = CommandSource::UI;
		SelectionState SelectionBefore;
		SelectionState SelectionAfter;
		std::vector<EntitySnapshot> EntitiesBefore, EntitiesAfter;    // same order, same IDs
		std::vector<AssetSnapshot> AssetsBefore, AssetsAfter;
		std::vector<AssetMove> Moves;                                 // renames and moves (handles survive)
		std::optional<Value> SettingsBefore, SettingsAfter;          // project settings
		size_t MemoryBytes = 0;
	};

	class UndoTransaction
	{
	public:
		void TouchEntity(UUID id);               // captures "before" on first touch
		void TouchEntitySubtree(UUID root);      // create/destroy/instantiate/paste
		void TouchAsset(const std::filesystem::path& relativePath);
		void RecordMove(const std::filesystem::path& from, const std::filesystem::path& to);
		void TouchProjectSettings();
	};

	class UndoSystem
	{
	public:
		UndoTransaction& Begin(std::string_view name, const CommandOptions& options);
		Result<void> Commit(EditorContext& editor);      // capture after, drop no-op, push or merge
		void Rollback(EditorContext& editor);            // restore every "before"
		Result<std::vector<std::string>> Undo(EditorContext& editor, uint32_t steps = 1);
		Result<std::vector<std::string>> Redo(EditorContext& editor, uint32_t steps = 1);
		MergeSession BeginMergeSession();
		void UsePlayModeStack(bool playMode);            // swap stacks on Play/Stop
		void MarkSaved();
		bool IsDirty() const;
		void Clear();                                    // new/open scene, project close
		void OnExternalAssetChange(const std::filesystem::path& relativePath);
		uint64_t GetVersion() const { return m_Version; }
	};

}
```

### 6.2 Capture and restore

- **Capture** uses the reflection registry: for each registered component present on the entity,
  `ComponentInfo::Get` plus the field getters produce a `Value::Map`. Hidden components
  (`IDComponent`, `EntityInfoComponent`, `RelationshipComponent`, `PrefabInstanceComponent`) are
  captured too; runtime-only fields (`FieldInfo::Runtime`, `WorldTransformComponent`) are not.
- **Restore** in two passes, using the snapshots of one side of an entry:
  1. Entities whose snapshot says `Exists == false` are destroyed (deepest first). Entities that
     must exist are created with their UUID if missing (`Scene::CreateEntityWithUUID`).
  2. For each existing entity: remove components absent from the snapshot, add or overwrite the
     others through the field setters, then restore `Parent` and `SiblingIndex` in ascending depth
     order. Mark world transforms dirty.

  Entity-typed fields are UUIDs, so references survive destroy/recreate cycles.
- **Asset files**: in-memory snapshots write bytes atomically (temp file and rename, `FileSystem`)
  and restore the `.meta`; stashed snapshots are moved back with `std::filesystem::rename`
  (same volume: `Library/` sits inside the project). Moves are replayed in reverse.
- **Selection**: undo applies `SelectionBefore`, redo `SelectionAfter`, filtered to existing items.

### 6.3 What is undoable

| Undoable | Not undoable (and why) |
|----------|------------------------|
| entity create/destroy/duplicate/rename/reparent/reorder/active/tag/layer, component add/remove/set/reset/paste, prefab create/apply/revert/unpack/instantiate, material create/set/assign, asset create/write/rename/move/duplicate/delete/import-settings, project settings, `lua.exec` in edit context, `hdri.apply` (scene part), `editor.batch` (one entry) | selection only (recorded inside entries instead), play/pause/step/stop, scene new/open/save (they clear or mark the stack), view and camera changes, layout and windows, preferences, `asset.import` and `hdri.download` (they add files from outside, like Unity imports), `build.*`, `log.clear` |

### 6.4 Merging continuous edits

A new entry merges into the top entry when all hold:

1. both carry the same non-empty `MergeKey`,
2. the top entry's merge session is still open (`MergeSession::Close()` not called),
3. nothing was pushed, undone or redone since.

Merging keeps the top entry's *before* snapshots, replaces its *after* snapshots, and adds
before/after pairs for objects touched for the first time. When a session closes, the entry is
compared again; if every before equals its after (a cancelled drag, a slider moved and returned)
the entry is removed. Equality is deep `Value` equality with exact floats.

Merge keys come from the UI only (`CommandOptions`); they are not part of the JSON parameters.
Gizmo drags use one session per drag; color pickers one per popup activation; inspector drags one
per widget activation.

Asset-writing commands (`material.set`, `asset.setImportSettings`) that run inside an open merge
session update the in-memory asset immediately and defer the atomic file write until the session
closes (and before save, Play, project close and quit), so dragging a material slider does not
rewrite the `.mat` file every frame. Calls without a merge key (every remote call) write at once.

### 6.5 Limits, dirty state, invalidation

- Stack limit: 1,000 entries and 256 MiB of snapshot memory (`MemoryBytes`, estimated from `Value`
  sizes and buffers); the oldest entries are evicted and their stash folders deleted.
- Dirty: the scene is dirty when the stack position differs from the position recorded at the last
  save, or when an evicted entry was newer than the save point. The Scene tab shows
  `ImGuiWindowFlags_UnsavedDocument` **[V]** and the window title an asterisk.
- External edits: when the asset watcher reports a change to a file that undo entries hold
  snapshots of, those entries are removed (each entry is self-contained, so removing one does not
  corrupt the others) and an Info log explains why.
- `Library/UndoStash/` is deleted at startup (orphans from a crash belong to deleted files) and
  when entries are evicted.
- Play mode: `PlayModeController` switches to a fresh play stack on Play and discards it on Stop,
  so Ctrl+Z works during play and never leaks into edit history.

### 6.6 Undo of `lua.exec` in edit context

Lua mutates scenes through the scripting API, not through `SceneMutator`. The command therefore
snapshots every entity before running the chunk, diffs after, and keeps only changed entities in
the entry. Cost is linear in scene size and only paid by this command.

---

## 7. Selection

- One global selection, like Unity: either entities **or** assets (never mixed), ordered, with an
  *active* item (last clicked). Selecting an asset clears the entity selection and vice versa.
- Stored as UUIDs / asset handles; entries that stop existing are pruned when
  `Scene::GetStructureVersion()` changes.
- `editor.select` is the only way to change it (UI calls it immediately; RPC through the same
  command). It is not an undo entry, but undo entries record and restore it (§6.2).
- **Ping**: selecting through an object field or `prefab.info` "Select" flashes the target row in
  the Hierarchy or Project browser for 1 s and scrolls it into view.
- **Inspector multi-editing**: components common to all selected entities are shown; a field whose
  values differ is drawn with `ImGuiItemFlags_MixedValue` **[V]**. Vectors are drawn as separate
  per-axis drags so that only the edited axis is written (command `component.setField` with JSON
  pointer `Translation/0`), matching Unity's per-axis mixed display.
- **Selection roots** for transforms (gizmo, duplicate, delete, parent): selected entities whose
  ancestors are not selected.

---

## 8. Play-mode state machine (Edit / Play / Pause / Simulate)

```text
            Play (Ctrl+P)                        Pause (Ctrl+Shift+P)
   ┌──────┐ ─────────────────▶ ┌─────────┐ ◀────────────────────▶ ┌──────────────┐
   │ Edit │                    │ Playing │                        │ Playing      │
   │      │ ◀───────────────── │         │                        │ (paused)     │──┐ Step (Ctrl+Alt+P):
   └──────┘   Stop (Ctrl+P)    └─────────┘                        └──────────────┘◀─┘ exactly one frame
      │  ▲                                                               │
      │  └───────────────────────── Stop ───────────────────────────────┘
      │ Simulate                ┌────────────┐   Pause/Step as above, physics only (no scripts)
      └───────────────────────▶ │ Simulating │
                                └────────────┘
```

State is `PlayState { Edit = 0, Playing, Simulating }` plus `bool Paused`. Pressing Pause while in
Edit arms "start paused": the next Play runs one frame and pauses (Unity behaviour).

**Enter Play** (from Edit only; disabled while assets import or a modal prompt is open):

1. Flush the command queue; close merge sessions; remember the selection UUIDs.
2. `m_RuntimeScene = Scene::Copy(*m_EditScene)`; set viewport sizes; `OnRuntimeStart()` (or
   `OnSimulationStart()`).
3. Switch `EditorContext::GetActiveScene()` to the runtime scene; `UndoSystem::UsePlayModeStack(true)`.
4. Reset `Input` state; Game view gets focus when the preference "Focus Game view on Play" is on;
   maximize it when "Maximize on Play" is on; clear the console when "Clear on Play" is on.
5. Apply the play-mode tint (§9.3). Log `Entered play mode`.

**Stop**: `OnRuntimeStop()`, destroy the runtime scene, restore the edit scene untouched, restore
the selection (existing UUIDs), discard the play stack, remove tint, restore the layout if it was
maximized, reset `Input`, release cursor lock.

**Step**: only while paused; runs exactly one frame with `deltaTime = ProjectSettings::Physics
FixedTimestep` (deterministic; Architecture §4.5 update order).

**Error pause**: with the Console's "Error Pause" toggle on, an Error-level log entry during
play pauses.

**Scene loads during play** (`Scene.Load` from scripts) replace the runtime scene; Stop always
returns to the edit scene.

**Commands in play mode** act on the runtime scene and their results carry `"transient": true`.
Commands whose policy is `EditOnly` (scene save/open/new, prefab apply, build, project switch)
fail with `WrongPlayMode` (RemoteControl.md §4).

**Headless pacing**: realtime play in the headless editor advances in fixed 1/60 s frames paced by
the wall clock, so results do not depend on machine load; `play.step` and `play.wait` in paused mode
advance without pacing (RemoteControl.md §5.11).

---

## 9. Look and feel

### 9.1 Palette tokens ("Melaphyre Dark", Unity 6-inspired)

The values below are Melaphyre's own design tokens, chosen to match the look of Unity 6's dark skin
by eye. They were not taken from Unity sources (repository rule: no outside code as reference)
**[U]** for exact likeness.

| Token | Hex | Used for |
|-------|-----|----------|
| `AppBg` | `#191919` | menu bar, main toolbar, status bar |
| `PanelBg` | `#383838` | docked windows |
| `PanelToolbarBg` | `#3C3C3C` | panel-local toolbars (search rows, Game view bar) |
| `TabBg` | `#282828` | tab bar background, unselected tabs |
| `TabSelectedBg` | `#383838` | selected tab (joins the panel) |
| `HeaderBg` | `#3E3E3E` | component card headers, collapsing headers |
| `HeaderHoverBg` | `#474747` | |
| `FieldBg` | `#2A2A2A` | inputs, object fields, combo boxes |
| `FieldHoverBg` | `#303030` | |
| `FieldActiveBg` | `#232323` | |
| `PopupBg` | `#2B2B2B` | menus, popups, tooltips |
| `ButtonBg` | `#585858` | |
| `ButtonHoverBg` | `#676767` | |
| `ButtonActiveBg` | `#464646` | |
| `Border` | `#1E1E1E` | window and frame borders |
| `Separator` | `#232323` | dock splitters, separators |
| `RowHover` | `#454545` | list and tree hover |
| `Selection` | `#2C5D87` | selected rows, focused window |
| `SelectionInactive` | `#4D4D4D` | selected rows, unfocused window |
| `Accent` | `#3A79BB` | focus, active tab overline, checked toggles, docking preview, progress |
| `Text` | `#D2D2D2` | |
| `TextLabel` | `#C4C4C4` | field labels |
| `TextDisabled` | `#858585` | (≥ 3:1 on `PanelBg`) |
| `Link` | `#4C7EFF` | `TextLink`, file:line links |
| `PrefabText` | `#7FAEEA` | prefab instance names |
| `Info` | `#C4C4C4` | console info icon |
| `Warning` | `#F4BC02` | |
| `Error` | `#FF5D5D` | |
| `Success` | `#6CC655` | |
| `ScrollbarBg` | `#2E2E2E` | |
| `ScrollbarGrab` | `#5F5F5F` / hover `#6B6B6B` / active `#7A7A7A` | |
| `SliderGrab` | `#999999` / active `#B5B5B5` | |
| `AxisX` / `AxisY` / `AxisZ` | `#DB3E1D` / `#9AF348` / `#3A7AF8` | gizmos, X/Y/Z field labels, scene gizmo |
| `GizmoSelected` | `#F6F232` | hovered/active gizmo handle |
| `PlayModeTint` | `#CCCCCC` (multiplier, user preference) | play mode |

### 9.2 ImGuiCol mapping

`Theme::Apply(ImGuiStyle&)` assigns **every** `ImGuiCol_` index (63 entries in 1.93.1 **[V]**); a
unit test iterates `0..ImGuiCol_COUNT` and fails if the theme table misses one, so an ImGui upgrade
that adds colors is caught.

| ImGuiCol | Token | ImGuiCol | Token |
|----------|-------|----------|-------|
| `Text` | Text | `TextDisabled` | TextDisabled |
| `WindowBg` | PanelBg | `ChildBg` | transparent |
| `PopupBg` | PopupBg | `Border` | Border |
| `BorderShadow` | transparent | `FrameBg` | FieldBg |
| `FrameBgHovered` | FieldHoverBg | `FrameBgActive` | FieldActiveBg |
| `TitleBg` | AppBg | `TitleBgActive` | AppBg |
| `TitleBgCollapsed` | AppBg | `MenuBarBg` | AppBg |
| `ScrollbarBg` | ScrollbarBg | `ScrollbarGrab*` | ScrollbarGrab (3 states) |
| `CheckMark` | Text | `CheckboxSelectedBg` | Accent |
| `SliderGrab` | SliderGrab | `SliderGrabActive` | SliderGrab active |
| `Button` | ButtonBg | `ButtonHovered` | ButtonHoverBg |
| `ButtonActive` | ButtonActiveBg | `Header` | Selection |
| `HeaderHovered` | RowHover | `HeaderActive` | Selection |
| `Separator` | Separator | `SeparatorHovered` | Accent @ 60 % |
| `SeparatorActive` | Accent | `ResizeGrip*` | transparent / Accent @ 60 % / Accent |
| `InputTextCursor` | Text | `TabHovered` | HeaderHoverBg |
| `Tab` | TabBg | `TabSelected` | TabSelectedBg |
| `TabSelectedOverline` | Accent | `TabDimmed` | TabBg |
| `TabDimmedSelected` | TabSelectedBg | `TabDimmedSelectedOverline` | transparent |
| `DockingPreview` | Accent @ 45 % | `DockingEmptyBg` | `#202020` |
| `PlotLines*`, `PlotHistogram*` | TextLabel / Accent | `TableHeaderBg` | HeaderBg |
| `TableBorderStrong` | Border | `TableBorderLight` | Separator |
| `TableRowBg` | transparent | `TableRowBgAlt` | white @ 2 % |
| `TextLink` | Link | `TextSelectedBg` | Accent @ 40 % |
| `TreeLines` | Separator | `DragDropTarget` | Accent |
| `DragDropTargetBg` | Accent @ 15 % | `UnsavedMarker` | Text |
| `NavCursor` | Accent | `NavWindowingHighlight` | white @ 70 % |
| `NavWindowingDimBg` | black @ 35 % | `ModalWindowDimBg` | black @ 45 % |

Component card headers, toolbars and the hierarchy use `PushStyleColor` with the tokens
(`HeaderBg`, `PanelToolbarBg`, `Selection` vs `SelectionInactive` chosen by
`IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)`).

Style metrics at UI scale 1.0 (scaled by §9.5):

| Field | Value | Field | Value |
|-------|-------|-------|-------|
| `WindowPadding` | (8, 6) | `FramePadding` | (6, 3) |
| `ItemSpacing` | (6, 4) | `ItemInnerSpacing` | (4, 4) |
| `CellPadding` | (4, 2) | `IndentSpacing` | 14 |
| `ScrollbarSize` | 12 | `ScrollbarRounding` | 6 |
| `GrabMinSize` | 10 | `GrabRounding` | 3 |
| `WindowRounding` | 0 | `ChildRounding` | 3 |
| `FrameRounding` | 3 | `PopupRounding` | 4 |
| `TabRounding` | 3 | `TabBarOverlineSize` | 2 |
| `WindowBorderSize` | 1 | `FrameBorderSize` | 1 |
| `PopupBorderSize` | 1 | `TabBorderSize` | 0 |
| `DockingSeparatorSize` | 2 | `SeparatorSize` | 1 |
| `TreeLinesFlags` | `ImGuiTreeNodeFlags_DrawLinesNone` | `WindowMenuButtonPosition` | `ImGuiDir_None` |
| `DockingNodeHasCloseButton` | false | `TabCloseButtonMinWidthUnselected` | `FLT_MAX` (close button only on selected/hovered) |
| `AntiAliasedLineEnds` | true | `ColorButtonPosition` | `ImGuiDir_Left` |

`DisplayWindowPadding`, hover delays and the rest keep ImGui defaults.

### 9.3 Play-mode tint

On Play the theme re-applies every color multiplied by `PlayModeTint` (RGB only) — the multiplier
is a preference, default `#CCCCCC`. Re-applying from the token table (not multiplying the current
style) keeps it exact and reversible.

### 9.4 Fonts and icons

Roles: `Regular` (Inter Regular 14), `SemiBold` (Inter SemiBold 14: card headers, section
titles), `Bold` (Inter Bold, dialog titles at 16), `Mono` (JetBrains Mono Regular 13: console,
script preview, JSON). Font Awesome 6 Solid is merged into each role at `IconSize = BaseSize * 0.86`
with a fixed advance so icon + label columns line up. Large icons (Project browser tiles, empty
states) reuse the same fonts through `ImGui::PushFont(font, 48.0f)`: dynamic fonts render the
merged icon at any size (1.92+).

Verified constraints (imgui_draw.cpp `ImFontAtlas::AddFont`) **[V]**:

- `GlyphOffset`/`GlyphMinAdvanceX` assert unless `SizePixels != 0`.
- `MergeMode` with an explicit size asserts if the destination font used an implicit size. So the
  text font gets an explicit size too.
- A merged source is scaled by `SizePixels / reference size` of the destination's first source.
- When several sources contain a code point, the first source wins. Inter 4.1 has 745 glyphs in
  the Private Use Area, so without exclusion e.g. U+E005 resolves to Inter, not Font Awesome
  (verified with a probe: source index 0 without exclusion, 1 with it).
- Since 1.92, font data must stay alive as long as the atlas; letting the atlas own an `IM_ALLOC`
  copy removes the lifetime question.

```cpp
// UI/EditorFonts.cpp
static const ImWchar s_FontAwesomeRange[] = { ICON_MIN_FA, ICON_MAX_16_FA, 0 };

static void* LoadForAtlas(const std::filesystem::path& path, int& outSize)
{
	std::optional<Buffer> bytes = FileSystem::ReadBinary(path);
	if (!bytes || bytes->Size < 100)
	{
		MP_CORE_ERROR("EditorFonts: cannot read font '{}'", FileSystem::ToUtf8(path));
		return nullptr;
	}
	void* data = IM_ALLOC(bytes->Size);                 // the atlas frees it (FontDataOwnedByAtlas = true)
	std::memcpy(data, bytes->Data, bytes->Size);
	outSize = static_cast<int>(bytes->Size);
	return data;
}

ImFont* EditorFonts::AddTextFontWithIcons(const std::filesystem::path& textFont, float size)
{
	ImFontAtlas* atlas = ImGui::GetIO().Fonts;
	int textSize = 0;
	int iconSize = 0;
	void* textData = LoadForAtlas(textFont, textSize);
	void* iconData = LoadForAtlas(m_FontAwesomePath, iconSize);
	if (!textData || !iconData)
	{
		IM_FREE(textData);
		IM_FREE(iconData);
		return nullptr;                                  // caller falls back to AddFontDefaultVector() and logs
	}

	ImFontConfig text;
	text.GlyphExcludeRanges = s_FontAwesomeRange;        // icons always come from Font Awesome
	ImFont* font = atlas->AddFontFromMemoryTTF(textData, textSize, size, &text);

	const float iconPixels = std::round(size * 0.86f);
	ImFontConfig icons;
	icons.MergeMode = true;
	icons.GlyphMinAdvanceX = iconPixels * 1.25f;        // fixed-width icons
	icons.GlyphOffset = ImVec2(0.0f, 1.0f);
	atlas->AddFontFromMemoryTTF(iconData, iconSize, iconPixels, &icons);
	return font;
}
```

Fonts are added once at startup with `io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures`
set by our NVRHI renderer backend; no glyph ranges are needed (dynamic atlas). If a font file is
missing the editor logs an error and uses `AddFontDefaultVector()` (ProggyForever) so it still
starts.

`UI/Icons.h` defines semantic aliases (`Icons::Play = ICON_FA_PLAY`, `Icons::Entity =
ICON_FA_CUBE`, ...). Never use the ASCII-mapped macros (`ICON_FA_PLUS`, `ICON_FA_EXCLAMATION`,
`ICON_FA_A`...) for icons; use `ICON_FA_CIRCLE_PLUS`, `ICON_FA_SQUARE_PLUS`,
`ICON_FA_CIRCLE_EXCLAMATION` **[V]**.

| Concept | Icon | Concept | Icon |
|---------|------|---------|------|
| Hand / Move / Rotate / Scale / Transform tools | `HAND`, `ARROWS_UP_DOWN_LEFT_RIGHT`, `ROTATE`, `UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER`, `VECTOR_SQUARE` | Play / Pause / Step / Simulate | `PLAY`, `PAUSE`, `FORWARD_STEP`, `ATOM` |
| Entity / prefab instance | `CUBE` (Text / PrefabText) | Camera / Light / Sun / Audio / Text | `VIDEO`, `LIGHTBULB`, `SUN`, `VOLUME_HIGH`, `FONT` |
| Folder / open folder | `FOLDER`, `FOLDER_OPEN` | Scene / Prefab / Model / Mesh | `CUBES`, `CUBE`, `SHAPES`, `DRAW_POLYGON` |
| Material / Texture / HDRI | `CIRCLE_HALF_STROKE`, `IMAGE`, `MOUNTAIN_SUN` | Audio clip / Lua script / Font / Plugin | `FILE_AUDIO`, `FILE_CODE`, `FONT`, `PUZZLE_PIECE` |
| Info / Warning / Error | `CIRCLE_INFO`, `TRIANGLE_EXCLAMATION`, `CIRCLE_XMARK` | Search / Settings / Lock / Visible | `MAGNIFYING_GLASS`, `GEAR`, `LOCK`, `EYE`/`EYE_SLASH` |
| Snap / Grid / Local-Global / Pivot | `MAGNET`, `BORDER_ALL`, `CUBE`/`GLOBE`, `CROSSHAIRS`/`ARROWS_TO_DOT` | Remote control / Tasks / Download | `ROBOT`, `SPINNER`, `CLOUD_ARROW_DOWN` |

### 9.5 DPI and UI scale

`UiScale = ContentScale * Preferences.General.UiScale` where `ContentScale` comes from
`ImGui_ImplGlfw_GetContentScaleForWindow` (returns 1.0 on macOS, where coordinates are points and
the framebuffer scale handles density; 1.0 on Wayland per the backend's code) **[V]**. On a
change (`WindowContentScaleEvent` or preference), rebuild between frames (never inside
`NewFrame`/`Render`): `ImGuiStyle style; Theme::Apply(style); style.ScaleAllSizes(UiScale);
style.FontSizeBase = BaseFontSize; style.FontScaleDpi = UiScale; ImGui::GetStyle() = style;`.
`ScaleAllSizes` is not idempotent, so always start from a fresh style. Viewport render targets
use `content size * io.DisplayFramebufferScale` so they stay crisp on Retina displays.

---

## 10. Docking layout

### 10.1 Host

```cpp
void EditorLayer::DrawHost()
{
	DrawMainMenuBar();                                   // ImGui::BeginMainMenuBar()
	const ImGuiWindowFlags barFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings;
	if (ImGui::BeginViewportSideBar("##MainToolbar", nullptr, ImGuiDir_Up, Theme::ToolbarHeight(), barFlags))
		m_Toolbar.Draw(m_Editor);
	ImGui::End();
	if (ImGui::BeginViewportSideBar("##StatusBar", nullptr, ImGuiDir_Down, Theme::StatusBarHeight(), barFlags))
		m_StatusBar.Draw(m_Editor);
	ImGui::End();
	ImGui::DockSpaceOverViewport(LayoutManager::DockSpaceId, ImGui::GetMainViewport(), ImGuiDockNodeFlags_None);
}
```

- `BeginViewportSideBar` is in `imgui_internal.h` (also used by `BeginMainMenuBar`) and reduces the
  viewport work area for the **next** frame **[V]**; sizes are constant, so only frame 0 differs.
- `LayoutManager::DockSpaceId = ImHashStr("MelaphyreDockSpace")` is a constant so `DockBuilder*`
  can address it before the first `DockSpaceOverViewport` call and saved layouts stay valid.
- Dockspaces must be submitted before the windows they host (imgui.h docking comments) **[V]**.
- Window identities are fixed `###` IDs; titles may carry icons or state:
  `ICON_FA_CUBE " Scene###Scene"`. Since 1.92.6 `"Title###Scene"` hashes like `"Scene"` **[V]**, so
  IDs in the ini and in `DockBuilderDockWindow` never depend on the visible title.
- `io.ConfigWindowsMoveFromTitleBarOnly = true` so dragging inside the Scene or Game view never
  moves or undocks the window **[U]** (exact docked-window behaviour to confirm in the UI harness).
- `io.ConfigFlags |= ImGuiConfigFlags_DockingEnable`; never `ViewportsEnable`.

### 10.2 Default layout (Unity 6 default)

Hierarchy left, Scene/Game centre, Inspector right over the full height, Project/Console bottom
under Hierarchy and Scene. Built with the internal `DockBuilder*` API (imgui_internal.h:
"call `DockBuilderSetNodeSize()` before `DockBuilderSplitNode()`", "call `DockBuilderFinish()`
after") **[V]**:

```cpp
void LayoutManager::BuildDefault(ImGuiID dockspaceId, ImVec2 workSize)
{
	ImGui::DockBuilderRemoveNode(dockspaceId);
	ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
	ImGui::DockBuilderSetNodeSize(dockspaceId, workSize);

	ImGuiID right = 0, left = 0, bottom = 0, top = 0, hierarchy = 0, center = 0;
	ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Right, 0.24f, &right, &left);
	ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, 0.32f, &bottom, &top);
	ImGui::DockBuilderSplitNode(top, ImGuiDir_Left, 0.22f, &hierarchy, &center);

	ImGui::DockBuilderDockWindow(WindowIds::Scene, center);      // "###Scene"
	ImGui::DockBuilderDockWindow(WindowIds::Game, center);
	ImGui::DockBuilderDockWindow(WindowIds::Hierarchy, hierarchy);
	ImGui::DockBuilderDockWindow(WindowIds::Inspector, right);
	ImGui::DockBuilderDockWindow(WindowIds::Project, bottom);
	ImGui::DockBuilderDockWindow(WindowIds::Console, bottom);
	ImGui::DockBuilderFinish(dockspaceId);

	m_PendingFocus = { WindowIds::Scene, WindowIds::Project };   // SetWindowFocus(name) next frame selects these tabs
}
```

The probe built exactly this tree at 1600×900: right node 384 px (Inspector), left split into top
1214×610 (Hierarchy 266 px | central node with Game and Scene) and bottom 1214×288 (Project,
Console) **[V]**. The central node is the Scene/Game node.

Presets (Window ▸ Layouts): **Default**, **Tall** (Scene/Game take the full centre height, Project
and Console tabbed with Hierarchy on the left), **Wide** (Inspector and Hierarchy tabbed right,
Project/Console bottom across the full width), **2 by 3** (Scene above Game on the left, Hierarchy
and Project in the middle column, Inspector right), each a `BuildX()` function like the above.

Utility windows that no preset docks (Lighting, Project Settings, Build, Poly Haven HDRIs,
Preferences, Undo History, Keyboard Shortcuts) open floating. The first time a project shows one (no
window and no ini entry yet), it gets the panel's default size (`EditorPanel::GetDefaultFloatingSize`,
times the UI scale), centred across the work area with its top a tenth of the way down, one cascade step
(two frame heights) down and to the right for every window already floating or placed earlier that
frame (`EditorUI::TakeCascadeSlot`, `LayoutManager::GetCascadeRect`), so windows opened together each
keep their title bar in view. From then on the ini keeps where the user left it. A minimum size
(`GetMinimumFloatingSize`) keeps every floating window large enough to show its contents; ImGui drops
it while the window is docked.

### 10.3 Persistence

| What | Where | How |
|------|-------|-----|
| Current docking, window sizes, table columns | `<project>/Library/EditorLayout.ini` | `io.IniFilename = nullptr`; on project open `LoadIniSettingsFromMemory(bytes)` before the first `NewFrame` of that project; save when `io.WantSaveIniSettings` (rate `io.IniSavingRate = 5 s`) and on project close: `SaveIniSettingsToMemory()` then atomic write, then `io.WantSaveIniSettings = false` **[V]** (imgui.h ini API). |
| Layout format version | `[Melaphyre][Layout]` section in the same ini | custom `ImGuiSettingsHandler` (`AddSettingsHandler`, imgui_internal.h) **[V]** with `Version=1`; a mismatch or a missing dockspace node discards the ini and builds Default. |
| Open/closed windows, panel state | `<project>/Library/EditorState.yaml` | YAML, PascalCase keys, `FileVersion: 1` (§22). |
| Named user layouts | `<user data>/Melaphyre/Layouts/<Name>.yaml` | our own tree description (below); global across projects like Unity. |

Named layouts are **captured from the live dock tree** (`DockBuilderGetNode(DockSpaceId)` then
recursive `ChildNodes[2]`, `SplitAxis`, `Size`, window list, `SelectedTabId`, all public fields of
`ImGuiDockNode` in imgui_internal.h **[V]**) and **applied** with `DockBuilderRemoveNode` +
`AddNode` + `SplitNode` (ratio from child sizes) + `DockWindow` + `Finish`. This avoids loading ini
blobs at run time, which works between frames (`LoadIniSettingsFromMemory` has its frame-scope
assert commented out **[V]**) but whose effect on already-created docked windows is not
guaranteed **[U]**. Unknown window IDs in a layout file are ignored.

```yaml
FileVersion: 1
Name: My Layout
Root:
  Split: X            # X | Y | None
  Ratio: 0.76         # size of the first child / parent
  Children:
    - { Split: None, Windows: [Hierarchy], Selected: Hierarchy }
    - { Split: None, Windows: [Scene, Game], Selected: Scene, Central: true }
```

---

## 11. Main menu

| Menu | Items (shortcut) |
|------|------------------|
| File | New Scene (Ctrl+N), Open Scene… (Ctrl+O), Open Recent ▸, Save (Ctrl+S), Save As… (Ctrl+Shift+S), New Project…, Open Project…, Recent Projects ▸, Build Settings… (Ctrl+Shift+B), Build And Run (Ctrl+B), Exit (Alt+F4; Cmd+Q on macOS) |
| Edit | Undo (Ctrl+Z), Redo (Ctrl+Y, Ctrl+Shift+Z), Undo History, Cut/Copy/Paste (Ctrl+X/C/V), Duplicate (Ctrl+D), Rename (F2), Delete (Delete), Select All (Ctrl+A), Deselect All (Ctrl+Shift+D), Find (Ctrl+F), Frame Selected (F), Lock View to Selected (Shift+F), Play (Ctrl+P), Pause (Ctrl+Shift+P), Step (Ctrl+Alt+P), Project Settings…, Preferences… (Ctrl+,) |
| Assets | Create ▸ (the Project browser's Create items, §13.3: one list, `ProjectBrowserModel::GetCreateKinds`), Show in Explorer/Finder/File Manager, Open, Rename, Duplicate, Delete, Import New Asset…, Refresh (Ctrl+R), Reimport, Reimport All |
| Entity | Create Empty (Ctrl+Shift+N), Create Empty Child (Alt+Shift+N), 3D Object ▸, Light ▸, Camera, Audio ▸, 2D Object ▸ Sprite, UI ▸ Canvas / Panel / Image / Text / Button / Toggle / Slider / Scroll View / Text (Screen, no canvas) / Text (World), Effects ▸ Post-processing, Move To View (Ctrl+Alt+F), Align With View (Ctrl+Shift+F), Align View to Selected, Toggle Active State (Alt+Shift+A), Create Prefab, Unpack Prefab |
| Component | Add… (Ctrl+Shift+A), then one submenu per category from `ComponentInfo::Category`; a component every selected entity has is checked and disabled (its tooltip says so), one only some have is added to the others (`component.add` of the entities without it, with `ifMissing` so one that gets it before the queue runs does not stop the rest), so an item never silently does nothing |
| Window | General ▸ Scene (Ctrl+1), Game (Ctrl+2), Inspector (Ctrl+3), Hierarchy (Ctrl+4), Project (Ctrl+5), Console (Ctrl+Shift+C), Undo History; Rendering ▸ Lighting; Poly Haven HDRIs; Layouts ▸ presets, Save Layout…, Delete Layout ▸, Reset to Default |
| Help | About Melaphyre, Keyboard Shortcuts, Scripting API (opens `Docs/ScriptingAPI.md`), Editor Commands (opens `Docs/EditorCommands.md`) |

Every item calls a command or opens a window; disabled items show the reason in a tooltip
(`SetItemTooltip`) when hovered, e.g. "Not available in Play mode".

---

## 12. Main toolbar

Height 32 px × UiScale, background `AppBg`, three groups:

- **Left**: tool buttons Hand (Q), Move (W), Rotate (E), Scale (R), Transform (Y) as a segmented
  toggle; Pivot/Center toggle (Z); Local/Global toggle (X); Snap toggle with a ▾ popup holding the
  increments (Move 0.25 per axis, Rotate 15°, Scale 0.1; editor state, persisted).
- **Centre** (centred on the window width): Play, Pause, Step, then Simulate. Active states use
  `Accent`; Step is enabled only while paused; Simulate is disabled while playing.
- **Right**: Layers ▾ (per-layer visibility and pickability in the Scene view, editor-only state),
  Layout ▾ (presets, Save Layout…, Reset).

Buttons are `ImGui::Button` with icon labels and `SetItemTooltip("Move (W)")`. Tool and pivot state
live in `EditorStateStore` (not commands; they are view state, §5.5).

---

## 13. Panels

Every panel is an ImGui window with a fixed `###` ID, closable from its tab and re-openable from
the Window menu. The open flag is stored in `EditorState.yaml`.

### 13.1 Hierarchy

**Layout**: a toolbar row (`+` create menu as `ICON_FA_CIRCLE_PLUS ▾`, search field with
`InputTextWithHint`), then the scene header row (scene icon, name, `*` when dirty, context menu:
Save, Save As, Add Entity), then the tree.

**Model** (`HierarchyModel`, pure):

```cpp
struct HierarchyRow
{
	UUID ID = 0;
	std::string Name;
	uint16_t Depth = 0;
	bool HasChildren = false;
	bool Expanded = false;
	bool ActiveInHierarchy = true;
	bool IsPrefabInstance = false;
	HierarchyIcon Icon = HierarchyIcon::Entity;
};

class HierarchyModel
{
public:
	void Rebuild(const Scene& scene, const std::unordered_set<UUID>& expanded, const HierarchyFilter& filter);
	const std::vector<HierarchyRow>& GetRows() const { return m_Rows; }
	std::optional<size_t> IndexOf(UUID id) const;
	bool NeedsRebuild(uint64_t structureVersion, uint64_t expandVersion, const HierarchyFilter& filter) const;
private:
	std::vector<HierarchyRow> m_Rows;
	std::unordered_map<UUID, size_t> m_Index;
	uint64_t m_StructureVersion = ~0ull;
	uint64_t m_ExpandVersion = ~0ull;
	HierarchyFilter m_Filter;
};
```

Rows are the depth-first flattening of expanded nodes in sibling order. With a non-empty filter the
view becomes a flat list of matches (name substring, case-insensitive; `t:Light` matches component
type; both may combine), each row tooltip showing its full path, like Unity.

**View**: rows have uniform height, so `ImGuiListClipper` keeps 10,000-entity scenes cheap. Each
row is `TreeNodeEx` with `ImGuiTreeNodeFlags_NoTreePushOnOpen | SpanFullWidth | OpenOnArrow |
FramePadding` (`Leaf` when no children) and manual indentation by `Depth`, so clipping never needs
the tree push stack. The open state comes from our `expanded` set (`SetNextItemOpen`), not ImGui
storage; toggles (`IsItemToggledOpen`) update the set; Alt+click expands or collapses recursively.
Inactive entities use `TextDisabled`; prefab instances `PrefabText`.

**Multi-selection** uses ImGui's multi-select **[V]** (`BeginMultiSelect`, `SetNextItemSelectionUserData`,
`EndMultiSelect`) with `ImGuiMultiSelectFlags_ClearOnEscape | ClearOnClickVoid | BoxSelect1d` and
`ImGuiMultiSelectFlags_SelectOnClickRelease` (select on release, for unselected items too, so a selection
or a single row can be dragged without changing what is selected; as built the panel decides its plain
clicks on release itself, see Interactions). The selection user data is the row index; requests
(`SetAll`, `SetRange` over row indices) are applied to a copy of the selection and committed with
`editor.select` immediately. When clipping, `clipper.IncludeItemByIndex(ms->RangeSrcItem)` keeps the
range source submitted (imgui.h clipper comments) **[V]**.

**Interactions**:

| Input | Result |
|-------|--------|
| Click / Ctrl+click / Shift+click / Ctrl+A | select / toggle / range / all. A plain click selects when the button goes up, selected row or not (Unity's Hierarchy): a press that becomes a drag selects nothing, so the Inspector stays on the selected entity while another row is dragged onto one of its entity fields. Ctrl and Shift act on the press. The held row shows as selected meanwhile |
| Double-click | frame the entity in the Scene view (`view.frame`) |
| F2 (Windows/Linux), Enter (macOS), or slow second click (`GetItemClickedCountWithSingleClickDelay()` **[V]**) | inline rename; Enter or focus loss commits (`entity.rename`), Escape cancels |
| Delete (Cmd+Backspace on macOS) | `entity.destroy` on selection roots |
| Ctrl+D, Ctrl+C/X/V | `entity.duplicate`, `entity.copy`, copy then destroy, `entity.paste` under the selected entity's parent |
| ←/→ on a row | collapse/expand (`ImGuiTreeNodeFlags_NavLeftJumpsToParent`) |
| Right-click | context menu (select first): Create Empty, 3D Object ▸ (Cube, Sphere, Capsule, Cylinder, Plane, Quad, Cone, Torus), Light ▸ (Directional, Point, Spot, Sky Light), Camera, Audio ▸ (Audio Source, Audio Listener), 2D Object ▸ Sprite, UI ▸ (Canvas, Panel, Image, Text, Button, Toggle, Slider, Scroll View; screen and world text), Effects ▸ Post-processing; Rename, Duplicate, Delete; Create Prefab…, Unpack Prefab, Select Prefab Asset; Copy/Paste; Frame |

Creating from the menu calls `entity.create { preset, parent: <selected or none>, position: <scene
camera pivot> }` and selects the result; Unity places new objects at the Scene view pivot.

**Drag and drop**: rows are drag sources (`MP_ENTITIES`, §14) carrying the selection when the row
is selected, else only that row. Drop zones per row: top quarter = insert before, bottom quarter =
insert after, middle = make child; the empty area below the tree = move to root end. Accepted with
`AcceptBeforeDelivery | AcceptNoDrawDefaultRect` to draw our own insertion line and to show
"Cannot parent an entity to itself or its own child" in red (validated against the model before
delivery; the label goes through the drop feedback of §14.1). Delivery: `entity.setParent { entities,
parent, siblingIndex, keepWorldTransform: true }`. Assets use the same zones: on a row's middle half
the row's entity takes them (Audio Source, Animator, material, script) or new entities become its
children; between rows new entities go to that place; below the rows they become roots. What each
asset does is the shared drop model's (§14.1).

The selection change from the Scene view auto-expands ancestors and scrolls the active row into
view (`SetScrollHereY` while drawing that row; with clipping, `clipper.IncludeItemByIndex`).

Expanded sets persist per scene in `EditorState.yaml` (`Hierarchy: { Scenes: { <scene handle>:
[uuid, ...] } }`).

### 13.2 Inspector

**Header** (entity): active checkbox (`entity.setActive`), name field (LiveEdit off; `entity.rename`),
Tag combo (project tags plus "Add Tag…" opening Project Settings ▸ Tags), Layer combo (named layers
`0: Default` …), and for prefab instances a row "Prefab: Crate [Select] [Revert] [Apply] [Unpack]"
(`prefab.*`). With several entities selected, the header says "3 Entities" and mixed values use
`MixedValue`.

A lock button (padlock, top-right) pins the inspected selection; a ⋮ menu offers Normal/Debug
mode (Debug also shows hidden components read-only: ID, Relationship, Prefab instance, World
transform).

**Component cards**, in registry display order (Transform first, Architecture §4.4):

```text
┌───────────────────────────────────────────────────────────────┐
│ ▾ [icon] [☑] Light                                       ? ⋮ │   HeaderBg, SemiBold, height 24
├───────────────────────────────────────────────────────────────┤
│ Type            [Directional          ▾]                      │   2-column table: label 40 % (min 120 px)
│ Color           [■■■■■■■■■■■■■■■■■■■■■]                      │
│ Intensity       [1.000                 ]                      │
└───────────────────────────────────────────────────────────────┘
```

- Collapse arrow state is view state (per component type, `EditorState.yaml`).
- The enable checkbox appears only if the component reflects a bool field named `Enabled`
  (generic, reflection-driven; none of the 1.0 components do except script entries). A script entry
  whose box is unticked is titled "Player (Script, disabled)" in the disabled text colour
  (`InspectorModel::GetScriptTitle`): a script that does not run says so without a look at its checkbox.
- **Setup notes**: with one entity inspected, a card starts with a warning line (wrapped, in the warning
  colour) for each thing about that component that the simulation accepts and that is rarely meant
  (`GetPhysicsSetupNotes`, `Physics/PhysicsSetup.h`): a Rigidbody without a solid collider on its entity or
  its active children ("nothing can touch this body", and for a dynamic body with gravity "gravity pulls it
  through the floor"), a Character Controller next to a Rigidbody or colliders (they are ignored), a mesh
  collider that is replaced by its convex hull. The notes are worked out once per frame from the components
  and follow every edit; several inspected entities show none. Reported by hand: a Rigidbody added to the
  empty parent of a model fell through the floor without a word anywhere.
- `?` opens the documentation anchor for the component (`Docs/Components.md#light` when that doc
  exists, otherwise hidden).
- ⋮ / right-click menu: Reset (`component.reset`), Remove Component (`component.remove`; disabled
  for Transform and hidden components with tooltip), Copy Component (JSON of the component's values
  to the clipboard, `{"component":"Light","values":{…}}`), Paste Component Values
  (`component.set`), Paste Component as New (`component.add` with values).
- Field drawers are chosen by `FieldType` and metadata (Architecture §4.4):

| FieldType | Widget | Notes |
|-----------|--------|-------|
| Bool | `Checkbox` | MixedValue shows the indeterminate state **[V]** (1.93.0) |
| Int | `DragScalar(S64)`; when `Min` and `Max` are both set, Unity's slider with a number beside it (`Widgets::SliderField`) | `ImGuiSliderFlags_AlwaysClamp` with Min/Max |
| Float | `DragFloat`, speed = `Step` or `max(abs(v) * 0.01, 0.01)` | format `%.3f`, `AlwaysClamp` |
| Vec2/3/4 | per-component `DragFloat` with coloured X/Y/Z/W labels (`AxisX/Y/Z`); when the value column cannot give each number the width of `-1234.567` (the default Inspector width, three numbers), they move to a line of their own under the label, across both columns (`InspectorModel::GetVectorFieldLayout`, `Widgets::BeginFullRow`), like Unity's narrow Inspector | per-axis MixedValue and `setField` pointer |
| Quat | Euler degrees, per component | continuity via Euler hints (§13.2.1) |
| Color3/Color4 | a `ColorButton` swatch as wide as the field that opens `ColorPicker3/4` in a popup (`ImGuiColorEditFlags_Float`; `HDR` when the field metadata says so); a click on the swatch closes an open picker. The popup lets a left press outside it through (`EditorUI::SetClickThroughPopup`, also with the picker's own options popup on top of it): the picker closes and the press still does what it was aimed at, as with Unity's Color window. A Project browser tile starts its drag, a Hierarchy row or an object in the Scene view is selected, a click on empty Scene view or Hierarchy space clears the selection (the Inspector then leaves the material), a toolbar button acts | one merge session per picker popup |
| Enum | `BeginCombo` over `EnumNames` | |
| String | `InputText(std::string*)` from `imgui_stdlib` **[V]** | LiveEdit off |
| Entity | object field: icon + name in a frame, drop target `MP_ENTITIES` (single), ◎ button opens a searchable picker; click pings the entity | `None` clears |
| Asset | object field filtered by `FieldInfo::AssetType`: thumbnail, name, drop target `MP_ASSETS` of matching type, ◎ picker listing assets of that type with search | type mismatch shows a red outline during the drag |
| Array | header with element count field, reorderable rows (drag handle), +/- buttons | `component.setField` with `Materials/1` pointers. An array of assets takes `MP_ASSETS` on its first line, the row's label included: the assets of the element type are appended (the others left out; none of them: a red outline), which is how an empty list, such as a new renderer's materials, is filled by dragging |
| Array of three Bools (`FieldPresentation::AxisToggles`: `glm::bvec3`, the Rigidbody's Freeze Position and Freeze Rotation) | three checkboxes labelled X, Y and Z on one row (`FieldDrawer::DrawAxisToggles`), never the list with +/- buttons: the value always has three elements | per-axis MixedValue; a click sends that axis only (`FreezeRotation/1`), so several targets keep the axes they differ in |
| Map | key/value table | script properties |

**Number fields type on a click**, like Unity's: `EditorUI::ConfigureImGui` sets
`io.ConfigDragClickToInputText`, so a click that does not move the mouse turns any drag field (vector
components, colour picker channels, every panel's numbers) into text input with its value selected; Enter,
Tab or a click elsewhere applies the typed number as one command (one undo step), Escape cancels, and
dragging still scrubs. A colour picker's channels apply as they are typed, inside the picker's one undo
step (§5.3); Escape there restores the channel's exact value, Tab keeps it and moves on. Value sliders are `Widgets::SliderField` (a slider plus such a number field; the
slider rounds to the number's format and takes no text; typed numbers are clamped to the slider's range
only with `ImGuiSliderFlags_AlwaysClamp`, which callers whose real range is wider than the slider leave out),
and float text fields
are `Widgets::InputNumber`: applied once on Enter, Tab or focus loss (no `EnterReturnsTrue`, which reports
Enter only), and only when something was typed (the text differs from the one it started with; Escape reverts
it), because ImGui reads the shown text back whenever the field is left and would round a stored 1/60 to
0.01667. A mixed value (several targets that differ, numbers or text) confirmed with Enter without typing
changes nothing (ImGui reports that Enter as an edit). The Inspector keeps showing the target
whose field takes typed text until the typing ends, so a click that selects something else (Hierarchy, Project
browser, Scene view) still applies the typed number to the target it was typed for.

`Category` metadata groups fields under `SeparatorText`. `ReadOnly` fields use `BeginDisabled`.
`Runtime` fields are shown only in play mode, read-only. Tooltips from `FieldInfo::Tooltip`
(`SetItemTooltip`).

**Script component**: one sub-card per script entry (title = script file name; enabled checkbox =
entry `Enabled`; properties from the script's declared `Properties` table, with `default`, `min`,
`max`, `tooltip`, `type` metadata supplied by the scripting module; Edit Script opens the external
editor; a missing script shows a warning box with the stored property values preserved).

**Add Component** button at the bottom opens a popup as wide as the inspector:

- The search field is focused on open (`SetKeyboardFocusHere`).
- Empty search: one heading per `ComponentInfo::Category`, the categories and their components in
  registration order (each component under the first heading of its category).
  Non-empty: a flat list ranked by fuzzy score (case-insensitive subsequence; bonus for word
  starts and prefix; ties in the grouped order). The main menu's Component menu shows the same order
  (`InspectorModel::GetComponentsToAdd`), one submenu per category.
- Keys: Up/Down move, Enter adds, Escape closes (ImGui's text field takes the first press, which also
  undoes what was typed since the field last took the keyboard; the second closes). Mouse: click adds;
  a click in the list that adds nothing (a heading, the scrollbar, an added component) leaves the
  keyboard in the search.
- Offers what the main menu's Component menu offers (`InspectorModel::IsOfferedToAdd`: no hidden,
  required or run-time only components, and no Script: scripts are assets, dropped on the Inspector or
  attached with `lua.attach`). A component every selected entity already has is listed as added
  (disabled, a check mark, the tooltip says so; the keyboard skips it), so searching for it finds it,
  like the Component menu (`InspectorModel::HasEverywhere`, which stops at the first entity without it,
  remembered by `ComponentPresenceCache` until the targets, the scene or the undo history change, or for
  half a second; a click that finds nothing left to add queues nothing; the hovered row's tooltip counts
  them). With several entities selected it adds to those lacking it
  (`component.add` of those entities, with `ifMissing`); the tooltips say "inspected" entities while
  the Inspector is locked.

#### 13.2.1 Euler hints

Showing a quaternion as Euler angles each frame flips between equivalent solutions (e.g. (180, 0,
180) and (0, 180, 0)). The inspector keeps `EulerHint[uuid]`: the last Euler triple the user typed,
or the one shown last. When the quaternion changes from elsewhere (gizmo, script, undo), it
displays `Math::QuatToEulerDegreesNear(q, hint)`:

1. `e = QuatToEulerDegrees(q)` (glm convention, Architecture §4.3).
2. Candidates `e` and `(e.x + 180, 180 - e.y, e.z + 180)` (the other solution of the same
   X-then-Y-then-Z rotation).
3. For each component add the multiple of 360 that brings it within ±180 of the hint.
4. Pick the candidate with the smallest L1 distance to the hint.

RPC results use the canonical `QuatToEulerDegrees` (no hints) so they are deterministic.

#### 13.2.2 Asset inspectors

| Asset | Inspector |
|-------|-----------|
| Material | every PBR field (Architecture §5 `Material` keys), texture slots as asset fields with thumbnails, preview (sphere/cube/plane, drag to rotate) rendered by the renderer's preview utility; edits through `material.set` (merge sessions per widget); materials that are model sub-assets are read-only with "Create editable copy" (`material.create` from values) |
| Texture2D / EnvironmentMap | preview with channel toggles and mip slider; import settings (sRGB, mipmaps, filter, wrap, max size) edited on a pending copy with **Apply**/**Revert** (`asset.setImportSettings`); EnvironmentMap adds "Use as Sky" (`hdri.apply`) |
| Model | "Instantiate"; Contents: the sub-assets (meshes, materials, textures, skeletons, animation clips), each a drag source (`MP_ASSETS`) for the Scene view and the Hierarchy (§14.1); import settings with Apply/Revert |
| AudioClip | format info, load type (decompressed/streamed, Architecture §4.10), play/stop preview through `AudioEngine` preview voice |
| LuaScript | read-only monospace preview (first 500 lines), Open in External Editor, `lua.check` result inline |
| Font | sample text at 3 sizes |
| Scene | Open button |
| Prefab | root components read-only, Instantiate |
| PluginAssembly | assembly name, build status, Rebuild |

### 13.3 Project browser

**Layout**: left pane folder tree (`Assets` root; resizable with a child splitter), right pane with
breadcrumbs (`Assets > Models > Props`, each clickable, also a drop target), search field, the
grid or list, and a bottom bar (selected asset path, zoom slider 0–1).

**Model** (`ProjectBrowserModel`, pure): entries of the current folder (folders first, then assets,
both in natural order so `Item2` sorts before `Item10`), optional expanded sub-assets for models,
and search results across all folders when the search field is non-empty. Query syntax: words
(AND, case-insensitive substring on the file name), `"quoted phrase"`, `t:Material` type filter
(several `t:` = OR). The model rebuilds when `AssetManager::GetVersion()` or the folder/query
changes.

**View**: zoom 0 = list mode (16 px icons, one row per item); zoom > 0 = grid with tile size
`lerp(64, 128, zoom) * UiScale`. Rows of tiles are clipped with `ImGuiListClipper`; only visible
items request thumbnails. Multi-select uses `BeginMultiSelect` with `BoxSelect2d` for the grid
(`BoxSelect1d` in list mode) **[V]**.

| Input | Result |
|-------|--------|
| Double-click / Enter | folder: open; Scene: `scene.open` (prompts for unsaved changes); script: external editor; other: select |
| F2 | rename inline (`asset.rename`) |
| Ctrl+D | `asset.duplicate` |
| Delete (Cmd+Backspace) | confirmation prompt, then `asset.delete` (undoable through the stash, §6.2) |
| Backspace / Alt+↑ | parent folder |
| Ctrl+F | focus search |
| Right-click | Create ▸ (Folder, Scene, Material, Unlit Material, Surface Shader, Lua Script, Animator Controller; every Create menu lists `ProjectBrowserModel::GetCreateKinds()`, and each item is one `asset.create`; the new asset is selected and renamed inline once it appears, so the Inspector shows it while it is named, and it stays selected under the new name), Open, Rename, Duplicate, Delete, Reimport, Copy Path, Show in Explorer/Finder/File Manager (`Platform::RevealInFileBrowser`), Properties (selects) |
| Right-click a folder in the tree | shows the folder (like a click, which also ends a search) and offers Create ▸ in it (the new asset starts in rename mode), Rename (inline in the tree; a shown folder stays shown under its new name), Delete (the confirmation prompt), Copy Path, Show in Explorer; Assets itself is never renamed or deleted |
| Right-click the tree's empty area | the content's empty-area menu: Create ▸ in the shown folder (Assets while searching), Show in Explorer, Refresh |

Drag sources: assets → `MP_ASSETS`; folders → `MP_FOLDERS`. A plain press selects nothing until the
release, on a selected entry or not (Unity's Project window; Ctrl and Shift act on the press): a click
without moving selects that entry alone, a drag carries the selection the entry is part of, or the entry
alone, and leaves the selection as it was. The Inspector so stays on the selected entity while a material,
a controller or a clip is dragged onto one of its fields (§13.2), like the Hierarchy. The held entry shows
as selected meanwhile. The drag's tooltip shows the entry and, under it, what the
target under the mouse would do (§14.1). Drop targets: folders and breadcrumb
items accept `MP_ASSETS`/`MP_FOLDERS` (`asset.move`); the content area accepts `MP_ENTITIES`
(Unity behaviour: dragging an entity into the Project creates a prefab → `prefab.create`). OS file
drops on the window import into the current folder (`asset.import`).

**Thumbnails** (§21) replace type icons when ready; until then the type icon is drawn at tile size.

### 13.4 Console

**Toolbar**: Clear, Collapse toggle, Clear on Play, Error Pause, Clear on Build, search
(`ImGuiTextFilter::DrawWithHint`; since 1.93.0 a space means AND, `-word` excludes, `"quoted"`
matches a phrase **[V]**), and three toggle buttons with counts (Info, Warning, Error), plus a
source filter ▾ (Engine, Script, Plugin, Editor, Remote).

**Model** (`ConsoleModel`): copies new entries from `LogBuffer` since the last sequence number each
frame (bounded ring, 10,000 entries), keeps counts per level, and in collapse mode groups identical
(level, source, message, file, line) entries with a count badge. Filtering is incremental.

**View**: rows of uniform height with `ImGuiListClipper`; Mono font; icon by level; timestamp
column (toggle). A splitter separates the details pane: full message and stack trace in a
read-only `InputTextMultiline` (selectable text), `file:line` segments as `TextLink` that open the
script in the external editor at the line. Click selects; double-click opens the first
`file:line`; Ctrl+C copies the selected entry. Auto-scroll while at the bottom.

### 13.5 Scene view

See §15.

### 13.6 Game view

See §16.

### 13.7 Lighting

Two sections, both editing the **active scene** through commands:

- **Environment**: the first active `SkyLightComponent` (Architecture §4.6): Environment asset
  field, Intensity, Rotation, Show Skybox, Skybox Blur; buttons "Browse Poly Haven…" (opens §13.10)
  and "Create Sky Light" when none exists (`entity.create { preset: SkyLight }`).
- **Post-processing**: the first active `PostProcessComponent`, drawn with the generic field
  drawers; "Create Post-processing" when none exists.

New scenes from the "Basic" template already contain a Sky Light (`Builtin/DefaultSky`) and
Post-processing (RemoteControl.md `scene.new`).

### 13.8 Project Settings

Left: category list (Player, Physics, Scripting, Network, Input, Tags and Layers, Scenes), search field filtering settings by
label. Right: the category's fields from the project settings reflection, edited with
`project.setSettings` (merge patch; undoable; written to the `.mproj` atomically after each change,
Unity also writes settings immediately).

- **Physics** includes the 32-layer collision matrix, drawn as a table with
  `ImGuiTableColumnFlags_AngledHeader` columns and `TableAngledHeadersRow()` **[V]**; only named
  layers are shown, as in Unity.
- **Input**: action maps (pick, add, rename, remove, enabled at start) and their actions with bindings:
  control paths typed or picked from a menu per device, composite parts, modifier, dead zone, scale
  (InputActions.md §7). The whole `Input` section goes in one patch per edit.
- **Navigation** is not a settings page: surfaces and agents are components; the Inspector shows Bake under a
  NavMeshSurface (`navigation.bake`) and the Scene view's toolbar toggles the navmesh overlay (Navigation.md §6).
- **Audio**: the mixer's buses (AudioMixer.md §7): name, parent, volume (dB drag, one patch on release),
  mute, solo and each bus's effects (type, enabled, cutoff or delay parameters), add and remove. The
  whole `Audio` section goes in one patch per edit; removing a bus moves its children to its parent.
- **Tags and Layers**: tag list with add/remove, 32 layer name fields (layer 0 "Default" read-only).
- **Scenes**: start scene asset field.

### 13.9 Build

Output folder (FileDialog, SelectFolder), configuration (Dist, Release), Clean output folder,
Verify after build (frames field, default 120), buttons **Build** and **Build And Run**. Running
builds show progress, the live log tail and Cancel (`editor.cancelTask`). Completion posts a
notification with Reveal / Run actions. Everything goes through `build.export` and `build.run`
(RemoteControl.md §5.14); the window is a form for their parameters.

### 13.10 Poly Haven HDRI browser

**Data source** (verified 2026-12-04 with live requests) **[V]**:

| Request | Use | Facts |
|---------|-----|-------|
| `GET https://api.polyhaven.com/assets?type=hdris` | full catalogue (one request) | object keyed by asset id; 1,000 entries today; fields used: `name`, `categories[]`, `tags[]`, `authors{name: role}`, `date_published` (Unix s), `download_count`, `max_resolution [w, h]`, `thumbnail_url`, `img_version` (may be absent); `Cache-Control: public, max-age=43200` |
| `GET https://api.polyhaven.com/files/{id}` | download URLs | `{ "hdri": { "1k": { "hdr": { "url", "size", "md5" }, "exr": {...} }, ... }, "tonemapped": {...}, "colorchart"?, "backplates"? }`; resolution keys are **unordered** (`8k, 16k, 4k, 24k, 2k, 1k`), sort numerically |
| `GET https://api.polyhaven.com/info/{id}` | details | same fields as a catalogue entry plus `description`, `info` (free text; may contain mis-encoded characters, display as-is) |
| `GET https://api.polyhaven.com/categories/hdris` | category counts | `{"all": 1001, "outdoor": 708, ...}` (legacy endpoint) |
| `thumbnail_url` | grid thumbnails | e.g. `https://cdn.polyhaven.com/asset_img/thumbs/kloppenheim_06_puresky.png?width=256&height=256&format=webp&v=2602f66e` → **rewrite `format=webp` to `format=jpg`** (stb_image cannot decode WebP; the CDN returns `image/jpeg` JFIF for `jpg`/`jpeg` and PNG for `png` or no format). Output fits the box keeping the 4:3 aspect: 256×192 for `width=256&height=256`, 512×384 for `width=512` |

File URLs look like `https://dl.polyhaven.org/file/ph-assets/HDRIs/hdr/2k/<id>_2k.hdr` but must
always be taken from `/files/{id}`. Only the `hdr` format is used (stb_image reads Radiance RGBE;
no EXR support). `GET /search?q=…&t=hdris` exists (semantic ranking, returns 429 with
`Retry-After` when rate-limited) but the browser filters the cached catalogue locally (offline-safe,
deterministic).

**Terms** (Poly Haven Public API ToS, read 2026-12-04) **[V]**: API calls must send a unique
User-Agent naming the software (§2.4) → `User-Agent: Melaphyre-Editor/<version>`; software built on
the live API must show a lightweight "Powered by Poly Haven" credit near the content (§2.5); the
assets are CC0 with no attribution requirement. The panel footer therefore shows
"Powered by Poly Haven" as a `TextLinkOpenURL` to `https://polyhaven.com`.

**Caching** (per user, shared by projects): `<user data>/Melaphyre/Cache/PolyHaven/assets.json`
(raw response + fetch time; refreshed when older than 12 h or on Refresh) and
`.../thumbs/<id>-<img_version or files_hash prefix>-<width>.jpg`. Offline: the cached catalogue is
shown with a banner; requests fail with notifications.

**UI**: top bar (search over name/tags/categories, category combo from the catalogue's `categories`
with counts, sort Popular/Newest/Name, resolution combo 1k/2k/4k/8k with 2k default, Refresh),
virtualized thumbnail grid (thumbnails fetched lazily for visible tiles, at most 6 concurrent
requests), hover tooltip (name, authors, tags). Selecting a tile opens a details pane: 512 px
preview from the CDN, name, authors, categories, tags, max resolution, file sizes per resolution
from `/files/{id}`, license "CC0", buttons **Download** and **Download & Apply**; a check mark when
`Assets/HDRI/<id>_<res>.hdr` already exists. Downloads call `hdri.download` / `hdri.apply` (with
progress and Cancel in the status bar). 8k shows its size and asks for confirmation (~70 MB+).

**Client** (`PolyHavenClient`, editor):

```cpp
struct PolyHavenAsset
{
	std::string ID;
	std::string Name;
	std::vector<std::string> Categories;
	std::vector<std::string> Tags;
	std::vector<std::string> Authors;
	int64_t DatePublished = 0;
	int64_t DownloadCount = 0;
	glm::ivec2 MaxResolution{ 0 };
	std::string ThumbnailUrl;        // already rewritten to format=jpg
	std::string ImageVersion;
};

struct PolyHavenFile { std::string Resolution; std::string Url; uint64_t Size = 0; std::string Md5; };

class PolyHavenCatalog       // pure parsing and querying, unit-tested with recorded JSON fixtures
{
public:
	static Result<PolyHavenCatalog> Parse(std::string_view assetsJson);
	static Result<std::vector<PolyHavenFile>> ParseHdrFiles(std::string_view filesJson);   // sorted by resolution
	static std::string RewriteThumbnailUrl(std::string_view url, std::string_view format, uint32_t width);
	std::vector<const PolyHavenAsset*> Query(const PolyHavenQuery& query) const;
};
```

Downloads stream to `Library/Downloads/<id>_<res>.hdr.part`, verify `size` and `md5` (a small
RFC 1321 implementation in `Core/Hash`, tested with the RFC test suite), then atomically rename into
`Assets/HDRI/` and let the asset manager import it (type EnvironmentMap).

**HTTPS** is a new Platform service (§26): `Http::Get` / `Http::Download` with cancellation and
progress, implemented with WinHTTP on Windows (`WinHttpOpen` with
`WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY`, `WINHTTP_FLAG_SECURE`, `WINHTTP_OPTION_DECOMPRESSION`; symbols
checked in Windows SDK 10.0.28000 `winhttp.h` **[V]**) and libcurl on Linux and macOS (system
library; Linux loads `libcurl.so.4` with `dlopen` so a missing library disables the browser with a
clear message instead of preventing startup; options `CURLOPT_FOLLOWLOCATION`, `CURLOPT_USERAGENT`,
`CURLOPT_NOSIGNAL`, `CURLOPT_XFERINFOFUNCTION` for progress/cancel, `CURLOPT_LOW_SPEED_LIMIT/TIME`
for stalls) **[U]** (curl headers are not vendored; confirm against the system headers). Only
`https://` URLs are allowed except `http://127.0.0.1` for tests.

### 13.11 Preferences

Stored per user in `<user data>/Melaphyre/Preferences.yaml` (YAML, PascalCase, `FileVersion`),
saved atomically on change. Sections:

| Section | Settings |
|---------|----------|
| General | UI scale (0.75–2.0), load last project on start, focus Game view on Play, recent projects (MRU 10) |
| Colors | play-mode tint, gizmo axis colors (defaults from §9.1) |
| Scene View | camera fly speed, acceleration, invert Y, zoom-to-cursor, gizmo size, grid opacity |
| Keys | the shortcut table with rebinding (click a chord, press keys), conflict warnings, Reset |
| External Tools | script editor command and argument template (`code -g {file}:{line}`, `{file}` `{line}` placeholders), .NET SDK path override |
| Network | enable Poly Haven browser, offline mode |
| Remote Control | enable JSON-RPC server (default on), fixed port (0 = automatic), show remote activity, log remote commands at Info |

### 13.12 Undo History, Project Launcher, Status bar

- **Undo History**: list of entries (name, source icon for remote commands), the current position
  highlighted; clicking an entry undoes/redoes to it (`editor.undo`/`editor.redo` with steps).
- **Project Launcher** (no project open): recent projects with last-opened date, New Project (name,
  location via FileDialog, template Empty / 3D Starter / Plugin), Open Project (SelectFolder),
  Remove from list.
- **Status bar** (22 px): left, the last log entry (icon + message; click opens the Console);
  centre, background tasks (spinner, title, progress bar; click shows the task list with Cancel);
  right, remote control indicator (robot icon with the number of connected clients, pulses for
  1 s after each remote command; tooltip lists the last 5 remote commands; click toggles
  "Pause remote control", which makes the RPC server answer `Busy` with a message that the user
  paused it), and FPS in play mode.

---

## 14. Drag-and-drop payloads

Payload type names are ≤ 32 characters and must not start with `_` **[V]**. Payload bytes are
copied by ImGui and may outlive the source widget, so they hold IDs only and are validated on
delivery (entities can disappear mid-drag during play).

| Type | Bytes | Sources | Targets |
|------|-------|---------|---------|
| `MP_ENTITIES` | `uint64_t SceneGeneration` then `uint64_t` UUIDs (count = (size − 8) / 8) | Hierarchy rows | Hierarchy (reparent/reorder), Project content (create prefab), Entity object fields (first ID), Scene view (none) |
| `MP_ASSETS` | `uint64_t` asset handles | Project browser (the selection), a model's Contents in the Inspector | Scene view, Hierarchy (§14.1), Inspector asset fields and empty area, Project folders/breadcrumbs (move) |
| `MP_FOLDERS` | UTF-8 project-relative paths separated by `'\0'` | Project folder tree and grid | Project folders/breadcrumbs (move) |
| `_COL3F` / `_COL4F` | ImGui standard float colors **[V]** | ImGui color buttons | color fields |

`SceneGeneration` increments when the active scene object changes (Play/Stop, scene open), so a
drag started in edit mode cannot be delivered into the runtime scene. Encoding/decoding lives in
`UI/DragDropPayloads.cpp` and is unit-tested.

Escape cancels a drag (ImGui 1.92.5) **[V]**. Targets use `AcceptBeforeDelivery` to preview validity
and only act on `payload->IsDelivery()`.

### 14.1 Asset drops (Scene view and Hierarchy)

One definition of what dropping assets does: `AssetDropModel` (`Panels/Models`, no ImGui). The panels
describe where the drop is (`AssetDropTarget`: the entity under the cursor or the row, the Animator
entity, the material slot under the cursor, the parent, place and position of new entities) and the
modifiers (`AssetDropContext`); `AssetDropModel::Plan` returns the commands, one label line per asset
that drops (Actions), why the others do not (Refusals) and the material preview. Several assets in one
drop build on each other (a second audio clip sets the Audio Source the first added, a second animation
clip becomes another state of the controller the first created; new entities between rows follow one
another in the label's order) and run as one atomic `editor.batch`
(one undo entry, nothing left behind when a step fails; names escaped with
`JsonUtils::EscapeBatchReferences`); a single command runs as itself. Failures are notified like every
queued command's. Plans are made every frame while assets hover; what they look up on disk (existing
folders, a free controller name) is asked once per drag (`AssetDropLookups`, `EditorUI::GetDropLookups`,
emptied when the drag ends or the scene changes), and the drop itself plans against the disk as it is: a
file another program writes during the drag can make the label name a path the drop then numbers.

| Asset | On an entity (Hierarchy row, Scene view pick) | Between rows / below the rows | Scene view, nothing under the cursor |
|-------|-----------------------------------------------|-------------------------------|---------------------------------------|
| Prefab, Model | `prefab.instantiate` as the row's child (Scene view: at the point) | there (`parent`, `siblingIndex`) / a root | at the point |
| StaticMesh | an entity with a MeshRenderer, as the row's child | there / a root | at the point |
| Material | `material.assign` to its MeshRenderer or SkinnedMeshRenderer: the Hierarchy every slot; the Scene view the slot under the cursor, every slot with Alt (one slot: no choice); previewed while hovering (§15.6) | refused | refused |
| LuaScript | `lua.attach` | refused | refused |
| AudioClip | `component.set` of its Audio Source's clip, or `component.add` of one playing it | a new entity named after the clip with an Audio Source | the same, at the point |
| AnimatorController | `component.set` of its Animator's controller, or `component.add` of an Animator with it | refused | refused |
| AnimationClip | its Animator's controller: `animation.addState` (`unique`: "Walk 1" when "Walk" is taken; the controller is never replaced). Without one: `animation.createController` named after the entity next to the clip's model (else in the Create menus' folder, else Assets) under a free name, the clip as its default state, and `component.add`/`set` of the Animator; refused in play mode | refused | refused |
| EnvironmentMap | Scene view: `hdri.apply` (the scene's Sky Light) | refused | `hdri.apply` |
| other types | refused ("Wood (Texture2D) cannot be dropped here") | refused | refused |

The Scene view picks renderers, so controllers and clips go to the nearest entity with an Animator at or
above the picked one (an imported character's root), else to the picked entity; the Hierarchy uses the row.

**Feedback.** Drop targets call `EditorUI::SetDropFeedback` every frame a payload hovers them, and drag
sources (Project browser tiles, a model's contents in the Inspector, Hierarchy rows) draw it in their
tooltip under their own line (`EditorUI::DrawDropFeedback`: an accent arrow per action, a red cross per
refusal), so one label shows whatever is dragged where ("Add an Audio Source playing tone to Cube",
"Assign Red to slot 1 (Right), Alt: every slot", "Create Cube.controller with state Walk and add an
Animator to Cube"). A target's own `SetTooltip` would not do: a source drawn later in the frame replaces
the tooltip. Feedback set in the last frame still shows, for targets drawn after the source.

**Refused drops** draw no accent: a Hierarchy row or line in the error colour, the Scene view outlined in
it (once the pick under the cursor answered); releasing there does nothing, adds no undo entry and posts
no notification.

---

## 15. Scene view

### 15.1 Structure

The window (`###Scene`, zero padding, `NoScrollbar | NoScrollWithMouse`) contains:

1. An overlay strip at the top-left drawn over the image: shading (Lit / Unlit / Wireframe / Lit +
   Wireframe), lighting toggle, gizmos/icons toggle, grid toggle, colliders toggle, camera
   settings popup (FOV, speed, near clip, dynamic clipping), camera preview toggle.
2. The viewport `ImGui::Image(texture, size)`. It must stay an `Image` (no item ID): ImGuizmo only
   activates when **no** item is hovered or active (§15.4) **[V]**.
3. The transform gizmo (ImGuizmo), the scene orientation gizmo (top-right), the camera preview
   inset (bottom-right, 25 % size, when a camera is selected), and the fly-speed toast.

Viewport size changes are recorded and applied to the `SceneRenderer` at the next frame's render
step (§4.2); zero-size viewports skip rendering.

### 15.2 Editor camera controls (Unity-compatible)

Input comes from ImGui IO while the Scene view is hovered or holds mouse capture; it never reads the
engine `Input` (that belongs to the game). This also makes camera tests deterministic.

| Input | Action |
|-------|--------|
| RMB drag | look around (yaw/pitch about the eye) |
| RMB + W/A/S/D, Q/E | fly forward/left/back/right, down/up; Shift ×4 |
| RMB + wheel | fly speed × 1.2 per notch (0.01–100), shown as a toast |
| Alt + LMB drag | orbit around the pivot |
| Alt + RMB drag | dolly |
| MMB drag, or LMB drag with the Hand tool (Q) | pan |
| Wheel | dolly toward the pivot (distance × 0.9 per notch; toward the cursor when "zoom to cursor" is on) |
| F / double-click in Hierarchy | frame selection (fit bounds, 0.25 s ease-out) |
| Shift+F | frame and follow selection until the camera moves |
| Orientation gizmo: click an axis cone | look along that axis (animated) |
| Orientation gizmo: click the centre | toggle perspective / orthographic |
| Ctrl+Alt+F / Ctrl+Shift+F | move selection to the pivot / align selection with the view |

While RMB is held the cursor is hidden and unconstrained through `Window::SetCursorMode(Disabled)`
(`GLFW_CURSOR_DISABLED` **[V]**); this also works on Wayland, where warping the cursor is not
possible **[U]**.

```cpp
class EditorCamera
{
public:
	void OnUpdate(Timestep ts, const EditorCameraInput& input);   // input sampled from ImGui IO by the panel
	void Frame(const AABB& bounds, bool animate = true);
	void AlignTo(const glm::vec3& viewDirection, bool animate = true);
	void SetOrthographic(bool orthographic);
	void SetViewportSize(uint32_t width, uint32_t height);

	glm::mat4 GetViewMatrix() const;
	glm::mat4 GetProjection() const;          // engine: reversed-Z, infinite far (perspective), via Math/Projection.h
	glm::mat4 GetGizmoProjection() const;     // ImGuizmo only: conventional, see §15.4
	Ray ScreenPointToRay(const glm::vec2& viewportPixel) const;

	const glm::vec3& GetPivot() const { return m_Pivot; }
	float GetDistance() const { return m_Distance; }
private:
	glm::vec3 m_Pivot{ 0.0f };
	float m_Distance = 10.0f;
	float m_Yaw = 0.0f;
	float m_Pitch = -0.35f;
	float m_FieldOfView = 60.0f;
	float m_NearClip = 0.03f;                  // dynamic clipping: clamp(distance * 0.001, 0.01, 1.0)
	bool m_Orthographic = false;
	float m_OrthographicSize = 5.0f;
	float m_FlySpeed = 1.0f;
	CameraTransition m_Transition;            // time-based interpolation for Frame/AlignTo
};
```

Scene camera state (pivot, distance, yaw, pitch, ortho, speed) persists per scene in
`EditorState.yaml` and is exposed through `view.getCamera`/`view.setCamera`.

### 15.3 Picking and marquee selection

- **Click** (LMB press and release within `io.MouseDragThreshold`, not on a gizmo, no Alt):
  request the entity ID under the cursor from the `SceneRenderer`'s `R32_UINT` ID target; the
  readback completes asynchronously one or two frames later (Architecture §4.8), then
  `editor.select` (replace; Shift/Ctrl toggle). Clicking an entity inside a prefab instance selects
  the instance root first and the clicked entity on the next click (Unity). Clicking empty space
  clears the selection. Light/camera/audio icons write their entity IDs into the ID target, so they
  are clickable.
- **Marquee**: LMB drag starting on empty space draws a rectangle; on release, read back the ID
  target region and select the unique IDs (Shift/Ctrl add). Layers hidden or unpickable (toolbar
  Layers ▾) are ignored.
- The press records `ImGuizmo::IsOver()`; a press that started on a gizmo never picks.

### 15.4 Transform gizmo (ImGuizmo)

**Verified behaviour of the vendored ImGuizmo** (`src/ImGuizmo.cpp`) **[V]**:

| Aspect | Behaviour | Consequence |
|--------|-----------|-------------|
| Matrices | `float[16]` column-major, same memory layout as glm; internally row-vector maths (`v * M`) | pass `glm::value_ptr`; a returned delta `D` applies as `newWorld = D * oldWorld` in glm |
| Screen mapping | `worldToPos`: clip = `M * p`, divide by `w`, `y = 1 - y` | expects +Y up NDC, **no Vulkan Y flip** in the projection |
| Behind-camera culling | in `Manipulate`: `camSpacePosition = MVP * origin` (undivided clip); hidden when `!orthographic && clip.z < 0.001` | with reversed-Z the clip z of a point behind the camera is positive, so the gizmo is **drawn mirrored** instead of hidden. Probe: object behind the camera drew 0 vertices with `perspectiveRH_ZO` and 102 vertices with a reversed infinite projection |
| Ray picking | `ComputeCameraRay` unprojects NDC z = 0 and z = 1 − ε, keeps homogeneous points at infinity, picks the end nearest the eye | with a reversed infinite projection the infinity end is a direction compared against the eye position; probe with the eye at (0,0,−1), cursor 1 % right of centre: ray direction (−0.203, 0, −0.979) instead of (0.023, 0, −1.000) |
| Handedness | `rightHanded = projection.m[2][3] < 0` | holds for any right-handed perspective |
| Activation | `CanActivate()` = `IsMouseClicked(0) && !IsAnyItemHovered() && !IsAnyItemActive()` | viewport must be an `Image`, not `InvisibleButton`/`ImageButton`; hovered overlay widgets block activation (desired) |
| Hover test | `FindWindowByName(drawList->_OwnerName)` vs `g.HoveredWindow` | call `SetDrawlist()` inside the Scene window so the owner is that window |
| `IsOver()` | previous frame's hotspot accumulation, or any active drag | one frame latency; fine for click filtering |
| Delta semantics | translation result is absolute from drag start; rotation applies per-frame increments to the passed matrix; scale is absolute from drag start (`mScaleValueOrigin`); scale always uses LOCAL mode | keep our own gizmo matrix during a drag (below) |
| ID scope | `ImGuizmo::PushID/PopID`; `SetID` is deprecated. `IsUsing()` and `GetActiveHandleType()` answer only inside the scope of the gizmo being dragged (false / `MT_NONE` elsewhere) | one ID per viewport; read the drag's handle type before `PopID` (read after it, every scale drag counted as a move and kept the scale) |
| Release | `!io.MouseDown[0]` ends the drag inside `Manipulate` | detect the end with `IsUsing()` going false |

**Therefore** the gizmo gets its own projection:

```cpp
glm::mat4 EditorCamera::GetGizmoProjection() const
{
	// ImGuizmo culls with clip-space z < 0.001 and unprojects NDC z = 0 and 1: give it a conventional,
	// right-handed, zero-to-one, finite-far projection with +Y up. Never the engine's reversed-Z matrix.
	constexpr float GizmoFarClip = 10000.0f;
	const float aspect = static_cast<float>(m_ViewportWidth) / static_cast<float>(m_ViewportHeight);
	if (m_Orthographic)
	{
		const float halfHeight = m_OrthographicSize;
		const float halfWidth = halfHeight * aspect;
		return glm::orthoRH_ZO(-halfWidth, halfWidth, -halfHeight, halfHeight, -GizmoFarClip, GizmoFarClip);
	}
	return glm::perspectiveRH_ZO(glm::radians(m_FieldOfView), aspect, m_NearClip, GizmoFarClip);
}
```

The x/y screen projection is identical to the engine's, so gizmos line up with the rendered image.

**Per-frame glue** (Scene window, after the `Image`):

```cpp
void TransformGizmo::Draw(EditorContext& editor, const ViewportRect& rect)
{
	const EditorCamera& camera = editor.GetSceneCamera();
	ImGuizmo::SetDrawlist();
	ImGuizmo::SetRect(rect.Min.x, rect.Min.y, rect.Size.x, rect.Size.y);
	ImGuizmo::SetOrthographic(camera.IsOrthographic());
	ImGuizmo::SetGizmoSizeClipSpace(0.12f * editor.GetPreferences().GetGizmoScale());

	if (!ImGuizmo::IsUsing())
		m_GizmoMatrix = ComputeGizmoFrame(editor);           // pivot (Pivot/Center) and orientation (Local/Global), unit scale

	const glm::mat4 view = camera.GetViewMatrix();
	const glm::mat4 projection = camera.GetGizmoProjection();
	const bool snap = ImGui::IsKeyDown(ImGuiMod_Ctrl);       // Cmd on macOS
	const float* snapValues = snap ? m_Snap.ValuesFor(m_Tool) : nullptr;

	ImGuizmo::PushID(static_cast<int>(m_ViewportId));
	const bool wasUsing = m_Dragging;
	ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), ToOperation(m_Tool), ToMode(m_Space), glm::value_ptr(m_GizmoMatrix), nullptr, snapValues);
	m_Dragging = ImGuizmo::IsUsing();
	ImGuizmo::PopID();

	if (m_Dragging && !wasUsing)
		BeginDrag(editor);                                     // capture targets' start world matrices, open merge session
	if (m_Dragging)
		SubmitTransforms(editor);                              // GizmoMath::Apply(...) → one component.set per frame, merged
	if (!m_Dragging && wasUsing)
		m_MergeSession.Close();
}
```

**Multi-selection maths** (`Viewport/GizmoMath`, pure and unit-tested):

```cpp
struct GizmoTarget
{
	UUID Entity = 0;
	glm::mat4 StartWorld{ 1.0f };
	glm::mat4 ParentWorld{ 1.0f };
	glm::vec3 StartLocalScale{ 1.0f };
};

// Returns the new local TRS of every target (selection roots only) for a gizmo frame that moved from
// gizmoStart to gizmoNow. Translate/Rotate: D = gizmoNow * inverse(gizmoStart), world_i = D * StartWorld_i,
// local_i = inverse(ParentWorld_i) * world_i, decomposed with Math::DecomposeTransform.
// Scale: r = per-axis scale of gizmoNow (frames have unit scale at start); localScale_i = StartLocalScale_i * r;
// in Center pivot mode positions also scale about the gizmo origin along the gizmo axes.
std::vector<LocalTransform> ApplyGizmo(std::span<const GizmoTarget> targets, const glm::mat4& gizmoStart, const glm::mat4& gizmoNow, GizmoOperation operation, PivotMode pivot);
```

Working from the start state every frame means no drift and an exact result after a cancelled or
reverted drag. Zero or negative scales are clamped by ImGuizmo to 0.001 **[V]**; NaN results
(degenerate matrices) are rejected before submitting.

Snapping defaults: Move 0.25 per axis, Rotate 15°, Scale 0.1 (ratio steps). Style: ImGuizmo
`GetStyle()` colors set from `AxisX/Y/Z`, `GizmoSelected`; line thicknesses scaled by `UiScale`.
Gizmos are available in play mode (changes are transient, §8).

### 15.5 Scene orientation gizmo

Our own widget (top-right, 80 px): three positive axis cones (X/Y/Z colours, labelled), three grey
negative stubs, a centre cube. Geometry is the camera rotation applied to unit axes and drawn with
`ImDrawList` (back-to-front by view-space depth). Hit testing is a pure function
(`SceneGizmo::HitTest(cursor, rotation, rect)`), clicking an axis calls `EditorCamera::AlignTo`,
the centre toggles the projection. `ImGuizmo::ViewManipulate` is not used: it rewrites the view
matrix through `LookAt` with a 40-frame (frame-count, not time-based) interpolation, keeps static
state, and the header carries a patent notice for the cube design **[V]**.

### 15.6 Drag and drop into the view

What each asset does is the shared drop model's (§14.1, `SceneViewPanel::PlanAssetDrop`). New entities
land at `ComputePlacementPoint`: on the y = 0 plane under the cursor within reach, else under the cursor
at the pivot's depth, else 10 m in front of the camera.

**The entity under the cursor.** While assets that need an entity hover the view, the panel asks the Scene
view's renderer for an asynchronous pick under the cursor (`SceneRenderer::RequestPickResult`; `HoverPick`
keeps one in flight, asks again when the cursor moves or what a pick depends on changes, and drops answers
of a hover that ended). A pick depends on the scene's edits, the camera, the view's size, the icons (they
take picks; the DPI scale sizes them), the game's frame while it plays (play mode shows no preview), a
standing animation preview's time and Alt. The answer comes a frame or two later; until the first one nothing is
claimed. On release the drop uses that answer when it is of the release point and of all that, so it does
what the label and the preview said. Otherwise (the cursor moved in the last frames, the answer is still on
its way, the camera or the scene changed) it picks there at once in the view as it shows, preview included
(`EditorViewportService::PickAsShown`), so it does what the screen shows, except where a previewed object
keeps its own faces (below). A playing animation preview
does not count: the hover would pick again every frame for as long as it plays, so its label can lag behind
the pose. `view.pick` and `view.getStats` render the Scene view's renderer without the preview and leave the
hover's waiting pick to the view's own next frame (`SceneRendererOptions::ServePicks`). Picks name the
**material slot** too: the render scene gives every draw item (one per submesh) its
own pick ID (`RenderScene::GetPickSubmeshes`, `PickResult::Submesh`; `view.pick` reports it as `slot`).

**Slot rule.** A material dropped on a renderer with several slots goes to the slot under the cursor; with
Alt held at the release, to every slot (Unity). One slot needs no choice. The Hierarchy knows no slot: every
slot. "Every slot" is one per submesh of the mesh and every slot the renderer lists beyond them
(`material.assign` without `slot`).

**Material preview.** While a material hovers a renderer, the Scene view draws that renderer with the
dragged material in the slot or slots the drop would use (`EditorViewportService::SetMaterialPreview`, a
`MaterialOverride` the Scene view's own frames pass to `SceneRendererOptions::MaterialOverrides`; the render
scene substitutes it while extracting draw items, the scene does not change). The picks under the cursor come
from those frames, so overridden renderers write their pick IDs with their geometry (`OverridePickPass`),
where the preview's faces or their own material's show: a blended or cut-out preview keeps its object as the
target, and so does a one-sided preview on a two-sided card seen from behind: the preview hides the card and
the screen shows what is behind it, while the label and the release stay on the card. Render-only: no command, no component change, no
undo entry, no dirty flag, never in a save; the Game view, camera previews, captures (`view.screenshot`),
`view.pick`, `view.getStats` and play mode never see it (the panel shows none while playing). It ends when the
cursor leaves the object or the view, the drag is cancelled (Escape) or released elsewhere, the view stops
being drawn (`OnNotDrawn`, the panel's destructor), and at the drop, where the real assignment takes over.

### 15.7 Overlays

Grid, icons, colliders, camera frustums, selection outline and debug lines are renderer overlays
(Architecture §4.8); the Scene view passes an `EditorOverlaySettings` struct (from the overlay strip)
to its `SceneRenderer`. The camera preview inset renders the selected camera with a second, low
resolution `SceneRenderer`.

The **selection's colliders** are always outlined (`ColliderGizmos::AddSelection`, Unity's collider
gizmos): the colliders and Character Controllers of the selected entities and of everything below them, in
the colours of the scene-wide outlines (`ColliderWireColors`: solid green, trigger blue, skipped red), each
entity once however the selection nests, in edit and play mode. That is how a capsule is sized against its
model. The "Collider outlines" toggle draws the same lines for every entity of the scene instead (off by
default); with it on, the selection adds none of its own.

---

## 16. Game view

### 16.1 Toolbar and sizing

Toolbar row (`PanelToolbarBg`): aspect ▾, scale slider (0.25×–4× for fixed resolutions), Maximize
on Play, Mute Audio, Stats (FPS, frame time, draw calls, triangles from the renderer), Gizmos (debug
draw in the Game view).

Aspect options: Free Aspect (fills the panel), 16:9, 16:10, 21:9, 4:3, 5:4, 9:16, Player resolution
(`ProjectSettings.Player.Width/Height`), 1280×720, 1920×1080, 2560×1440, 3840×2160, plus user
entries stored in preferences. Fixed aspects letterbox with `AppBg`. The chosen size is the render
target size and what `Screen.width/height` report. The same state is set by
`view.setGameResolution`.

### 16.2 Input focus routing

```cpp
bool GameViewInputRouter::OwnsInput() const
{
	return m_PlayMode.IsPlaying() && !m_PlayMode.IsPaused()
		&& m_WindowFocused                      // ImGui::IsWindowFocused() sampled inside the Game window
		&& !ImGui::GetIO().WantTextInput        // no text field active anywhere
		&& !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
}
```

- When `OwnsInput()` is true, `EditorLayer::OnEvent` forwards key, char, button, scroll and
  cursor events to the engine `Input`. Mouse positions are remapped to render-target pixels
  (`(mouse - imageMin) * renderSize / imageSize`, top-left origin, values may lie outside).
  Otherwise nothing is forwarded.
- When ownership is lost (focus change, pause, popup) the router calls `Input::ResetState()` so no
  key stays pressed.
- Clicking the Game view during play focuses it (Unity). Editor shortcuts with modifiers
  (Ctrl+P, Ctrl+Shift+P) stay global; single-key editor shortcuts are scoped to other panels and
  never fire while the game has focus (§17).
- **Cursor lock** requested by the game is honoured only while the router owns input:
  `Window::SetCursorMode(Disabled)` plus `ImGuiConfigFlags_NoMouse` so ImGui ignores the virtual
  cursor. Escape releases the lock (and is still delivered to the game); losing focus or Stop also
  releases it.
- Injected input (`input.*` commands) bypasses the router and works in headless mode and while the
  Game view is unfocused (RemoteControl.md §5.12).

---

## 17. Keyboard shortcuts

### 17.1 Registry

```cpp
enum class ShortcutScope { Global = 0, SceneView, GameView, Hierarchy, Project, Inspector, Console };

struct ShortcutAction
{
	std::string ID;                       // "Edit/Undo"
	std::string DisplayName;
	ShortcutScope Scope = ShortcutScope::Global;
	std::vector<ImGuiKeyChord> Defaults;  // several chords allowed (Ctrl+Y and Ctrl+Shift+Z)
	bool Repeat = false;
	std::function<void()> Invoke;         // usually enqueues or executes a command
};

class ShortcutRegistry
{
public:
	void Register(ShortcutAction action);
	void ProcessScope(ShortcutScope scope);                 // call inside the panel's Begin/End (Global: once per frame)
	static std::optional<ImGuiKeyChord> ParseChord(std::string_view text);   // "Ctrl+Shift+Z"
	static std::string FormatChord(ImGuiKeyChord chord);     // "Cmd+Shift+Z" on macOS
	std::vector<ShortcutConflict> FindConflicts() const;
};
```

- Panel scopes call `ImGui::Shortcut(chord, ImGuiInputFlags_RouteFocused [| Repeat])` inside their
  window, so the deepest focused window wins and an active `InputText` keeps its own keys **[V]**
  (routing comments in imgui.h). Global actions use `ImGuiInputFlags_RouteGlobal`; Play/Pause/Step
  add `RouteOverFocused` so they work while the Game view has focus.
- `ImGuiMod_Ctrl` maps to Cmd on macOS with `io.ConfigMacOSXBehaviors` (default on Apple) **[V]**.
- Persisted chords use our own key names (`"Ctrl+Shift+Z"`); `ImGui::GetKeyName()` is
  "debug only, not meant to be saved" **[V]**.
- Menus show the chord with `MenuItem(label, FormatChord(chord))`.

### 17.2 Default table

| Action | Default | Scope |
|--------|---------|-------|
| New / Open / Save / Save As scene | Ctrl+N / Ctrl+O / Ctrl+S / Ctrl+Shift+S | Global |
| Build Settings / Build And Run | Ctrl+Shift+B / Ctrl+B | Global |
| Undo / Redo | Ctrl+Z / Ctrl+Y, Ctrl+Shift+Z (repeat) | Global |
| Play / Pause / Step | Ctrl+P / Ctrl+Shift+P / Ctrl+Alt+P | Global (over focused) |
| Preferences | Ctrl+, | Global |
| Quick open windows | Ctrl+1 Scene, Ctrl+2 Game, Ctrl+3 Inspector, Ctrl+4 Hierarchy, Ctrl+5 Project, Ctrl+Shift+C Console | Global |
| Refresh assets | Ctrl+R | Global |
| Create Empty / Create Empty Child | Ctrl+Shift+N / Alt+Shift+N | Global |
| Add Component | Ctrl+Shift+A | Global (opens the popup in the Inspector) |
| Deselect All | Ctrl+Shift+D | Global |
| Move To View / Align With View | Ctrl+Alt+F / Ctrl+Shift+F | Global |
| Toggle active state | Alt+Shift+A | Global |
| Maximize hovered panel | Shift+Space | Global |
| Tools Hand/Move/Rotate/Scale/Transform | Q / W / E / R / Y | SceneView, Hierarchy |
| Pivot mode / Handle space | Z / X | SceneView, Hierarchy |
| Frame selected / Lock view to selected | F / Shift+F | SceneView, Hierarchy |
| Duplicate / Delete / Rename | Ctrl+D / Delete (Cmd+Backspace on macOS) / F2 (Enter on macOS) | Hierarchy, Project, SceneView (no rename) |
| Copy / Cut / Paste | Ctrl+C / Ctrl+X / Ctrl+V | Hierarchy, SceneView |
| Select All | Ctrl+A | Hierarchy, Project, SceneView |
| Find | Ctrl+F | Hierarchy, Project, Console, PolyHaven |
| Parent folder | Backspace, Alt+Up | Project |
| Copy entry | Ctrl+C | Console |
| Release cursor | Escape | GameView |
| Fly (with RMB) | W A S D Q E, Shift | SceneView |

The Help ▸ Keyboard Shortcuts window lists the live table. A unit test fails on conflicts in
overlapping scopes.

---

## 18. File dialogs (ImGui, no OS dialogs)

```cpp
enum class FileDialogMode { OpenFile = 0, OpenFiles, SaveFile, SelectFolder };

struct FileFilter { std::string Name; std::vector<std::string> Extensions; };   // { "Scenes", { ".scene" } }

struct FileDialogSpecification
{
	FileDialogMode Mode = FileDialogMode::OpenFile;
	std::string Title;
	std::filesystem::path InitialDirectory;
	std::string DefaultFileName;                          // SaveFile
	std::vector<FileFilter> Filters;
	std::optional<std::filesystem::path> RootLock;        // e.g. <project>/Assets for Save Scene As
	bool ConfirmOverwrite = true;
};

class FileDialog
{
public:
	void Open(const FileDialogSpecification& specification, std::function<void(std::vector<std::filesystem::path>)> onAccept);
	void Draw();                                          // once per frame from EditorLayer (modal popup)
	bool IsOpen() const;
};
```

- **Layout**: modal 760×480 (scaled): places sidebar (Project, Assets, Home, Desktop when it
  exists, recent folders from preferences, file-system roots from `Platform::GetFileSystemRoots()`:
  drive letters on Windows, `/` and mounted volumes elsewhere), breadcrumb plus editable path field
  (Ctrl+L), a sortable table (name, size, modified) with folders first and natural ordering, file
  name field and filter combo (Save/Open), New Folder, OK/Cancel.
- **Listing** runs on a task worker with a generation counter (network paths can block for
  seconds); `std::filesystem::directory_iterator(dir, directory_options::skip_permission_denied, ec)`
  with `std::error_code` overloads only (no exceptions); a spinner shows while listing; errors show
  inline ("Access denied").
- **Paths**: display with `FileSystem::ToUtf8(path)` (C++20 `u8string()` is `std::u8string`; never
  `path.string()` on Windows, which converts through the ANSI code page) and build paths from UTF-8
  with `FileSystem::PathFromUtf8`. Hidden files (dot files; Windows hidden attribute through
  `Platform::IsHiddenFile`) are behind a toggle.
- **Validation** (SaveFile): non-empty name; reject `<>:"/\|?*` and control characters on Windows,
  `/` and NUL elsewhere; reject Windows reserved names (CON, PRN, AUX, NUL, COM1–COM9, LPT1–LPT9)
  on every OS so projects stay portable; append the filter's extension when missing; ask before
  overwriting. `RootLock` keeps navigation and results inside the root (checked on the canonical
  path).
- **Keys**: type-to-filter, arrows, Enter accept/enter folder, Backspace parent, Escape cancel,
  double-click.

---

## 19. Notifications and background tasks

```cpp
enum class NotificationSeverity { Info = 0, Success, Warning, Error };

struct NotificationAction { std::string Label; std::function<void()> Invoke; };

struct NotificationSpecification
{
	NotificationSeverity Severity = NotificationSeverity::Info;
	std::string Title;
	std::string Message;
	float DurationSeconds = 0.0f;                  // 0: default by severity
	std::vector<NotificationAction> Actions;       // e.g. "Open Console", "Reveal"
	std::optional<TaskId> Task;                    // shows progress and Cancel
};

class NotificationCenter
{
public:
	NotificationId Post(const NotificationSpecification& specification);
	void Dismiss(NotificationId id);
	void Update(Timestep ts);
	void Draw();                                   // GUI only
};
```

- Toasts stack bottom-right above the status bar (max 5 visible, oldest first out), fade 150 ms,
  hover pauses the timer, click dismisses. Defaults: Info/Success 4 s, Warning 8 s, Error sticky.
- Windows: `NoDecoration | NoDocking | NoFocusOnAppearing | NoNav | NoSavedSettings |
  AlwaysAutoResize`, positioned from the main viewport work area.
- Every notification is also logged (unless it was created from a log entry). In headless mode
  `Draw` is never called and notifications are log-only.
- `EditorTaskManager` runs long work on workers with progress and cancellation tokens; completions
  run on the main thread in `Update()`. Tasks never touch scene or editor state from the worker.

---

## 20. Remote activity in the GUI

The GUI editor runs the same `RpcServer` as the headless editor (RemoteControl.md §6). Remote
commands execute between frames, show up in the status bar indicator and, when enabled, in the
Console with source "Remote". Remote commands never open modal UI: anything that would prompt
(unsaved changes) takes an explicit parameter or fails with `UnsavedChanges`. If a UI merge session
is open (the user is dragging), a remote command simply starts a new undo entry.

---

## 21. Thumbnails

`ThumbnailCache` provides `ImTextureRef GetThumbnail(AssetHandle, uint32_t size)` returning a
placeholder until ready.

| Asset | Generation |
|-------|------------|
| Texture2D, EnvironmentMap | CPU: decode on a worker (stb_image), box-downscale to 128 px, tonemap HDR (Reinhard) |
| Material | GPU: sphere preview with the default sky through the renderer's preview utility |
| Model, StaticMesh, Prefab | GPU: framed render of the bounds |
| others | type icon (no thumbnail) |

- Disk cache: `Library/Thumbnails/<handle>_<key16>.png` where `key16` is the first 16 hex digits of
  FNV-1a 64 over (file size, modification time, `.meta` bytes, generator version). Stale files for
  a handle are deleted when a new key is written; orphans are removed at project open.
- GPU budget: at most 2 renders per frame; requests are prioritized by the frame they were last
  requested (visible first). LRU of 512 GPU textures, released through NVRHI deferred release.
- Headless editors without a GPU skip GPU thumbnails; `asset.thumbnail` returns
  `GpuUnavailable` for those types.

---

## 22. Persistence summary

| File | Scope | Format | Contents |
|------|-------|--------|----------|
| `<project>/Library/EditorLayout.ini` | project, machine | ImGui ini + `[Melaphyre][Layout]` | docking, window sizes, tables |
| `<project>/Library/EditorState.yaml` | project, machine | YAML, `FileVersion: 1` | open windows, last scene, per-scene camera and hierarchy expansion, browser folder/zoom/mode, console toggles and filters, tool/pivot/space/snap, Game view aspect and options, inspector collapse states |
| `<project>/Library/EditorSession.json`, `EditorLock` | project | JSON / OS lock | RPC session (RemoteControl.md §6.3) |
| `<project>/Library/Thumbnails/`, `UndoStash/`, `Downloads/`, `Recovery/`, `Screenshots/`, `Logs/` | project | files | caches and transient data |
| `<user data>/Melaphyre/Preferences.yaml` | user | YAML | §13.11 |
| `<user data>/Melaphyre/Layouts/*.yaml` | user | YAML | named layouts (§10.3) |
| `<user data>/Melaphyre/Cache/PolyHaven/` | user | JSON, JPEG | catalogue and thumbnails |

All writers are atomic (temp + rename). Readers accept missing or unknown keys (defaults, warning
with file and key) and reject a newer `FileVersion` with a clear message, falling back to defaults.

**Crash recovery**: while a scene is dirty, the editor writes `Library/Recovery/<scene
handle>.scene` (same YAML as a scene) every 60 s and on abnormal shutdown paths it controls (signal,
parent process death, idle timeout); saving the scene deletes it. On project open, a recovery file
newer than its scene offers "Recover unsaved changes" (GUI prompt) and is reported by `project.info`
(RemoteControl.md §5.2).

---

## 23. Error handling

| Situation | Behaviour |
|-----------|-----------|
| Command failure from the UI | `CommandQueue::Flush` logs `Command 'x' failed: <message>` and posts a Warning/Error notification with the hint; the UI state re-reads the unchanged scene next frame |
| Missing asset referenced by a field | object field shows "Missing (Asset 1234)" in `Error` colour; selecting it logs the handle |
| Malformed `EditorState.yaml` / `Preferences.yaml` / layout | defaults, warning naming the file and the bad key |
| Missing font | `AddFontDefaultVector()` fallback, error log (§9.4) |
| ImGui recoverable errors | `io.ConfigErrorRecovery = true`; asserts on in Debug, `ConfigErrorRecoveryEnableAssert = false` in Release/Dist with `ConfigErrorRecoveryEnableDebugLog` routed to our log |
| ImGui ID conflicts | `io.ConfigDebugHighlightIdConflicts` on in Debug **[V]**; the UI harness fails a test when `ImGuiContext::DebugDrawIdConflictsCount` (imgui_internal.h) is non-zero **[V]** |
| Network failure (Poly Haven) | Warning notification with retry; cached data stays usable |
| GPU device lost / no GPU | viewports show a message; commands needing the GPU return `GpuUnavailable` |

---

## 24. Platform and compiler pitfalls

| Pitfall | Rule |
|---------|------|
| C++20 deprecates `\|` between different enum types; ImGui splits flags into public and `...Private_` enums (`ImGuiDockNodeFlags_DockSpace` is private). `ImGuiDockNodeFlags_NoTabBar \| ImGuiDockNodeFlags_NoResize` fails MSVC `/W4 /WX` with C5054 **[V]** (and GCC/Clang `-Wdeprecated-enum-enum-conversion`) | cast one side: `static_cast<ImGuiDockNodeFlags>(ImGuiDockNodeFlags_NoTabBar) \| ImGuiDockNodeFlags_NoResize`. `ImGuiMod_Ctrl \| ImGuiKey_S` is fine (same enum) **[V]** |
| `imgui_internal.h` errors if `IMGUI_DEFINE_MATH_OPERATORS` is defined after `imgui.h` was included **[V]** | define `IMGUI_DEFINE_MATH_OPERATORS` (and `IMGUI_DISABLE_OBSOLETE_FUNCTIONS`, which ImGui, its GLFW backend and ImGuizmo compile with **[V]**) as PUBLIC compile definitions of the ImGui target |
| ImGui and ImGuizmo headers under `/W4 /WX` | include them as SYSTEM (`/external:anglebrackets /external:W0`, `-isystem`) like all vendored code |
| `u8"..."` literals are `char8_t` in C++20 and do not convert to `const char*` | use plain literals with `/utf-8` (MSVC) and `\x` escapes for non-ASCII (the icon header already does) |
| `std::filesystem::path::string()` on Windows converts through the ANSI code page | `FileSystem::ToUtf8`/`PathFromUtf8` everywhere in UI code |
| Asset paths and case | asset references compare case-exactly on every OS; the asset manager warns when two paths differ only by case (works on Windows/macOS, breaks on Linux) |
| macOS modifiers | `ImGuiMod_Ctrl` = Cmd; delete is Cmd+Backspace; rename is Enter; menu labels show "Cmd" |
| HiDPI | Windows/X11 scale sizes and fonts (§9.5); macOS and Wayland rely on framebuffer scale |
| Wayland | no cursor warping; use disabled cursor mode for camera drags **[U]** |
| ImGui `Platform_OpenInShellFn` | the default uses `ShellExecuteW` on Windows and a blocking `fork`/`execvp("xdg-open")` + `waitpid` on POSIX **[V]**; set it to `Platform::OpenUrl` (non-blocking, logged) |
| Drawing code | 1.92.8 swapped `AddRect`/`AddPolyline`/`PathStroke` thickness/flags order; 1.93.0 strokes are inside for closed shapes and centred for lines; use `AddLineH/V` for crisp 1 px separators **[V]** |
| `stb_image_write` JPEG | call `stbi_write_jpg_to_func(func, ctx, w, h, comp, data, quality)` (declaration order) **[V]**; do not use the global `stbi_flip_vertically_on_write` from several threads |
| Thread safety | no ImGui call, font query or `CalcTextSize` off the main thread **[V]** |

---

## 25. Test plan

All tests use doctest in `Melaphyre-Tests/Editor/`, are deterministic (fixed timesteps, seeded
randomness, no sleeps) and run in `Scripts/test.py`.

### 25.1 Pure model tests (no ImGui, no GPU)

| Area | Cases |
|------|-------|
| `HierarchyModel` | flattening order, expand/collapse, filter by name and `t:Type`, rebuild on version change only, 10,000-entity build under 5 ms in Release |
| `ProjectBrowserModel` | natural sort, folders first, query parsing (words, quotes, `t:`), sub-asset expansion |
| `ConsoleModel` | level counts, collapse grouping, search incl/excl, ring overflow keeps counts consistent |
| `GizmoMath` | translate/rotate/scale for 1 and N targets, Pivot vs Center, Local vs Global, nested selection uses roots only, parent with non-uniform scale, cancelled drag returns exact start state, NaN rejection |
| `EditorCamera` | orbit/pan/dolly/fly maths, `Frame(AABB)` distance, `AlignTo`, fixed-dt interpolation end state, `ScreenPointToRay` vs ImGuizmo `ComputeMouseRay` with the gizmo projection (same ray) |
| `GetGizmoProjection` | ImGuizmo culls an object behind the camera (0 draw-list vertices) and draws one in front; regression test for the reversed-Z finding |
| Euler hints | `QuatToEulerDegreesNear`: round trip within 1e-4, continuity across 1,000 random small rotations, hint wraparound |
| Theme | every `ImGuiCol_` assigned; contrast of `Text` on `PanelBg` ≥ 7:1 and `TextDisabled` ≥ 3:1 |
| Fonts | with the real font files in a headless ImGui context: `FindGlyph(0xE005)->SourceIdx == 1` on every role (icons come from Font Awesome) |
| Shortcuts | parse/format round trip, macOS display, conflict detection, default table has no conflicts |
| Drag-drop payloads | encode/decode, wrong sizes rejected, generation mismatch rejected |
| Layout description | capture → YAML → apply → capture gives the same tree (in a headless ImGui context) |
| FileDialog model | validation rules, reserved names, extension append, `RootLock`, UTF-8 names (temp directories) |
| Notifications | lifetimes with fixed dt, hover pause, max visible |
| PlayModeController | every transition, Step = exactly one fixed frame, start-paused, error pause, selection restore |
| Poly Haven | `PolyHavenCatalog::Parse` on recorded fixtures (`Melaphyre-Tests/Editor/Data/PolyHaven/assets_hdris.json`, `files_kloppenheim_06_puresky.json`): resolution sorting, missing `img_version`, thumbnail URL rewrite (`webp` → `jpg`, absent format, extra parameters), queries; MD5 RFC 1321 vectors |

### 25.2 Command and undo tests (through `CommandRegistry`, AGENTS.md rule)

Table-driven: for every undoable command, `execute → assert → undo → assert initial state equals
(serialized scene/asset bytes) → redo → assert after-state`. Plus: merge sessions (N edits = 1
entry), cancelled drag leaves no entry, no-op command leaves no entry, nested commands in
`editor.batch` produce one entry, rollback after a failing step restores everything, play-mode
stack discarded on Stop, external file change purges entries, stack limits and stash cleanup,
dirty flag across save/undo.

### 25.3 Headless UI harness

`EditorUiHarness` creates an ImGui context without a platform window: `io.DisplaySize =
(1600, 900)`, `io.DeltaTime = 1/60`, `io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures`,
`io.IniFilename = nullptr`, real fonts, and a null texture backend that answers texture requests
after each `Render()` (the pattern the probe used **[V]**):

```cpp
void NullTextureBackend::Update()
{
	for (ImTextureData* texture : ImGui::GetPlatformIO().Textures)
	{
		if (texture->Status == ImTextureStatus_WantCreate || texture->Status == ImTextureStatus_WantUpdates)
		{
			texture->SetTexID(static_cast<ImTextureID>(1));
			texture->SetStatus(ImTextureStatus_OK);
		}
		else if (texture->Status == ImTextureStatus_WantDestroy && texture->UnusedFrames > 0)
		{
			texture->SetTexID(ImTextureID_Invalid);
			texture->SetStatus(ImTextureStatus_Destroyed);
		}
	}
}
```

Input is injected with `io.AddMousePosEvent`, `AddMouseButtonEvent`, `AddKeyEvent`,
`AddInputCharactersUTF8` over successive frames (`io.ConfigInputTrickleEventQueue` makes press and
release in one frame spread across frames, so tests advance frames between events). Viewports
render nothing (no GPU); picking uses a fake ID source. Scenarios:

- default layout node tree after frame 1;
- Hierarchy: click/Ctrl/Shift selection, drag A onto B (reparent), drag between rows (reorder),
  drag onto own child (rejected), F2 rename + Enter, Delete;
- asset drops on Hierarchy rows from the Project browser and a model's contents (`AssetDropUiTests.cpp`):
  an audio clip adds an Audio Source or sets its clip, a controller an Animator or its controller, a
  material reaches a SkinnedMeshRenderer, an animation clip makes `<entity>.controller` or a new state of
  the Animator's controller; below the rows an audio clip makes an entity named after it, between rows a
  sibling in that place; refused drops (a controller on empty space, a material on an entity without a
  renderer or between rows) leave no undo entry and no notification; several assets are one undo entry; the
  label by the cursor (`EditorUI::GetDropFeedback`) says what each does;
- Inspector: drag a float over 10 frames → one undo entry; Escape during the drag → no entry;
  MixedValue display with two entities; Add Component popup search + Enter;
- Project browser: rename, create material, drag asset onto folder; the folder tree's menus (Create in a
  node's folder, inline rename, delete, the empty area's Create);
- Create menus: the content's, the folder tree's and the main menu's Assets ▸ Create list the same items;
  Animator Controller makes a valid empty controller in rename mode as one undo entry;
- Component menu: a component every selected entity has is checked and disabled with a tooltip, one some
  have is added to the others (one undo entry); Add Component finds a present component, shown added;
- Animator: Create Controller on an instantiated model makes `<model>.controller` next to it with a state
  per clip (Idle, else a clip with "idle" as a word of its name, else the first, is the default) and
  assigns it, one undo entry; on an entity without a model an empty `<entity>.controller` in the Create
  menus' folder (Assets while the browser searches); for a model whose clips cannot be loaded nothing
  is made and a notification says why; when the assignment fails the batch leaves no file; in play
  mode the button is disabled and its tooltip says why;
- add menus: a component one target gets before the menu's command runs does not stop the others
  (`ifMissing`); Add Component's tooltip says "inspected" entities while the Inspector is locked;
- number fields: a click types (Enter, Tab or a click elsewhere applies in one undo step, Escape cancels) in
  the Inspector, Project Settings, Preferences, the Animator inspector and slider fields; a Hierarchy click
  that selects another entity still applies the typed number to its own entity; a mixed value confirmed
  without typing stays; a rename whose field goes away (another folder shown, its node folded) still applies;
- Scene view gizmo: scale handles (centre, one axis, the universal tool's, several roots) change the scale in
  one undo entry, move handles never do;
- shortcut routing: `W` in the Scene view switches tools, `W` typed in a text field does not;
  Ctrl+Z inside an active `InputText` does not trigger editor undo;
- Game view focus: key events reach `Input` only while playing and focused; focus loss resets;
- mutation guard: `Scene::GetDataVersion()` changes only inside `CommandQueue::Flush()`;
- `DebugDrawIdConflictsCount == 0` after every frame.

### 25.4 GPU tests (`[gpu]`, validation layers, skipped without a device)

- Scene view picking: render a cube, click its centre → selected; click empty → cleared.
- Gizmo drag: drag the X handle 100 px → entity moved along +X only; one undo entry.
- Marquee selection over three of five cubes.
- Thumbnails: material and model thumbnails are produced without validation messages.
- Drag a material onto a cube → assigned; onto the second quad of a two-slot panel → that slot only, every
  slot with Alt; onto an imported skinned character → its SkinnedMeshRenderer (`AssetDropUiTests.cpp`).
- With the Inspector's colour picker still open after a colour change, drag the material from the Project
  browser onto a cube → assigned (the press on the tile used to only close the picker); without the GPU, the
  same onto a Hierarchy row, also with the picker's options popup open, a press on another row selects it,
  and a click on the swatch closes the picker. A number typed into R stays when the press that closes the
  picker lands on a Hierarchy row, the Scene view, the Project browser (a drop on a cube) or the Inspector,
  also typed one character a frame (the last edit held back); Escape after typing restores the exact value
  and leaves no undo entry; Tab keeps the typed number and Escape in the next channel leaves it.
  Combos, list pickers and menus keep the press that closes them; a tool popup inside another popup is
  dismiss-only too. Several assets dropped between rows land in the label's order (`AssetDropUiTests.cpp`,
  `EditorModelTests.cpp`). A `view.pick` during a drag leaves the hover's pick to the view's next frame.
- An asset made from a Create menu is selected at once (the Inspector shows a new material while its name is
  typed) and stays the selection under the typed name; a new folder leaves the Inspector alone
  (`AssetDropUiTests.cpp`).
- Drags onto the unlocked Inspector of the selected entity (`AssetDropUiTests.cpp`): a press on a Project
  browser tile or a Hierarchy row selects nothing, so a material lands on the empty Materials list's line
  or label (appended), on an element's field (replaced) and a controller on the Animator's field, an asset of another
  type is refused by the list without an undo entry, and a Hierarchy row lands on a joint's Connected Body;
  the entity stays selected; a click without a drag selects on release; a release the row never saw is
  forgotten.
- The release uses the hover's pick: with Alt, a material over a two-slot panel whose right quad is blended
  goes to every slot from the right quad, which a pick of the scene's own materials sees through; while the
  game runs, a body that fell away from the cursor after the label named it gets nothing (the release picks
  again); an edit in the release's frame makes it pick the view as shown, preview included, so the panel still
  gets every slot; the label settles while an animation preview plays; a camera change with the cursor still
  makes the release pick again; a release over a two-sided card its one-sided preview hides goes to the card.
  The hover pick's version changes with the camera, the view's size, the icons and their DPI scale, the
  scene, the game's frame, a standing animation preview's time and Alt (`EditorModelTests.cpp`).
  An overridden renderer is picked where the override's faces or its own show, not where neither does, and a
  mirrored object by its faces toward the camera (`GpuSceneRendererTests.cpp`); `view.pick` and
  `view.getStats` never see the preview (`ViewportCommandTests.cpp`).
- Hover a material over a cube: drawn with it (pixels), cleared when the cursor leaves, on Escape, on a
  release elsewhere and when the view hides; no undo entry, the scene and a save during the hover unchanged;
  none in play mode.
- Scene view drops of controllers and clips reach the Animator above the picked mesh; an audio clip over
  nothing makes an entity named after it; a controller over nothing is refused without an undo entry.
- Drag an audio clip onto a cube with an AudioSource → its clip; onto one without → a new AudioSource
  playing it (UI harness with the GPU viewport service, `EditorViewportUiTests.cpp`).

### 25.5 Manual acceptance checklist (Phase 6)

DPI 100/150/200 % on Windows, a 4K monitor, docking every panel, layout reset, play-mode tint,
cursor lock in a first-person test scene, Poly Haven download of 1k/2k/4k, offline mode.

Reported by hand and fixed (re-check after changes to the Scene view, field drawers or the Project
browser):

- Scene view: place a cube, choose the Scale tool (R) and drag the centre and each axis handle: the cube's
  Scale changes (X, Y, Z alone for the axis handles); also with the Transform tool (T) and with two cubes
  selected; one Ctrl+Z undoes each drag.
- Inspector: click a Scale number once without moving the mouse: its value is selected, typing replaces
  it, Enter or Tab applies it (one Ctrl+Z undoes it), Escape restores it; dragging still scrubs. Type a
  number and click another entity in the Hierarchy: the first entity gets the number. The same in Project
  Settings, Preferences and the Animator inspector. A colour picker's channels apply as you type (Escape
  restores them): type a number into R and, with the picker open, click a Hierarchy row, the Scene view, the
  Project browser (dragging the material onto a cube) or another Inspector row: the colour keeps it.
- Project browser: right-click a folder in the tree: the menu creates a folder, script, material or scene
  inside that folder, renames it in the tree, deletes it after asking; right-clicking below the tree's
  folders creates in the shown folder.
- Component menu: select an imported animated model in the scene (it already has an Animator) and open
  Component ▸ Animation: Animator is checked and greyed out, and its tooltip says the entity already has
  it. Select it together with an entity without one: the item adds an Animator to that entity only.
- Asset drops (§14.1): drag an audio clip from the Project browser onto a Hierarchy row without an Audio
  Source (one is added, playing it), onto one with (its clip changes) and below the rows (a new entity named
  after the clip); drag an animator controller onto a row (an Animator with it) and onto empty space
  (refused: red, nothing happens). Select an imported animated model in the Project browser, drag one of the
  clips listed under Contents in the Inspector onto a cube's row (`Cube.controller` appears next to the
  model, the cube gets an Animator; one Ctrl+Z removes both) and onto your character's row (a new state of
  its controller). Each time the tooltip by the cursor says what will happen.
- Material drop after a colour change (the reported case): make a cube with 3D Object ▸ Cube and a material
  with Assets ▸ Create ▸ Material, change its colour in the Inspector's picker and, leaving the picker open,
  drag the material from the Project browser onto the cube in the Scene view: the picker closes, the drag
  starts at once and the cube takes the material (one Ctrl+Z). The press on the tile used to only close the
  picker (an open ImGui popup leaves every other window unhoverable), so no drag started: nothing at all
  happened, without a message. With the picker open, a press elsewhere also acts: on a Hierarchy row it
  selects that entity, on empty Scene view space it clears the selection; a click on the swatch only closes
  the picker; with the picker's options open (right click in it) the drag still starts.
- Drags onto the Inspector (reported by hand: the press selected the dragged thing, so the Inspector left
  the entity before the drag reached its field): select a new cube, then, without locking the Inspector,
  drag a material from the Project browser onto its Materials label or the "0 elements" beside it (appended),
  another onto that element's field (replaced) and an animator controller onto an Animator's Controller
  field; select an entity with a joint and drag another Hierarchy row onto its Connected Body. The cube and
  the jointed entity stay selected throughout; a click without moving still selects the tile or the row.
- Play mode: start the game with a falling body in view, hold a material over it until the label names it,
  keep the mouse still while it falls away and release: nothing is assigned (the release picks again).
- Material drops in the Scene view: drag a material over a cube, then over a multi-material model and your
  animated character: each shows the material while hovered (only the slot under the cursor on the
  multi-material model; holding Alt shows every slot) and goes back when the cursor leaves or Escape is
  pressed; releasing assigns it (the tooltip names the slot), one Ctrl+Z each; the scene is not marked as
  changed while hovering. Select several assets in the Project browser and drag them together onto a row:
  one Ctrl+Z undoes all.
- A character set up by hand (reported: a Rigidbody on a model's parent fell through the floor and nothing
  said why): make an empty entity over a platform, put an animated model under it and add a Rigidbody to the
  empty: its card says that nothing can touch the body and that gravity pulls it through the floor. Freeze
  Position and Freeze Rotation are X, Y and Z checkboxes on one row each. Remove the Rigidbody and add a
  Character Controller: a green capsule appears in the Scene view while the entity is selected; type Height
  1.8, Radius 0.3 and Center Y 0.9 and it encloses the model. Attach the player script of
  ScriptingAPI.md ("Gravity, floors and jumping"), press Play, click into the Game view: the character
  lands, walks with WASD, turns to face where it goes and jumps with Space. Untick the script's box: its
  title says "(Script, disabled)" and the character no longer moves.
- Controller names (reported by hand: a state's name was plain text and could not be changed): select a
  `.controller`, double-click a state's name in its States list: the name becomes a text field with its
  text selected. Type a name and press Enter, or click anywhere else: the state has the new name, and so
  have the default state mark and the transitions that named it; one Ctrl+Z puts the old name back. Escape
  keeps the name. Typing another state's name shows a notice and changes nothing. Parameter names work the
  same way (their conditions follow).
- Animator controller: right-click in the Project browser (content and folder tree) and use Assets ▸
  Create: each offers Animator Controller, which appears in rename mode and selected (the Inspector shows it,
  also after the name is typed). Select an animated model in the
  scene: its Animator card offers Create Controller, which makes `<model>.controller` next to the model
  with one state per clip, assigns it, pings it in the Project browser, and the card's preview plays the
  states at once; one Ctrl+Z removes the controller and the assignment.

---

## 26. Required from other modules (and Architecture.md updates)

| Module | Requirement |
|--------|-------------|
| Core | `FileSystem::ToUtf8`, `PathFromUtf8`, `GetHomeDirectory`; `Platform::GetFileSystemRoots`, `IsHiddenFile`, `RevealInFileBrowser`, `OpenUrl`; `Hash::Md5`; thread-safe `LogBuffer` with sequence numbers, level, source, file:line and stack; a wake-up primitive for the headless loop (`Application::WaitForWork`) |
| Core (new service) | `Http` (Get/Download, cancellation, progress, User-Agent) with WinHTTP and libcurl backends; Architecture §4.1 platform services list must add it |
| Scene | `GetStructureVersion`, `GetDataVersion`, `CreateEntityWithUUID`, sibling index get/set, mutation guard (Debug), `Scene::Copy` for play |
| Reflection | field getters/setters usable for snapshot and restore; deep `Value` equality; `ComponentInfo::Category` paths; JSON conversion producing `nlohmann::ordered_json` (RemoteControl.md §3) |
| Asset | `GetVersion`; change events with project-relative paths; move/rename keeping handles; sub-asset read-only flag; case-collision warnings |
| Renderer | per-viewport `SceneRenderer` with overlay settings, ID target with async point/rect readback, depth readback at a point, preview utility (material/mesh thumbnails), screenshot readback, `ImTextureRef` for NVRHI textures, framebuffer-scale-aware sizes |
| Scripting | script property schema per Lua asset (`Properties` metadata), syntax check (`lua.check`), edit-context execution with instruction-count timeout |
| Math | `QuatToEulerDegreesNear`, `DecomposeTransform` robust to negative scale |
| ImGui layer | ImGui context owner, NVRHI backend with `RendererHasTextures`, `IMGUI_DEFINE_MATH_OPERATORS` and `IMGUI_DISABLE_OBSOLETE_FUNCTIONS` as PUBLIC definitions, `ImGui_ImplGlfw_InitForOther(window, true)` after the engine installed its GLFW callbacks (the backend chains to them, imgui_impl_glfw.h) **[V]** |

Architecture.md §4.14 should be updated in the same change that lands this design for: the
gizmo-projection rule, the `###` window IDs and layout files, the Http service, and the
`Melaphyre/Remote` module (RemoteControl.md §1).

---

## 27. Open items

- **[U]** `ConfigWindowsMoveFromTitleBarOnly` effect on docked windows' empty space (§10.1): confirm
  in the UI harness; if dragging still undocks, give the viewport windows
  `ImGuiWindowFlags_NoMove` and rely on tab dragging.
- **[U]** Exact Unity 6 colors (§9.1) are approximations.
- **[U]** libcurl option names and the minimum libcurl version on Ubuntu 24.04 (§13.10).
- **[U]** Runtime ini reloading for layouts is avoided by design; if ever needed, verify with
  windows already docked.
