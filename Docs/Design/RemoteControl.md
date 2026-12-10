# Remote control design: commands, JSON-RPC, headless editor, CLI and MCP

Status: implementation-ready design for the Phase 3 "command layer + JSON-RPC + CLI + MCP +
headless batch" work and the Phase 4 editor integration. Companion: [Editor.md](Editor.md)
(command core types, undo, UI). Binding contracts: [Architecture.md](../Architecture.md) §1 and
§4.15, [AGENTS.md](../../AGENTS.md).

Verification legend:

- **[V]** verified on 2026-12-04: against the vendored sources (nlohmann/json 3.12.0, ImGui,
  stb), with a throwaway MSVC build in `build/research/editor/` (deleted afterwards), or against the
  live MCP specification, Claude Code documentation and Poly Haven API.
- **[U]** not verified; the implementer must confirm.

---

## 0. Decisions at a glance

| Topic | Decision |
|-------|----------|
| One command layer | `CommandRegistry` (Editor.md §5) is the single entry point for the UI, JSON-RPC, batch files, C# plugins, the MCP server and tests. ~110 built-in commands in 15 families. |
| Names | `family.action`, action in lowerCamelCase (`entity.setParent`). MCP tool name = `.` replaced by `_` (`entity_setParent`). |
| Schemas | Built in C++ with a small schema builder that emits JSON Schema 2020-12 and validates the same subset. Every params and result root is an object. |
| Wire values | 64-bit IDs and handles are **decimal strings**; vectors are arrays; rotations Euler degrees; enums by name; reflected data keeps PascalCase keys, protocol keys are camelCase. |
| Errors | JSON-RPC standard codes for protocol errors, application codes 1001–1802 with `data.name` and `data.hint`. |
| Transport | JSON-RPC 2.0, one message per line (`\n`), over TCP on `127.0.0.1` only, ephemeral port, 32 MiB message limit, per-connection token handshake, session file `Library/EditorSession.json` with owner-only permissions, OS file lock `Library/EditorLock`. |
| Headless | `Melaphyre-Editor --project <dir> --headless [--serve] [--exec file]`; fixed-step realtime play; recovery files instead of prompts. |
| CLI | `melaphyre` with `call`, `batch`, `start`, `stop`, `status`, `screenshot`, `log`, `commands`, `describe`, `mcp`; auto-starts a headless editor; documented exit codes. |
| MCP | `melaphyre mcp` is a **dual-era** stdio server: MCP 2026-07-28 (stateless, `server/discover`, per-request `_meta`) and the `initialize`-based revisions 2025-11-25, 2025-06-18, 2025-03-26, 2024-11-05. Every command is a tool; screenshots are `image` content. Registered in `.mcp.json` through `Scripts/melaphyre.py`. |

---

## 1. Components and data flow

```text
                 ┌──────────────────────── Melaphyre-Editor process (GUI or --headless) ───────────────────────┐
  UI panels ───▶ │ CommandQueue ─┐                                                                            │
  C# plugins ──▶ │               ├──▶ CommandRegistry ──▶ handlers ──▶ SceneMutator / assets / settings        │
  --exec file ─▶ │ BatchRunner ──┤         │                              │                                   │
                 │               │         └── UndoSystem (transactions) ◀┘                                   │
                 │ RpcServer ────┘  ◀── 127.0.0.1:<port>, JSON-RPC 2.0 lines, token handshake                 │
                 └──────────────────────────────▲────────────────────────────────────────────────────────────┘
                                                │ TCP (RpcClient, Melaphyre/Remote)
              ┌─────────────────────────────────┴──────────────────────────────┐
              │ melaphyre CLI (Melaphyre-Cli)                                   │
              │   call / batch / start / stop / status / screenshot / log ...   │
              │   mcp: stdio MCP server ── tools/call ──▶ RpcClient ──▶ editor  │
              └─────────────────────────────────▲──────────────────────────────┘
                                                │ stdin/stdout, newline-delimited JSON-RPC (MCP)
                                    Claude Code / other MCP clients
```

Code layout:

| Location | Contents |
|----------|----------|
| `Melaphyre/src/Melaphyre/Remote/` (new engine module, depends on Core only) | `JsonRpc.h/.cpp` (message model, parse, serialize, error codes), `LineFramer.h/.cpp`, `SessionInfo.h/.cpp` (session file), `RpcClient.h/.cpp`, `CommandCatalog.h/.cpp` (catalogue model shared by editor dump and CLI) |
| `Melaphyre-Editor/src/Commands/` | `CommandRegistry`, `CommandQueue`, `CommandSpec`, `CommandContext`, `CommandResult`, `JsonSchema` (builder + validator), `EntityRef`/`AssetRef` resolution, `ValueJson` glue, `Builtin/<Family>Commands.cpp` |
| `Melaphyre-Editor/src/Remote/` | `RpcServer`, `RpcConnection`, `BatchRunner`, `HeadlessArguments` |
| `Melaphyre-Cli/src/` | `CliMain.cpp`, `CliArguments`, `EditorLauncher`, `Commands/*`, `Mcp/McpServer`, `Mcp/McpToolCatalog`, `Mcp/StdioTransport` |

The `Remote` module is an addition to the Architecture §4 module map ("Remote → Core"); the
runtime does not reference it, so the static linker drops it from games.

---

## 2. Command model

### 2.1 Specification

```cpp
namespace Melaphyre {

	enum class CommandFlags : uint32_t
	{
		None = 0,
		Undoable = BIT(0),          // runs inside an undo transaction
		ReadOnly = BIT(1),          // never changes project, scene, assets or settings (MCP readOnlyHint)
		Destructive = BIT(2),       // may delete user data (MCP destructiveHint)
		Idempotent = BIT(3),        // repeating with the same params changes nothing more (MCP idempotentHint)
		RequiresProject = BIT(4),
		Async = BIT(5),             // may complete in a later frame; may send progress
		Network = BIT(6),           // talks to the internet (MCP openWorldHint)
		Exclusive = BIT(7),         // conflicting exclusive commands fail with Busy while it runs
		RequiresGui = BIT(8),       // ViewUnavailable in headless mode
		RequiresGpu = BIT(9)        // GpuUnavailable without a Vulkan device
	};

	enum class PlayModePolicy { Any = 0, EditOnly, PlayOnly };

	struct CommandExample
	{
		std::string Title;
		Json Params;
		Json Result;
	};

	struct CommandSpec
	{
		std::string Name;                      // "entity.create"
		std::string Title;                     // "Create entity"
		std::string Summary;                   // one line, <= 160 characters, starts with a verb
		std::string Description;               // markdown, <= 1,500 characters; critical facts first
		JsonSchema Params;                     // object schema
		JsonSchema Result;                     // object schema
		CommandFlags Flags = CommandFlags::None;
		PlayModePolicy PlayMode = PlayModePolicy::Any;
		std::vector<RpcErrorCode> Errors;      // documented application errors (InvalidParams is implicit)
		std::vector<CommandExample> Examples;  // used by the generated docs and tests
	};

	class CommandContext
	{
	public:
		EditorContext& GetEditor();
		Scene& GetScene();                          // active scene (runtime scene while playing)
		SceneMutator& GetMutator();                 // touches the transaction before every mutation
		CommandSource GetSource() const;
		Result<Entity, CommandError> ResolveEntity(const Json& reference) const;     // §3.2
		Result<AssetHandle, CommandError> ResolveAsset(const Json& reference, AssetType expected = AssetType::None) const;
		void ReportProgress(float progress, std::string_view message);              // async commands
		const CancellationToken& GetCancellation() const;
	};

	struct CommandError
	{
		RpcErrorCode Code = RpcErrorCode::InternalError;
		std::string Message;                   // names the thing: "Entity 'Plyer' not found"
		Json Data;                             // always contains "name"; usually "hint"
	};

	class CommandResult
	{
	public:
		static CommandResult Ok(Json result);                        // result must be an object
		static CommandResult Fail(CommandError error);
		static CommandResult Pending(Ref<CommandTask> task);         // completes on the main thread later
		...
	};

	using CommandHandler = std::function<CommandResult(CommandContext& context, const Json& params)>;

}
```

Rules:

- Names match `^[a-z][a-zA-Z0-9]*(\.[a-z][a-zA-Z0-9]*){1,2}$` (built-ins have exactly one dot;
  C# plugin commands are `plugin.<pluginName>.<action>`). `Register` asserts on violations and
  duplicates (programmer errors).
- Handlers never throw. Third-party exceptions are caught where they arise (AGENTS.md).
- Handlers receive validated params with defaults **not** filled in; `JsonSchema` provides
  `GetOr(params, "name", default)` helpers so defaults live in one place (the schema).
- Results are always JSON objects (MCP `structuredContent` must be an object in the legacy
  revisions **[V]**, see §9.5).
- Async commands perform their scene mutation in one synchronous continuation on the main thread,
  wrapped in the undo transaction at that point (Editor.md §6).

### 2.2 Schema builder and validator

```cpp
JsonSchema params = Schema::Object()
	.Property("name", Schema::String().MaxLength(256).Description("Entity name; defaults to the preset's name."))
	.Property("preset", Schema::Enum(EntityPresetNames).Default("Empty"))
	.Property("parent", Schema::Ref("EntityRef"))
	.Property("position", Schema::Ref("Vec3"))
	.Property("components", Schema::Map(Schema::Object().AnyProperties()).Description("Component name -> field values."))
	.Property("select", Schema::Boolean().Default(false))
	.NoAdditionalProperties();
```

Supported JSON Schema 2020-12 subset (the builder cannot emit anything else, the validator
implements exactly this): `type` (single, or with `"null"` for nullable), `properties`,
`required`, `additionalProperties` (`false` or a schema), `items`, `minItems`, `maxItems`, `enum`,
`const`, `minimum`, `maximum`, `minLength`, `maxLength`, `anyOf` (never at the root), `$ref` to
`#/$defs/<Name>` (non-recursive), and the annotations `title`, `description`, `default`,
`examples`, `deprecated`, `contentEncoding`, `contentMediaType`. No `pattern` (formats are checked
by the converters, with messages). Validation errors are collected (not first-only) as
`{ "pointer": "/position/2", "message": "expected number, got string" }` and unknown properties
come with a closest-name suggestion (Damerau-Levenshtein ≤ 2).

### 2.3 Plugin commands

C# `EditorCommands.Register(name, description, handler)` (Architecture §4.12) registers
`plugin.<plugin>.<action>` with a params schema of `{ "type": "object" }` (any properties) unless
the plugin supplies a JSON Schema string, and `Flags = Undoable` with a whole-scene snapshot
transaction (like `lua.exec`, Editor.md §6.6), because managed code mutates through the bridge.
Managed exceptions become `PluginError`. Plugin commands are not in the static catalogue (§10);
agents reach them with `editor.commands` and the MCP `editor_call` tool.

---

## 3. Wire conventions

### 3.1 Keys and identifiers

- Protocol keys (command params, result fields) are **camelCase**. Reflected data (component
  fields, project settings, import settings, material values) keeps its **PascalCase** serialized
  names, exactly as in YAML (Architecture §4.4).
- UUIDs and asset handles are **decimal strings** (`"1795385630925148461"`): JSON numbers above
  2^53 lose precision in JavaScript-based clients such as MCP hosts. Inputs also accept an integer
  that nlohmann parsed as `uint64_t`/`int64_t` exactly; floats are rejected.
- Paths: project-relative with `/` separators (`Assets/Scenes/Main.scene`); outputs never use
  backslashes. Absolute paths (only `project.*`, `asset.import`, `build.*`, `view.screenshot.path`)
  are native but printed with `/`.
- Times: ISO 8601 UTC with milliseconds (`2026-12-04T09:12:44.120Z`).

### 3.2 References

| Type | Accepted forms | Resolution |
|------|----------------|------------|
| `EntityRef` (string) | digits only → UUID; leading `/` → absolute hierarchy path (`/Level/Player`); anything else → unique entity name | path segments match names exactly; a name or path segment matching several siblings/entities → `AmbiguousReference` with candidates; nothing → `EntityNotFound` with up to 5 close names. Names that are all digits or contain `/` must be addressed by id |
| `AssetRef` (string) | digits only → handle; `Builtin/<Name>` → built-in asset; otherwise a project-relative path, optionally `#<SubAsset>` (`Assets/Models/Crate.glb#Mesh0`) | case-exact on every OS (Linux is case-sensitive; Editor.md §24); `..` segments and absolute paths → `PathOutsideProject` |
| `ProjectPath` (string) | project-relative path | normalized, must stay inside the project (canonical path prefix check; else `PathOutsideProject`); never `Library/` or the project file (`ProtectedPath`); usable on every OS (else `InvalidValue`); commands that make assets need it inside `Assets/` (`PathOutsideAssets`) |

Results always return `EntityInfo { id, name, path }` and `AssetInfo { handle, path, type }` so
clients can switch to ids.

### 3.3 Reflected values

`Value` ↔ JSON conversion lives with the reflection module (`Reflection/ValueSerialization`,
Architecture §4.4) and produces `nlohmann::ordered_json` so fields keep reflection order.

| FieldType | Output | Accepted input |
|-----------|--------|----------------|
| Bool | `true` | boolean |
| Int | integer | integer, or a number with zero fraction |
| Float | number, **shortest float representation** | number (finite) |
| String | string | string (valid UTF-8) |
| Vec2/3/4 | `[x, y, z]` | array of exactly N numbers |
| Quat | Euler degrees `[x, y, z]` (canonical `QuatToEulerDegrees`) | 3 numbers (Euler degrees, X then Y then Z about fixed axes, Architecture §4.3) or 4 numbers `[x, y, z, w]` (normalized on input) |
| Color3/Color4 | `[r, g, b]` / `[r, g, b, a]` | same arrays (Color4 accepts 3 → alpha 1) or `"#RRGGBB"` / `"#RRGGBBAA"` (each byte / 255, **no** transfer function: the same space as the stored numbers) |
| Enum | name (`"Directional"`) | name (case-insensitive) or integer value |
| Entity | `EntityRef` id string or `null` | `EntityRef` or `null` |
| Asset | `AssetRef` string (path when known, else handle) or `null` | `AssetRef` or `null`; type checked against `FieldInfo::AssetType` (`TypeMismatch`) |
| Array | array | array |
| Map | object | object |

Verified pitfalls (nlohmann/json 3.12.0) **[V]**:

- `dump()` defaults to `error_handler_t::strict` and **throws `type_error.316`** on invalid UTF-8
  (an entity name or log line from a bad file). Every outbound message uses
  `dump(-1, ' ', false, Json::error_handler_t::replace)`.
- A `float` widened to `double` prints as `0.10000000149011612`. Floats are converted with
  `fmt::format("{}", value)` (fmt 12.1.0 bundled with spdlog prints the shortest representation that
  round-trips as `float`) and parsed back to `double`, so `0.1f` is written `0.1`. Do not use
  floating-point `std::to_chars`/`from_chars`: libc++ marks them unavailable for older macOS
  deployment targets **[U]**.
- `parse_error` carries the byte offset (`e.byte`, e.g. `parse_error.101 ... at line 1, column 13`):
  reported in `data.byte`. Trailing commas are rejected. A number out of double range makes the
  whole parse fail (parse error), as observed with `1e400`.
- The parser and the destructor are iterative (`sax_parse_internal` keeps a `std::vector<bool>`
  state stack; `json_value::destroy` flattens into a heap stack); `serializer::dump` is
  recursive. Inputs are therefore limited to nesting depth 64 by a pre-scan (§6.9).

### 3.4 Common result types

```text
EntityInfo    = { id: string, name: string, path: string }
AssetInfo     = { handle: string, path: string, type: AssetType }
AssetType     = "Scene" | "Prefab" | "Model" | "StaticMesh" | "Material" | "Texture2D" | "EnvironmentMap"
              | "AudioClip" | "LuaScript" | "Font" | "PluginAssembly" | "Folder"
PlayState     = { state: "edit" | "playing" | "paused" | "simulating" | "simulatingPaused",
                  frame: integer, time: number, deltaTime: number }
Image         = { mimeType: "image/png" | "image/jpeg", width: integer, height: integer,
                  data?: string (base64; contentEncoding "base64", contentMediaType from mimeType),
                  path?: string }
Transform     = { position: Vec3, rotation: Euler, scale: Vec3 }
SceneInfo     = { name: string, asset: AssetInfo | null, dirty: boolean, runtime: boolean,
                  entityCount: integer, rootCount: integer }
```

Mutating commands executed in play mode add `"transient": true` to their result (Editor.md §8).

---

## 4. Error codes

Every error is `{ "code": int, "message": string, "data": { "name": string, "hint"?: string, ... } }`.
Messages name the failing thing; hints say what to do next (agents use them to self-correct).

| Code | Name | Meaning | Typical `data` |
|------|------|---------|----------------|
| -32700 | ParseError | line is not valid JSON | `byte`, `detail` |
| -32600 | InvalidRequest | not a request object, bad `jsonrpc`/`id`, too large, too deep, empty batch | `reason` |
| -32601 | MethodNotFound | unknown method | `suggestions` |
| -32602 | InvalidParams | params fail the schema, or params not an object | `errors: [{pointer, message}]` |
| -32603 | InternalError | bug; logged with context | `detail` |
| 1001 | Unauthorized | not authenticated, bad token | — |
| 1002 | NoProject | command needs an open project | — |
| 1003 | WrongPlayMode | not allowed in the current play state | `state`, `allowed` |
| 1004 | Busy | exclusive command running, assets importing, queue full, or remote control paused by the user | `reason` |
| 1005 | Cancelled | cancelled by `session.cancel` or `editor.cancelTask` | — |
| 1006 | Timeout | documented waits that time out | `timeoutSeconds` |
| 1007 | Unsupported | not available in this build, mode or platform | `reason` |
| 1101 | EntityNotFound | entity reference resolves to nothing | `ref`, `suggestions` |
| 1102 | ComponentTypeNotFound | unknown component type name | `component`, `suggestions` |
| 1103 | ComponentMissing | entity lacks the component | `entity`, `component`; `components` when any of several would do (material.assign: MeshRenderer, SkinnedMeshRenderer) |
| 1104 | FieldNotFound | unknown field, script property, setting or import key | `field`, `suggestions` |
| 1105 | AssetNotFound | asset reference resolves to nothing | `ref`, `suggestions` |
| 1106 | NotFound | other names: task, layout, window, method, tag, layer, HDRI id, file | `kind`, `name`, `suggestions` |
| 1201 | AlreadyExists | target path exists | `path` |
| 1202 | ComponentAlreadyPresent | component exists and `AllowMultiple` is false | `entity`, `component` |
| 1203 | InvalidHierarchy | cycle or self-parenting | `entity`, `parent` |
| 1204 | AmbiguousReference | name/path matches several entities | `ref`, `candidates: EntityInfo[]` |
| 1205 | TypeMismatch | value or asset of the wrong type | `expected`, `actual` |
| 1206 | ReadOnly | read-only field, built-in asset, model sub-asset | `target` |
| 1207 | InvalidValue | out of range, NaN/Inf, bad enum name, malformed color, index out of range | `field`, `reason` |
| 1208 | UnsavedChanges | would discard unsaved changes; pass `unsavedChanges` | `scenes` |
| 1209 | NotAllowed | operation not permitted on this target (remove Transform, delete the open scene, not a prefab instance) | `reason` |
| 1210 | Locked | project is open in another editor process | `pid` |
| 1301 | IoError | file-system failure | `path`, `detail` |
| 1302 | ImportFailed | importer error | `path`, `detail` |
| 1303 | InvalidFile | malformed content (YAML, JSON, not UTF-8) | `path`, `line`, `detail` |
| 1304 | PathOutsideProject | path leaves the project (absolute, `..`) | `path` |
| 1305 | ProtectedPath | a file the editor manages: `Library/` (caches, session, lock) or the project file | `path`, `reason` (`library`, `projectFile`) |
| 1306 | PathOutsideAssets | an asset-making command got a path outside the asset folder | `path` |
| 1401 | LuaError | Lua syntax/runtime error | `message`, `chunk`, `line`, `traceback` |
| 1402 | LuaTimeout | Lua exceeded `timeoutMs` | `timeoutMs` |
| 1501 | BuildFailed | export step failed; runtime not built from the editor's sources (both build identities and the rebuild command in the message, the command in `hint`) | `step`, `detail`, `log`, `hint` |
| 1502 | BuildVerificationFailed | exported game failed its headless run or did not prove it ran | `problems`, `report`, `log`, `output`, `exitCode`, `framesRun` |
| 1601 | NetworkError | DNS/TLS/connection failure or offline | `url`, `detail` |
| 1602 | HttpError | non-2xx HTTP status | `url`, `status` |
| 1603 | IntegrityError | download size or MD5 mismatch | `expected`, `actual` |
| 1701 | GpuUnavailable | needs a Vulkan device | — |
| 1702 | ViewUnavailable | GUI-only command in headless mode | `view` |
| 1801 | PluginError | C# plugin command failed | `exception`, `message` |
| 1802 | DotnetUnavailable | .NET runtime not available | — |

Application codes are positive and outside JSON-RPC's reserved range (−32768…−32000); they are
not MCP error codes (the MCP server turns them into tool results, §9.6).

Example:

```json
{"jsonrpc":"2.0","id":7,"error":{"code":1101,"message":"Entity 'Plyer' not found","data":{"name":"EntityNotFound","ref":"Plyer","hint":"Did you mean 'Player' (id \"9012783456120934\")? Use entity.find to search.","suggestions":[{"id":"9012783456120934","name":"Player","path":"/Player"}]}}}
```

---

## 5. Command catalogue

Notation (maps one-to-one onto the emitted JSON Schema): `name: T` required, `name?: T = d`
optional with default; `T[]` array (`[a..b]` item counts); `integer[a..b]` range; `"x" | "y"`
enum; `Json` any object; `Value` any JSON value; shared definitions `EntityRef`, `AssetRef`,
`ProjectPath`, `Vec2`, `Vec3`, `Euler`, `Color`, `KeyName` (§5.16). Every params object has
`additionalProperties: false` unless it is `Json`. Each parameter's description comes from the
spec and appears in `editor.describe`, the generated docs and MCP tool schemas.

Flags: **U** undoable, **R** read-only, **D** destructive, **I** idempotent, **A** async (progress,
cancellable), **X** exclusive, **N** network, **G** GUI only, **P** GPU. Mode: **E** edit only,
**Pl** play only, **\*** any. `InvalidParams` is always possible and not repeated.

Families are described below in order; §5.16 has the full JSON Schemas of the shared definitions
and three representative commands.

### 5.1 `editor`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `editor.info` | — | `{ editorVersion, protocolVersion: 1, mode: "gui"\|"headless", pid, project: { name, path } \| null, playState: PlayState, gpu: { available, device? }, dotnet: { available, version? }, remotePaused }` | R I \* | — |
| `editor.commands` | `family?: string`, `includeSchemas?: boolean = false` | `{ commands: [{ name, title, summary, flags: string[], playMode, params?, result? }] }` | R I \* | NotFound |
| `editor.describe` | `name: string` | `{ name, title, summary, description, flags, playMode, params, result, errors: [{ code, name }], examples }` | R I \* | NotFound |
| `editor.undo` | `steps?: integer[1..100] = 1` | `{ undone: string[], canUndo, canRedo }` | \* (play stack while playing) | Busy |
| `editor.redo` | `steps?: integer[1..100] = 1` | `{ redone: string[], canUndo, canRedo }` | \* | Busy |
| `editor.history` | `limit?: integer[1..1000] = 50` | `{ entries: [{ index, name, source }], position, savedPosition, canUndo, canRedo }` | R \* | — |
| `editor.select` | `entities?: EntityRef[]`, `assets?: AssetRef[]`, `mode?: "replace"\|"add"\|"remove"\|"toggle" = "replace"`, `ping?: boolean = false` (only one of `entities`/`assets`; neither = clear) | `Selection = { kind: "none"\|"entities"\|"assets", entities: EntityInfo[], assets: AssetInfo[], active: string \| null }` | I \* | EntityNotFound, AssetNotFound |
| `editor.selection` | — | `Selection` | R \* | — |
| `editor.batch` | `steps: [{ id?: string[1..64 chars], method: string, params?: Json }] [1..1000]`, `atomic?: boolean = true`, `continueOnError?: boolean = false` (only with `atomic: false`), `undoName?: string` | `{ results: [{ id?, method, ok, result?, error? }], succeeded, failed }` | U (one entry) \* | the failing step's error (atomic), with `data.failedStep` and `data.results` |
| `editor.wait` | `frames?: integer[1..100000]`, `seconds?: number[0..3600]`, `until?: "importsIdle"\|"tasksIdle"`, `timeoutSeconds?: number[0..3600] = 120` (at least one of the first three) | `{ frames, seconds, satisfied }` | R A \* | — |
| `editor.tasks` | — | `{ tasks: [{ id, kind, title, progress: number \| null, cancellable, startedAt }] }` | R \* | — |
| `editor.cancelTask` | `id: string` | `{ cancelled }` | \* | NotFound |
| `editor.notify` | `message: string[1..500 chars]`, `title?: string`, `severity?: "info"\|"success"\|"warning"\|"error" = "info"`, `durationSeconds?: number[0..60]` | `{}` | \* (headless: log only) | — |
| `editor.setLayout` | `name: string` (`Default`, `Tall`, `Wide`, `2 by 3` or a saved layout) | `{ name }` | G \* | NotFound, ViewUnavailable |
| `editor.openWindow` | `window: "Scene"\|"Game"\|"Hierarchy"\|"Inspector"\|"Project"\|"Console"\|"Lighting"\|"ProjectSettings"\|"Build"\|"PolyHaven"\|"Preferences"\|"UndoHistory"`, `focus?: boolean = true` | `{ window }` | G \* | ViewUnavailable |
| `editor.quit` | `save?: "none"\|"all" = "none"`, `force?: boolean = false` | `{}`; the process exits after sending it | X \* | UnsavedChanges (dirty, `save: "none"`, not forced) |

Batch steps may reference earlier results: a string value that is exactly `"${<id>.<path>}"` is
replaced by that JSON value (`"${player.id}"`, `"${mat.handle}"`, `"${list.entities.0.id}"`); inside
longer strings the value is stringified (`"Hello ${player.name}"`); `$${` escapes. Nested
`editor.batch` steps are rejected. `editor.quit {force: true}` writes recovery files for dirty scenes
before exiting (Editor.md §22), so no work is silently lost.

### 5.2 `project`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `project.info` | — | `ProjectInfo = { name, path, projectFile, startScene: AssetInfo \| null, openScene: SceneInfo \| null, assetCount, recovery: [{ scene, savedAt }] }` | R I \* | NoProject |
| `project.create` | `path: string` (absolute, or relative to the editor's working directory), `name?: string` (default: folder name), `template?: "Empty"\|"3DStarter"\|"3DPlatformer"\|"Plugin" = "3DStarter"`, `open?: boolean = true`, `unsavedChanges?: "error"\|"save"\|"discard" = "error"` | `ProjectInfo` | X E | AlreadyExists (non-empty folder), IoError, UnsavedChanges |
| `project.open` | `path: string`, `unsavedChanges?: "error"\|"save"\|"discard" = "error"` | `ProjectInfo` | X E | NotFound, InvalidFile, Locked, UnsavedChanges |
| `project.save` | — | `{ scenes: string[], assets: string[] }` | E | IoError |
| `project.getSettings` | `section?: "Player"\|"Physics"\|"Tags"\|"Layers"\|"Scenes"` | `{ settings: Json }` (PascalCase, as in the `.mproj`) | R I \* | — |
| `project.setSettings` | `settings: Json` (RFC 7386 merge patch; arrays replace) | `{ settings: Json }` | U E | FieldNotFound, InvalidValue |
| `project.refresh` | — | `{ added, removed, modified }` | A \* | ImportFailed (reported per file in `data`) |
| `project.recover` | `action: "list"\|"restore"\|"discard"`, `scene?: AssetRef` (default: all) | `{ recovery: [{ scene, savedAt }], restored: AssetInfo[] }` | E | NotFound |

The MCP server handles `project_create`/`project_open` itself when no editor is running (§9.7).

### 5.3 `scene`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `scene.info` | — | `SceneInfo` | R I \* | NoProject |
| `scene.new` | `template?: "Empty"\|"Basic" = "Basic"`, `unsavedChanges?: "error"\|"save"\|"discard" = "error"` | `SceneInfo` | E (clears undo) | UnsavedChanges |
| `scene.open` | `scene: AssetRef`, `unsavedChanges?: … = "error"` | `SceneInfo` | E (clears undo) | AssetNotFound, TypeMismatch, InvalidFile, UnsavedChanges |
| `scene.save` | `path?: ProjectPath` (required for an untitled scene; a different path = Save As), `overwrite?: boolean = true` | `{ asset: AssetInfo }` | E (marks undo position saved) | AlreadyExists, PathOutsideProject, IoError |
| `scene.get` | `root?: EntityRef`, `depth?: integer[-1..64] = -1`, `components?: "none"\|"names"\|"values" = "names"`, `limit?: integer[1..100000] = 2000` | `{ scene: SceneInfo, entities: EntityNode[], truncated }`, `EntityNode = EntityInfo & { active, components?: string[] \| { <Name>: Json }, children: EntityNode[] }` | R I \* | EntityNotFound |

"Basic" contains: `Main Camera` (Camera, Primary, position (0, 1, 10), looking down −Z), `Directional
Light` (rotation (−50, −30, 0)), `Sky Light` (`Builtin/DefaultSky`) and `Post-processing` (defaults).

### 5.4 `entity`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `entity.create` | `name?: string[1..256]`, `preset?: EntityPreset = "Empty"`, `parent?: EntityRef`, `siblingIndex?: integer[0..]`, `position?: Vec3`, `rotation?: Euler`, `scale?: Vec3`, `components?: { <Component>: Json }`, `tag?: string`, `layer?: integer[0..31]`, `active?: boolean = true`, `select?: boolean = false` | `EntityInfo & { components: string[] }` | U \* | EntityNotFound, ComponentTypeNotFound, FieldNotFound, InvalidValue, TypeMismatch, NotFound (tag) |
| `entity.destroy` | `entities: EntityRef[1..10000]` | `{ destroyed: EntityInfo[], count }` (`count` includes descendants) | U D \* | EntityNotFound |
| `entity.duplicate` | `entities: EntityRef[1..1000]` | `{ entities: EntityInfo[] }` (siblings after the originals, names `X (1)`) | U \* | EntityNotFound |
| `entity.rename` | `entity: EntityRef`, `name: string[1..256]` | `EntityInfo` | U I \* | EntityNotFound |
| `entity.setParent` | `entities: EntityRef[1..]`, `parent: EntityRef \| null`, `siblingIndex?: integer[0..]` (where the moved entities go, together and in the given order, among the parent's children that are not moved), `keepWorldTransform?: boolean = true` | `{ entities: EntityInfo[] }` | U \* | EntityNotFound, InvalidHierarchy |
| `entity.setActive` | `entities: EntityRef[1..]`, `active: boolean` | `{ entities: EntityInfo[] }` | U I \* | EntityNotFound |
| `entity.setTag` | `entities: EntityRef[1..]`, `tag: string` | `{ entities: EntityInfo[] }` | U I \* | NotFound (tag not defined in project settings) |
| `entity.setLayer` | `entities: EntityRef[1..]`, `layer: integer[0..31]` | `{ entities: EntityInfo[] }` | U I \* | EntityNotFound |
| `entity.get` | `entity: EntityRef`, `components?: string[]` (default all), `includeChildren?: boolean = false` | `EntityDetail = EntityInfo & { active, activeInHierarchy, tag, layer, parent: EntityInfo \| null, children: EntityInfo[], prefab: { asset: AssetInfo, sourceEntity } \| null, components: { <Name>: Json }, world: Transform }` | R I \* | EntityNotFound, ComponentTypeNotFound |
| `entity.find` | `name?: string` (`*` and `?` wildcards, case-insensitive), `tag?: string`, `component?: string`, `layer?: integer[0..31]`, `activeOnly?: boolean = false`, `under?: EntityRef`, `limit?: integer[1..10000] = 100` | `{ entities: EntityInfo[], total }` | R I \* | ComponentTypeNotFound |
| `entity.setTransform` | `entity: EntityRef`, `position?: Vec3`, `rotation?: Euler`, `scale?: Vec3`, `space?: "local"\|"world" = "local"` | `{ local: Transform, world: Transform }` | U I \* | EntityNotFound, InvalidValue (NaN, degenerate parent for world space) |
| `entity.lookAt` | `entity: EntityRef`, `target?: EntityRef`, `point?: Vec3` (exactly one), `up?: Vec3 = [0, 1, 0]` | `{ local: Transform, world: Transform }` | U I \* | EntityNotFound, InvalidValue |
| `entity.copy` | `entities: EntityRef[1..]` | `{ yaml: string, count }` (scene YAML subset, Architecture §5; GUI also puts it on the clipboard) | R \* | EntityNotFound |
| `entity.paste` | `yaml: string[1..8 MiB]`, `parent?: EntityRef`, `position?: Vec3` | `{ entities: EntityInfo[] }` (new UUIDs; references inside the pasted set remapped) | U \* | InvalidFile (with `line`), EntityNotFound |

`EntityPreset` (also used by the Hierarchy create menu):

| Preset | Default name | Components (after Transform) |
|--------|-------------|------------------------------|
| `Empty` | Entity | — |
| `Cube`, `Sphere`, `Capsule`, `Cylinder` | Cube, … | MeshRenderer (`Builtin/<Shape>`) + BoxCollider / SphereCollider / CapsuleCollider / CapsuleCollider (Unity's choices) |
| `Plane`, `Quad`, `Torus` | Plane, … | MeshRenderer + MeshCollider (`Convex: false`, static use) |
| `Cone` | Cone | MeshRenderer + MeshCollider (`Convex: true`) |
| `Camera` | Camera | Camera (`Primary` true only if the scene has no primary camera) |
| `DirectionalLight` | Directional Light | Light (Directional), rotation (−50, −30, 0) |
| `PointLight`, `SpotLight` | Point Light, Spot Light | Light (Point / Spot) |
| `SkyLight` | Sky Light | SkyLight (`Builtin/DefaultSky`) |
| `AudioSource`, `AudioListener` | Audio Source, Audio Listener | AudioSource / AudioListener |
| `TextScreen`, `TextWorld` | Text | TextRenderer (`Space` Screen / World, `Text: "New Text"`) |
| `PostProcess` | Post-processing | PostProcess |

`components` is applied after the preset: existing components are updated (`component.set`
semantics), new ones added. Without `position`, RPC creates at the origin (deterministic); the GUI
passes the Scene view pivot.

### 5.5 `component`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `component.list` | `name?: string`, `includeHidden?: boolean = false` | `{ components: [{ name, displayName, category, allowMultiple, hidden, fields: [{ name, displayName, type, default, min?, max?, step?, enum?, assetType?, tooltip?, readOnly, runtime, category? }], methods: [{ name, params: [{ name, type }], returns?, playModeOnly }] }] }` | R I \* | ComponentTypeNotFound |
| `component.add` | `entities: EntityRef[1..]`, `component: string`, `values?: Json`, `ifMissing?: boolean = false` | `{ added: EntityInfo[], skipped: EntityInfo[] }` | U \* | ComponentTypeNotFound, ComponentAlreadyPresent, NotAllowed (hidden/internal), FieldNotFound, InvalidValue |
| `component.remove` | `entities: EntityRef[1..]`, `component: string`, `ifPresent?: boolean = false` | `{ removed: EntityInfo[], skipped: EntityInfo[] }` | U D \* | ComponentMissing, NotAllowed (Transform, hidden) |
| `component.get` | `entity: EntityRef`, `component: string`, `fields?: string[]` | `{ component, values: Json }` | R I \* | ComponentMissing, FieldNotFound |
| `component.set` | `entities: EntityRef[1..]`, `component: string`, `values: Json` (field → value, at least one) | `{ updated, values: Json }` (values of the first entity after the change) | U I \* | ComponentMissing, FieldNotFound, InvalidValue, TypeMismatch, ReadOnly |
| `component.setField` | `entities: EntityRef[1..]`, `component: string`, `field: string` (JSON Pointer without the leading `/`: `Translation/1`, `Materials/0`, `Scripts/0/Properties/speed`), `value: Value` | `{ updated }` | U I \* | as `component.set` |
| `component.reset` | `entities: EntityRef[1..]`, `component: string` | `{ updated }` | U I \* | ComponentMissing |
| `component.copy` | `source: EntityRef`, `targets: EntityRef[1..]`, `component: string`, `addIfMissing?: boolean = true` | `{ updated, added }` | U \* | ComponentMissing |
| `component.call` | `entity: EntityRef`, `component: string`, `method: string`, `args?: Value[]` | `{ result: Value }` | \* (method-defined; most are Pl) | NotFound (method), WrongPlayMode, InvalidValue |

All fields of all entities are resolved and validated before the first write, so a failing call
changes nothing.

### 5.6 `asset`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `asset.list` | `folder?: ProjectPath = "Assets"` (any project folder, `"."` for the project folder; never `Library/`, the project file or hidden folders), `recursive?: boolean = true`, `type?: AssetType`, `search?: string`, `includeSubAssets?: boolean = false`, `limit?: integer[1..100000] = 1000` | `{ assets: AssetInfo[], folders: string[], total, truncated }` | R I \* | NotFound (folder), ProtectedPath |
| `asset.info` | `asset: AssetRef` | `AssetInfo & { size, modified, importSettings: Json, subAssets: AssetInfo[], readOnly }` | R I \* | AssetNotFound |
| `asset.create` | `type: "Folder"\|"Scene"\|"Material"\|"LuaScript"\|"SurfaceShader"\|"Prefab"\|"AnimatorController"`, `path: ProjectPath`, `template?: string` (Scene `Basic`/`Empty`; LuaScript `Behaviour`/`Empty`; SurfaceShader `Surface`/`Empty`), `content?: string` (LuaScript, SurfaceShader, Prefab), `values?: Json` (Material properties; AnimatorController sections), `fromModel?: AssetRef` (AnimatorController: a state per clip of the model; both through `animation.createController`), `overwrite?: boolean = false` | `AssetInfo` | U \* | AlreadyExists, PathOutsideProject, PathOutsideAssets, ProtectedPath, ReadOnly (`.meta` paths), NotAllowed (the open scene), IoError, InvalidValue, InvalidFile, AssetNotFound, TypeMismatch, ImportFailed |
| `asset.import` | `source: string` (absolute file or folder outside the project), `folder?: ProjectPath = "Assets"`, `overwrite?: boolean = false` | `{ assets: AssetInfo[] }` | A \* | NotFound, AlreadyExists, ImportFailed, IoError |
| `asset.write` | `path: ProjectPath`, `content: string`, `encoding?: "utf8"\|"base64" = "utf8"`, `overwrite?: boolean = true` | `AssetInfo & { bytes }` | U \* | AlreadyExists, PathOutsideProject, InvalidValue (bad base64), ReadOnly (`.meta` files), IoError |
| `asset.read` | `asset: AssetRef` (or the project path of any file outside `Library/`, the project file excepted), `encoding?: "utf8"\|"base64" = "utf8"`, `maxBytes?: integer[1..33554432] = 1048576` | `{ content, encoding, size, truncated }` | R I \* | AssetNotFound, InvalidFile (not UTF-8; use base64), ProtectedPath |
| `asset.rename` | `asset: AssetRef` (or a folder path), `name: string` (extension kept when omitted) | `AssetInfo` | U \* | AlreadyExists, InvalidValue (characters, reserved names) |
| `asset.move` | `assets: AssetRef[1..]` (files or folders), `folder: ProjectPath` | `{ assets: AssetInfo[] }` | U \* | AlreadyExists, PathOutsideProject |
| `asset.duplicate` | `asset: AssetRef` | `AssetInfo` (new handle, name `X 1.ext`) | U \* | AssetNotFound |
| `asset.delete` | `assets: AssetRef[1..]` (files or folders, inside `Assets/` or not) | `{ deleted: string[] }` | U D \* | ReadOnly (built-in), NotAllowed (the asset folder, the open scene), ProtectedPath (`Library/`, the project file) |
| `asset.reimport` | `assets: AssetRef[1..]` | `{ reimported: AssetInfo[] }` | A \* | ImportFailed |
| `asset.setImportSettings` | one of `asset: AssetRef`, `assets: AssetRef[]`, `folder: string`; `settings: Json` (merge patch, PascalCase) | `{ importSettings: Json, updated: string[] }` | U \* | FieldNotFound, InvalidValue, ImportFailed |
| `asset.dependencies` | `asset: AssetRef`, `direction?: "dependencies"\|"dependents" = "dependents"`, `scope?: "project"\|"openScene" = "project"` | `{ assets: AssetInfo[], entities: EntityInfo[] }` | R I \* | AssetNotFound |
| `asset.thumbnail` | `asset: AssetRef`, `size?: integer[32..512] = 128` | `Image` (PNG) | R A P \* | GpuUnavailable, Unsupported |

### 5.7 `material`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `material.create` | `path: ProjectPath`, `values?: Json` (Architecture §5 keys), `overwrite?: boolean = false` | `AssetInfo` | U \* | AlreadyExists, FieldNotFound, InvalidValue |
| `material.get` | `material: AssetRef` | `{ material: AssetInfo, values: Json, readOnly }` | R I \* | AssetNotFound, TypeMismatch |
| `material.set` | `material: AssetRef`, `values: Json` | `{ values: Json }` | U I \* | ReadOnly (built-in, model sub-asset), FieldNotFound, InvalidValue, TypeMismatch |
| `material.assign` | `entities: EntityRef[1..]`, `material: AssetRef`, `slot?: integer[0..255]` (one material slot = submesh; default every slot: one per submesh of the mesh and every listed slot) | `{ updated }` | U I \* | ComponentMissing (neither MeshRenderer nor SkinnedMeshRenderer), InvalidParams (a slot past 255) |

### 5.8 `prefab`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `prefab.create` | `entity: EntityRef`, `path: ProjectPath`, `replaceWithInstance?: boolean = true`, `overwrite?: boolean = false` | `{ prefab: AssetInfo, instance: EntityInfo \| null }` | U E | AlreadyExists |
| `prefab.instantiate` | `prefab: AssetRef` (Prefab or Model), `parent?: EntityRef`, `siblingIndex?: integer[0..]` (place among the parent's children or the roots; default last), `name?: string`, `position?: Vec3`, `rotation?: Euler`, `scale?: Vec3`, `select?: boolean = false` | `EntityInfo & { prefab: AssetInfo }` | U \* | AssetNotFound, TypeMismatch |
| `prefab.apply` | `instance: EntityRef` | `{ prefab: AssetInfo, updatedInstances }` | U E | NotAllowed (not an instance root), IoError |
| `prefab.revert` | `instance: EntityRef` | `EntityInfo` (entity UUIDs kept) | U \* | NotAllowed |
| `prefab.unpack` | `instance: EntityRef` | `EntityInfo` | U \* | NotAllowed |
| `prefab.info` | `entity: EntityRef` | `{ prefab: AssetInfo, root: EntityInfo, sourceEntity, modified, overrides: [{ entity, path }], added, removed }` | R I \* | NotAllowed (not in an instance) |

Apply and revert are whole-instance. Applying updates the prefab's other instances, except for the values
they have of their own, which `prefab.info.overrides` lists ([Prefabs.md](Prefabs.md)).

### 5.9 `lua`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `lua.exec` | `code: string[1..1 MiB]`, `context?: "auto"\|"edit"\|"play" = "auto"`, `chunkName?: string = "rpc"`, `timeoutMs?: integer[1..60000] = 5000` | `{ returns: Value[], output: string[] }` (`print` output captured and also logged) | U (edit context, whole-scene snapshot) \* | LuaError, LuaTimeout, WrongPlayMode (`play` while editing) |
| `lua.check` | `script?: AssetRef`, `code?: string` (exactly one) | `{ ok, errors: [{ line, message }], warnings: [{ line, message }], className?, kind?: "behaviour"\|"module", returns?, attachable?, hint?, properties?, methods? }` (modules that return a function or a value are `ok`, not attachable) | R I \* | AssetNotFound |
| `lua.attach` | `entities: EntityRef[1..]`, `script: AssetRef`, `properties?: Json`, `enabled?: boolean = true` | `{ updated }` | U \* | AssetNotFound, TypeMismatch, FieldNotFound (undeclared property) |
| `lua.detach` | `entities: EntityRef[1..]`, `script: AssetRef`, `index?: integer[0..]` (one entry of the `Scripts` list, for a script attached twice) | `{ updated }` | U \* | NotFound |
| `lua.setProperty` | `entities: EntityRef[1..]`, `script: AssetRef`, `property: string`, `value: Value`, `index?: integer[0..]` | `{ updated }` | U I \* | NotFound, FieldNotFound, InvalidValue |
| `lua.api` | `namespace?: string` (e.g. `Physics`), `format?: "luals"\|"markdown" = "luals"` | `{ text }` (from `melaphyre.d.lua` / `Docs/ScriptingAPI.md`) | R I \* | NotFound |

The edit context runs in a sandboxed state bound to the edit scene with the same API as scripts;
the instruction-count hook enforces `timeoutMs` (scripting module requirement).

### 5.10 `log`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `log.read` | `since?: integer = 0` (exclusive sequence number), `limit?: integer[1..5000] = 200`, `levels?: ("trace"\|"debug"\|"info"\|"warn"\|"error"\|"critical")[]`, `search?: string`, `source?: "engine"\|"script"\|"plugin"\|"editor"\|"remote"` | `{ entries: [{ seq, time, level, source, message, file?, line?, stack? }], nextSeq, counts: { info, warn, error }, dropped }` (`dropped`: entries older than `since` were overwritten in the ring) | R I \* | — |
| `log.clear` | — | `{}` | \* | — |

### 5.11 `play`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `play.start` | `mode?: "play"\|"simulate" = "play"`, `paused?: boolean = false` | `PlayState` | E | WrongPlayMode (already playing), Busy (importing) |
| `play.stop` | — | `PlayState` | Pl | WrongPlayMode |
| `play.pause` | `paused?: boolean = true` | `PlayState` | Pl I | WrongPlayMode |
| `play.step` | `frames?: integer[1..100000] = 1` | `PlayState` | Pl (pauses first if running) | WrongPlayMode |
| `play.state` | — | `PlayState & { fixedTimestep, timeScale, fps }` | R I \* | — |
| `play.wait` | `frames?: integer[1..1000000]`, `seconds?: number[0..3600]` (game time), `until?: string` (Lua boolean expression evaluated after each frame in the play state, e.g. `Scene.FindEntityByName("Player").transform.position.y < 0`), `timeoutSeconds?: number[0..3600] = 60` (at least one condition) | `{ satisfied, frames, time, value?: Value }` | A Pl | LuaError, WrongPlayMode |

Pacing: GUI play uses the real frame time. Headless play runs fixed 1/60 s frames paced by the wall
clock. While paused, `play.step` and `play.wait` advance frames back-to-back without pacing, each
with `deltaTime = FixedTimestep` (deterministic test runs). `play.step` executes synchronously.

### 5.12 `input` (play mode only)

| Command | Parameters | Result | Flags |
|---------|-----------|--------|-------|
| `input.key` | `key: KeyName`, `action: "press"\|"release"\|"tap"`, `frames?: integer[1..600] = 1` (tap duration) | `{ applyAtFrame }` | Pl |
| `input.mouseButton` | `button: "Left"\|"Right"\|"Middle"\|"Button4"\|"Button5"`, `action: …`, `frames?: integer = 1` | `{ applyAtFrame }` | Pl |
| `input.mouseMove` | `x: number`, `y: number` (Game view pixels, top-left origin), `relative?: boolean = false` | `{ applyAtFrame }` | Pl |
| `input.scroll` | `dx?: number = 0`, `dy: number` | `{ applyAtFrame }` | Pl |
| `input.gamepad` | `index?: integer[0..15] = 0`, `button?: GamepadButton`, `action?: …`, `axis?: GamepadAxis`, `value?: number[-1..1]` (a button with an action, or an axis with a value) | `{ applyAtFrame }` | Pl |
| `input.sequence` | `events: [{ frame: integer[0..], type: "key"\|"mouseButton"\|"mouseMove"\|"scroll"\|"gamepadButton"\|"gamepadAxis", key?, button?, action?, x?, y?, dx?, dy?, index?, axis?, value? }] [1..10000]`, `step?: boolean = false` (run the frames now; requires paused) | `{ frames, state: PlayState }` | Pl |
| `input.state` | — | `{ keys: KeyName[], mouseButtons: string[], mouse: Vec2, gamepads: [{ index, buttons, axes }] }` | R Pl |
| `input.clear` | — | `{}` | Pl |

Errors: WrongPlayMode, InvalidValue (unknown key name with suggestions). Injected events go
through `Input::Inject*` (Architecture §4.1) and apply at step 1 of the next game frame
(Architecture §4.5); `frame` in sequences is relative to the next frame. Injection bypasses the
Game view focus routing (Editor.md §16.2) and works headless.

### 5.13 `view`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `view.screenshot` | `view?: "game"\|"scene"\|"editor" = "game"`, `width?: integer[16..8192]`, `height?: integer[16..8192]`, `format?: "png"\|"jpeg" = "png"`, `quality?: integer[1..100] = 90`, `path?: string` (absolute, or project-relative; parent folders created), `returnData?: boolean = true`, `overlays?: boolean = true` (scene view grid/gizmos/icons) | `Image` | R A P \* (editor view: G) | GpuUnavailable, ViewUnavailable, IoError |
| `view.getCamera` | — | `SceneCamera = { position: Vec3, rotation: Euler, pivot: Vec3, distance, fieldOfView, orthographic, orthographicSize }` | R I \* | — |
| `view.setCamera` | `position?: Vec3`, `rotation?: Euler`, `pivot?: Vec3`, `distance?: number`, `lookAt?: Vec3`, `fieldOfView?: number[1..179]`, `orthographic?: boolean`, `orthographicSize?: number`, `animate?: boolean = false` | `SceneCamera` | I \* | InvalidValue |
| `view.frame` | `entities?: EntityRef[]` (default: selection) | `SceneCamera` | \* | EntityNotFound |
| `view.setOptions` | `grid?`, `icons?`, `colliders?`, `wireframe?`, `lighting?`, `gizmos?`, `cameraPreview?: boolean`, `shading?: "lit"\|"unlit"\|"wireframe"\|"litWireframe"` | `{ options: Json }` | I \* | — |
| `view.setGameResolution` | `width?: integer[16..8192]`, `height?: integer[16..8192]`, `aspect?: "free"\|"16:9"\|"16:10"\|"21:9"\|"4:3"\|"5:4"\|"9:16"` | `{ width, height, aspect }` | I \* | — |
| `view.pick` | `view?: "scene"\|"game" = "scene"`, `x: number`, `y: number` (pixels of that view's render size) | `{ entity: EntityInfo \| null, slot: integer \| null }` (the material slot drawn there; null for icons) | R A P \* | GpuUnavailable |

`game` renders the active scene's primary camera at the Game view resolution (default 1280×720 in
headless mode), in edit mode too; `scene` renders the editor camera; `editor` captures the whole
GUI window after ImGui rendering. Viewport and screenshot readbacks are asynchronous (Architecture
§4.8), so the command completes one or two frames later. PNG encoding (`stb_image_write`) runs on a
task worker; the image is flipped in our code, never with the global
`stbi_flip_vertically_on_write`.

### 5.14 `build`

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `build.export` | `outputDir: string`, `configuration?: "Dist"\|"Release" = "Dist"`, `clean?: boolean = false`, `bundleDotNet?: boolean = false`, `verify?: boolean = true`, `verifyFrames?: integer[1..10000] = 120` | `{ executable, outputDir, sizeBytes, durationSeconds, configuration, identity, archiveBytes, assets: { largest, byType }, dotNet, verification: { passed, exitCode, frames, framesRun, timedOut, problems: string[], report, log: string[], output: string[] } \| null }` | A X E | BuildFailed, BuildVerificationFailed, IoError, NotAllowed, Cancelled |
| `build.run` | `executable?: string` (default: last export), `args?: string[]`, `wait?: boolean = false`, `timeoutSeconds?: number[1..3600] = 300` | `{ pid, logFile }` detached; `{ exitCode, timedOut, log: string[] \| null, output: string[] }` with `wait` | A \* | NotFound, IoError, Timeout |

Safety: `outputDir` must not be inside the project; `clean: true` only deletes a folder that
contains the marker file `.melaphyre-export` written by a previous export (never an arbitrary
folder); a non-empty folder without the marker is `NotAllowed`. Implementation follows
Architecture §4.16.

Proof, not exit codes: the runtime must report the editor's own build identity
(`Melaphyre-Runtime --version`) or the export fails with `BuildFailed` before writing anything (the
message names both identities and `python Scripts/build.py --config <Config> --target
Melaphyre-Runtime`). Verification runs `<game> --headless --frames N --verify-report <file>
--log-file <file>`; it passes only with exit code 0 and a complete report showing the same identity
and game, the start scene loaded, N frames run and no script faults, engine errors, runtime failures
or validation messages. A missing report (a crash, a runtime from before the option) fails it.
`verification.log` is the game's log (Dist games log only to a file); `build.run` with `wait`
captures it the same way, detached runs name the file in `logFile`.

### 5.15 `hdri` (Poly Haven)

| Command | Parameters | Result | Flags | Errors |
|---------|-----------|--------|-------|--------|
| `hdri.search` | `query?: string`, `category?: string`, `sort?: "popular"\|"newest"\|"name" = "popular"`, `offset?: integer[0..] = 0`, `limit?: integer[1..100] = 24`, `refresh?: boolean = false` | `{ total, results: HdriSummary[], fetchedAt, offline }` | R A N \* | NetworkError, HttpError (only when no cache exists) |
| `hdri.categories` | `refresh?: boolean = false` | `{ categories: [{ name, count }] }` | R A N \* | NetworkError |
| `hdri.info` | `id: string` | `HdriSummary & { description, files: [{ resolution, size, url }] }` | R A N \* | NotFound, NetworkError, HttpError |
| `hdri.thumbnail` | `id: string`, `width?: integer[64..1024] = 256` | `Image` (JPEG from the CDN) | R A N \* | NotFound, NetworkError |
| `hdri.download` | `id: string`, `resolution?: "1k"\|"2k"\|"4k"\|"8k" = "2k"`, `folder?: ProjectPath = "Assets/HDRI"`, `overwrite?: boolean = false` | `AssetInfo & { bytes, md5Verified: true }` | A N \* | NotFound, AlreadyExists, NetworkError, HttpError, IntegrityError, IoError, Cancelled |
| `hdri.apply` | `asset?: AssetRef`, `id?: string` (exactly one; an id downloads first), `resolution?: … = "2k"`, `intensity?: number[0..]`, `rotation?: number`, `createSkyLight?: boolean = true` | `{ skyLight: EntityInfo, environment: AssetInfo }` | U (scene part) A \* | TypeMismatch, ComponentMissing, download errors |

`HdriSummary = { id, name, categories: string[], tags: string[], authors: string[], maxResolution:
[w, h], downloadCount, published, thumbnailUrl, downloaded: string[] }`. Data source, URL rewriting,
caching, User-Agent and the "Powered by Poly Haven" credit are specified in Editor.md §13.10
(verified against the live API on 2026-12-04).

### 5.16 Shared definitions and full schemas

`$defs` emitted with every schema (MCP inlines them, §9.5):

```json
{
  "EntityRef": { "type": "string", "minLength": 1, "maxLength": 1024,
    "description": "Entity id as a decimal string (e.g. \"1795385630925148461\"), an absolute hierarchy path (\"/Level/Player\") or a unique entity name." },
  "AssetRef": { "type": "string", "minLength": 1, "maxLength": 1024,
    "description": "Asset handle as a decimal string, a project-relative path (\"Assets/Materials/Wood.mat\", sub-asset \"Assets/Models/Crate.glb#Mesh0\") or a built-in (\"Builtin/Cube\")." },
  "ProjectPath": { "type": "string", "minLength": 1, "maxLength": 1024,
    "description": "Project-relative path with '/' separators, e.g. \"Assets/Scenes/Main.scene\"." },
  "Vec2": { "type": "array", "items": { "type": "number" }, "minItems": 2, "maxItems": 2 },
  "Vec3": { "type": "array", "items": { "type": "number" }, "minItems": 3, "maxItems": 3 },
  "Euler": { "type": "array", "items": { "type": "number" }, "minItems": 3, "maxItems": 4,
    "description": "Rotation as Euler degrees [x, y, z] (applied X, then Y, then Z about fixed axes) or a quaternion [x, y, z, w]." },
  "Color": { "anyOf": [
      { "type": "array", "items": { "type": "number" }, "minItems": 3, "maxItems": 4 },
      { "type": "string", "minLength": 7, "maxLength": 9, "description": "\"#RRGGBB\" or \"#RRGGBBAA\"" } ] },
  "KeyName": { "type": "string", "description": "Key name as in the Lua Key enum: \"A\"..\"Z\", \"D0\"..\"D9\", \"Space\", \"Enter\", \"Escape\", \"Left\", \"Right\", \"Up\", \"Down\", \"LeftShift\", \"F1\"..." }
}
```

`KeyName`, `GamepadButton` and `GamepadAxis` use the same name tables as the Lua `Key`,
`GamepadButton` and `GamepadAxis` enums (one table in Core, `KeyCodes.h`), so scripts and RPC never
disagree.

`entity.create` params (as emitted, `$ref`s shown):

```json
{
  "type": "object",
  "properties": {
    "name": { "type": "string", "minLength": 1, "maxLength": 256, "description": "Entity name. Default: the preset's name." },
    "preset": { "enum": ["Empty", "Cube", "Sphere", "Capsule", "Cylinder", "Plane", "Quad", "Cone", "Torus", "Camera", "DirectionalLight", "PointLight", "SpotLight", "SkyLight", "AudioSource", "AudioListener", "TextScreen", "TextWorld", "PostProcess"], "default": "Empty" },
    "parent": { "$ref": "#/$defs/EntityRef" },
    "siblingIndex": { "type": "integer", "minimum": 0 },
    "position": { "$ref": "#/$defs/Vec3", "description": "Local position. Default [0, 0, 0]." },
    "rotation": { "$ref": "#/$defs/Euler" },
    "scale": { "$ref": "#/$defs/Vec3" },
    "components": { "type": "object", "additionalProperties": { "type": "object" },
      "description": "Component name -> { Field: value }. Added or updated after the preset. See component.list." },
    "tag": { "type": "string" },
    "layer": { "type": "integer", "minimum": 0, "maximum": 31 },
    "active": { "type": "boolean", "default": true },
    "select": { "type": "boolean", "default": false }
  },
  "additionalProperties": false
}
```

`component.set` params:

```json
{
  "type": "object",
  "properties": {
    "entities": { "type": "array", "items": { "$ref": "#/$defs/EntityRef" }, "minItems": 1, "maxItems": 10000 },
    "component": { "type": "string", "minLength": 1, "description": "Component type name, e.g. \"Light\" (see component.list)." },
    "values": { "type": "object", "minProperties": 1,
      "description": "Field name (PascalCase, e.g. \"Intensity\") -> value in the field's JSON form." }
  },
  "required": ["entities", "component", "values"],
  "additionalProperties": false
}
```

(`minProperties` joins the supported subset of §2.2.)

`view.screenshot` result:

```json
{
  "type": "object",
  "properties": {
    "mimeType": { "enum": ["image/png", "image/jpeg"] },
    "width": { "type": "integer" },
    "height": { "type": "integer" },
    "data": { "type": "string", "contentEncoding": "base64", "description": "Image bytes; present when returnData is true." },
    "path": { "type": "string", "description": "Written file, when path was given." }
  },
  "required": ["mimeType", "width", "height"],
  "additionalProperties": false
}
```

---

## 6. JSON-RPC transport

### 6.1 Endpoint

- Every editor (GUI unless disabled in preferences, and headless with `--serve`) listens on
  `127.0.0.1` (IPv4 loopback literal, never `localhost`, never `0.0.0.0`) on an ephemeral port
  (`bind` port 0) or `--port N`.
- Windows: `WSAStartup` once in the Platform layer; the listener uses `SO_EXCLUSIVEADDRUSE` so no
  other process can bind the same port **[U]**.
- Both ends set `TCP_NODELAY` (small request/response messages otherwise wait on delayed ACKs).
- POSIX: writing to a closed socket raises `SIGPIPE`, which terminates the process by default.
  Ignore `SIGPIPE` at startup (`signal(SIGPIPE, SIG_IGN)`) and also pass `MSG_NOSIGNAL` (Linux) /
  `SO_NOSIGPIPE` (macOS) **[U]** for the exact macOS option behaviour.

### 6.2 Framing

One JSON-RPC message (object or batch array) per line, UTF-8, terminated by `\n`; a trailing `\r`
is stripped; empty lines are ignored. Serialized messages contain no raw newline (JSON escapes
them; `dump(-1, ...)` emits one line). `LineFramer` (pure, unit-tested):

```cpp
class LineFramer
{
public:
	explicit LineFramer(size_t maxLineBytes);
	// Calls onLine for each complete line (without "\n" or "\r\n"); for a line longer than the limit,
	// calls onOverflow once and discards bytes up to the next "\n", then continues (resynchronizes).
	void Append(std::span<const std::byte> bytes, const std::function<void(std::string_view)>& onLine, const std::function<void()>& onOverflow);
	size_t GetBufferedBytes() const;
};
```

Overflow answers `-32600` with `id: null` and `data.reason: "message exceeds 33554432 bytes"`.

### 6.3 Session file and project lock

`<project>/Library/EditorLock` is held with an OS file lock (`Platform::FileLock`: `LockFileEx` on
Windows, `flock(LOCK_EX | LOCK_NB)` on POSIX) for the editor's lifetime; the OS releases it if the
process dies, so a crashed editor never blocks the project. A second editor on the same project
fails with exit code 3 / error `Locked` naming the PID from the session file.

`<project>/Library/EditorSession.json` is written atomically after the listener is bound:

```json
{
  "fileVersion": 1,
  "protocolVersion": 1,
  "pid": 12345,
  "host": "127.0.0.1",
  "port": 51874,
  "token": "9f2c4c8e0d6b4b1f8a3e5d7c2b9a1f0e6d4c3b2a19087f6e5d4c3b2a1908f7e6",
  "mode": "headless",
  "project": "J:/Games/Tetris",
  "editorVersion": "0.1.0",
  "startedAt": "2026-12-04T09:12:44.120Z"
}
```

- This extends Architecture §4.15's (`pid`, `port`, `token`); keys are camelCase like the rest of the
  protocol (it is protocol data, not a YAML asset format).
- Permissions: owner-only. POSIX: create the temp file with `open(..., O_CREAT | O_EXCL, 0600)` and
  rename; Windows: create it with a security descriptor whose DACL grants only the current user
  (`FileSystem::WriteFilePrivate`, Platform layer). Projects on shared drives would otherwise expose
  the token to other local users.
- Deleted on clean shutdown. Clients treat it as stale when the PID is not alive or the
  connection/authentication fails.
- Token: 32 bytes from the OS CSPRNG (`Platform::GetSecureRandomBytes`: `BCryptGenRandom`,
  `getrandom`, `arc4random_buf`), lowercase hex; new on every start.

### 6.4 Authentication

The first request on a connection must be:

```json
{"jsonrpc":"2.0","id":1,"method":"session.authenticate","params":{"token":"9f2c…","client":{"name":"melaphyre-cli","version":"0.1.0"}}}
```

Result: `{ "protocolVersion": 1, "editorVersion": "0.1.0", "mode": "headless", "project": { "name", "path" } | null, "connectionId": "c3" }`.

- Token comparison is constant-time.
- Any other method before authentication, or a wrong token, gets `1001 Unauthorized` and the
  connection is closed. No authentication within 10 s closes it.
- A first line that starts with an HTTP method (`GET `, `POST `, `PUT `, `OPTIONS `, `HEAD `) is
  closed without a reply: browsers can reach loopback ports, but never with a valid token.
- This refines Architecture §4.15's "requests must carry the token" into "every connection
  authenticates before any other request"; update Architecture.md with this design.

### 6.5 Message rules (JSON-RPC 2.0)

- `jsonrpc` must be `"2.0"`; `method` a string; `params`, when present, an **object** (by-name;
  positional arrays → `-32602`); `id` a string or an integer (null and fractional ids → `-32600`,
  stricter than JSON-RPC, matching MCP). The response echoes the id unchanged.
- Notifications (no `id`) are executed and never answered, even on error (errors are logged).
- Batches (arrays) are executed in order and answered with an array of the responses for the
  requests that had ids (no response if all were notifications; `[]` → single `-32600`).
- Method names starting with `rpc.` are reserved by JSON-RPC and unused. Transport methods use the
  `session.` prefix; everything else is a command name.

| Method | Direction | Purpose |
|--------|-----------|---------|
| `session.authenticate` | client → editor (request) | §6.4 |
| `session.ping` | request | liveness, `{}` |
| `session.subscribe` / `session.unsubscribe` | request | `topics: ("log"\|"play"\|"scene"\|"selection"\|"tasks"\|"assets")[]` → `{ topics }` |
| `session.cancel` | notification | `{ id }` of an earlier request on this connection |
| `session.event` | editor → client (notification) | `{ topic, data }` for subscribed topics; scene/selection events coalesced per frame |
| `session.progress` | editor → client (notification) | `{ id, progress (0..1), message? }` for async requests of this connection |

### 6.6 Threading and dispatch

```text
 acceptor thread ── accept() ──▶ RpcConnection
                                   reader thread: LineFramer → parse → inbound queue (per connection)
                                   writer thread: outbound queue → send (blocks only itself)
 main thread: RpcServer::Pump(budget) ── round-robin over connections ──▶ CommandRegistry::Execute
                                       ── results/errors ──▶ connection outbound queue
```

- At most 8 connections (more are refused with `1004 Busy` and closed); at most 256 queued
  requests per connection (more get `Busy`).
- Requests of one connection **start** in arrival order. Synchronous commands finish before the
  next one starts. Async commands (`Pending`) let the next request start while they complete
  later, like LSP; responses then arrive out of order and are matched by id. Clients that need
  ordering (the CLI, batch files, MCP tool calls that depend on each other) wait for the response.
  Exclusive commands make conflicting ones fail with `Busy`.
- `Pump` budget: 4 ms per GUI frame (checked between commands); the headless loop pumps until the
  queues are empty, then blocks on a condition variable that the reader threads and task
  completions signal (no busy waiting).
- Slow clients only fill their own outbound queue; the main thread never blocks on a socket. An
  outbound queue above 256 MiB closes that connection.
- The server, connections and queues are owned by `RpcServer`; `Stop()` closes the listener,
  answers queued requests with `1005 Cancelled`, cancels async ones, joins threads and deletes the
  session file.

### 6.7 Cancellation and progress

`session.cancel {id}`: a queued request is removed and answered with `1005 Cancelled`; a running
async command gets its cancellation token signalled and answers `Cancelled` when it stops; a
finished or unknown id is ignored. Async commands report progress through
`CommandContext::ReportProgress`, sent as `session.progress` at most 10 times per second.

### 6.8 Remote control paused by the user

The GUI status bar toggle (Editor.md §13.12) makes the server answer every new request (except
`session.*`, `editor.info`) with `1004 Busy`, `data.reason: "Remote control paused by the user"`.

### 6.9 Limits

| Limit | Default | Reason |
|-------|---------|--------|
| Message size | 32 MiB (`--max-message-mb`) | `asset.write` with base64 content, `lua.exec` |
| JSON nesting depth | 64 | `serializer::dump` and our converters recurse **[V]**; checked by a pre-scan that skips strings and escapes |
| Connections | 8 | thread-per-connection |
| Queued requests per connection | 256 | memory bound |
| Authentication timeout | 10 s | |
| Batch steps | 1,000 | |
| Screenshot size | 8192 × 8192 | memory; agents should request ≤ 1568 px on the long side for model input |

---

## 7. Headless editor

### 7.1 Command line

```text
Melaphyre-Editor [--project <dir> | --new-project <dir> [--template Empty|3DStarter|3DPlatformer] [--name <name>]]
                 [--headless] [--serve] [--port <n>] [--exec <file.json>] [--exec-output <file.json>]
                 [--idle-timeout <seconds>] [--parent-pid <pid>] [--log-level trace|debug|info|warn|error]
                 [--log-file <path>] [--no-gpu] [--no-rpc] [--view-size <W>x<H>] [--max-message-mb <n>]
                 [--dump-commands <file.json>] [--dump-commands-md <file.md>] [--version] [--help]
```

Without `--headless` the GUI starts (Project Launcher when no project is given) and serves RPC
unless `--no-rpc` or the preference disables it. `--dump-commands*` need no project: they write the
catalogue (§10) and exit.

### 7.2 Startup

1. Parse arguments (error → usage on stderr, exit 2).
2. Logging: console sink to **stderr**, rotating file sink in the user log directory, plus
   `--log-file` when given.
3. `Application` with `Headless = true` (no window, no swapchain, Architecture §4.1).
4. `--new-project`: create from the template (exit 3 on failure).
5. Acquire `Library/EditorLock` (exit 3: "Project is open in another editor (pid N)").
6. Open the project: settings, asset scan and import (progress at Info), then the last scene from
   `EditorState.yaml` or the start scene; an unreadable scene is logged and an empty scene opened.
7. GPU: headless Vulkan device unless `--no-gpu`; failure is a warning and GPU commands return
   `GpuUnavailable`.
8. Register built-in commands, then plugin commands when .NET is available.
9. `--serve`: start `RpcServer`, write the session file, log `Listening on 127.0.0.1:<port>`.
10. `--exec`: run the batch (§7.4); without `--serve`, exit with its code.
11. Serve until `editor.quit`, `SIGINT`/`SIGTERM`/Ctrl+C/console close (graceful), the
    `--parent-pid` process exiting (checked every second through `Platform::IsProcessAlive`), or
    `--idle-timeout` seconds without connections and requests.

### 7.3 Shutdown

Stop accepting; answer queued requests with `Cancelled`; give running async commands 5 s, then
cancel; send the `editor.quit` response; close connections; write recovery files for dirty scenes
when the shutdown is not a user-requested save/discard (signal, parent exit, idle timeout,
`force`); delete the session file; release the lock; exit.

| Exit code | Meaning |
|-----------|---------|
| 0 | success |
| 1 | an `--exec` step failed |
| 2 | invalid arguments |
| 3 | project error: missing, invalid, locked, creation failed |
| 4 | RPC server could not bind |
| 70 | internal error |

### 7.4 Batch files (`--exec`, `melaphyre batch`)

A batch file is the params object of `editor.batch` plus a version:

```json
{
  "fileVersion": 1,
  "atomic": false,
  "continueOnError": false,
  "steps": [
    { "id": "player", "method": "entity.create", "params": { "name": "Player", "preset": "Capsule", "position": [0, 1, 0] } },
    { "method": "component.add", "params": { "entities": ["${player.id}"], "component": "Rigidbody", "values": { "Mass": 2 } } },
    { "method": "scene.save", "params": { "path": "Assets/Scenes/Main.scene" } }
  ]
}
```

`BatchRunner` executes it through `editor.batch` (one implementation). `--exec-output` (default
stdout) receives the `editor.batch` result as one JSON document.

### 7.5 Main loop and pacing

```cpp
void HeadlessEditorLayer::OnUpdate(Timestep ts)
{
	m_Rpc->Pump(RpcServer::Unbounded);
	m_Editor->GetTasks().Update();
	m_Editor->Update(m_Pacing.GetFrameTimestep());   // fixed 1/60 s while playing in realtime
	m_Editor->GetCommandQueue().Flush(m_Editor->GetCommands());
	m_Editor->GetViewports().ProcessPendingCaptures();  // screenshot/pick requests only, no idle rendering
	m_Pacing.WaitForNextFrame(*m_Rpc, m_Editor->GetTasks());   // sleeps until the next 1/60 s tick while playing, else blocks until work arrives
}
```

The wake-up primitive (`Application::WaitForWork`) is a Core requirement (Editor.md §26).

`play.step` and `play.wait` run their frames back to back inside the command (fixed 1/60 s steps, no
real-time pacing, no rendering: the views render only for the GUI's panels and for captures,
`EditorViewportService::GetRenderCount`), so they run as fast as the game simulates. Phase 6 measured
Prismfall at 31.5 frames/s in a Debug editor: two thirds of each frame went to `Scene::GetPrimaryCameraEntity`
walking the whole hierarchy for each of its 14 HUD scripts' `Camera.WorldToScreenPoint` calls. It now
visits only the cameras (about 90 frames/s in Debug; Release builds run several times faster still).

---

## 8. CLI (`melaphyre`)

### 8.1 Usage

```text
melaphyre <command> [options]

  new <dir> [--template 3DStarter|3DPlatformer|Empty] [--name N] [--gui]
                              Create a project and start its editor (= call project.create)
  call <method> [params]      Call a command. params: JSON object, key=value pairs, @file.json or - (stdin)
  batch <file.json>           Run a batch file (editor.batch)
  start [--gui]               Start an editor for the project (headless by default) and wait until it serves
  stop [--save all|none] [--force]
  status                      Show the running editor (session + editor.info); never starts one
  screenshot [--view game|scene|editor] [--out file.png] [--width N --height N] [--format png|jpeg]
  log [--follow] [--level warn] [--limit N] [--since SEQ]
  commands [family] [--json]  List commands (offline, from the catalogue)
  describe <command> [--json] Show a command's schema and examples (offline)
  mcp [--project <dir>] [--root <dir>] [--editor <path>] [--startup-timeout S]
  version | help [command]

Global options:
  --project <dir>    Project folder (default: $MELAPHYRE_PROJECT, else the nearest parent folder of the
                     working directory that contains exactly one *.mproj)
  --timeout <s>      Seconds to wait for a response (default 600, 0 = no limit)
  --json             Machine output: the raw JSON-RPC result or error object, one line, on stdout
  --no-start         Do not start a headless editor automatically
  --gui              Start the GUI editor instead of a headless one (start / auto-start)
  --port <n> --token <hex>   Connect without the session file
  --quiet | --verbose
```

### 8.2 Parameters

- `params` as JSON: `melaphyre call entity.create '{"name":"Player","preset":"Capsule"}'`.
- `key=value` pairs: each value is parsed as JSON if it parses (numbers, booleans, arrays, objects,
  quoted strings), otherwise taken as a string: `melaphyre call entity.create name=Player
  preset=Capsule position=[0,1,0]`. Dotted keys build nested objects (`values.Intensity=3`).
- `@file.json` or `-` read the params object from a file or stdin.
- Windows PowerShell 5.1 strips embedded double quotes from arguments passed to native programs
  (fixed in PowerShell 7.3 with `PSNativeCommandArgumentPassing`) **[U]**: the help text recommends
  `key=value`, `@file` or stdin there.

### 8.3 Connecting and auto-start

Commands that name their project need no `--project`: `new <dir>` and `call project.create {path}`
check the parameters against the command's schema and the folder and name like the command
(`EditorContext::CheckNewProject`: `InvalidParams`, `InvalidValue`, `AlreadyExists`, exit 1), then
start `Melaphyre-Editor --new-project <dir> --headless --serve --idle-timeout 900`, which creates the
project and keeps serving it, and print `project.info` (the command's own result). `call project.open
{path}` connects to (or starts) the editor of that project and prints `project.info`; a folder
without a `.mproj` is `NotFound`. With `--port`/`--token` both go to that editor unchanged. `commands`,
`describe` and `version` are offline; `status` and `stop` never start an editor; every other command
needs a project:

1. Locate the project; read `Library/EditorSession.json`; connect; authenticate.
2. Stale or missing session: if the lock is held by a live editor that does not answer → exit 3
   ("editor running but not responding"). Otherwise, unless `--no-start`, launch
   `Melaphyre-Editor --project <dir> --headless --serve --idle-timeout 900` (or `--gui`), with
   stdout/stderr redirected to `Library/Logs/EditorHeadless.log`, detached: Windows
   `CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP` (and `CREATE_BREAKAWAY_FROM_JOB` when allowed
   **[U]**); POSIX a new session (`setsid`) so Ctrl+C in the terminal does not reach it.
3. Wait for a session file whose `pid` is the child and a successful authentication (poll every
   50 ms, up to `--startup-timeout`, default 300 s: first imports can be slow); print on stderr
   `Started a headless editor (pid N); it exits after 15 minutes without requests. Stop it with:
   melaphyre stop`, or with `--gui` `Started the editor window (pid N); it runs until its window is
   closed. Stop it from here with: melaphyre stop` (`CliMessages::DescribeStartedEditor`; `new` says
   "Created the project and ..." and names the project in the stop hint).

The editor executable is found next to `melaphyre` (`build/<preset>/bin/<Config>/`), or from
`--editor` / `MELAPHYRE_EDITOR`.

### 8.4 Output and exit codes

Human mode prints results as indented JSON (strings longer than 2,000 characters are shortened
with a `…(N bytes)` marker; `screenshot` writes the file instead) and errors on stderr:

```text
melaphyre: error 1101 EntityNotFound: Entity 'Plyer' not found
hint: Did you mean 'Player' (id "9012783456120934")? Use entity.find to search.
```

| Exit code | Meaning |
|-----------|---------|
| 0 | success |
| 1 | the editor returned an error (any JSON-RPC error; for `batch`: a failed step) |
| 2 | usage error (unknown command/option, malformed JSON, unreadable file) |
| 3 | no editor reachable (not running and not started, start failed, project missing or locked) |
| 4 | timeout |
| 5 | authentication failed |
| 6 | protocol error (malformed response, connection lost mid-request) |
| 130 | interrupted (Ctrl+C) |

Windows console: the CLI switches the console output code page to UTF-8 (`SetConsoleOutputCP`
through the Platform layer) for human output.

---

## 9. MCP server (`melaphyre mcp`)

### 9.1 Specification status (checked 2026-12-04) [V]

- The current MCP revision is **2026-07-28** (`LATEST_PROTOCOL_VERSION` in
  `schema/2026-07-28/schema.ts`). It is stateless: no handshake; every request carries
  `_meta["io.modelcontextprotocol/protocolVersion"]` and
  `_meta["io.modelcontextprotocol/clientCapabilities"]` (both required; missing → `-32602`), optional
  `clientInfo`; servers **must** implement `server/discover`; every result has `resultType`
  (`"complete"`); `tools/list` and `server/discover` results are cacheable and **require** `ttlMs` and
  `cacheScope`; servers should put `_meta["io.modelcontextprotocol/serverInfo"]` in every result;
  unsupported versions get `-32022` with `data: { supported, requested }`; `ping` no longer exists.
- Legacy revisions (2025-11-25 and earlier) use `initialize` → result → `notifications/initialized`.
  The server answers with the requested version when supported, otherwise its latest supported one.
- stdio: one JSON-RPC message per line, no embedded newlines, UTF-8; only valid MCP messages on
  stdout; logs may go to stderr; the server exits when stdin closes; no JSON-RPC batches.
- Claude Code (docs read 2026-12-04): its v2 MCP runtime (TypeScript SDK 2.0) asks stdio servers
  whether they support 2026-07-28 and otherwise falls back to the earlier revisions; it may skip
  asking a stdio server for 7 days "after the server exits when asked", so the server must never
  exit on an unknown method. On Windows it stops servers by closing stdin, then ending the process
  tree after 300 ms. Tool full names are `mcp__<server>__<tool>`, limited to 128 characters; tool
  input schemas must validate against JSON Schema 2020-12, top-level property names must be 1–64
  characters of `[A-Za-z0-9_.-]`, root-level `anyOf`/`oneOf`/`allOf` are flattened. Results over
  25,000 tokens (`MAX_MCP_OUTPUT_TOKENS`) or 50,000 characters are saved to a file unless the tool
  declares `_meta["anthropic/maxResultSizeChars"]` (ceiling 500,000); PNG/JPEG/GIF/WebP image
  content is shown to the model. `readOnlyHint` tools may be called in parallel. Server
  instructions and upfront tool descriptions are cut at 4,096 characters. Project `.mcp.json`
  servers expand `${VAR}` and `${VAR:-default}` in `command`, `args`, `env`; referencing
  `CLAUDE_PROJECT_DIR` there requires a default (`${CLAUDE_PROJECT_DIR:-.}`); a per-server
  `"timeout"` (ms) caps tool calls (default about 28 hours).

### 9.2 Process structure

```text
stdin reader thread ── lines ──▶ McpServer (dispatcher thread) ──▶ EditorBridge (RpcClient, launches/connects editor)
stdout writer (mutex, flush per message) ◀── responses/notifications ──┘
stderr ◀── all logging (spdlog stderr sink only)
```

- Windows: stdin and stdout switch to binary mode (`_setmode(_fileno(stdin|stdout), _O_BINARY)`,
  Platform layer) so `\n` is not rewritten to `\r\n` and a `0x1A` byte is not treated as end of
  file.
- Nothing else may write to stdout: logging is configured to stderr before anything else runs.
- Startup reads the catalogue (§10) and is ready in well under 1 s; no editor is started until a
  tool needs one.
- stdin EOF: stop reading, cancel in-flight forwards (no responses are sent for them), close the
  editor connection, and if this process launched the editor, send it `editor.quit
  {"force": true}` without waiting (it writes recovery files and exits; it also watches
  `--parent-pid`), then exit 0 within 100 ms.

### 9.3 Dual-era protocol handling

| Incoming | Handling |
|----------|----------|
| Request with `_meta.io.modelcontextprotocol/protocolVersion` | modern: supported `2026-07-28` → serve statelessly; other → `-32022` `{ supported: ["2026-07-28", "2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"], requested }`. Missing `clientCapabilities` → `-32602`. |
| `server/discover` | `{ resultType: "complete", supportedVersions: ["2026-07-28"], capabilities: { tools: { listChanged: false } }, instructions, ttlMs: 3600000, cacheScope: "public", _meta: { serverInfo } }` |
| `initialize` | legacy: `protocolVersion` = requested if in the legacy list, else `"2025-11-25"`; result `{ protocolVersion, capabilities: { tools: { listChanged: false } }, serverInfo: { name: "melaphyre", title: "Melaphyre Editor", version }, instructions }`; requests without `_meta` are served under that version for the rest of the process |
| `notifications/initialized` | ignored |
| `ping` (legacy) | `{}` |
| `tools/list` | §9.5; modern adds `resultType`, `ttlMs: 300000`, `cacheScope: "public"` |
| `tools/call` | §9.6 |
| `notifications/cancelled` `{ requestId }` | §9.8 |
| a request without `_meta` before any `initialize` | `-32602` "missing _meta.io.modelcontextprotocol/protocolVersion" |
| unknown method | `-32601` (never exit) |
| JSON array (batch) | `-32600`, `id: null` |
| invalid JSON | `-32700`, `id: null` |

Capabilities declare only `tools` (no resources, prompts, logging, subscriptions); `listChanged` is
false because the tool list is fixed per binary (plugin commands go through `editor_call`).
Version-dependent fields: `title` and `outputSchema`/`structuredContent` only for ≥ 2025-06-18;
`resultType` and result `_meta.serverInfo` only for 2026-07-28.

### 9.4 Tools

- One tool per catalogue command, named with `.` → `_` (`entity.create` → `entity_create`). Names
  are unique because command segments contain no `_`; the longest full name
  (`mcp__melaphyre__asset_setImportSettings`, 39 characters) is far below 128. A test asserts both.
- Bridge-local tools:

| Tool | Behaviour |
|------|-----------|
| `editor_status` | `{ connected, project, editor: { pid, mode, port } \| null, launchedByBridge, catalog: { commands, editorVersion } }` (read-only) |
| `editor_call` | `{ method: string, params?: object }`: forwards any command, including `plugin.*` commands listed by `editor_commands` |
| `project_open` | `{ path: string, gui?: boolean = false, unsavedChanges?: "error"\|"save"\|"discard" }`: when connected, forwards `project.open`; otherwise launches an editor on that project (headless with `--parent-pid`, or GUI detached when `gui`), waits until ready, returns `project.info` |
| `project_create` | `{ path, name?, template?, gui?: false }`: forwards `project.create` when connected, otherwise launches `Melaphyre-Editor --new-project` |
| `editor_commands`, `editor_describe` | answered from the local catalogue when no editor is connected (same output) |

- Relative paths in `project_open`/`project_create` resolve against `--root` (the repository root
  passed by `.mcp.json`), not the server's working directory.
- With no project bound, other tools return an error result: "No project is open. Call
  project_open {path} or project_create {path} first."

### 9.5 `tools/list` mapping

```json
{
  "name": "entity_create",
  "title": "Create entity",
  "description": "Create an entity in the open scene: empty, a primitive (Cube, Sphere, ...) or a preset (Camera, PointLight, SkyLight, ...), optionally under a parent and with initial component values ({\"Light\": {\"Intensity\": 3}}). Returns {id, name, path}. Undoable with editor_undo; save with scene_save.",
  "inputSchema": { "type": "object", "properties": { "...": "inlined from the command's params schema" }, "additionalProperties": false },
  "outputSchema": { "type": "object", "properties": { "...": "..." } },
  "annotations": { "title": "Create entity", "readOnlyHint": false, "destructiveHint": false, "idempotentHint": false, "openWorldHint": false }
}
```

- `inputSchema`: the params schema with every `$ref` inlined (non-recursive by construction) so
  clients never need `$defs`; root `type: "object"`; no root combinators; property names checked
  against `^[A-Za-z0-9_.-]{1,64}$` by a test.
- `outputSchema`: the result schema (always an object, which the 2025-11-25 schema requires).
- `description`: summary first, then the essentials of the description, capped at 1,500 characters
  (well under Claude Code's 4,096 cut).
- `annotations`: `readOnlyHint` = ReadOnly, `destructiveHint` = Destructive, `idempotentHint` =
  Idempotent, `openWorldHint` = Network.
- `_meta["anthropic/maxResultSizeChars"] = 200000` on tools with large text results:
  `scene_get`, `entity_get`, `editor_commands`, `editor_describe`, `component_list`, `asset_list`,
  `asset_read`, `log_read`, `lua_api`.
- Order: sorted by name (deterministic, cache-friendly).

### 9.6 `tools/call` mapping

1. Unknown tool → JSON-RPC error `-32602` `"Unknown tool: <name>"` (protocol error, per spec).
2. Ensure an editor connection (connect via the session file of the bound project, or launch;
   progress notifications while starting when the request has a `progressToken`).
3. Forward as an RPC request (`method` = command name, `params` = `arguments` or `{}`), wait.
4. Success → `content: [ImageContent?, TextContent]` + `structuredContent` + `isError: false`:
   - any result property whose schema has `contentEncoding: "base64"` and whose sibling
     `mimeType` starts with `image/` becomes `{ "type": "image", "data": <base64>, "mimeType" }`
     and is removed from the text and `structuredContent` (no duplicate megabytes);
   - the text block is the remaining result as compact JSON;
   - `structuredContent` is the remaining result object.
5. Editor error (any code, including `-32602` validation) → `isError: true` with one text block
   (`"EntityNotFound (1101): Entity 'Plyer' not found.\nHint: …"`, plus validation pointers) and no
   `structuredContent` (it would not match `outputSchema`). The spec classifies input-validation
   failures as tool execution errors so the model can correct itself.
6. Editor unreachable or launch failure → `isError: true` with instructions (build missing, project
   locked, see `Library/Logs/EditorHeadless.log`).

Screenshot example (modern):

```json
{"jsonrpc":"2.0","id":9,"result":{"resultType":"complete","content":[{"type":"image","data":"iVBORw0KGgo…","mimeType":"image/png"},{"type":"text","text":"{\"mimeType\":\"image/png\",\"width\":960,\"height\":540}"}],"structuredContent":{"mimeType":"image/png","width":960,"height":540},"isError":false,"_meta":{"io.modelcontextprotocol/serverInfo":{"name":"melaphyre","version":"0.1.0"}}}}
```

### 9.7 Concurrency

Claude Code may issue several `tools/call` requests at once (read-only ones in parallel). The
bridge forwards each immediately over its single editor connection with its own RPC id and maps
responses back; the editor starts them in order (§6.6). Responses are written as they complete.

### 9.8 Cancellation and progress

`notifications/cancelled {requestId}` → `session.cancel` for the forwarded id; no response is sent
for the cancelled request (spec: "MUST NOT send any further messages for it"). `session.progress`
from the editor becomes `notifications/progress { progressToken, progress, total: 1, message }`
when the original request carried `_meta.progressToken`.

### 9.9 Server instructions (sent in `server/discover` and `initialize`)

```text
Melaphyre game-engine editor. Every editor operation is a tool named family_action.
Start: project_open {path} or project_create {path, template}; then scene_get for the hierarchy and
component_list for component fields. References: entities by id string (from results), "/Parent/Child"
path or unique name; assets by "Assets/..." path, "Builtin/Cube" or handle string. Values: vectors
[x,y,z], rotations Euler degrees [x,y,z], colors [r,g,b,a] or "#RRGGBB", enums by name, component
fields in PascalCase. Changes are undoable (editor_undo) and are NOT saved until scene_save.
Scripts: write Lua with asset_write, check with lua_check, attach with lua_attach; lua_api returns
the scripting API. Test deterministically: play_start {paused:true}, input_sequence or input_key,
play_step / play_wait, then view_screenshot and log_read; play_stop discards play-mode changes.
Errors include a name and a hint: fix the arguments and retry. editor_call reaches plugin commands
listed by editor_commands.
```

### 9.10 `.mcp.json` and launcher

The repository root `.mcp.json` (project scope; Claude Code asks the user to approve it once):

```json
{
  "mcpServers": {
    "melaphyre": {
      "type": "stdio",
      "command": "${MELAPHYRE_PYTHON:-python}",
      "args": ["${CLAUDE_PROJECT_DIR:-.}/Scripts/melaphyre.py", "mcp", "--root", "${CLAUDE_PROJECT_DIR:-.}"],
      "timeout": 900000
    }
  }
}
```

- `Scripts/melaphyre.py` finds the newest built CLI (`build/*/bin/*/melaphyre[.exe]` by
  modification time; the Release one when it has the same build identity; `MELAPHYRE_CONFIG` or
  `MELAPHYRE_CLI` choose), runs it with inherited stdio through
  `subprocess.call` (on Windows `os.exec*` spawns a new process and returns, which would look like
  the server exiting), forwards the exit code, and prints a build hint on stderr when no CLI exists.
  It never writes to stdout.
- `MELAPHYRE_PYTHON` covers systems where only `python3` exists (Ubuntu without
  `python-is-python3`).
- `timeout` (15 min) bounds a single tool call such as `build_export`.
- Developers can also register a fixed binary: `claude mcp add --transport stdio melaphyre --
  <path>/melaphyre mcp --root <repo>`.

```python
#!/usr/bin/env python3
"""Run the newest built `melaphyre` CLI with the given arguments (stdio passed through unchanged)."""
import os
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
EXECUTABLE = "melaphyre.exe" if os.name == "nt" else "melaphyre"


def find_cli():
    override = os.environ.get("MELAPHYRE_CLI")
    if override:
        return pathlib.Path(override)
    candidates = [p for p in ROOT.glob(f"build/*/bin/*/{EXECUTABLE}") if p.is_file()]
    return max(candidates, key=lambda p: p.stat().st_mtime) if candidates else None


def main():
    cli = find_cli()
    if cli is None or not cli.is_file():
        print("melaphyre: CLI not built. Run: python Scripts/build.py", file=sys.stderr)
        return 1
    try:
        return subprocess.call([str(cli), *sys.argv[1:]])
    except KeyboardInterrupt:
        return 130


if __name__ == "__main__":
    sys.exit(main())
```

---

## 10. Catalogue artifact and generated docs

- `Melaphyre-Editor --dump-commands <file.json>` writes `CommandCatalog.json`:
  `{ "fileVersion": 1, "editorVersion", "protocolVersion": 1, "defs": {...}, "commands": [CommandSpec as JSON] }`
  (sorted by name). A CMake post-build step of the editor writes it to
  `build/<preset>/bin/<Config>/Resources/Editor/CommandCatalog.json`, where the CLI reads it.
- `--dump-commands-md` renders `Docs/EditorCommands.md` (per family: table, then each command's
  summary, description, params/result schemas, errors, examples). A test regenerates it in memory
  and fails when the committed file differs ("run `Melaphyre-Editor --dump-commands-md
  Docs/EditorCommands.md`"), so the docs never drift (Architecture §4.15).
- `editor.commands` returns the live catalogue including plugin commands.

---

## 11. Security model

| Threat | Mitigation |
|--------|------------|
| Other local processes or users | loopback only; 256-bit token per start; owner-only session file; constant-time compare |
| Browsers / DNS rebinding | not HTTP; HTTP request lines are dropped; no token in any URL |
| Path traversal | every path canonicalized and prefix-checked against the project; `Library/` and `.meta` writes refused; `build.export` never cleans folders without its marker |
| Resource exhaustion | size, depth, queue, connection, batch and screenshot limits (§6.9); Lua instruction-count timeout |
| Malformed input | schema validation, converters with messages, no assertion on any remote input (AGENTS.md) |
| Unattended destructive actions | undo for edits and deletions (stash); recovery files; MCP `destructiveHint` lets hosts ask the user |

`lua.exec` and C# plugin commands run with the user's privileges inside the editor, like scripts
the user would write; the sandbox (Architecture §4.11) still applies to Lua.

---

## 12. Platform pitfalls

| Pitfall | Rule |
|---------|------|
| `SIGPIPE` on POSIX sockets and on the MCP stdout pipe | ignore `SIGPIPE`, handle `EPIPE` |
| Windows text-mode stdio | binary mode for MCP stdin/stdout |
| Nagle / delayed ACK latency | `TCP_NODELAY` on both ends |
| Port hijacking on Windows | `SO_EXCLUSIVEADDRUSE` |
| Winsock init | `WSAStartup` once (Platform) |
| PowerShell 5.1 argument quoting | `key=value`, `@file`, stdin |
| Console code page | UTF-8 output code page for human CLI output |
| Console windows when launching the editor from the CLI | `CREATE_NO_WINDOW` |
| Ctrl+C reaching the auto-started editor | new process group / session |
| Claude Code ends the process tree 300 ms after closing stdin (Windows) | exit fast; launched editors watch `--parent-pid` and write recovery files |
| Strict UTF-8 in `nlohmann::json::dump` | `error_handler_t::replace` everywhere |
| 64-bit IDs in JavaScript clients | IDs as strings |
| `0.1f` printed as `0.10000000149011612` | shortest float formatting |
| Case-sensitive file systems | asset paths compared case-exactly |

---

## 13. Test plan

All in `Melaphyre-Tests/Remote/` and `Melaphyre-Tests/Cli/` (doctest, CTest), deterministic: port 0
plus the session file, no fixed ports, no sleeps for correctness (process start-up waits poll a
condition with a deadline), seeded data.

### 13.1 Unit tests (no sockets, no processes)

| Area | Cases |
|------|-------|
| `LineFramer` | split across chunks, CRLF, empty lines, exact-limit line, overflow then resync, 1-byte feeding |
| `ParseRpcMessage` | parse error with byte offset, invalid request variants (no method, `jsonrpc` ≠ "2.0", array params, null/fractional id), notifications, batches (mixed, all notifications, empty), depth limit, invalid UTF-8 rejected, huge integers |
| Serialization | invalid UTF-8 replaced, floats shortest (`0.1f` → `0.1`), one line, ids echoed exactly |
| Schema builder/validator | emitted JSON matches golden files; accept/reject tables for every keyword; error pointers; unknown-property suggestions |
| References | id/path/name resolution, ambiguity candidates, digits-only names via path, asset paths with sub-assets, built-ins, case mismatch, `..` rejection |
| Value conversion | every `FieldType` both ways, Euler vs quaternion input, colors (arrays and hex), enums case-insensitive, entity/asset null |
| Error mapping | `CommandError` → JSON-RPC error; → CLI text; → MCP `isError` result |
| Batch | `${id.path}` substitution (whole value keeps type, embedded stringifies, `$${` escape), atomic rollback, `continueOnError` |
| Catalogue | every built-in command: name regex, object params/result, summary length, flags consistency (ReadOnly ⇒ not Undoable), documented errors exist, examples validate against their schemas; `Docs/EditorCommands.md` up to date |
| CLI arguments | subcommands, `key=value` typing and dotted keys, `@file`, `-`, project discovery, exit-code mapping |
| MCP server (in-memory transport + fake bridge) | modern discover/tools.list/tools.call fields (`resultType`, `ttlMs`, `cacheScope`, `serverInfo`), `-32022` with lists, missing `_meta` → `-32602`, legacy initialize with supported/unsupported versions, `ping`, `notifications/initialized`, unknown method → `-32601` and the server keeps running, batch → `-32600`, image lifting, error → `isError`, unknown tool → `-32602`, cancellation suppresses the response, progress mapping, tool names unique and ≤ 128 with prefix, property names regex, no root combinators, every `inputSchema` valid JSON Schema 2020-12 (subset checker), parallel calls answered by id |

### 13.2 Command tests through `CommandRegistry`

One test file per family (Editor.md §25.2 covers undo): every command's examples run against a
fixture project (`Melaphyre-Tests/Data/Projects/RemoteFixture`), errors for each documented code,
play-mode policy enforcement, `transient` flag in play mode.

### 13.3 Integration tests

| Test | Steps |
|------|-------|
| RPC round trip (in-process server, test registry) | connect, wrong token → 1001 + close, authenticate, call, notification without reply, subscribe to `log`, cancel a queued request, 9th connection refused, oversize line → `-32600` then the connection keeps working, slow reader does not stall `Pump`, `Stop()` with open connections |
| Session file | written after bind, private permissions (POSIX mode 0600; Windows DACL owner-only), removed on stop, stale detection, `EditorLock` blocks a second editor and is released when the process is killed |
| Headless editor (process) | `--new-project <tmp> --headless --serve`; create entities, save, undo/redo, play paused + `input.sequence` + `play.step` + `play.wait`, `[gpu]` screenshot, `editor.quit` → exit 0, session file gone |
| `--exec` | batch success (exit 0, output document), failing step (exit 1, `failedStep`) |
| Recovery | dirty scene, kill the editor (`TerminateProcess` / `SIGKILL`), reopen: `project.info.recovery` lists it, `project.recover restore` restores it |
| Parent watch and idle timeout | editor with `--parent-pid` of a short-lived helper exits after the helper; `--idle-timeout 1` exits with recovery files |
| CLI end-to-end | `call` with JSON and `key=value`, `--json`, every exit code, `start`/`status`/`stop`, `screenshot` `[gpu]`, `log --since` |
| MCP end-to-end | spawn `melaphyre mcp --root <tmp>` with pipes; modern `server/discover`, `tools/list`, `tools/call project_create`, `entity_create`, `view_screenshot` `[gpu]` (image content); legacy `initialize` flow on a second process; close stdin → server exits within 1 s and its editor exits |

### 13.4 Acceptance (Phase 6)

Build a complete game (the `make-a-game` skill) exclusively through MCP tools in a fresh Claude Code
session; every gap found becomes a command or a fix.

---

## 14. Skill outlines

### 14.1 `.claude/skills/editor-control/SKILL.md`

```markdown
---
name: editor-control
description: Drive the Melaphyre editor through its command layer (melaphyre CLI, JSON-RPC, MCP tools or --exec batch files). Use to inspect or change scenes, entities, components, assets and settings, play-test, take screenshots and read logs.
---
# Editor control
1. Choose the transport: MCP tools (Claude Code, `.mcp.json`), `melaphyre call` (shell), batch files
   (`--exec` / `melaphyre batch`) for repeatable setups, JSON-RPC for tests.
2. Setup: build (`python Scripts/build.py`); open a project (`project_open`, `melaphyre start --project`).
3. Inspect before changing: `scene_get`, `entity_find`, `entity_get`, `component_list`, `asset_list`.
4. Change with the smallest command; batch related steps in `editor_batch` (one undo entry).
5. Verify: `view_screenshot`, `log_read` (errors since the change), `entity_get`.
6. Save: `scene_save` / `project_save`. Nothing is saved automatically.
- References and value formats (ids are strings, Euler degrees, PascalCase fields).
- Error names and their usual fixes (EntityNotFound → entity_find; AmbiguousReference → use the id; ...).
- Play-mode rules: edits are transient; `play_stop` discards them.
- Gotchas: PowerShell quoting, `--no-start`, editor already open in the GUI (shared session).
```

### 14.2 `.claude/skills/make-a-game/SKILL.md`

```markdown
---
name: make-a-game
description: Build a complete game (Tetris, Breakout, a platformer, ...) using only the editor tools: project setup, scenes, prefabs, Lua gameplay scripts, physics, UI text, audio, deterministic play-testing and export.
---
# Make a game
0. Plan: rules, entities, scripts, controls, win/lose, UI; write it to the project's README.md.
1. Project: `project_create {template: "3DStarter"}`; settings (resolution, tags, layers, collision matrix).
2. Scene: camera, lights, sky (`hdri_search` / `hdri_apply`), post-processing.
3. Content: materials (`material_create`), primitives/models, prefabs for repeated pieces.
4. Gameplay: Lua behaviours (`lua_api` first; `asset_write`; `lua_check`; `lua_attach` with properties).
5. UI: TextRenderer entities for score/state; input via the Input API.
6. Play-test loop: `play_start {paused:true}` → `input_sequence` → `play_step`/`play_wait` →
   `view_screenshot` + `log_read` → fix → repeat; finish with a real-time run.
7. Polish: audio, lighting, juice; keep the log free of warnings.
8. Ship: `scene_save`, `build_export {verify:true}`; report the executable path and how to play.
- Quality bar: no errors in `log_read`, deterministic test sequence documented, game restartable.
```

---

## 15. Required from other modules (and Architecture.md updates)

| Module | Requirement |
|--------|-------------|
| Core / Platform | `TcpListener`/`TcpStream` with timeouts, `TCP_NODELAY`, exclusive bind; `FileLock`; `WriteFilePrivate`; `GetSecureRandomBytes`; `Process::Spawn` (detached / new group, redirected output), `IsProcessAlive`, `Kill`; console helpers (binary stdio, UTF-8 output code page, Ctrl+C handler); `SIGPIPE` ignored at startup; `Application::WaitForWork` |
| Remote (new module) | as §1; added to the Architecture §4 module map |
| Reflection | JSON conversion rules of §3.3 on `nlohmann::ordered_json`; shortest-float output |
| Input | `Inject*` APIs with frame-accurate application; shared key/gamepad name tables |
| Scripting | edit-context state, instruction-count timeout, syntax check, property schema, `print` capture |
| Renderer | async screenshot and pick readbacks with completion callbacks; headless offscreen views |
| Export | `build.export` steps, marker file, headless verification |
| Architecture.md §4.15 | per-connection authentication, session file fields, MCP dual-era note, `--parent-pid`/`--idle-timeout`/`--exec-output` flags, CLI subcommands of §8 |

---

## 16. Open items

- **[U]** `SO_EXCLUSIVEADDRUSE` and `SO_NOSIGPIPE` details, `CREATE_BREAKAWAY_FROM_JOB` behaviour
  under job objects: confirm against the platform SDK documentation while implementing `Platform`.
- **[U]** PowerShell 5.1 quoting behaviour (from memory of the PowerShell 7.3 change).
- **[U]** libc++ availability markup for floating-point `std::to_chars` on macOS deployment targets.
- Claude Code behaviour (protocol negotiation, limits, Windows termination) was read from the
  documentation on 2026-12-04 and may change; the MCP end-to-end tests protect the protocol side.
