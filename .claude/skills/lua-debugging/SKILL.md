---
name: lua-debugging
description: Debug a Melaphyre game's Lua scripts through the editor's debug.* commands (MCP, CLI, JSON-RPC) - set breakpoints (conditions, hit counts, logpoints), run until the game stops, read the stack, variables and expressions of the stopped frame, change values, step over, into and out of calls and coroutine waits, break on errors - and attach VS Code. Use when a game behaves wrongly and logs alone do not show why, or when changing the Lua debugger itself.
---

# Debug Lua scripts

Design and limits: `Docs/Design/LuaDebugger.md`. Every command below is an MCP tool
(`debug_setBreakpoints`, ...), a CLI call (`python Scripts/melaphyre.py call debug.getState`) and a
JSON-RPC method; `editor.describe {"name": "debug.variables"}` shows a schema live.

## 1. The loop

```jsonc
play.start {"paused": true}                       // nothing has run yet
debug.setBreakpoints {"script": "Assets/Scripts/Player.lua", "breakpoints": [{"line": 42}]}
debug.continue {"wait": {"frames": 600}}          // runs frames until a stop, at most 600
// -> {"stopped": true, "reason": "breakpoint", "stop": {"script": ..., "line": 42, "entity": "Hero",
//     "behaviour": "Player", "stack": [{"id": 65537, "name": "Player:OnUpdate", "line": 42}, ...]}}
debug.variables {"depth": 1}                      // the innermost frame's locals, children inlined
debug.evaluate {"expression": "self.velocity.y, grounded"}
debug.stepOver {"wait": {"frames": 1}}            // the next line (same frame, usually)
debug.continue {"wait": {"seconds": 5}}           // to the next stop, or {"stopped": false, "reason": "seconds"}
debug.setBreakpoints {"script": "Assets/Scripts/Player.lua", "breakpoints": []}
play.stop
```

- `wait` works whether the game is stopped or not: it is how to run to a breakpoint. Without it the
  answer is the debugger's state at once (`debug.getState`).
- A breakpoint binds to its line or the next line with code (`"line"` in the answer); `verified: false`
  says why it cannot bind (past the end, a syntax error, no such script). `debug.source` lists the code
  lines. A `local function f()` header has no code; its body does.
- Frame ids and variable references (`reference`) are valid until the game continues: read them again
  after every stop.

## 2. While the game is stopped

The game is frozen in the middle of a frame. Only read-only commands and `debug.*` run; others answer
`DebuggerStopped` (continue first). A command that was running when the game stopped (`play.step`,
`play.wait`, `lua.exec`) is answered at once with `DebuggerStopped` and ends early once the game
continues: carry on with `debug.*`.

| Want | Command |
|------|---------|
| where and why | `debug.getState` (the stop, the innermost 12 frames) |
| all frames, other coroutines | `debug.stackTrace {"thread": n}`, `debug.threads` |
| locals of another frame | `debug.variables {"frame": <id>, "scope": "Locals"}` (also Upvalues, Varargs, Globals) |
| a table's or object's children | `debug.variables {"reference": r}` (entities, components and vectors list their properties) |
| a value | `debug.evaluate {"expression": "...", "frame": <id>}` (locals and upvalues visible; no breakpoints inside; the instruction budget applies) |
| change something | `debug.setVariable {"name": "health", "value": "100"}` or `debug.evaluate {"expression": "self.health = 100"}` |
| the script text it runs | `debug.source {"script": ...}` |

## 3. Breakpoint kinds

```jsonc
{"line": 30, "condition": "self.health <= 0"}     // Lua, read in the frame
{"line": 30, "hitCondition": "%60"}                // N / ==N (the Nth hit), >=N, >N, %N (every Nth)
{"line": 30, "logMessage": "pos={self.transform.position} hp={self.health}"}  // logs, never stops
debug.setExceptionBreakpoints {"uncaught": true}   // stop where an error nobody catches is raised
debug.setExceptionBreakpoints {"all": true}        // also errors pcall catches
```

Logpoints write to the log (`log.read`), so they suit long runs: no stops, no frame budget.
`Debug.Break()` in a script stops there when a debugger is attached (nothing otherwise).

## 4. Stepping

`debug.stepOver` stays in the function (calls run through; when it returns, the next line of the
caller). `debug.stepIn` enters calls; `debug.stepOut` runs to the caller. A step over a wait
(`Coroutine.WaitForSeconds`, `WaitForFrames`, `coroutine.yield`) stops at the next line of the **same**
coroutine when it resumes, frames later, so use a `wait` with enough frames. Stepping out of a lifecycle
method (`OnUpdate`) stops at the next line any script runs. Any breakpoint ends a step.

## 5. Ending

`play.stop` while stopped ends the stopped scripts without running another line (no `OnDisable` or
`OnDestroy`) and answers `"stopping": true`; play has stopped before the next command runs. Breakpoints
stay set (they are the editor's) until `debug.setBreakpoints` clears them.

## 6. VS Code

`debug.startAdapter {"port": 4711}` (or Preferences > Network > Lua Debug Adapter) in the editor, or
`Melaphyre-Runtime --project <dir> --lua-debug-port 4711 --lua-debug-wait` for the game player; then a
launch configuration with `"debugServer": 4711` (Docs/Design/LuaDebugger.md §8). 127.0.0.1 only; a
client can run any Lua in the game. Port 0 picks a free port: the player's log names it ("attach a Debug
Adapter Protocol client (VS Code) to 127.0.0.1:N"), and `debug.startAdapter` answers it; scripts and tests
should use 0 and read the port back rather than pick one (Windows excludes some TCP port ranges).

## 7. Changing the debugger

Core: `Melaphyre/src/Melaphyre/Scripting/Debug/` (tests `Melaphyre-Tests/src/Scripting/LuaDebuggerTests.cpp`,
`DebugAdapterTests.cpp`); editor: `Editor/EditorDebugger`, `Commands/Builtin/DebugCommands.cpp`,
`Panels/DebuggerPanel` (tests `Editor/DebugCommandTests.cpp`, `Editor/DebuggerPanelTests.cpp`). Rules:
never run Lua on the stopped thread (hooks are off there: use `RunIsolated`); anything new that runs
game scripts from a command must not be `ReadOnly`/`DebuggerSafe`; new engine→Lua entry points go
through `LuaContext::ProtectedCall` (the gate); regenerate `Docs/EditorCommands.md` after command
changes.
