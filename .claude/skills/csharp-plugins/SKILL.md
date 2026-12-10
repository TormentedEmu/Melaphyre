---
name: csharp-plugins
description: Write, build, load and debug Melaphyre C# plugins (Plugins/<Name>/<Name>.csproj in a game project) — the Plugin lifecycle, the managed API (Scene, Entity, ComponentProxy, Input, Time, Physics, Log), editor commands, Lua-callable functions (Plugins.Call), hot reload — and change the plugin host itself (Melaphyre/src/Melaphyre/Plugins, Melaphyre-ScriptCore) with its tests. Use whenever C# code, .csproj files, the .NET host or Plugins.Call are involved.
---

# C# plugins

Contract: `Docs/Architecture.md` §4.12. Design: `Docs/Design/CSharpPlugins.md`.

## Map

| Piece | Where |
|-------|-------|
| Managed API (`Melaphyre.ScriptCore.dll`, net10.0, `RollForward=LatestMajor`) | `Melaphyre-ScriptCore/` → `<bin>/<Config>/DotNet/` |
| Runtime host (nethost → hostfxr → `load_assembly_and_get_function_pointer`) | `Plugins/DotNetHost.*` |
| Interop ABI (two blittable function tables, `InteropVersion`) | `Plugins/PluginInterop.h` ⇄ `Source/Interop/InteropTypes.cs` |
| Engine functions plugins call | `Plugins/NativeApi.*` |
| Engine services by name (`InvokeEngineJson`: `InputActions.*`, `Scene.*`, `Entity.*`, `Prefs.*`, …) | `Plugins/PluginEngineFunctions.*`, `PluginSceneFunctions.*` (arguments: `PluginArguments.*`) ⇄ `Source/InputActions.cs`, `Scene.cs`, … through `Interop/EngineFunctions.cs` |
| Discover / build / load / hot reload, context scene | `Plugins/PluginManager.*`, `Plugins/PluginBuilder.*` |
| Editor commands + script functions | `Plugins/PluginRegistry.*` (the command layer reads it) |
| Scene lifecycle forwarding (`ISceneSystem`, order −50) | `Plugins/PluginSystem.*` |
| Lua `Plugins.Call` / `Plugins.Has` | `Plugins/PluginLuaBindings.cpp` |
| New-plugin template | `Templates/Plugin/` (`MyPlugin` is replaced by the name) |
| Tests | `Melaphyre-Tests/src/Plugins/` (suites `Plugins` and `DotNet`), `Melaphyre-Tests/DotNet/TestPlugin/` |

## Write a plugin

```sh
# From code/tools: PluginBuilder::CreateFromTemplate(<repo>/Templates/Plugin, project/Plugins, "Spawner")
# By hand: copy Templates/Plugin to <Project>/Plugins/Spawner/, rename MyPlugin.* and replace "MyPlugin".
```

```csharp
using System.Numerics;
using System.Text.Json;
using Melaphyre;

namespace Spawner
{
	public sealed class Entry : Plugin            // every non-abstract Plugin subclass is instantiated
	{
		public override void OnLoad()
		{
			// Lua: local id = Plugins.Call("Spawner.Spawn", "Crate", Vec3(0, 2, 0))
			ScriptBridge.Register("Spawner.Spawn", "Creates an entity.", arguments =>
			{
				Entity entity = Scene.CreateEntity(arguments[0].GetString() ?? "Entity");
				entity.Position = PluginJson.Deserialize<Vector3>(arguments[1]); // vectors arrive as arrays
				entity.AddComponent("Light").SetFields(new { Intensity = 2.0f, Type = "Point" });
				return entity;                         // entities leave as ID strings
			});
			// Editor/RPC/CLI/MCP: "plugin.spawner.clear" (action: lowercase letter, then letters/digits)
			EditorCommands.Register("clear", "Removes spawned entities.", EditorCommands.NoParameters, _ => null);
		}

		public override void OnFixedUpdate(float fixedDeltaTime) { }   // before physics steps
		public override void OnNetworkMessage(uint peer, string name, JsonElement data, Entity? target) { } // the scene's network
		// Typed component wrappers over ComponentProxy.Invoke: Animator.Of(entity)?.CrossFade("Run", 0.2f),
		// ParticleSystem.Of(entity)?.Emit(30), LODGroup.Of(entity)?.CurrentLOD
		public override void OnUpdate(float deltaTime)
		{
			// Named input actions of the project (Docs/Design/InputActions.md §8); slots count from 0.
			if (InputActions.WasPressedThisFrame("Jump")) { }
			Vector2 move = InputActions.ReadVector2("Move");
		}
		public override void OnUnload() { }        // stop threads, unhook static events
	}
}
```

API: `Scene` (`Name`, `RootEntities`, `CreateEntity`, `FindEntityByName`, `FindEntitiesWithTag`,
`FindEntitiesWithComponent`, `Instantiate(prefab, position?, rotation?, parent?)`, `Load(scene)`); `Entity` (`ID`,
`IsValid`, `Name`, `Tag`, `Layer`, `IsActive`, `IsActiveInHierarchy`, `Parent`, `SetParent`, `Children`, `FindChild`,
`FindDescendant`, world `Position`/`Rotation`, `LocalPosition`/`LocalRotation`/`LocalScale`, `Forward`/`Right`/`Up`,
`Destroy`, `Has/Add/Get/RemoveComponent`, `GetComponentInChildren/InParent`); `Prefs` (the store Lua's `Prefs` uses); `ComponentProxy` (`Get<T>(field)`, `Set`, `SetFields`,
`GetFields`, `Invoke(method, args)`, fields by their serialized PascalCase names, enums by name, rotations
of `Transform` as Euler degrees); `Input.GetKey/GetKeyDown/GetKeyUp(Key)`; `Time.Elapsed/DeltaTime/
FixedDeltaTime`; `Physics.Raycast(..., out RaycastHit)`; `Network` (`StartServer`, `StartHost`, `Connect`,
`Disconnect`, `Kick`, `Send`, `Broadcast`, `Spawn`, `GetPeers`, `GetStats`, `State`, `IsServer`, ...) with the
`Plugin.OnPeerConnected/OnPeerDisconnected/OnNetworkMessage` callbacks (`target` null: a scene-wide
message, which any peer may send; else an entity message, owner-checked on the server) and `NetworkIdentity.Of(entity)`
(`IsOwner`, `SendToServer`, `SendToClients`, `SendToOwner`, `SetOwner`; message data is JSON, entities as ID
strings that are not translated between peers); `Profiler` (`BeginSample(name)`/`EndSample(name?)`,
`Sample(name, action)` and `Sample<T>(name, function)`, which end the samples a throwing action left
open; `Enabled`, `LastCpuFrameTime`, `LastGpuFrameTime`; samples pair inside one callback, forgotten ones
are ended and reported once; no managed allocation per marker; the `profiling` skill);
`Log.Trace…Critical` (prefixed `[Plugin]`, any thread); `PluginJson.Deserialize<T>/Serialize/CreateOptions`.

Rules the runtime enforces (each breaks with a clear exception or log line):

- The Melaphyre API is **main thread only** (`InvalidOperationException` elsewhere); only `Log` is free.
- The **active scene** is the scene whose callback runs, else the playing scene, else the editor's edit
  scene; `Plugins.Call` uses the calling script's scene. Without one, `Scene.CreateEntity` throws and
  `FindEntityByName` returns null.
- An exception in `OnSceneStart`/`OnUpdate`/`OnFixedUpdate` is logged with the plugin's name and
  **disables that instance's scene callbacks** until it is reloaded (like a faulted Lua behaviour). An
  exception in `OnLoad` fails the load and drops its registrations. Handler exceptions become the
  caller's error (`Plugins.Call` raises `"<Type>: <message>"`; commands get `ExceptionType`).
- Register commands/functions **from a plugin callback** (usually `OnLoad`); names are unique across
  plugins; they disappear when the plugin unloads.
- Hot reload needs collectable code: nothing outside the plugin may keep its objects (static events of
  other assemblies, running threads, timers). A leak logs "was unloaded, but its assembly is still
  referenced". Keep `JsonSerializerOptions` in the plugin (`PluginJson.CreateOptions()`).

## Build, load, reload

- The engine (`Engine::Initialize`, `EngineSpecification::Plugins`) builds every
  `Plugins/<Folder>/<Name>.csproj` with `dotnet build -c Release -o Library/Plugins/<Name>
  --artifacts-path Library/PluginBuild/<Name> -p:MelaphyreDotNetDirectory=<bin>/DotNet` (no `bin/`/`obj/`
  in the plugin folder) and loads `<Name>.dll`. Runtime-mode projects (exported games) load the prebuilt
  `Library/Plugins/<Name>/<Name>.dll` without building.
- Players need the .NET 10+ runtime, unless the game was exported with `bundleDotNet` (about 80 MB more).
- The .NET runtime starts only when a project has plugins. Without one (no runtime, no .NET support in
  the build) the engine logs **one** error and runs on.
- `EngineLayer::OnUpdate` → `PluginManager::Update()` checks source fingerprints once a second while no
  scene plays: changed plugins are rebuilt **first**, then the old version unloads (verified collection)
  and the new one loads. A failed build keeps the old version loaded and reports `error CS…` lines
  (`PluginManager::GetPlugins()[i].Error`, the log).
- Assemblies load from memory (files stay unlocked); native dependencies load from their path.
- Building from an IDE: set `MELAPHYRE_DOTNET_DIR` to the engine's `DotNet` folder.
- Host applications: after opening another project, call `PluginManager::SetSpecification(...)` (build
  from source unless the project is an exported game) and `PluginManager::LoadProjectPlugins()`; set
  `PluginManager::SetEditScene(scene)` so editor commands act on the edited scene.
  `EngineSpecification::Plugins = false` keeps project plugins from loading.

## Debug

- Logs: plugin messages use the client logger (`[Name] …`); host problems (`.NET host: …`, missing
  runtime, `FrameworkMissingFailure 0x80008096`) the engine logger.
- Attach a managed debugger (Visual Studio "Managed (.NET Core)" or Rider) to `Melaphyre-Editor`; PDBs
  load from memory with the assembly. Set `-p:Optimize=false` in the csproj for stepping, or change
  `PluginManagerSpecification::BuildConfiguration` to `Debug`.
- `Interop::GetNativeApiCallCount(entry)` counts calls per engine function.

## Change the host

- ABI change: edit `PluginInterop.h` **and** `InteropTypes.cs` in the same order, bump `InteropVersion` on
  both sides, add the entry to `NativeApiEntry`/`EntryNames` (a `static_assert` checks the count) and make
  the test plugin call it (`TestPlugin.Exercise` — the test fails for any uncalled entry).
- A new engine service for plugins needs no ABI change: add `"<Service>.<Function>"` handlers to
  `InvokeEngineFunction` (`Plugins/PluginEngineFunctions.cpp`: validate every JSON argument, return errors)
  and a static class in ScriptCore that calls `Native.InvokeEngineJson` (`Source/InputActions.cs`).
- Every `UnmanagedCallersOnly` method catches **every** exception (one reaching native frames ends the
  process); every NativeApi function validates strings, pointers, IDs and JSON and returns a status.
- ScriptCore is warnings-as-errors with documentation required on every public member (CS1591).
- Tests: `Plugins` suite (no runtime: registry, Lua marshalling with native handlers, NativeApi input
  validation, discovery, template, shared libraries) runs with the unit tests; `DotNet` suite (one runtime
  per process, started by `TestMain`) is its own suite in `Scripts/test.py` ("C# plugin tests") and CTest
  ("C# plugin tests"), **SKIP** when the build has no .NET support:

```sh
python Scripts/test.py --filter "Plugins*"
build/windows-msvc/bin/Debug/Melaphyre-Tests --test-suite=DotNet*      # includes a ~10 s rebuild test
```
