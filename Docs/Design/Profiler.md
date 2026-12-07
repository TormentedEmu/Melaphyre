# Profiler: CPU scopes, GPU pass timings, counters and the Profiler window

The engine's profiler answers "why is this game slow, and what is it doing": per-frame hierarchical CPU
scopes on every thread, GPU timings of every render pass, per-frame counters, the slowest scripts by asset
and entity, and whether the CPU or the GPU bounds the frame. It is compiled into every configuration (Dist
too, so exported games can be profiled) and switched on at run time. The editor shows it in a Unity-like
Profiler window; AI agents reach the same through `profiler.*` commands; the game player writes captures
with `--profile`; scripts and plugins add their own markers.

Contract: `Docs/Architecture.md` §4.1 (Debug) and §4.8 (GPU timings). Recipe for finding a bottleneck: the
`profiling` skill.

## 1. Decisions

| Question | Decision | Why |
|----------|----------|-----|
| Build on the Instrumentor or add a library (Tracy)? | Replace the Instrumentor with an engine profiler; no library | The Instrumentor wrote Chrome JSON through a mutex and a stream per scope, compiled in only with `MP_ENABLE_PROFILING`. Tracy would bring a server/viewer model, its own GPU layer and a second instrumentation vocabulary; what the editor, the commands and the files need is the engine's own data. One mechanism remains: `MP_PROFILE_*` record into `Profiler`. |
| When is it compiled in? | Always (Debug, Release, Dist) | Off, an `MP_PROFILE_*` site costs one relaxed atomic load (§4, §12); exported Dist games can then be profiled with `--profile`. The `MP_ENABLE_PROFILING` option is gone. |
| How do threads record? | A single-producer ring of 24-byte records per thread (begin and end records), drained by the main thread at the end of each frame | No lock and no allocation per scope after a thread's first scope; the reader (main thread) only reads below the writer's published index. |
| What is a frame? | The main thread's root scope, `Application::Run`'s iteration; frames may nest | A frame begun inside another (`profiler.capture` stepping Play frames inside a command; `Application::RunNestedFrame`, the editor's frames while the game is stopped in the Lua debugger) is recorded as a frame of its own, flagged `nested`, and published as it ends: the profiler keeps recording through a stop, and the stopped game is one long outer frame around those frames, never a stall. |
| GPU timings | NVRHI timer queries around every pass, read back after an event query says the GPU finished the command list | Non-blocking; a query is never read before the GPU ran its reset (§5). |
| Script time | Wrapping the engine's call sites (`ScriptSystem::ScopedCall`), not Lua hooks | The Lua debugger owns `lua_sethook`; a scope per callback is cheaper and attributes time to the script asset and entity exactly. |
| File format | JSON with PascalCase keys and a `FileVersion`, zstd-compressed above 1 MiB, and a Chrome trace export | Diff-friendly and inspectable like every engine format; captures of a few hundred frames compress about 4×. |

## 2. Overview

```
 threads ── MP_PROFILE_SCOPE / ProfileScope ──▶ per-thread ring (Begin/End records)
                                                   │ drained at EndFrame (main thread)
 Application::Run ── BeginFrame/EndFrame ──▶ collector ─▶ ProfileFrame ─▶ history ring (300 frames)
                                                                      └──▶ capture (N frames)
 SceneRenderer / ImGui / runtime blit ── RenderPassScope ──▶ GpuProfiler (NVRHI timer queries)
                                     resolved at GraphicsDevice::BeginFrame ──▶ Profiler::DeliverGpuResults
 EngineProfiling ── counter collector at EndFrame (render stats, entities, bodies, voices, Lua memory, GPU memory)
 ProfileAnalysis ── summaries, verdict, scripts ──▶ Profiler panel, profiler.* commands
 ProfileCaptureFile ── .mprof (JSON / zstd), Chrome trace ──▶ profiler.save/load, Melaphyre-Runtime --profile
```

## 3. Data model (`Debug/ProfileTypes.h`)

- **Scopes** are interned: `Profiler::RegisterScope(name, category, kind, source)` returns the same id for
  the same four values. Kinds: `Code` (macros), `Script` (a behaviour's callback; `Source` = the script
  asset's path), `UserMarker` (`Profiler.BeginSample`), `Gpu` (a pass). Categories (`Other`, `Input`,
  `Scripts`, `Plugins`, `Physics`, `Animation`, `Audio`, `Navigation`, `Particles`, `UI`, `Networking`,
  `Assets`, `Rendering`, `Shadows`, `PostProcessing`, `Editor`, `Wait`) colour the graph and stack frame
  time; `Wait` marks time the main thread is blocked (the GPU throttle, acquiring and presenting, the
  frame limiter), which separates a GPU-bound frame from a CPU-bound one. Scope 0 is the frame.
- **A frame** (`ProfileFrame`): its index (unique in the process), begin and end (nanoseconds of the
  profiler's clock), flags (`Game`: it ran a game frame; `Nested`; `Truncated`: scopes were dropped),
  dropped scopes, one **lane** per thread that recorded (main thread first) with its **samples** in
  pre-order (`Begin`, `End`, `Depth`, `Scope`, `Context` — the entity's UUID for script samples — and
  flags `Continued`/`Open` for worker scopes that span frames), the GPU state (`None`, `Pending`,
  `Complete`, `Unavailable`) with its **GPU samples** (pre-order, depth, duration: the GPU reports
  durations, not start times), and the counter values (NaN where unset).
- **Tables** name what frames refer to: scopes, thread names, counters, entity names, the GPU's
  support. `ProfileFrameSet` reads frames and tables alike from the live history, a capture in progress
  or a `ProfileCapture` (a self-contained recording: frames plus copies of the tables, the application
  and the engine's build identity).

## 4. Recording on the CPU (`Debug/Profiler.h`)

- **Macros**: `MP_PROFILE_FUNCTION()` names the scope after the function (`ProfileFunctionName` cleans
  `__FUNCSIG__`/`__PRETTY_FUNCTION__` to `SceneRenderer::Render`) and takes the category of the source
  file's module (`ProfileCategoryFromFile`: `Melaphyre/Physics/` → Physics, `Melaphyre-Editor/` →
  Editor); `MP_PROFILE_SCOPE("Name")` likewise; `MP_PROFILE_SCOPE_CATEGORY("Name", Wait)` explicitly.
  Each site is a constant-initialized `ProfileScopeSite` (a function-local static without a guard) and a
  `ProfileScope`, which checks `Profiler::IsEnabled()` (a relaxed atomic load) and does nothing more while
  the profiler is off; the site registers its scope the first time it runs while recording. Render passes'
  `RenderPassId`s are registered once at first use (a guarded static next to the pass's debug marker).
- **Thread buffers**: each thread's `ThreadRecorder` (2^17 records on the main thread, 2^14 elsewhere,
  allocated on the thread's first scope while recording) is a single-producer single-consumer ring. A
  begin reserves room for the ends of every open scope, so an end always fits; a begin that does not fit,
  or nests deeper than 255, is dropped and counted (the frame is flagged `Truncated`), and its end is never
  written (`ProfileScope` remembers). A thread's recorder outlives the thread (shared ownership); the
  collector drops it once retired and drained.
- **Frames**: `BeginFrame` records the frame scope (its context is the frame index); `EndFrame` ends the
  user samples the frame left open (warning once per sample), runs the counter collector, records the
  end, drains the main thread's ring into a stack of frame builders (nested frames push builders) and
  the other threads' rings into the frame being published, and publishes it into the history ring
  (default 300 frames, `SetHistorySize` 2-10,000) and the capture. Enabling discards whatever threads
  wrote before; scopes begun outside a recorded frame are skipped, and frames inside them (the loop's
  own scope when the profiler is on before `Application::Run`) are recorded as usual. Only `BeginFrame`
  records the frame scope (id 0): `BeginScope` records id 0 as `Unknown Scope` (id 1, also the stand-in
  when the scope table is full). A worker scope continued into a frame never ends before its part begins.
  Switching the profiler off ends a capture in progress with the frames it has. A thread's scopes in
  destructors that run after its recorder retired record nothing.
- **Editor detail**: Editor-category scopes nested in another Editor scope are recorded only with
  `SetEditorDetail(true)` (the Profiler window's "Editor" toggle, `profiler.start {"editor": true}`);
  otherwise the editor's work shows as a few collapsed scopes around the game's (the Game view's render
  is Rendering, so it stays visible).
- **What is instrumented**: the frame and its event polling (Input); each scene system's phases
  (`Scripting.Update`, `Physics.FixedUpdate`, `Animation.Update`, `Audio.Update`, `Navigation.Update`,
  `Particles.Update`, `UI.Update`, `Network.Update`, `Plugins.Update`, `Input.BeginFrame`, ...); every
  behaviour callback, coroutine resume and message as `<Class>.<Callback>` (§4.1); C# plugin callbacks
  as `<Plugin>.<Class>.On<Callback>`; world transforms, deferred destruction; asset imports on the
  import workers ("Import Worker N" lanes); render extraction (`RenderScene::Extract`), batching
  (`InstanceBatcher::*`), each view's command recording (`Record Commands`) and every pass's recording,
  submission (`GraphicsDevice::ExecuteCommandLists`), the GPU throttle (`Wait for GPU`), `Acquire Image`
  and `Present`; the editor's layers and each panel (`<Title> Panel`, with editor detail).
- **Counters** (`Engine/EngineProfiling`): registered once by name, unit and category, set at the end of
  each recorded frame: the game view's last statistics (draw calls, shadow draw calls, batches,
  instances, triangles, visible renderers, lights, LOD groups and hidden renderers, sprites, UI elements,
  particles) when a game view rendered that frame; the profiled scene's entities, physics bodies, script
  instances, Lua memory (the Lua allocator's bytes), navigation agents, network peers; audio voices; GPU
  memory in use (VK_EXT_memory_budget, when the device has it). Heap allocations are not counted
  (§13).
- **Entity names**: the context namer (installed by `EngineProfiling`) names each script sample's entity
  the first time a published frame refers to it, from the profiled scene (the runtime's scene, the
  editor's play or edit scene); captures copy the names they use. Names no kept frame refers to are
  dropped once the names have doubled (games that keep spawning scripted entities).

### 4.1 Scripts

`ScriptSystem::ScopedCall` wraps every call into a behaviour: lifecycle methods (`Invoke`), collisions,
triggers and joint breaks, `SendMessage` (only when the receiver has the method) and coroutine resumes
(`LuaCoroutineScheduler::Resume`). It records the class's scope (`ScriptClass::GetProfileScope`, cached per
class and method: "Player.OnUpdate", "Player.Coroutine", "Player.TakeDamage") with the entity's UUID as
context, and opens a **marker frame**: `Profiler.EndSample` cannot end a sample begun before the callback,
and samples the callback leaves open end when it returns (one warning per script and sample, naming the
script, the callback and the entity). The pairing rules hold whether or not the profiler records, so a game
behaves the same with it on or off. `profiler.getScripts` and the Scripts tab sum a script's callbacks per
asset and per entity; a script's total includes the engine calls it made and scripts it called, but never
itself twice.

## 5. GPU timings (`Renderer/GpuProfiler.h`, `Renderer/RenderPassProfiling.h`)

- Every pass of the `SceneRenderer` is wrapped in a `RenderPassScope` (a debug marker, a CPU scope for its
  recording and a GPU scope): `Uploads`, `Skinning`, `Shadows` (`Cascade 0`-`3`, `Spot Shadow` per light,
  `Point Shadow Face` per face), `Depth Prepass`, `Icon Picking`, `Pick Copy`, `Ambient Occlusion`,
  `Opaque`, `Skybox`, `Transparent` (with `Particles` around each run of particle batches; on the GPU only
  while there are at most 4 runs, since every timer query costs a pool entry and breaks NVRHI's render
  pass: more particle systems interleaved with glass count in `Transparent`), `Sprites`,
  `Auto Exposure`, `Bloom`, `Tonemapping`, `FXAA`, `Overlays` (`Selection Outline`, `Grid`, `Wireframe`,
  `Debug Lines`, `Icons`, `Screen Text`, `World Text`, `Canvases`). Each `SceneRenderer`'s command list is
  one top-level pass named after its `DebugName` ("Editor Game View", "Editor Scene View", "Runtime"), so
  the Game and Scene views are separate when both render. The editor's ImGui pass is `Editor UI`; the
  runtime's copy to the window is `Blit to Screen`.
- `GpuProfiler` (owned by the `GraphicsDevice`) times a pass only while the profiler records a frame and the
  device has timestamps. `BeginPass` takes a query from a pool (created on demand, at most 1,000; NVRHI's
  pool is raised to 1,024), records `beginTimerQuery`, and remembers the pass, its depth and the CPU frame
  it belongs to; `NoteGpuWork` makes that frame `Pending`. When the device executes the command list
  (`GraphicsDevice::ExecuteCommandLists` → `OnExecuted`), its passes become a batch with an event query.
  `Resolve` (every `GraphicsDevice::BeginFrame`, non-blocking) reads batches in submission order whose event
  query completed, returns queries to the pool, and delivers a frame's samples once its CPU frame ended and
  every pass is in; `ResolveIdle` (after `WaitIdle`) reads everything. A frame that lost a pass (out of
  queries, device lost) is delivered `Unavailable` rather than partial; running out of queries is logged
  once (again after the pool recovered), and the window says the frame's timings were lost.
- **Why the event query**: NVRHI resets a timer query inside the command list (`vkCmdResetQueryPool`) and
  polls with `vkGetQueryPoolResults` without waiting. Between submission and the GPU executing the reset,
  the query still holds its previous use's results and reports them as available. Reading only after the
  batch's event query completed rules that out. A list recorded but never executed (a render that failed)
  and opened again in a later frame loses those passes (its frame is `Unavailable`); one reopened in the
  same frame is not detected (no such path exists: a failed recording is a lost device, which abandons
  every pass).
- **Support**: `GraphicsDeviceInfo::TimestampValidBits`/`TimestampPeriod` come from the graphics queue
  family. Without timestamps, with fewer than 32 valid bits (NVRHI reads 32-bit results), or without a
  device, `Profiler::GetGpuInfo()` says why and frames carry no GPU timings: the UI says "not available"
  and the verdict is "unknown". NVRHI reads results as 32 bits (no 64-bit flag) and subtracts them: correct
  for passes shorter than 2^32 ticks (4.3 s at 1 ns per tick) on drivers that wrap, which every desktop
  driver does; the Vulkan specification also allows saturation (§13).
- **The frame's GPU time** is the sum of its top-level passes (the GPU's busy time for the frame's views),
  shown next to the CPU frame time; the GPU lane of timelines lays passes end to end (first child at its
  parent's start, siblings in order).
- Headless tests and machines without Vulkan (macOS CI) have no device: frames have GPU state `None`.
  Lavapipe has timestamps (the GPU suite times passes there).

## 6. Analysis (`Debug/ProfileAnalysis.h`)

- `BuildProfileTree(lane)`: samples of one scope under the same parent merge into one node (calls, total,
  self). `BuildGpuTree(frame)` does the same for passes.
- `SummarizeProfile(frames, first, count)`: per scope, its total and self time per frame (0 in frames that
  did not run it; a recursive scope's total counts the outermost call) as average, min, max and
  nearest-rank p50/p95/p99, calls and frames run; the slowest by self and by total; GPU passes by path
  ("Editor Game View > Shadows > Cascade 0") in the order they ran; counters' range and last value; the
  main thread's self time per category; and the **verdict**: the median `cpuBusy` (frame minus outermost
  Wait scopes) against the median GPU time of frames with complete timings — `gpu` when the GPU needs more
  than 1.1× the main thread's work, `cpu` when the main thread needs more than 1.1× the GPU's, else
  `balanced`; `limited` when frames are a quarter longer than both (VSync, a frame cap); `unknown` without
  GPU timings. Medians, because one slow frame (pipelines created on first use, a hitch) would decide an
  average; the explanation names the slowest frame when it takes more than twice the median.
- `SummarizeScripts`: per script asset and per (script, entity), the time per frame (statistics), self
  time, calls, entities and each callback's share.

## 7. Capture files (`Debug/ProfileCaptureFile.h`)

`.mprof` by convention; the reader tells plain JSON from zstd (the frame's magic number) by content, so the
extension never matters. JSON objects use PascalCase keys:

```json
{
  "Format": "Melaphyre Profile Capture", "FileVersion": 1,
  "Application": "Melaphyre Runtime", "BuildIdentity": "0.1.0+358f51f3ec9b",
  "TimeUnit": "ns", "TimeBase": 123456789000,
  "Gpu": {"Supported": true, "Device": "NVIDIA GeForce RTX 3090 Ti", "Reason": ""},
  "Scopes": [["Frame", "Other", "Code", ""], ["Player.OnUpdate", "Scripts", "Script", "Assets/Scripts/Player.lua"]],
  "Threads": ["Main Thread", "Import Worker 1"],
  "Counters": [["Draw Calls", "Count", "Rendering"]],
  "Contexts": [["1795385630925148461", "Player"]],
  "Frames": [
    {"Index": 42, "Begin": 0, "End": 16210000, "Flags": 4, "DroppedScopes": 0,
     "Lanes": [{"Thread": 0, "Samples": [0,0,16210000,0,0,0, 1,120000,830000,1,0,1]}],
     "GpuState": "Complete", "Gpu": [2,0,3100000],
     "Counters": [143]}
  ],
  "FrameCount": 1
}
```

- Times are integer nanoseconds relative to `TimeBase` (the first frame's start). A lane's samples are a
  flat array of six integers each: scope, begin, end, depth, flags, context (1-based into `Contexts`, 0 for
  none); GPU passes three: scope, depth, duration. Entity ids are strings (64-bit integers lose precision
  in JavaScript). Counters are numbers or `null`. Frame flags: 1 nested, 2 truncated, 4 game.
- `FrameCount` is written last: a file cut short is refused. JSON above 1 MiB is written compressed (zstd
  level 3), atomically.
- **The reader trusts nothing**: nesting deeper than 8 levels is refused before parsing; at most 1 GiB (also
  decompressed) and 4 Mi × 6 + 8 Mi JSON values, an array or object counting as four (counted while
  parsing; values past the limit are discarded, never built, so loading holds about half a GiB at most
  whatever a small compressed file unpacks to), 100,000 frames, 4 Mi samples and GPU passes, 4 Mi scopes.
  `ProfileCaptureFile::Validate`, which the reader and `Encode` both apply (what the engine writes, it
  reads): times within ±2^61 ns of the first frame and GPU passes of at most 2^36 ns; every frame and
  sample ending at or after it begins; a lane's samples in pre-order, each child inside its parent and
  after its previous sibling (so sums of durations within a lane cannot overflow); every index within its
  table; GPU passes nesting. Every sample's depth must nest under the samples before it (≤ 255),
  unknown categories, kinds, units, states and flags are errors that name the member
  (`Frames[3].Lanes[0].Samples[12]`). A newer `FileVersion` is refused with a message.
- **Chrome trace export** (`format: "chrome"`, `--profile-format chrome`): `X` events (microseconds from the
  first frame) per CPU sample with the thread as `tid`, the frame index and scripts' asset and entity as
  `args`; GPU passes on a "GPU (passes end to end)" track starting at each frame's start; counters as `C`
  events; thread names as metadata. chrome://tracing and https://ui.perfetto.dev open it.

## 8. The editor

- **ProfilerSession** (`Editor/ProfilerSession.h`, owned by `EditorContext`): the panel's source (`history`
  or `capture`), selected frame, tab and capture file; `RunSteppedCapture`. It keeps the capture it handed out
  alive until its next call, and the panel holds its own reference while it draws.
- **Captures**: stepped (the default in Play mode): each of N frames is a profiler frame of its own (nested
  in the editor's frame that runs the command) that steps the game one fixed step (pausing Play mode like
  `play.step`) and renders the Game view at its size (once before the capture too, so creating the
  renderer and pipelines on first use is not in its first frame); the editor waits for the GPU after each frame, so CPU
  and GPU times are the frame's own and its GPU timings are in when the command returns. Live
  (`live: true`, the window's stopwatch): the next N real frames; a headless editor keeps ticking at 60 Hz
  while one runs (and renders nothing). A capture switches the profiler on for its frames if it was off.
- **The Profiler window** (Window > Analysis > Profiler, Ctrl+7; `ProfilerPanel`, logic in
  `Panels/Models/ProfilerModel`): a toolbar (record/pause, clear, History/Capture, capture N frames,
  "Editor" detail, save, load, and the shown frame's CPU and GPU time); a scrolling graph of the CPU frame
  time stacked by category over the GPU time stacked by pass category, with 60 and 30 fps lines, a legend
  and tooltips; clicking a frame selects it and pauses recording; tabs for the selected frame: Hierarchy
  (a lane per thread, rows merged per scope, sortable by name, total, self and calls, expansion kept across
  frames by scope path), Timeline (threads and the GPU as lanes, wheel zoom around the pointer, drag to pan,
  double-click to fit, tooltips with scripts' asset and entity), GPU (the pass tree with times and shares),
  Counters, Scripts (the selected frame, or every frame the graph shows, summarized again when they change
  and at most every two seconds while they scroll; a failure to summarize is shown, never fatal). Every
  action is
  a command: toolbar actions run after every panel drew (they replace frames the draw reads), selection,
  source and tab at once (`profiler.select {tab}` shows a tab; a click on one runs it). The CPU and the GPU
  halves of the graph have their own scales (a GPU far faster than the CPU still shows its passes).

## 9. Commands (`Commands/Builtin/ProfilerCommands.cpp`)

`profiler.start {editor?, history?}`, `profiler.stop`, `profiler.clear`, `profiler.setOptions`,
`profiler.capture {frames, live?, render?}`, `profiler.getState`, `profiler.getSummary {source?, frames?,
top?, thread?}`, `profiler.getScripts {source?, frames?, top?}`, `profiler.getFrame {source?, frame?,
maxDepth?, minMs?}`, `profiler.select {source?, frame?, tab?}`, `profiler.save {path, source?, format?}`,
`profiler.load {path}`. Every argument has a schema (ranges, enums, at least one property where needed);
errors: `NotFound` with a hint when the source has no frames or the frame is not in it, `WrongPlayMode` for a
stepped capture outside Play mode, `InvalidValue` past 10,000 stepped frames or for a relative path without a
project, `InvalidFile` for files that are not readable captures, `PathOutsideProject`/`ProtectedPath` for
paths the editor refuses, `IoError` for writes. Nothing is undoable: profiling never changes the project.
Every command but `profiler.capture` is `ReadOnly`, so it runs while the game is stopped in the Lua
debugger (looking at a slow frame from a breakpoint); a capture steps or records game frames, so it answers
`DebuggerStopped` until the game continues.

## 10. Lua and C#

- Lua (`Bindings/ProfilerBindings.cpp`): `Profiler.BeginSample(name)`, `Profiler.EndSample(name?)`,
  `Profiler.Sample(name, fn, ...)` (fn's results; the sample ends when fn raises, which is raised again; fn
  must not yield), `Profiler.enabled` (read/write), `Profiler.lastCpuFrameTime` and `lastGpuFrameTime`
  (milliseconds or nil). Names are 1-256 bytes of UTF-8, at most 10,000 distinct ones; markers are Scripts
  `UserMarker` scopes. Mismatches raise errors naming both samples.
- C# (`Melaphyre-ScriptCore/Source/Profiler.cs`): `Profiler.BeginSample`, `EndSample(name = null)`,
  `Sample(name, Action)`, `Sample<T>(name, Func<T>)` (after a throw, every sample above the depth it began
  at ends, never one begun before it), `Enabled`, `LastCpuFrameTime`, `LastGpuFrameTime` (`double?`); main
  thread only, like the rest of the API. NativeApi (InteropVersion 4) has `ProfilerRegisterScope`,
  `ProfilerBeginCallback`/`ProfilerEndCallback` (the loader wraps every plugin callback, `OnLoad` and
  `OnUnload` included: a scope `<Plugin>.<Class>.On<Callback>` and a marker frame that ends forgotten
  samples), `ProfilerReportUnclosed` (called only when a callback left samples open: the warning names the
  plugin), `ProfilerBeginSample`/`EndSample` (status codes; `ProfilerDescribeSampleStatus` builds the message
  only on failure, so markers allocate nothing), `ProfilerGetSampleDepth`/`ProfilerCloseSamples`,
  `ProfilerGetState`, `ProfilerSetEnabled` (both refuse other threads).

## 11. The game player

`Melaphyre-Runtime --profile <path> [--profile-frames N] [--profile-format capture|chrome]` starts a capture
of N frames (default 300, at most 100,000) when the start scene starts (or the demo scene) and writes it
when complete; a run that ends first writes the frames it has (after waiting for the GPU). Exported (Dist)
games have it too. `--profile-frames` or `--profile-format` without `--profile`, 0 frames and an unknown
format are usage errors (exit code 2); a file that cannot be written fails the run like an engine error.

## 12. Overhead

Measured on Windows 11, Release, an RTX 3090 Ti, with `Projects/InstancingDemo`'s benchmark scene (10,000
objects, 300 frames after 120 of warm-up, VSync off; the run is CPU-bound: the main thread needs 7.5 ms, the
GPU 1.1 ms). "Baseline" is `main` before the profiler (its macros compiled out); "off" is this branch with the
profiler off, "on" records the history (the scene's script sets `Profiler.enabled`), "capturing" runs with
`--profile` and a capture longer than the run (every frame copied into the capture, GPU timings included).
Medians of five interleaved runs; the first measurement, then again after the second review's changes
(lazily registered sites, monotonic times, recycled lanes; the scripted scene's runs spread up to ±10 %
that time, the others about ±3 %):

| Scene | Scopes per frame | Baseline | Off | On | Capturing |
|-------|------------------|----------|-----|----|-----------|
| 10,000 objects | 112 (+17 GPU passes) | 8.04 ms | 7.91 ms | 7.96 ms (+0.6 % on off) | 7.92 ms (+0.2 %) |
| The same, again | | 7.76 ms | 7.65 ms | 7.82 ms (+2.3 %) | 7.54 ms (−1.4 %) |
| The same with 2,000 scripted entities (`OnUpdate` each) | 2,133 | 8.65 ms | 8.47 ms | 8.71 ms (+2.8 %) | 8.68 ms (+2.4 %) |
| The same, again | | 8.96 ms | 8.88 ms | 9.30 ms (+4.8 %) | 9.20 ms (+3.7 %) |

Off costs nothing measurable (a relaxed atomic load per `MP_PROFILE_*` site). Recording costs about 0.1-0.2 µs per scope with
everything included (two clock reads, the ring, the script call's scope and entity, the collector at the
frame's end); the 300-frame history of the scripted scene holds 640,000 samples (32 bytes each, about 20 MB). Its capture of
419 frames is a 7.0 MB file (31 MB of JSON compressed 4.4×; the plain scene's 1.8 MB, 3.8×).

## 13. Limits and known gaps

- Physics job threads (Jolt's pool) and the audio device thread (miniaudio's mixing) record no scopes: Jolt's
  jobs have no hook without changing Jolt, and miniaudio owns its device callback. Their cost shows on the
  main thread (`Physics.FixedUpdate` includes waiting for the step's jobs).
- Heap allocations are not counted (it would need replacing the global allocator).
- Start-up and shut-down are outside frames and not recorded (the removed `MP_ENABLE_PROFILING` sessions
  wrote them).
- GPU timelines lay passes end to end (durations only); NVRHI reads 32-bit timestamps, so a driver that
  saturates instead of wrapping could report a wrong duration for a pass that straddles the wrap.
- No in-game overlay of the profiler in development builds; no GPU timings of asset uploads, mip and IBL
  processing outside frames.
- Lua samples cannot span a `coroutine.yield` (they end when the resume returns) and `Profiler.Sample`'s
  function cannot yield.
- Stepped captures pause Play mode and serialize CPU and GPU (no overlap between frames): their frame times
  are the work of each side, not the throughput of a pipelined game loop; live captures measure that.

## 14. Tests

| Where | What |
|-------|------|
| `Melaphyre-Tests/src/Debug/ProfilerTests.cpp` | Scope trees, nesting, depths and times from an injected clock; threads in lanes; worker scopes split across frames; the history ring and resizing; captures (GPU wait, give-up); nested frames; dropped scopes; user samples (pairing, callback frames, off); editor detail; counters; switching mid-frame; context names; function names and categories |
| `Debug/ProfileAnalysisTests.cpp` | Trees, self and total time, category stacking, percentiles, recursion, verdicts (GPU-, CPU-bound, limited, unknown, pending), GPU layout and paths, scripts by asset and entity, counters |
| `Debug/ProfileCaptureFileTests.cpp` | Round trips (plain, compressed, files), the Chrome trace's structure, 15 kinds of malformed files |
| `Renderer/GpuProfilerTests.cpp` (GPU) | Every pass of a game view and an editor view timed under its view, depths nesting, times ≥ 0; nothing timed while off or outside frames; frames delivered in order across frames in flight; skipped with a message without timestamps |
| `Scripting/ScriptProfilerTests.cpp` | A slow script under its own asset and entity (scripts move the injected clock), coroutines and messages; markers under their callback, forgotten ones reported once |
| `Lua/Core/Profiler.test.lua`, FeatureTest `Core.lua` | Every Lua member, mismatches and errors |
| `Plugins/PluginLifecycleTests.cpp` (DotNet) | C# markers, mismatches, state, plugin callback scopes and forgotten samples |
| `Editor/ProfilerCommandTests.cpp`, `ProfilerPanelTests.cpp` | Every command and bad argument; stepped and live captures; save, load, Chrome export; the model; the window in the UI harness (every tab, clicking the graph, timeline zoom) |
| `Runtime/RuntimeTests.cpp` | `--profile` writes a loadable capture, short runs write what they have, bad options are usage errors |
