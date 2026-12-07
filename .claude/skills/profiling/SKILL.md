---
name: profiling
description: Find out why a Melaphyre game is slow - record frames with the engine's profiler through the editor's commands (profiler.start, profiler.capture, profiler.getSummary, getScripts, getFrame, save/load), read the CPU scopes per thread, GPU pass timings, counters, slowest scripts and the CPU-vs-GPU verdict, capture exported or headless runs with Melaphyre-Runtime --profile, mark your own code with Profiler.BeginSample in Lua or C#, and change the profiler itself (Melaphyre/src/Melaphyre/Debug, Renderer/GpuProfiler, the Profiler panel) with its tests. Use when a game's frame rate is low, a frame spikes, or code needs MP_PROFILE scopes.
---

# Profiling

Design, format and overhead numbers: `Docs/Design/Profiler.md`. Commands: `Docs/EditorCommands.md`
(`profiler.*`). Lua: `Docs/ScriptingAPI.md` (`Profiler`). Drive the editor: the `editor-control` skill.

## Find a bottleneck (agents)

```jsonc
play.start {"paused": true}
play.step {"frames": 60}                     // let the game settle (spawns, first imports)
profiler.capture {"frames": 120}             // steps 120 Play frames now, each rendering the Game view
profiler.getSummary {"top": 15}              // what to read first: verdict, cpuMs/gpuMs, slowestBySelf
profiler.getScripts {}                       // which script, on which entity
profiler.getFrame {"frame": <lastFrame>, "maxDepth": 4, "minMs": 0.05}   // one frame as a tree
profiler.save {"path": "Captures/Level1.mprof"}  // keep it; profiler.load reads it back
play.stop
```

1. **Read the verdict first** (`verdict.bound`): `cpu` → look at `slowestBySelf` (main thread) and
   `categoriesMs`; `gpu` → look at `gpuPasses` (`"Editor Game View > Shadows > Cascade 0"`); `unknown` →
   no GPU timings (headless editor without a GPU, `gpu.reason` says why): judge by `cpuBusyMs` only.
   `limited: true` means VSync or a frame cap holds frames back: neither side is the problem.
2. **Self time finds the hot spot, total time the expensive subtree.** A scope with a large total and
   a small self time spends it in its children: `profiler.getFrame` shows them.
3. **Scripts**: `Scripting.Update` large → `profiler.getScripts` ranks scripts per asset and per entity
   (`instances`), with each callback's share (`OnUpdate`, `Coroutine`, messages). Fix the script, then
   capture again and compare the same numbers.
4. **Spikes**: compare `p99`/`max` with `avg`. A spike in one frame: find it with
   `profiler.getSummary {"source": "history"}` after `profiler.start`, or scan frames with getFrame.
5. **Counters** (`counters`): draw calls, batches, instances, triangles, visible renderers, entities,
   physics bodies, script instances, Lua memory, audio voices, navigation agents, network peers, GPU
   memory. Many draw calls with few batches saved → check `Graphics.instancing` and materials.

- Stopped at a Lua breakpoint (`lua-debugging` skill), every `profiler.*` command but `capture` still
  answers: `profiler.getFrame`/`getSummary {"source": "history"}` show the frames before the stop, and the
  editor's frames during it (each a nested frame; the stopped one is published when the game continues).
- Stepped captures need Play mode and **pause it** (like `play.step`); the GPU finishes each frame
  before the next, so CPU and GPU times are each the frame's own (no overlap). `render: false` skips
  the Game view (CPU-only, faster).
- Live captures (`"live": true`) record the editor's next real frames: the GUI, both views, presenting.
  Poll `profiler.getState` until `capture.state` is `"complete"`. A headless editor renders nothing in
  them: use stepped captures for GPU timings.
- `profiler.start {"editor": true}` records the editor's own scopes in detail (panels, the command
  layer); off (the default), editor work is a few collapsed scopes around the game's.
- In the windowed editor, `profiler.select {"frame": 1200, "tab": "gpu"}` shows a frame's tab in the
  Profiler window (hierarchy, timeline, gpu, counters, scripts) for `editor.screenshot`.
- Exported or headless games: `Melaphyre-Runtime --project <dir> --headless --frames 600 --profile
  run.mprof --profile-frames 300` (`--profile-format chrome` for chrome://tracing or ui.perfetto.dev),
  then `profiler.load {"path": "run.mprof"}` in an editor. Headless runs have no GPU timings; windowed
  runs do.

## Mark your own code

```lua
function Enemy:OnUpdate(dt)
	Profiler.BeginSample("Enemy.Think")
	self:Think()
	Profiler.EndSample()
	local path = Profiler.Sample("Enemy.Path", NavMesh.FindPath, self.transform.position, self.goal)
end
```

C#: `Profiler.BeginSample("Rules")` / `Profiler.EndSample()`, `Profiler.Sample("Rules", () => ...)`.
Samples must end in the callback that began them (the engine ends forgotten ones and warns once);
`EndSample` without an open sample, or with another sample's name, is an error. `Sample` must not yield.

## Change the profiler

| File | What |
|------|------|
| `Melaphyre/src/Melaphyre/Debug/Profiler.*` | Recording: macros, thread buffers, frames, history, captures, user samples, counters |
| `Debug/ProfileTypes.*`, `ProfileAnalysis.*`, `ProfileCaptureFile.*` | Data model; summaries and verdict; files and Chrome export |
| `Renderer/GpuProfiler.*`, `RenderPassProfiling.*` | NVRHI timer queries per pass; `RenderPassScope` around each pass |
| `Engine/EngineProfiling.*` | Counters and entity names |
| `Scripting/ScriptSystem.cpp` (`ScopedCall`), `ScriptClass` | Script callback scopes and marker frames |
| `Melaphyre-Editor/src/Editor/ProfilerSession.*`, `Commands/Builtin/ProfilerCommands.cpp` | Panel state, stepped captures, `profiler.*` |
| `Panels/ProfilerPanel.*`, `Panels/Models/ProfilerModel.*` | The Profiler window and its testable model |

- Instrument with `MP_PROFILE_FUNCTION()` / `MP_PROFILE_SCOPE("Name")` (category from the file's module)
  or `MP_PROFILE_SCOPE_CATEGORY("Name", Wait)`. Names are interned once per site: never build names from
  data in a hot path; per-object scopes (scripts) cache their ids (`ScriptClass::GetProfileScope`).
- A render pass: `static const RenderPassId s_Pass("Name", ProfileCategory::...); const RenderPassScope
  scope(commandList, s_Pass, GetGpuProfiler());` (marker + CPU scope + GPU timing). A pass timed on a
  command list must end before the list closes.
- Tests: `ProfilerTestFixture` (injected clock, engine hooks off) for exact times; `ProfilerResetScope`
  (real clock, engine counters on) for engine and editor tests; GPU tests skip with a message when the
  device has no timestamps. Never assert wall-clock durations beyond `>= 0` and ordering.
