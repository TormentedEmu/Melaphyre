# C# plugins — design

Implementation-ready design for Architecture §4.12. Verified on this machine (2026-12-05): .NET
SDKs 8/10/11 installed; the host packs live in
`C:/Program Files/dotnet/packs/Microsoft.NETCore.App.Host.<rid>/<version>/runtimes/<rid>/native/`
and contain `nethost.h`, `hostfxr.h`, `coreclr_delegates.h`, `libnethost.lib` (static),
`nethost.lib` + `nethost.dll` (dynamic). Linux/macOS packs ship `libnethost.a` and
`libnethost.so`/`.dylib` with the same headers. Items marked **[U]** are unverified.

## 1. Goals and shape

- Plugins are C# class libraries in a project's `Plugins/<Name>/<Name>.csproj`. They extend the
  game and the editor: per-frame logic, editor commands (visible to the RPC/CLI/MCP command
  registry), and functions callable from Lua (`Plugins.Call("name", ...)`).
- One .NET runtime per process, hosted through `nethost` → `hostfxr`. The managed API assembly is
  `Melaphyre.ScriptCore.dll` (folder `Melaphyre-ScriptCore/`), built from CMake.
- Native code never holds managed references; managed code never holds native pointers beyond
  a call. All traffic is through two blittable function-pointer tables.
- When .NET is missing (no SDK at build time, `MP_ENABLE_DOTNET=OFF`, or no runtime at run time)
  the engine runs without plugins and logs one clear message.

## 2. Build integration (CMake)

- `cmake/MelaphyreDotNet.cmake` already detects the SDK (`MP_DOTNET_ENABLED`). Extend it to find
  the host pack: dotnet root = directory of the real `dotnet` executable (or `DOTNET_ROOT`), RID from
  the target platform (`win-x64`, `win-arm64`, `linux-x64`, `linux-arm64`, `osx-x64`, `osx-arm64`),
  newest pack version with major ≥ 10 (fall back to ≥ 8). Expose an imported target
  `Melaphyre::NetHost` with the include directory and the **static** library
  (`libnethost.lib` / `libnethost.a`) and `NETHOST_USE_AS_STATIC` defined; on Linux also link
  `${CMAKE_DL_LIBS}`. Static linking avoids shipping `nethost.dll`.
- `Melaphyre-ScriptCore/Melaphyre.ScriptCore.csproj`: `net10.0`, `<Nullable>enable`,
  `<AllowUnsafeBlocks>true`, `<EnableDynamicLoading>true`,
  `<GenerateRuntimeConfigurationFiles>true` and `<RollForward>LatestMajor</RollForward>` so a machine
  with only a newer runtime still runs it. Deterministic build, warnings as errors.
- A CMake custom target `Melaphyre-ScriptCore` runs `dotnet build -c <Release|Debug> -o
  <bin>/<Config>/DotNet/` (DEPENDS on the .cs files via GLOB CONFIGURE_DEPENDS; OUTPUT a stamp). The
  editor, runtime and tests depend on it when `MP_DOTNET_ENABLED`. The same pattern builds
  `Melaphyre-Tests/DotNet/TestPlugin/TestPlugin.csproj` for the tests.
- `MP_ENABLE_DOTNET` adds the compile definition `MP_HAS_DOTNET=1` to the engine.

## 3. Native host (`Melaphyre/src/Melaphyre/Plugins/`)

`DotNetHost` (one per process; created by `Engine::Initialize` when enabled, destroyed in
`Engine::Shutdown`):

1. `get_hostfxr_path(buffer, &size, nullptr)` (nethost). Failure → "the .NET runtime is not
   installed" (one log line, plugins disabled).
2. Load hostfxr with `Platform::LoadSharedLibrary` (new Platform service: `LoadLibraryExW` with
   `LOAD_LIBRARY_SEARCH_DEFAULT_DIRS | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR` / `dlopen(RTLD_NOW |
   RTLD_LOCAL)`) and resolve `hostfxr_initialize_for_runtime_config`, `hostfxr_get_runtime_delegate`,
   `hostfxr_close`, `hostfxr_set_error_writer` (route errors into the log).
3. `hostfxr_initialize_for_runtime_config(<bin>/DotNet/Melaphyre.ScriptCore.runtimeconfig.json)`;
   accept return codes 0, 1 (`Success_HostAlreadyInitialized`), 2 (`Success_DifferentRuntimeProperties`).
4. `hostfxr_get_runtime_delegate(hdt_load_assembly_and_get_function_pointer)`, then
   `load_assembly_and_get_function_pointer(assemblyPath, L"Melaphyre.Interop.Host, Melaphyre.ScriptCore",
   L"Initialize", UNMANAGEDCALLERSONLY_METHOD, nullptr, &initialize)`. Paths are `char_t` (UTF-16 on
   Windows, UTF-8 elsewhere): convert with `Unicode`.
5. `initialize(&nativeApi, sizeof(NativeApi), &managedApi, sizeof(ManagedApi))` returns 0 on
   success. Version check: both tables start with `uint32_t Version` and `uint32_t Size`.

The runtime cannot be unloaded: `DotNetHost` lives until process exit; plugin assemblies are
unloaded through collectible load contexts instead.

## 4. The interop tables

All functions use the C calling convention, take and return only blittable types: integers,
floats, `uint64_t` entity IDs, pointers to UTF-8 bytes with explicit lengths, and out-pointers.
Every call happens on the main thread (asserted in Debug).

```cpp
struct InteropString { const char* Data; int32_t Length; };        // UTF-8, not null-terminated
using WriteStringFn = void (*)(void* context, const char* data, int32_t length);

struct NativeApi // native -> managed (functions the managed side calls)
{
	uint32_t Version, Size;
	void (*Log)(int32_t level, InteropString message);
	// Scene (the active runtime scene, or the edit scene in the editor)
	uint64_t (*CreateEntity)(InteropString name, uint64_t parent);
	int32_t (*DestroyEntity)(uint64_t id);
	uint64_t (*FindEntityByName)(InteropString name);
	int32_t (*IsEntityValid)(uint64_t id);
	int32_t (*GetEntityName)(uint64_t id, void* context, WriteStringFn write);
	// Transform fast path (world space)
	int32_t (*GetPosition)(uint64_t id, float* xyz);
	int32_t (*SetPosition)(uint64_t id, const float* xyz);
	int32_t (*GetRotation)(uint64_t id, float* xyzw);
	int32_t (*SetRotation)(uint64_t id, const float* xyzw);
	// Generic component access through reflection, values as JSON (ValueToJson/ValueFromJson)
	int32_t (*HasComponent)(uint64_t id, InteropString component);
	int32_t (*AddComponent)(uint64_t id, InteropString component);
	int32_t (*RemoveComponent)(uint64_t id, InteropString component);
	int32_t (*GetComponentJson)(uint64_t id, InteropString component, void* context, WriteStringFn write);
	int32_t (*SetComponentFieldsJson)(uint64_t id, InteropString component, InteropString json, void* context, WriteStringFn writeError);
	int32_t (*InvokeComponentMethodJson)(uint64_t id, InteropString component, InteropString method, InteropString argumentsJson, void* context, WriteStringFn writeResult);
	// Input, time, physics
	int32_t (*GetKey)(int32_t key, int32_t query); // 0 down, 1 pressed this frame, 2 released this frame
	void (*GetTime)(double* time, float* deltaTime, float* fixedDeltaTime);
	int32_t (*Raycast)(const float* origin, const float* direction, float maxDistance, uint32_t layerMask, uint64_t* entity, float* pointNormalDistance);
	// Extension points
	int32_t (*RegisterEditorCommand)(InteropString name, InteropString description, InteropString parameterSchemaJson, int32_t handlerId);
	int32_t (*RegisterScriptFunction)(InteropString name, int32_t handlerId);
};

struct ManagedApi // managed -> native (functions native code calls)
{
	uint32_t Version, Size;
	int32_t (*LoadPlugin)(InteropString assemblyPath, void* context, WriteStringFn writeError);
	int32_t (*UnloadAllPlugins)(void);
	void (*OnSceneStart)(void);
	void (*OnSceneStop)(void);
	void (*OnUpdate)(float deltaTime);
	void (*OnFixedUpdate)(float fixedDeltaTime);
	int32_t (*InvokeHandler)(int32_t handlerId, InteropString argumentsJson, void* context, WriteStringFn writeResult);
};
```

Return values: `1`/`0` for success/failure, `-1` for invalid entity or component. Strings returned to
the caller go through `WriteStringFn` so no allocation crosses the boundary.

Managed side declares the same structs with `[StructLayout(LayoutKind.Sequential)]` and
`delegate* unmanaged[Cdecl]<...>` fields; `Initialize` is
`[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]`. Every `UnmanagedCallersOnly`
method wraps its body in `try/catch (Exception e)` → `Log.Error` + failure code: an exception must
never reach native frames (it would terminate the process).

## 5. Managed API (`Melaphyre.ScriptCore`)

- `namespace Melaphyre`: `abstract class Plugin { virtual void OnLoad(); OnUnload(); OnSceneStart();
  OnSceneStop(); OnUpdate(float); OnFixedUpdate(float); }`; `Log` (Info/Warning/Error); `Entity`
  (readonly struct wrapping the ID: `Name`, `IsValid`, `Position`, `Rotation`, `Destroy()`,
  `HasComponent(string)`, `AddComponent(string)`, `GetComponent(string)` → `ComponentProxy` with
  `Get<T>(field)`/`Set(field, value)` over JSON (System.Text.Json), `Invoke(method, args)`);
  `Scene` (`CreateEntity`, `FindEntityByName`, `FindEntitiesWithTag`, `FindEntitiesWithComponent`, `RootEntities`,
  `Instantiate`, `Load`); `Entity` also has what Lua's has: `Tag`, `Layer`, `IsActive`, `Parent`, `Children`,
  `FindChild`, local transforms (through `InvokeEngineJson`: `PluginSceneFunctions.cpp`); `Prefs`; `Input` (`GetKey`, `GetKeyDown`, `GetKeyUp`, a
  `Key` enum mirroring KeyCodes.h); `Time`; `Physics.Raycast`; `Vector3`/`Quaternion` (use
  `System.Numerics`).
- Extension points: `EditorCommands.Register(string name, string description, string
  parameterSchemaJson, Func<JsonElement, object?> handler)` and `ScriptBridge.Register(string name,
  Func<JsonElement[], object?> function)`; handlers are stored in a managed table and identified by
  an `int` handler ID passed to native code.
- `Melaphyre.Interop.PluginLoader`: one collectible `AssemblyLoadContext` per plugin
  (`isCollectible: true`, resolving dependencies next to the plugin with
  `AssemblyDependencyResolver`; `Melaphyre.ScriptCore` itself always resolves to the default
  context so types match). Finds every non-abstract `Plugin` subclass, instantiates it, calls
  `OnLoad`.
- Unload (editor hot reload): call `OnUnload`, unregister the plugin's handlers (native side drops
  its commands/functions), clear managed references, `alc.Unload()`, then
  `GC.Collect(); GC.WaitForPendingFinalizers();` in a bounded loop until a `WeakReference` to the
  context is dead (log a warning naming the plugin if it does not unload — something holds a
  reference).

## 6. Engine integration

- `PluginSystem` implements `ISceneSystem` (runtime only) and forwards start/stop/update/fixed
  update to `ManagedApi`.
- `PluginManager` (native): discovers `Plugins/*/*.csproj` in the active project, builds them with
  `Process::Run("dotnet", {"build", csproj, "-c", "Release", "-o", Library/Plugins/<Name>, "--nologo"})`
  (editor only; output and errors go to the log/console), loads the resulting `<Name>.dll`,
  rebuilds and reloads on change (edit mode only).
- Editor commands registered by plugins appear in the `CommandRegistry` (Phase 3 command layer) with
  their JSON schema; their handler invokes `ManagedApi::InvokeHandler`.
- Lua: `Plugins.Call(name, ...)` converts arguments to JSON, calls `InvokeHandler`, converts the
  JSON result back to Lua values; unknown names raise a Lua error.
- Export: copy `DotNet/` (ScriptCore + runtimeconfig) and `Library/Plugins/*` into the game folder;
  at start the runtime checks for a .NET runtime and reports clearly if missing. Players install .NET
  themselves, unless the export bundles it (`ExportOptions::BundleDotNet`, `build.export`'s `bundleDotNet`, about
  80 MB): the version that runs the plugins on the exporting machine (its `host/fxr/<v>` and
  `shared/Microsoft.NETCore.App/<v>`) goes to `DotNet/Runtime/`, laid out like an installation, and `DotNetHost`
  gives that folder to nethost and hostfxr as the root when it exists (nothing else is looked at then).

## 7. Tests

When `MP_DOTNET_ENABLED` (otherwise reported as skipped, never passed):

- Host start: runtime initializes, table versions match, a second initialization is a no-op.
- `TestPlugin` (built by CMake) exercises every `NativeApi` entry: creates an entity, sets and reads
  transforms, adds a Light through JSON, invokes a component method, logs at every level.
- Lifecycle order: `OnLoad`, `OnSceneStart`, N × `OnUpdate`/`OnFixedUpdate` (fixed timestep),
  `OnSceneStop`, `OnUnload`.
- Exceptions thrown in plugin callbacks are logged with the plugin name and do not terminate.
- Editor command and script function registration and invocation round-trip JSON.
- Unload releases the collectible context (WeakReference dead) and reload picks up a rebuilt
  assembly.
- A missing runtime config or assembly produces errors, not crashes.

## 8. Risks

- **[U]** macOS: `hostfxr` path resolution with Homebrew installs (`DOTNET_ROOT` may be needed).
- Collectible contexts fail to unload when plugin code stores delegates in static engine-side
  tables: all handler tables must be cleared before `Unload()`.
- `UnmanagedCallersOnly` methods cannot be called from managed code: keep thin wrappers.
- The runtime cannot be restarted in-process: tests share one host for the whole test run.

## 9. As implemented (2026-12-05, `feature/csharp`)

Verified on Windows (SDK 11.0.100, host pack 11.0.0, runtime 11.0.0 through `LatestMajor`). Changes
against the sections above, with the reason:

- **SDK 10+** (not 8+): ScriptCore targets `net10.0`. Host packs: newest release first; on Windows packs
  before 11 ship a static-CRT C++ `libnethost.lib` that cannot link into `/MD` builds, so they use
  `nethost.lib` + `nethost.dll` (copied next to the binaries); 11+ link statically with
  `/NODEFAULTLIB:LIBCMT /NOIMPLIB /NOEXP` (AGENTS.md gotchas).
- **The runtime starts on demand** (the first plugin load), not in `Engine::Initialize`: projects without
  plugins pay nothing. The Lua `Plugins` module, the `PluginSystem` and the `PluginRegistry` always exist,
  so the scripting API is the same with and without .NET.
- **ABI** (`InteropVersion` 4; version 4 added the profiler's entries, `NativeApi::ProfilerRegisterScope`,
  `ProfilerBeginCallback`/`ProfilerEndCallback`/`ProfilerReportUnclosed` around each plugin callback (the
  plugin's name is passed only when the callback left samples open), `ProfilerBeginSample`/`ProfilerEndSample`
  returning a status (`ProfilerDescribeSampleStatus` explains a failure, so markers allocate nothing),
  `ProfilerGetSampleDepth`/`ProfilerCloseSamples` for `Profiler.Sample`, `ProfilerGetState` and
  `ProfilerSetEnabled` (main thread only), Profiler.md §10; version 2 added `NativeApi::InvokeNetworkJson` and
  `ManagedApi::OnNetworkEvent` for `Melaphyre.Network`, Networking.md §8.2; version 3 added
  `NativeApi::InvokeEngineJson`, one generic entry for engine services called by name
  (`"InputActions.IsPressed"`, `"AudioMixer.SetVolume"`, `"NavMesh.FindPath"`, `"Scene.Instantiate"`, `"Entity.SetParent"`, `Plugins/PluginEngineFunctions.cpp`), so new
  services need no ABI change, and `ManagedApi::OnEngineEvent(name, dataJson)`, its counterpart for engine
  events sent to every plugin (`"JointBreak"` → `Plugin.OnJointBreak`, `PluginPhysicsBridge.h`); the host
  refuses a managed table with any entry missing, `DotNetHost::IsValidManagedApi`): `CreateEntity`, `Add/RemoveComponent` and the registration functions take
  an error writer; `RegisterEditorCommand`/`RegisterScriptFunction` take the plugin ID and
  `RegisterScriptFunction` a description; `UnregisterPlugin` was added. `ManagedApi::LoadPlugin` receives
  the ID chosen by the engine (registrations made during `OnLoad` need it) and returns 1/0;
  `UnloadPlugin(id)` reports whether the context was collected; `InvokeHandler` writes
  `{"exception", "message"}` on failure so the command layer can fill `PluginError`.
- **Editor command names**: plugins register an action (`bake`); the registry names the command
  `plugin.<plugin>.<action>` (RemoteControl.md §2.3) with a sanitized, lower-camel plugin segment.
- **Context scene** (`PluginManager::GetContextScene`): the scene of the running callback, else the most
  recently started playing scene, else the edit scene; `Plugins.Call` scopes it to the script's scene.
- **Faults**: an exception in `OnSceneStart`/`OnUpdate`/`OnFixedUpdate` disables the instance's scene
  callbacks until reload (like faulted Lua behaviours) instead of repeating every frame.
- **Unload**: assemblies load from memory (rebuilds can overwrite them); before the `WeakReference` loop
  the loader calls the framework's `MetadataUpdateHandler` `ClearCache` methods, because
  System.Text.Json's accessor cache otherwise pinned every plugin whose types it had serialized.
- **Builds** use `--artifacts-path Library/PluginBuild/<Name>` and `--disable-build-servers`; a changed
  plugin is rebuilt before the old one unloads, so a failed build keeps the old version running.
- **Tests**: suite `Plugins` (registry, Lua marshalling with native handlers, NativeApi input validation,
  discovery, template, shared libraries; no runtime) runs with the unit tests; suite `DotNet` (one runtime
  per process, started by `TestMain`) runs as "C# plugin tests" in `Scripts/test.py` and CTest and is
  reported as skipped in builds without .NET support.
- **Export** (`GameExporter`, `feature/runtime`): plugins are built from source for the game (Release,
  intermediates in a temporary folder, so an editor building the same project is not disturbed) into
  `Game/Library/Plugins/<Name>/` instead of copying the editor's `Library/Plugins`, which may be stale or
  a Debug build; `DotNet/` gets only `Melaphyre.ScriptCore.dll`, its `runtimeconfig.json` and `deps.json`
  (no `.pdb`, XML docs or `runtimeconfig.dev.json`). The runtime loads them in runtime asset mode.
