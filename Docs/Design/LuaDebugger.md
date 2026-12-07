# Lua debugger — design

The Lua debugger finds why a game is wrong: line breakpoints (with conditions, hit counts and
logpoints), pause, stepping, breaks on errors, and the inspection of a stopped game (threads, stacks,
variables, evaluation). People use it from the editor's **Debugger** window; AI agents through the
`debug.*` commands (MCP, CLI, JSON-RPC); VS Code (or any Debug Adapter Protocol client) by attaching
to the editor or to the game player. C# plugins are out of scope: .NET has its own debuggers (attach
Visual Studio or VS Code's C# debugger to the process).

| Part | Where |
|------|-------|
| Debugger core | `Melaphyre/src/Melaphyre/Scripting/Debug/LuaDebugger.h`, `LuaDebugger.cpp` (sessions, breakpoints, hooks, stepping, stops), `LuaDebuggerInspect.cpp` (threads, frames, variables, evaluation) |
| Lua internals it needs | `Scripting/Lua/LuaInternals.h/.cpp` (every thread of a state; the lines of a chunk that hold code) |
| The one hook | `LuaContext::Hook` (`Scripting/Lua/LuaContext.cpp`): count events → `LuaBudget::OnCount`, line/call/return events → the debugger |
| Debug Adapter Protocol | `Scripting/Debug/DebugAdapter.h/.cpp` (one session, any transport), `DebugAdapterFraming`, `DebugAdapterServer` (TCP on 127.0.0.1) |
| Editor | `Editor/EditorDebugger.h/.cpp` (session, stop loop host, waits, adapter server), `Commands/Builtin/DebugCommands.cpp`, `Panels/DebuggerPanel.*`, `Panels/Models/DebuggerModel.*`, `EditorLayer` (the stop loop) |
| Game player | `Melaphyre-Runtime/src/RuntimeLayer.*` (`--lua-debug-port`, `--lua-debug-wait`, the stop loop) |
| Lua API | `Debug.Break()` (`Scripting/Lua/Bindings/DebugBindings.cpp`) |

## 1. Decisions at a glance

| Topic | Decision |
|-------|----------|
| Pausing | A stop runs the host's loop **inside the Lua hook** (or the error handler): the game is frozen mid-frame on the main thread; the host keeps its UI, servers and window going without advancing the game. No second thread, no fibers, no yields from hooks. |
| Hooks | One `lua_Hook` per thread (Lua allows one): `LuaContext::Hook` dispatches count events to the instruction budget and line/call/return events to the debugger. Without a session, or with nothing to break on, every thread keeps the count event alone. |
| Coroutines | Hooks are per thread and `lua_newthread` copies its creator's hook; changing the debugger's events visits **every** thread of the state (`LuaInternals::ForEachThread`, the collector's `allgc` list). |
| Who may run while stopped | Commands flagged `ReadOnly` or `DebuggerSafe` (the `debug.*` family, selection, view, `play.pause`, `play.stop`); everything else answers `DebuggerStopped`. Engine calls into the stopped state are refused by its gate (Inspector reads excepted). |
| Stop play while stopped | The debugger **aborts**: every registered state raises an abort error at its next instruction (all threads escalate to a count hook of 1) and refuses new calls; play stops once the scripts have unwound. No `OnDisable`/`OnDestroy` runs. |
| Evaluation | On a fresh thread: breakpoints suppressed, the state's gate open, an instruction budget of its own (the context's limit). Locals, upvalues and varargs of the frame are visible and assignable through a proxy `_ENV`. |
| Waiting commands | `debug.continue/pause/step* {"wait": {frames, seconds}}` answer when the game stops next (or the limit runs out). Remote callers get a deferred answer; the frames run in the editor's next update, back to back. |
| Clients | One shared set of breakpoints for the Debugger window, the commands and a DAP client. The editor keeps a session for its whole life; the game player has one only while a DAP client is connected. |

## 2. Sessions, targets and costs

`LuaDebugger::Get()` is process-wide and main-thread only. Every Lua state of a **playing** scene
registers with it (`ScriptSystem::EnsureContext` / `OnRuntimeStart`; edit-mode console states and the
definition cache's state never do). Sessions are counted (`BeginSession`/`EndSession`): the editor holds
one from start to exit (`EditorDebugger`), each debug adapter client one. When the last session ends,
breakpoints, exception filters, pause and step requests are cleared and a stopped game continues.

The debugger's events per thread (`ComputeMask`):

| State | Events |
|-------|--------|
| No session | count only (the budget's, every 10 000 instructions) |
| Session, no breakpoints, no pause or step | count only — the same cost as without the debugger |
| Breakpoints set, or a pause pending | count + line |
| Stepping | count + line + call + return |

A line event with breakpoints reads the running function's chunk name straight from its prototype
(`LuaInternals::GetSource`, no `lua_getinfo`, no copy) and compares it with the chunk names of the files
that have breakpoints (a short list rebuilt when breakpoints change). Only a line of such a file looks
further (§11 has the measured costs).

## 3. The pausing model

### 3.1 The stop loop

A stop happens on the main thread inside the frame update, in one of four places: a line hook (breakpoint,
step, pause), the engine's message handler (an uncaught error, before the stack unwinds), the sandbox's
`pcall`/`xpcall` handler (a caught error, "all errors"), `Debug.Break()`, or the coroutine scheduler
(an engine coroutine that died with an error; its stack is intact until it is closed). `LuaDebugger::Stop`:

1. asks the host whether it can stop (`ILuaDebugHost::GetStopBlocker`); if not, the stop is skipped and
   logged once (a headless batch run without remote control, a game player without a client, a UI frame
   being drawn);
2. records the stop (thread, base level, threads, the innermost Lua frame and its behaviour), freezes
   the state's gate, tells the host and the listeners (the editor answers waiting commands, the adapter
   sends `stopped`);
3. calls `ILuaDebugHost::PumpWhileStopped()` until a command continues, steps or aborts;
4. releases the stop, opens the gate (or makes it `Aborting`), tells the host and listeners, and returns
   into the script.

The hosts' loops:

| Host | One round of the loop |
|------|-----------------------|
| Windowed editor | `Application::RunNestedFrame`: the editor's own update (queued UI commands, the RPC server, the debug adapter, network keep-alive, the UI's update), then a whole UI frame (every panel, the Scene and Game views showing the frozen frame), presented, then the window's events. `BeginNestedFrames`/`FinishNestedFrames` leave the graphics frame as the interrupted update had it. |
| Headless editor | the RPC server, the debug adapter, lifetime checks (stop signal, idle timeout, parent exit), network keep-alive, then a 16 ms wait for work. |
| Game player | window events (`Application::PollEventsWhileStopped`; the window shows the last frame), the debug adapter, network keep-alive, a 16 ms wait for the adapter. |

What does **not** run during a stop: the game (scene update, physics, animation, scripts), the engine
layer's update (`AssetManager::Update`, plugin hot reload, `AudioEngine::Update`), the application's
main-thread queue, and asset imports finishing (`AssetManagerBase::HoldImports`: assets are swapped only
between frames). They resume with the next real frame. The next frame's timestep starts after the stop
(the nested loops reset the frame clock), so a long stop never becomes one huge frame.

### 3.2 Commands while stopped

`CommandRegistry` refuses every command that is neither `ReadOnly` nor `DebuggerSafe` with
`DebuggerStopped` (the stop's description in `data.stop`): the scene is frozen mid-frame, and a command
that creates entities, enables behaviours or runs `lua.exec` would run game scripts inside the stop
(nested stops, half-updated state). Safe: the `debug.*` commands, `editor.select`, `editor.openWindow`,
`editor.setLayout`, `editor.quit`, `view.setCamera`, `view.frame`, `view.setOptions`, `play.pause`,
`play.stop`, and every read-only command (`scene.get`, `entity.get`, `log.read`, `view.screenshot`, ...).

Defense in depth, in the engine: while a state is `Frozen`, `LuaContext::ProtectedCall` refuses every call
(logged, never a fault) except reads in a `LuaContext::InspectionScope` (the Inspector's live property
values). The debugger's own evaluations open the gate for their duration.

The UI's command queue is flushed at the start of the next update (`EditorUI::FlushCommands`), outside the
ImGui frame, so a queued command that runs game scripts can stop while the UI keeps drawing; during a stop,
the flush runs the commands queued since (Continue, Step) even though the outer flush is suspended in the
stopped command (`CommandQueue::Flush(..., nested)`). Every UI action that can run game scripts is queued:
the toolbar's and menu's Play, Pause and Step and their shortcuts, Undo and Redo, and the quit's
`play.stop`. A stop is refused while the UI frame is drawn and while a window event is dispatched (the
stop loop polls the window's events, which platforms forbid from inside their callbacks).

### 3.3 Edge cases

| Case | What happens |
|------|--------------|
| **Stop Play while stopped** | `EditorContext::StopPlay` sees game code on the stack (`IsGameCodeRunning`: stopped, or the play state's budget depth > 0): it calls `LuaDebugger::RequestAbort()` and answers `stopping: true`. Every registered state's gate becomes `Aborting`: each thread's count hook fires on every instruction and raises the abort error (a light userdata no script can forge; scripts that catch it are stopped at their next instruction), and `ProtectedCall` refuses new calls. The stop loop exits, the hook raises at once (no further line runs), the frame's remaining script calls are refused, `Fault` ignores aborted errors (nothing is logged as a fault), and once the scripts unwound (`HandleScriptStopRequest` after the frame or the outer command) play stops — without `OnDisable`/`OnDestroy` — and `EndAbort()` reopens the gates. The play copy is discarded; the edit scene is untouched. |
| **Script hot reload while stopped** | Deferred: the engine layer (file watcher, imports) does not run during a stop and finished imports are held; `asset.write` and other edit commands are refused. A running state never reloads classes anyway (changes apply at the next Play); the debugger shows the text the game runs (`LuaSourceText::Running`) even after the file changed. |
| **Breakpoint during scene load** (OnCreate/OnEnable in `play.start`, `Scene.Load`) | Stops inside `StartPlay`/`ApplyPendingSceneLoad`. Stop Play then aborts: the rest of the load runs without scripts and play stops after it. |
| **OnStart, OnDestroy** | Ordinary stops (OnDestroy also during `play.stop`; a second Stop there aborts the remaining OnDestroys). |
| **Physics contact, joint break, UI event, network event** | They are delivered by their systems during the frame through `ProtectedInvoke`: ordinary stops inside the system's dispatch loop. Nothing else of the frame runs meanwhile. |
| **Coroutine resume** | Engine coroutines resume from the scheduler in `OnUpdate`: stops on the coroutine's thread (listed as a thread of its own with its behaviour); the main thread has no frames then. |
| **Lua called from native code** (`SendMessage`, `Plugins.Call` into a C# function that creates entities, component methods) | The native frames stay on the C stack below the stop; they are shown as `[native]` frames. While stopped, plugin hot reload cannot run (the engine layer waits), so the managed frames stay valid. |
| **A breakpoint hit by a command's code** (`lua.exec`, a `play.wait` condition, `play.step`'s frames) | A normal stop inside the command. The command is not answered by its handler: the JSON-RPC server answers every request still executing with `DebuggerStopped` at once (`RpcServer::AnswerInFlight`), so a sequential client (MCP) can debug with further requests; the handler's own result is dropped when it finishes. `play.step`, `play.wait` and debug runs end after the frame that stopped. Batches are answered as a whole when they finish. |
| **Window close while stopped** | The close request reaches the editor's UI in the nested frames; it queues `play.stop` (which aborts the stopped scripts), and once play has ended the quit goes on (the unsaved-changes prompt, then the editor closes): one close quits. Closing while playing queues `play.stop` the same way, so `OnDisable`/`OnDestroy` never run inside the window's close callback. `editor.quit`, a stop signal and the headless idle timeout close the application: the next round of the stop loop aborts the scripts, the frame unwinds, and the editor exits as usual. In the game player the window's close aborts and quits. |
| **Stopped inside an atomic `editor.batch`** | `play.stop`, `play.pause` and `editor.quit` run (they are `DebuggerSafe`; the batch rule for play-state commands does not apply while game code is running): `play.stop` aborts the stopped scripts and play stops after the batch. |
| **Audio** | The audio device's thread mixes independently of the main thread: what plays keeps playing (music, loops), nothing starves; no new sound starts while the game is frozen. The offline engine (headless) only advances with game frames, so it simply waits. |
| **Networking** | The stop loops call `NetworkSystem::KeepAlive` (the transport answers its peers; no event reaches scripts): peers keep the connection and do not time out. Messages arriving meanwhile are handled in one burst after the stop (the session's rate limits allow a burst covering the stall). Game-time protocols (snapshots, interpolation) see a gap, as after a paused editor. |
| **Nested stops** | Impossible: evaluations suppress stops, commands that could run scripts are refused, and `Stop` returns at once while a stop is active. |
| **A state closing while stopped** | Not possible through any path above (play stops by aborting first); `Unregister` asserts it. |

### 3.4 Why not another design

- *Yielding from the hook* (run every engine→Lua call in a coroutine and `lua_yield` at a breakpoint):
  a yield cannot cross a C boundary, and the engine's calls nest through C++ (`SendMessage`, `Instantiate`'s
  `OnCreate`, collision dispatch, `Plugins.Call`); most stops would be impossible.
- *A game thread or fibers*: scenes, scripts and the editor share the main thread by design
  (AGENTS.md); fibers need sanitizer annotations and break C++ exception unwinding assumptions on some
  platforms.

## 4. The hook and the budget

`LuaContext::Hook(L, ar)`:

1. `Aborting` gate: raise the abort error (before any other work, also for count events).
2. Count event: `LuaBudget::OnCount` (charges the budget; escalates to a count of 1 once exceeded; heals
   threads left escalated).
3. Line/call/return events: `LuaDebugger::OnHook`.

`LuaContext::SetHookCount` re-installs the hook with the debugger's mask, so the budget never drops
the debugger's events; `SetDebugMask` visits every thread (each keeps its count). New threads copy
their creator's hook (`lstate.c`, `lua_newthread`), so they start with the same events. The budget
still bounds scripts while breakpoints are set (count events are always on), and evaluations get a
budget of their own (`LuaBudgetSuspension` sets the interrupted call's budget aside).

Lua calls hooks with `allowhook = 0` on the hooked thread: code run on that thread inside the hook
would run without the budget and without breakpoints. The debugger therefore never runs Lua on the
stopped thread itself; evaluations, conditions, logpoints and `__tostring` run on a fresh thread
(`RunIsolated`), resumed from the stopped one (so the C-call depth carries over). Engine calls an
evaluation makes (`AddScript` runs `OnCreate`, UI listeners, `SetActive`) run on the main thread, which may
be the stopped one: while an evaluation runs, the debugger turns the main thread's hooks back on
(`LuaInternals::SetHooksAllowed`; Lua's hook calls nest) and off again before its hook returns, so that code
has the budget too. After an aborted stop the hook raises the abort before returning, so not even the rest
of the stopped line runs. While stopped, the stop's anchor table keeps the stopped thread and every listed
coroutine alive (an evaluation may stop and release them), and the `_ENV` proxy an evaluation used stops
reaching the frame however the evaluation ends.

## 5. Breakpoints and errors

### 5.1 Binding

Breakpoints are keyed by chunk name: the project path the script was loaded under
(`Assets/Scripts/Player.lua`). `LuaInternals::CollectCodeLines` compiles the text in a scratch state and
collects the line of every instruction of the main chunk and every nested prototype (Lua's own
"activelines" rule: a vararg function's first `VARARGPREP` excluded) — exactly the lines the line hook
reports. A breakpoint binds to the first code line at or after the requested line; one past the last
code line, in a file that does not exist or does not compile, or with a condition that does not compile,
is **unverified** with a message (and kept: it binds when the script loads or changes). The text used is
the one a running state loaded (`LuaContext::LoadChunk` → `OnChunkLoaded`; clients hear
`OnBreakpointChanged`), else the asset system's (`IScriptAssetProvider`: `Assets.mpak` in exported games).

**Setting a script's breakpoints again.** Clients send a script's whole list when one breakpoint changes
(VS Code, the gutter). A breakpoint asked for again unchanged (same line, condition, hit condition and log
message) keeps its id and hit count, so `%N` and `==N` keep counting; a changed one is a new breakpoint.
The other clients hear of the change (`ILuaDebugListener::OnBreakpointAdded`/`OnBreakpointRemoved`; the
client that set them is the `origin` and is not told): a debug adapter's client gets `breakpoint` events
(`new`, `removed`, and `changed` when a binding moves), so VS Code shows breakpoints set in the editor; the
editor's Debugger window reads the list every frame, so it shows VS Code's. A script takes at most 1000
breakpoints (command and DAP alike); the line hook looks a line up in the file's sorted bound lines. Hit
conditions `N`, `==N` and `%N` need N ≥ 1 (0 could never stop).

Notable Lua line rules users meet: a `local function f()` header line has no code (its closure is made at
its `end`); a method definition's line does (the assignment); every `end` has the function's implicit
return; a loop header runs once per iteration.

### 5.2 Conditions, hit counts, logpoints

A breakpoint's line runs → its condition (a Lua expression, evaluated in the frame) must be truthy; a
condition that fails stops and says why → the hit count increases → the hit condition must hold (`N` or
`==N`: the Nth hit; `>=N`; `>N`; `%N`: every Nth) → a logpoint logs its message (`{expression}` parts
evaluated in the frame, `{{`/`}}` for braces; an expression error shows as `{error: ...}`) at Info level
and to the clients' consoles, and never stops.

### 5.3 Errors

| Filter | Stops where |
|--------|-------------|
| `uncaught` | the engine's message handler (nothing caught the error; base level 1 skips the handler), and dead engine coroutines (`LuaCoroutineScheduler`) |
| `all` | also every error a script's `pcall`/`xpcall` catches |

The sandbox's `pcall`/`xpcall` are the engine's: Lua's own logic (`lua_pcallk` with the same
continuation, so waits inside `pcall` still work), plus — only while `all` is on — a message handler that
offers the error to the debugger at the throw point and passes it on unchanged (`xpcall` runs the script's
handler after it). With the filter off they cost one pointer test more than Lua's. Memory errors never
reach a handler (Lua does not call one), and the abort error is never offered.

## 6. Stepping and inspection

### 6.1 Steps

A step records the thread, the call it started in (`lua_Debug::i_ci`, stable while the call lasts) and
that call's function. Call and return events track the frame: a **tail call** from it marks the frame
replaced (what runs there is deeper); its **return** moves the step to the caller — the nearest Lua
frame below (native callers such as `pcall` or `table.sort` are stepped over) — or, with no Lua frame
left (back to the engine, or the end of a coroutine), to "the next line anywhere". An **error** unwinds
without return events: a line of the thread whose stepping call is no longer on its stack ends the step.

| Line event on | Step in | Step over | Step out |
|---------------|---------|-----------|----------|
| the stepping frame | stop | stop | continue |
| a deeper frame of the thread | stop | continue | continue |
| the thread, the stepping frame gone | stop | stop | stop |
| another thread, the stepping coroutine suspended (a wait, `coroutine.yield`) | continue | continue | continue |
| another thread, the stepping thread active (it resumed this one) | stop | continue | continue |
| another thread, the stepping thread dead or back in the engine | stop | stop | stop |

So a step over `Coroutine.WaitForFrames(2)` stops at the next line of the same coroutine two frames
later, never inside other behaviours' updates. Any stop (a breakpoint elsewhere included) ends the step.

### 6.2 Threads, frames, scopes, variables

Thread 1 is the state's main thread; engine coroutines are listed with their behaviour ("Coroutine 3 of
Player on 'Hero'"); a coroutine a script created that stopped is listed too. Frame ids encode the thread
and the frame index (`(thread << 16) | (index + 1)`); variable references index a per-stop table whose Lua
side (a registry table) keeps every expanded value alive. Both are valid until the game continues.

Frames name their function (`Player:OnUpdate` — methods the engine calls are found in the behaviour's
class), script and line, and the entity and behaviour they run for (the `self` behaviour instance, or
the coroutine's owner). Scopes: Locals (temporaries hidden), Varargs, Upvalues (without `_ENV`),
Globals (the script's own environment table, without the inherited API). Tables list their raw entries
(no metamethods: integer keys in order, then numbers, strings, the rest) and their metatable; engine
userdata list their reflected fields (component proxies' `__pairs`) or the properties the API registry
records for their type (Entity, Vec3, ...), each read protected; values show `__tostring` (bindings: 
`Vec3(1, 2, 3)`, `Entity('Hero', ...)`). Instance tables show their class (`Player {speed = 5, ...}`).

### 6.3 Evaluation and assignment

`Evaluate` compiles `return <expression>`, else the text as statements, with an `_ENV` whose `__index`
and `__newindex` read and write the frame's locals (innermost declaration wins), then its upvalues,
then its globals (its `_ENV` upvalue, else the read-only API). The frame's varargs are the chunk's `...`.
The proxy keeps its frame in a full userdata that is invalidated afterwards, so a chunk that stores its
`_ENV` cannot reach a dead frame. `SetVariable` evaluates the value the same way and assigns a local,
vararg, upvalue, global, table entry (raw) or userdata property (through the binding, so read-only
properties and type errors are reported).

## 7. Editor

### 7.1 Commands

| Command | Does |
|---------|------|
| `debug.getState` | running/stopped/idle, the stop (where, why, the innermost 12 frames), settings, the adapter |
| `debug.setBreakpoints`, `debug.getBreakpoints` | one script's breakpoints (replaced as a whole); errors name the field (`breakpoints[0].hitCondition`) |
| `debug.setExceptionBreakpoints` | `uncaught`, `all` |
| `debug.continue`, `debug.pause`, `debug.stepOver`, `debug.stepIn`, `debug.stepOut` | with optional `wait: {frames, seconds}` |
| `debug.threads`, `debug.stackTrace`, `debug.scopes`, `debug.variables` (`depth` inlines children) | inspection |
| `debug.evaluate`, `debug.setVariable` | in a frame (default: the innermost Lua frame) |
| `debug.source` | the text as it runs and its code lines |
| `debug.startAdapter`, `debug.stopAdapter` | the DAP server |

### 7.2 Waiting for a stop

`wait` makes AI workflows a loop of single requests: `debug.continue {"wait": {"frames": 600}}` runs the
game until it stops (answer: `stopped: true` with the stop) or the frames run out (`stopped: false`).
For a remote caller the handler parks a `CommandAnswer` (`CommandOptions::DeferredAnswer`, offered by
`RpcServer` for single requests) and asks `EditorContext::RequestDebugRun`; the editor's next update runs
those frames back to back with fixed steps (`RunDebugFrames`, like `play.step`); the answer is completed
by the stop (`EditorDebugger::OnDebugStopped`), by the end of the run, or when play stops. Callers that
cannot wait (the UI, batch files) run the frames inside the command instead and get the stop's result
after the game continued. A stop also ends `play.step`, `play.wait` and runs that were in progress.

### 7.3 The Debugger window

`Window > General > Debugger` (Ctrl+Shift+G): a toolbar (Continue F5, Pause F6, Step Over F10, Step Into
F11, Step Out Shift+F11, break on uncaught/all errors), the stop's reason, a read-only source view (the
current line highlighted, code lines' numbers brighter, a gutter that toggles breakpoints — F9 toggles at
the clicked line — and a button that opens the script editor), the call stack (with a thread selector),
variables (lazy tree), watch expressions (evaluated at each stop and frame change) and the breakpoint
list (remove, jump to). Double-clicking a script in the Project window or an error row in the Console
shows it there. All actions are `debug.*` commands; reads use the debugger's API.

Preferences > Network: **Lua Debug Adapter** (off by default) and its port (4711).

## 8. Debug Adapter Protocol

`DebugAdapter` handles one session; `DebugAdapterServer` serves it over TCP on 127.0.0.1 only, one client
at a time, Content-Length framing (headers ≤ 8 KiB, messages ≤ 16 MiB; malformed framing closes the
connection, a message that is not a JSON object is ignored with an `output` event, and more than 64 MiB
queued either way closes the connection). A connected client, and its traffic, keep a headless editor
from its `--idle-timeout`. Reader and writer threads move bytes; every
message is handled on the main thread (`Pump`, every frame and in the stop loop). `Pump` may nest (a
request's handling stops the game, and the stop loop pumps again): connections open and close only in the
outermost one, so the adapter handling a request outlives it. The editor ends play for `terminate` after
the pump (`EditorDebugger::PumpAdapter`), not inside the request: ending play runs `OnDestroy`, which may
stop. `variables` pages describe only the requested children (`start`, `count`).

| Request | Maps to |
|---------|---------|
| `initialize` | capabilities: configurationDone, conditional and hit-conditional breakpoints, logpoints, evaluate for hovers, setVariable, terminate, delayed stack loading, filters `uncaught` and `all`; then the `initialized` event |
| `launch`, `attach` | both attach (`projectRoot` overrides where the client keeps the project) |
| `setBreakpoints` | `SetBreakpoints` (paths outside the project are unverified) |
| `setExceptionBreakpoints` | `SetExceptionFilters` |
| `configurationDone` | marks the client ready (`--lua-debug-wait` starts the game) |
| `threads`, `stackTrace`, `scopes`, `variables` | inspection (frame names carry `[Entity]`; native frames are `subtle`) |
| `evaluate`, `setVariable` | in a frame; evaluate needs a stop |
| `source` | the script's text (by `sourceReference` or path) |
| `continue`, `next`, `stepIn`, `stepOut`, `pause` | execution control |
| `terminate`, `disconnect {terminateDebuggee}` | the editor stops play mode, the game player quits; a plain disconnect continues a stopped game |

Events: `initialized`, `stopped` (reason, description, `allThreadsStopped`, `hitBreakpointIds`, `text`),
`continued`, `output` (logpoints, with source and line), `breakpoint` (binding changed), `terminated`
and `exited` (the game player ends).

**Paths.** Scripts map to `<project>/Assets/...` absolute paths. A client path maps back when it lies
under the project folder (case-insensitive prefix: clients differ in drive-letter case), else by its
`Assets/` part (a copy of the project elsewhere). The game player of an exported game has no source
folder: frames carry `sourceReference`s and the client asks for the text.

**VS Code.** VS Code connects to a running adapter with `debugServer`; any installed extension that
contributes a Lua debugger type provides the `type` (for example "Lua Debug", type `lua`):

```json
{
  "version": "0.2.0",
  "configurations": [
    {
      "name": "Attach to Melaphyre",
      "type": "lua",
      "request": "attach",
      "debugServer": 4711
    }
  ]
}
```

Start the adapter first: in the editor Preferences > Network > Lua Debug Adapter (or `debug.startAdapter
{"port": 4711}`); for the game player `Melaphyre-Runtime --project <dir> --lua-debug-port 4711
--lua-debug-wait` (the game starts once VS Code has set its breakpoints).

**Port 0.** Everywhere a port is given, 0 means "any free port": `--lua-debug-port 0` (the log's line
"Lua debugger: attach a Debug Adapter Protocol client (VS Code) to 127.0.0.1:N" names it),
`debug.startAdapter {"port": 0}` (the answer and `debug.getState`'s `adapter.port` name it) and the
Preferences port (its tooltip names it). Tests and tools that start a player use 0 and read the port back:
a port picked beforehand may be taken meanwhile, or lie in a TCP range Windows excludes
(`netsh int ipv4 show excludedportrange protocol=tcp`) even when it is free for UDP.

**Security.** `evaluate` and `setVariable` run any Lua in the game (which can reach every engine API the
game can). The server is off by default, listens on 127.0.0.1 only, serves one client, and is meant for
the developer's own machine; never forward the port.

## 9. Lua internals

`LuaInternals.cpp` is the only file that reads Lua's private structures (vendored Lua 5.4.9):
`global_State::allgc` and `mainthread` (threads cannot have finalizers, so every coroutine is on
`allgc` in both collector modes), and `Proto` (`p`, `sizep`, `is_vararg`, `sizelineinfo`) with
`luaG_getfuncline`; the running function's chunk name (`CallInfo` → `LClosure::p->source`, for the
line hook); and `lua_State::allowhook` (read, and set back on for an evaluation inside a hook). The hook
dispatcher also uses `lua_Debug::i_ci` (declared public) as an opaque call identity. Check both when Lua is
upgraded.

## 10. Tests

- `Melaphyre-Tests/src/Scripting/LuaDebuggerTests.cpp` (a test host replays each stop's handler):
  binding and unverified breakpoints, conditions, hit conditions, logpoints, stepping order over calls,
  returns, tail calls, errors and coroutine waits, threads, variables (tables, userdata, upvalues,
  metatables), evaluation and assignment, evaluation without stops and with a budget, uncaught, caught and
  coroutine errors, `Debug.Break`, pause, skipped stops, abort (no further line, no `OnDestroy`, no
  fault), stops in `OnStart`, `OnDestroy`, a contact callback, a message handler (Lua called from native
  code) and a UI event, the frozen gate, the running text after a file change, the budget with
  breakpoints, no line hook when idle (every thread), code lines; a skipped benchmark (§11).
- `DebugAdapterTests.cpp`: framing, path mapping, a whole session transcript (in-memory transport, bad
  arguments), a loopback TCP session.
- `Editor/DebugCommandTests.cpp`: commands and their errors, a deferred wait answered at the stop,
  inspection and changes through commands, refused commands while stopped, waits without a deferred
  answer, `play.step` ending at a stop, `play.stop` while stopped, a breakpoint hit by `lua.exec`, a stop
  while play starts (`OnCreate`) and `play.stop` there, no stop without a stop loop, the adapter commands.
  `Remote/RpcServerTests.cpp`: early and deferred answers. `Remote/HeadlessEditorTests.cpp`: a headless
  editor process stopped at a breakpoint answers the CLI, refuses a change and quits while stopped.
- `Runtime/RuntimeTests.cpp`: the game player's `--lua-debug-*` options, and a DAP client attaching to a
  player process, stopping it at a breakpoint and ending it.
- `Editor/DebuggerPanelTests.cpp`: the window through the UI harness (gutter, a stop shown, F10, the
  Continue button, watches, an ID sweep while stopped) and its model.
- `Melaphyre-Tests/Lua/Core/Debug.test.lua` and the FeatureTest's Core suite: `Debug.Break()` without a
  session.

## 11. Costs

The skipped benchmark `LuaDebugger: cost of the debugger on a script-heavy scene` (run it with
`Melaphyre-Tests --no-skip --test-case="LuaDebugger: cost*"`) steps 300 frames of 200 behaviours whose
`OnUpdate` runs a 50-iteration loop (about 30 000 Lua lines a frame), plus one behaviour of another file:

| State | Debug, Windows (ms per frame) | Release, Windows (ms per frame) |
|-------|-------------------------------|---------------------------------|
| No debugger session | 4.98 | 0.65 |
| Session (the editor always has one), no breakpoints | 4.86 | 0.62 |
| A breakpoint in another file | 46.3 | 1.26–1.37 |
| A breakpoint in the busy file, on a line no frame runs | 47.2 | 1.38–1.41 |

- **No session and a session without breakpoints are the same**: the hook mask is the budget's count
  event in both (§2), so the differences are noise (Debug 5.0–5.2 and 4.9–5.1 ms over several runs,
  Release 0.65–0.66 and 0.61–0.62 ms). Nothing of
  the debugger runs per instruction, per line or per call; `Debug.Break()` costs one function call.
- **A breakpoint anywhere turns the line event on** for every running Lua function: Lua's interpreter
  traps every instruction while a line hook is set (`luaG_traceexec`) and calls the hook on each new line.
  That trap and the hook call are most of the cost (≈1.4 µs a line in Debug, ≈25 ns in Release, about twice
  the frame's Lua time); our side is a pointer read of
  the chunk name and a comparison with each file that has breakpoints (§2). Stepping adds call and return
  events only while a step is active. Keeping breakpoints only while debugging (the editor's Debugger window
  makes that visible) keeps play at full speed otherwise.

## 12. Limits (also under Roadmap "Known gaps")

- One Lua thread runs at a time, so DAP threads are Lua threads, all stopped together; coroutines created
  by scripts appear only when they are the stopped one.
- Errors inside `coroutine.wrap` functions created by scripts stop (uncaught) where the error leaves the
  wrapper, not at the throw point inside it; `all` stops at the throw point through `pcall` only.
- Function breakpoints, data breakpoints and "step into target" are not supported.
- The game player's window is not redrawn while stopped (it shows the last frame).
- Batches (JSON-RPC arrays, `editor.batch`) are answered when they finish, not at a stop.
- A `debug.continue` or step `wait` runs its frames back to back inside one editor update, like
  `play.wait` (fast fixed steps): the window does not redraw until the run ends or stops.
- C# plugins are debugged with .NET's own debuggers.
