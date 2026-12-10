# Lua scripting — design

Implementation design for `Melaphyre/Scripting` (Architecture §4.11) on the vendored **Lua 5.4.9**
(compiled as C++) and **sol2 v3.5.0**. Phase 2 builds sections 2–12 and 15 (state, sandbox, behaviours,
properties, math types, lifecycle); Phase 3 builds the full API surface, generated documentation and the
coverage test (sections 13–19). C# interop is in [`CSharpPlugins.md`](CSharpPlugins.md).

Verification tags used below:

- **[verified]** — checked on this machine (Windows 11, MSVC 19.52 / toolset 14.52.37032, x64,
  `/std:c++20 /permissive- /EHsc /utf-8 /Zc:__cplusplus /Zc:preprocessor`) with a throwaway program
  built against the vendored sources (deleted afterwards).
- **[source]** — read in the vendored sources (file named), not executed.
- **[unverified]** — could not be checked here (no GCC/Clang/Linux/macOS on this machine); treat as a
  requirement for CI to confirm.

---

## 1. Decisions at a glance

| Topic | Decision |
|-------|----------|
| Lua build | Lua 5.4.9 sources compiled as C++ (`LANGUAGE CXX`), warnings off, plus a forced-include `LuaUserConfig.h` (fixed string-hash seed, portable `os.date` options). |
| sol2 config | `SOL_ALL_SAFETIES_ON=1`, `SOL_USING_CXX_LUA=1`, `SOL_PRINT_ERRORS=0`. **Never** `SOL_EXCEPTIONS_SAFE_PROPAGATION`, `SOL_EXCEPTIONS_CATCH_ALL`, `SOL_NO_EXCEPTIONS`, `SOL_ASSERT`. |
| State ownership | We create the `lua_State` with `lua_newstate` (our allocator) and wrap it in `sol::state_view`; `sol::state` is not used. |
| Sandbox | Scripts never see the real globals table. Each chunk runs in its own environment whose `__index` is a whitelisted `Sandbox` table. No `io`, `debug`, `package`, `dofile`, `loadfile`, `string.dump`; `os` = `time`, `clock`, `date`. |
| `require` | Our own C function (not `package.require`), resolves dotted names to `Assets/…/*.lua` through the asset manager. |
| Engine → Lua calls | Raw Lua C API (`lua_pcall` with our message handler); sol2 is used for **bindings**, not for per-frame dispatch. |
| Errors | Structured `ScriptError` (message, full file path, line, traceback); the failing instance is faulted; the engine never aborts. |
| Runaway scripts | Per-call instruction budget (count hook, escalates to every instruction once exceeded) + allocator memory cap. |
| Behaviours | Chunk returns a class table; instances are plain tables with an engine-owned metatable chain `instance → Behaviour methods → class`. |
| Namespaces (`Time`, `Physics`, …) | sol2 usertype + one singleton instance (setters and read-only checks work; static properties on usertype tables do not). |
| Components | One generic C-API proxy userdata per component type, driven by the reflection registry. |
| Entities | sol2 usertype, **interned** (one userdata per live entity), detects destruction through the EnTT version. |
| Coroutines | Lua threads resumed from C++ after `OnUpdate`; waits are raw C functions that `lua_yield` a tagged instruction. |
| API surface | Registered through `LuaApiBinder`, which binds with sol2 **and** records metadata in `LuaApiRegistry` → coverage test, `melaphyre.d.lua`, `Docs/ScriptingAPI.md`. |

### 1.1 Required changes to the in-progress build files

The foundation branch already defines `lua` and `sol2` targets in `Melaphyre/vendor/CMakeLists.txt`.
Three settings there must change (owner: whoever owns that file; this document does not edit it):

1. **Remove `SOL_EXCEPTIONS_SAFE_PROPAGATION=1`.** [verified] With it, sol2 stops catching C++
   exceptions in its trampolines; the C++-compiled Lua `LUAI_TRY` (`ldo.c`: `catch(...)` sets status
   `-1`) swallows the exception and leaves a stray stack value as the error object. Observed:
   `pcall(Throws, 1)` returned `false, 1` instead of the message, and an engine-level `lua_pcall` of a
   chunk calling a throwing binding failed a Lua API check (`lapi.c:70 "invalid index"`, abort under
   `LUA_USE_APICHECK`). With the default (off) the same calls return `false, "boom from C++"` and
   status `LUA_ERRRUN` with the message. The flag is only meaningful for hosts that call Lua
   *unprotected* and want C++ exception types to reach the caller; Melaphyre calls Lua only protected.
2. **Add `SOL_PRINT_ERRORS=0`.** [source: `sol/version.hpp`, `sol/trampoline.hpp`,
   `sol/state_handling.hpp`] In Debug builds (and whenever `SOL_ALL_SAFETIES_ON` is on) sol2 otherwise
   writes errors to `std::cerr`, which AGENTS.md forbids; we route errors to the log ourselves.
3. **Force-include `LuaUserConfig.h` into the `lua` target** (section 2.2): reproducible `pairs()`
   order and identical `os.date` behaviour on every OS. [verified]

Also add `/bigobj` for MSVC to targets whose translation units contain many sol2 bindings (section 2.4).

---

## 2. Build configuration

### 2.1 Lua library target

- Sources: every `Melaphyre/vendor/lua/*.c` except `lua.c` (the vendored copy has no `luac.c`,
  `ltests.c` or `onelua.c`). [source]
- Compiled as C++: `set_source_files_properties(... PROPERTIES LANGUAGE CXX)` in the **same directory
  scope** that creates the target (source properties are directory-scoped). With
  `cmake_minimum_required(3.28)` policy CMP0119 is NEW, so CMake passes `/TP` (MSVC) or `-x c++`
  explicitly. [verified: Lua 5.4.9 compiles as C++20 with `/TP /permissive- /EHsc` without errors]
- Warnings off (`mp_configure_vendor_target`). [verified] At `/W4` Lua-as-C++ emits C4244 (51×),
  C4701 (33×), C4310 (13×), C4334 (5×), C4702 (2×); never compile it with engine warning flags.
- Why C++: `ldo.c` implements `LUAI_THROW` as `throw` and `LUAI_TRY` as `try { } catch (...)` when
  `__cplusplus` is defined and `LUA_USE_LONGJMP` is not. A Lua error therefore unwinds C++ frames with
  destructors, which sol2 bindings and our RAII code rely on. Never define `LUA_USE_LONGJMP`. [source:
  `ldo.c` lines 47–76]
- Definitions: `LUA_USE_POSIX` on Linux/macOS (mkstemp, `localtime_r`), **not** `LUA_USE_LINUX` /
  `LUA_USE_DLOPEN` (no native module loader is ever compiled). On Windows `luaconf.h` defines
  `LUA_USE_WINDOWS` itself; never define `LUA_USE_C89` there — it switches `lua_Integer` to 32-bit
  `long` on Windows (`luaconf.h` `LUA_C89_NUMBERS`). `LUA_USE_APICHECK` in Debug only (it only affects
  code inside the Lua library, so it may differ from engine TUs). [source]
- Do **not** try to change `LUA_IDSIZE`: `luaconf.h` defines it unconditionally and it sizes
  `lua_Debug::short_src` in a public header, so it would have to change for every TU. Section 5.3 works
  around the 60-character limit instead. [source]

### 2.2 `LuaUserConfig.h` (forced include, Lua target only)

Location: `Melaphyre/vendor/Implementation/LuaUserConfig.h` (our own file next to the other vendor
implementation helpers; record it in `vendor/README.md` under *Local changes* as "configuration, no
vendored file edited").

```c
/* Forced include for the Lua library only (/FI on MSVC, -include on GCC/Clang). */
#pragma once

/* Fixed string-hash seed: pairs() over string keys iterates in the same order on every run, so a
   scene played twice behaves the same. Lua's default seed mixes time(NULL) and ASLR addresses. */
#define luai_makeseed(L) 0x4D454C41u

/* Portable strftime subset (ISO C89 conversions): os.date accepts the same formats on every OS
   (Windows otherwise accepts %z and '#' flags, POSIX accepts %e, %F, %E*, %O*). */
#define LUA_STRFTIMEOPTIONS "aAbBcdHIjmMpSUwWxXyYZ%"
```

- [verified] With the stock seed, four runs printed four different `pairs` orders for
  `{ speed, jumpImpulse, target, tint, alpha }`; with the fixed seed every run printed
  `tint speed alpha jumpImpulse target`. Both macros are guarded with `#if !defined(...)` in
  `lstate.c` / `loslib.c`. [source]
- [verified] With the override, `os.date('%d')` works and `os.date('%z')` / `os.date('%e')` fail with
  `invalid conversion specifier` on Windows (and will on every platform).
- Function-like macros cannot be passed with MSVC `/D`, hence the forced include.
- Keys that hash by address (tables, userdata, functions as keys) still iterate in a
  run-dependent order; see section 22.

### 2.3 sol2 configuration

`sol2` is an INTERFACE target linked **PUBLIC** to `Melaphyre` (as on the foundation branch). Every
`SOL_*` macro must be identical in every TU that includes sol2 (they change inline function bodies:
ODR), so they live only on the INTERFACE target, never in a source file.

| Macro | Value | Why |
|-------|-------|-----|
| `SOL_USING_CXX_LUA` | 1 | Lua has C++ linkage. Without it sol2 wraps `lua.h` in `extern "C"` → unresolved symbols, and MSVC `/EHsc` would treat Lua functions as non-throwing. It also turns off `SOL_EXCEPTIONS_CATCH_ALL` by default (`compatibility/lua_version.hpp`). [source] |
| `SOL_ALL_SAFETIES_ON` | 1 | Argument type checks, `self` checks, stack checks, numeric checks. Without `SOL_SAFE_FUNCTION_CALLS`, a wrong argument type is undefined behaviour instead of a Lua error. [verified: wrong types produce Lua errors] |
| `SOL_PRINT_ERRORS` | 0 | No `std::cerr` output (see 1.1). An explicit definition wins over `SOL_ALL_SAFETIES_ON`. [source] |
| `SOL_EXCEPTIONS_SAFE_PROPAGATION` | *undefined* | See 1.1. [verified] |
| `SOL_EXCEPTIONS_CATCH_ALL` | *undefined* | Must stay off with C++ Lua: Lua raises errors and yields by throwing `lua_longjmp*`; a `catch (...)` in sol2's trampoline would turn every nested Lua error into `"caught (...) exception"` and break `lua_yield` from bindings. [source: `lua_version.hpp` comment, `trampoline.hpp`] |
| `SOL_ASSERT`, `SOL_ASSERT_MSG` | *undefined* | sol2 3.5.0's user-assert hook is broken (`assert.hpp` redefines `SOL_ASSERT` as `SOL_C_ASSERT`, which does not exist, and `SOL_ASSERT_MSG` expands to itself). Its Debug default prints and calls `std::terminate`, and is used only for internal invariants. [source] |
| `SOL_NO_EXCEPTIONS` | *undefined* | Exceptions are required (Lua-as-C++ uses them). |

What `SOL_ALL_SAFETIES_ON` costs: one type check per argument and per `self`, `luaL_checkstack` per
push. Acceptable everywhere including Dist; correctness over a few nanoseconds.

### 2.4 Compiler notes

- **Include sol2 only in `Scripting/**/*.cpp`** (and tests), never in a public header or `mppch.h`.
  A TU with `sol/sol.hpp` and a handful of usertypes took ~5 s to compile (Debug) [verified]; split
  bindings one namespace per `.cpp` so they compile in parallel.
- **MSVC `/bigobj`**: sol2 binding TUs grow past 65 535 COFF sections (C1128) once they hold dozens of
  usertypes. Not hit by the research TU; add `$<$<CXX_COMPILER_ID:MSVC>:/bigobj>` to `Melaphyre` and
  `Melaphyre-Tests` pre-emptively (no effect on code generation).
- **MSVC C5321** [verified]: compiled *without* `/external:W0`, sol2 3.5.0 at `/W4` emits only
  `C5321: nonstandard extension used: encoding '\xF0' as a multi-byte utf-8 character` from `u8"\xF0..."`
  literals in `sol/inheritance.hpp`. The SYSTEM include (CMake `SYSTEM` target property → `/external:I`
  + `/external:W0`) hides it; `/Zc:u8EscapeEncoding` also silences it. Note that without that switch
  MSVC encodes those internal keys differently from GCC/Clang (harmless: they are private to one
  binary). Do not disable C5321 globally.
- [verified] With SYSTEM includes, sol2 3.5.0 + the configuration above compiles at
  `/W4 /WX /permissive- /Zc:preprocessor /Zc:__cplusplus /utf-8` with no diagnostics.
- [unverified] GCC 13+/Clang 17+/Apple Clang with libc++: sol2 3.5.0 contains the GCC fix for
  `optional<T&>::emplace` (it uses placement new, `optional_implementation.hpp:2190`) [source]. Other
  GCC/Clang behaviour must be confirmed in CI. Keep sol2 as SYSTEM there too (GCC/Clang suppress
  diagnostics located in system headers).
- macOS: sol2 disables its `sol::nil` alias when Objective-C's `nil` macro is visible; never include
  Objective-C headers in scripting TUs. [source: `version.hpp` `SOL_NO_NIL`]

### 2.5 CMake sketch (deltas only)

```cmake
# Melaphyre/vendor/CMakeLists.txt — lua target (additions)
set(MP_LUA_USER_CONFIG "${MP_VENDOR_DIR}/Implementation/LuaUserConfig.h")
target_compile_options(lua PRIVATE
	$<$<CXX_COMPILER_ID:MSVC>:/FI${MP_LUA_USER_CONFIG}>
	$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-include;${MP_LUA_USER_CONFIG}>)
set_property(SOURCE ${MP_LUA_SOURCES} APPEND PROPERTY OBJECT_DEPENDS "${MP_LUA_USER_CONFIG}")

# sol2 target: replace the definitions with
target_compile_definitions(sol2 INTERFACE SOL_USING_CXX_LUA=1 SOL_ALL_SAFETIES_ON=1 SOL_PRINT_ERRORS=0)
```

`OBJECT_DEPENDS` makes Ninja rebuild Lua when the forced include changes (it is not in the scanned
`#include` graph of the `.c` files).

---

## 3. Module layout

### 3.1 Files

```
Melaphyre/src/Melaphyre/Scripting/
├─ ScriptEngine.h/.cpp            process-wide: settings, LuaApiRegistry, ScriptBridge, definition cache (editor)
├─ ScriptSystem.h/.cpp            ISceneSystem for a running scene: instances, lifecycle, collisions, coroutines
├─ ScriptInstance.h               runtime record of one behaviour instance
├─ ScriptClass.h/.cpp             one loaded behaviour class in one LuaContext (refs, method mask, schema)
├─ ScriptPropertySchema.h/.cpp    Properties → schema; ScriptComponent overrides
├─ ScriptDefinitionCache.h/.cpp   edit mode: schema/errors per script asset, hot reload
├─ ScriptBridge.h/.cpp            named native functions callable from Lua (Plugins.Call target)
├─ ScriptError.h                  structured script error
└─ Lua/
   ├─ LuaContext.h/.cpp           owns the lua_State: allocator, panic, warnings, sandbox, protected calls
   ├─ LuaAllocator.h/.cpp         accounting allocator with a cap
   ├─ LuaSandbox.h/.cpp           libraries, Sandbox table, environments, load/collectgarbage wrappers
   ├─ LuaModuleLoader.h/.cpp      require
   ├─ LuaErrorHandler.h/.cpp      message handler, traceback with full paths, location extraction
   ├─ LuaBudget.h/.cpp            instruction budget hook and scope
   ├─ LuaValue.h/.cpp             reflection Value ↔ Lua
   ├─ LuaCoroutineScheduler.h/.cpp
   ├─ LuaApiRegistry.h/.cpp       bound-API metadata + coverage counters
   ├─ LuaApiBinder.h              templates: bind with sol2 + record metadata + coverage wrapper
   ├─ LuaApiDocWriter.h/.cpp      melaphyre.d.lua and Docs/ScriptingAPI.md generation
   └─ Bindings/                   one file per namespace: MathBindings.cpp, TimeBindings.cpp, InputBindings.cpp,
                                  DebugBindings.cpp, SceneBindings.cpp, EntityBindings.cpp, ComponentProxy.h/.cpp,
                                  PhysicsBindings.cpp, AudioBindings.cpp, CameraBindings.cpp, AssetBindings.cpp,
                                  MaterialBindings.cpp, ScreenBindings.cpp, ApplicationBindings.cpp,
                                  PrefsBindings.cpp, CoroutineBindings.cpp, BehaviourBindings.cpp,
                                  PluginBindings.cpp, LuaBindings.h/.cpp (RegisterAll)
Melaphyre/vendor/Implementation/LuaUserConfig.h
Melaphyre/Resources/Scripting/melaphyre.d.lua          generated (section 18)
Docs/ScriptingAPI.md                                   generated region (section 18)
Melaphyre-Tests/Scripting/*.cpp                        C++ unit/integration tests
Melaphyre-Tests/Lua/**/*.test.lua + Melaphyre-Tests/Lua/Harness/Harness.lua
```

Only `ScriptEngine.h`, `ScriptSystem.h`, `ScriptError.h`, `ScriptPropertySchema.h`,
`ScriptDefinitionCache.h` and `ScriptBridge.h` are included outside the module. None of them includes
`lua.h` or sol2 (forward declare `struct lua_State;`).

### 3.2 Dependencies

`Scripting → Core, Reflection, Scene, Asset, Physics, Audio, Renderer (read-only queries and the
debug-draw queue), Input, Project (Prefs)`. Plugins (C#) depend on Scripting through `ScriptBridge`;
Scripting never includes Plugins headers. Cross-module requirements are collected in section 26.

### 3.3 Three kinds of context

| `LuaContextKind` | Scene | Lifecycle runs | Used by |
|------------------|-------|----------------|---------|
| `Definitions` | none | no | editor: evaluate script chunks to read class tables / Properties (inspector, hot reload, syntax check) |
| `Edit` | edit scene | no | `lua.exec` in edit mode |
| `Runtime` | running scene | yes | Play mode and the runtime player; **one per running scene, created at `OnRuntimeStart`, destroyed at `OnRuntimeStop`** |

All three bind the same API (one code path). Functions that need a running scene call
`RequireRunningScene(L)` which raises a Lua error such as `Physics.Raycast requires a running scene`.

---

## 4. The Lua state (`LuaContext`)

### 4.1 Creation sequence

```cpp
// Lua/LuaContext.h (sketch)
namespace Melaphyre {

	enum class LuaContextKind
	{
		Definitions = 0,
		Edit,
		Runtime
	};

	struct LuaContextSpecification
	{
		LuaContextKind Kind = LuaContextKind::Runtime;
		Scene* TargetScene = nullptr;                 // null for Definitions
		size_t MemoryLimit = 512ull * 1024 * 1024;   // bytes, 0 = unlimited (ProjectSettings Scripting.MemoryLimitMB)
		uint64_t InstructionBudget = 250'000'000;    // per top-level call, 0 = unlimited
		std::optional<int64_t> RandomSeed;           // nullopt: time-based seed, logged
		bool RecordApiCoverage = false;              // tests only
	};

	class LuaContext
	{
	public:
		static Result<Scope<LuaContext>> Create(const LuaContextSpecification& specification);
		~LuaContext();

		static LuaContext& From(lua_State* L);        // reads LUA_EXTRASPACE (any thread of this state)
		lua_State* GetState() const { return m_State.get(); }
		// ... ProtectedCall, LoadChunk, Execute, environments: see below
	private:
		struct StateCloser
		{
			void operator()(lua_State* L) const { lua_close(L); }
		};
	private:
		LuaContextSpecification m_Specification;
		LuaAllocator m_Allocator;                     // must outlive the state
		std::unique_ptr<lua_State, StateCloser> m_State; // declared before every sol2 member:
		Scope<sol::state_view> m_Lua;                  //   members are destroyed in reverse order,
		int m_SandboxRef = LUA_NOREF;                  //   so sol2 references die before lua_close
		int m_EntityCacheRef = LUA_NOREF;
		LuaBudget m_Budget;
	};

}
```

`Create` does, in order:

1. `lua_newstate(&LuaAllocator::Allocate, &m_Allocator)`; null → `Error("could not create a Lua state (out of memory)")`.
2. `*static_cast<LuaContext**>(lua_getextraspace(L)) = this;` — `lua_newthread` copies the main
   thread's extra space into every coroutine, so `LuaContext::From(L)` works on any thread of the
   state with one pointer read. [source: `lstate.c` `lua_newthread`]
3. `lua_atpanic(L, &LuaContext::OnPanic)` and `lua_setwarnf(L, &LuaContext::OnWarning, this)`. Neither
   allocates. `lua_newstate` sets no warning function (unlike `luaL_newstate`) [source: `lauxlib.c`];
   with ours, Lua `warn(...)` and errors in `__gc` finalizers ("error in __gc") reach the log.
4. Everything else runs inside **one** protected call (any allocation can raise `LUA_ERRMEM`):
   open libraries (4.3), sanitize them, build the Sandbox (4.4), create `sol::state_view`, register the
   API (section 14), create the weak entity cache, seed `math.random`, set the GC to generational
   (`lua_gc(L, LUA_GCGEN, 0, 0)`), arm the instruction hook (section 6).
5. Any failure returns an `Error` naming the step; the half-built state is destroyed correctly by the
   member order above.

`sol::state` is not used: its constructor calls `luaL_newstate` (no allocator), and
`sol::set_default_state` installs globals (`sol.🔩` error handler, `sol.☢☢` exception handler) and a
`thread_local` "current state" used by `sol::lua_value` [source: `state.hpp`, `state_handling.hpp`,
`lua_value.hpp`]. Never use `sol::lua_value` (its implicit state would dangle when another context is
destroyed).

### 4.2 Allocator and memory cap

```cpp
void* LuaAllocator::Allocate(void* userData, void* block, size_t oldSize, size_t newSize)
{
	auto& allocator = *static_cast<LuaAllocator*>(userData);
	const size_t currentSize = block ? oldSize : 0; // for new blocks oldSize is the object type tag
	if (newSize == 0)
	{
		allocator.m_Used -= currentSize;
		std::free(block);
		return nullptr;
	}
	// Only growth may fail: frees and shrinks never do (Lua raises on failed shrinks of prototypes).
	if (newSize > currentSize && allocator.m_Limit != 0 && allocator.m_Used - currentSize + newSize > allocator.m_Limit)
		return nullptr;
	void* result = std::realloc(block, newSize);
	if (!result)
		return nullptr;
	allocator.m_Used = allocator.m_Used - currentSize + newSize;
	allocator.m_Peak = std::max(allocator.m_Peak, allocator.m_Used);
	return result;
}
```

- When the allocator returns null, Lua runs an emergency full GC and retries once (`lmem.c`
  `tryagain`) before raising `LUA_ERRMEM`. [source]
- [verified] `pcall(string.rep, 'x', 64 * 1024 * 1024)` under a 4 MiB headroom cap returns
  `false, "not enough memory"`; the state stays usable; after `lua_close` the allocator balance is 0.
- The cap is per state; defaults 512 MiB (project setting `Scripting.MemoryLimitMB`, 0 = unlimited).
  Expose `GetMemoryUsed()`/`GetPeakMemory()` for the editor profiler and tests.
- Lua is never touched from other threads, so the counters are plain integers.

### 4.3 Standard libraries

Open exactly these, with `luaL_requiref(L, name, openf, 1)` then `lua_pop(L, 1)`:

| Library | Name argument | Kept functions |
|---------|---------------|----------------|
| base | `LUA_GNAME` (`"_G"`) | see Sandbox whitelist |
| coroutine | `LUA_COLIBNAME` | all (`create resume running status wrap yield isyieldable close`) |
| string | `LUA_STRLIBNAME` | all except `dump` (removed from the library table itself) |
| table | `LUA_TABLIBNAME` | all |
| math | `LUA_MATHLIBNAME` | all (5.4.9 without `LUA_COMPAT_MATHLIB`: no `pow`, `atan2`, …) |
| utf8 | `LUA_UTF8LIBNAME` | all |
| os | `LUA_OSLIBNAME` | `time`, `clock`, `date` only (everything else is deleted from the table) |

Not opened: `io`, `debug`, `package`. Do not use `sol::state_view::open_libraries`: it opens the base
library under the name `"base"`, and `luaL_requiref` publishes every library as a global with that
name, so `_G.base == _G` appears. [verified: opening with `LUA_GNAME` leaves no `base` global]

`math.random` is seeded by Lua from `time(NULL)` and the state address (`lmathlib.c` `randseed`)
[source]. After opening, the context calls `math.randomseed(seed)` with `RandomSeed` or a seed derived
from the high-resolution clock, and logs it at Info (`Lua random seed for scene 'Main': 1234`), so any
run can be reproduced (`play.start { "seed": 1234 }` or the project setting).

### 4.4 Sandbox and environments

Scripts must never reach the real globals table (`LUA_RIDX_GLOBALS`):

- sol2 stores each usertype's storage userdata **in the globals table** under `sol.<C++ type>.♻`
  (`usertype_storage.hpp`, `stack::get_field<true>` = `lua_getglobal`) [source]. [verified] A script
  that deletes those globals and collects garbage destroys the storage: every later use of the type
  fails (`attempt to index a sol.glm::vec<3,float,0> value`). No crash was observed, but bindings keep
  light-userdata pointers to that storage, so it is a memory-safety hazard by construction.
- Removed functions must stay unreachable.

Design:

1. **Real globals** = engine-only: sol2 internals, the API as registered, sanitized libraries.
2. **`Sandbox` table** (registry ref `m_SandboxRef`) built after binding: whitelisted base functions,
   the library tables (`string`, `table`, `math`, `utf8`, `coroutine`, `os`), every public API name.
   Nothing else. Entries are references to the same tables/userdata as in the real globals.
3. **One environment table per chunk** (each behaviour script, each module, each `lua.exec`
   console, each `load` without an explicit env):

```cpp
// Pushes a new environment whose reads fall through to the Sandbox and whose metatable is locked.
void LuaSandbox::PushNewEnvironment(lua_State* L, int sandboxRef)
{
	lua_createtable(L, 0, 8);                       // env
	lua_createtable(L, 0, 2);                       // metatable
	lua_rawgeti(L, LUA_REGISTRYINDEX, sandboxRef);
	lua_setfield(L, -2, "__index");
	lua_pushboolean(L, 0);
	lua_setfield(L, -2, "__metatable");             // getmetatable(_ENV) == false, setmetatable fails
	lua_setmetatable(L, -2);
	lua_pushvalue(L, -1);
	lua_setfield(L, -2, "_G");                      // _G is the script's own globals
}

// After luaL_loadbufferx: a main chunk has exactly one upvalue, _ENV.
lua_pushvalue(L, envIndex);
lua_setupvalue(L, chunkIndex, 1);
```

Base-library whitelist placed in `Sandbox`:

| Name | Source |
|------|--------|
| `assert error getmetatable ipairs next pairs pcall rawequal rawget rawlen rawset select setmetatable tonumber tostring type xpcall _VERSION` | Lua base library as is |
| `print` | engine: like `Debug.Log` (values joined with tabs, `luaL_tolstring` for `__tostring`), with the caller's file:line |
| `warn` | Lua's `warn`; our warning function logs at Warning and ignores `@on`/`@off` control messages |
| `load` | wrapper: mode forced to `"t"` (a `"b"` in the mode argument raises an error); when no `env` argument is given, the chunk gets a **new** environment (never the real globals) |
| `collectgarbage` | wrapper: only `"collect"` (default), `"count"`, `"step"`, `"isrunning"`; other options raise `collectgarbage option 'stop' is not allowed in scripts` |
| `require` | engine (section 7) |

Not present: `dofile`, `loadfile`, `string.dump`, `io`, `debug`, `package`, `os.execute/exit/getenv/remove/rename/setlocale/tmpname/difftime`.
Binary chunks are refused everywhere: every engine load uses mode `"t"`. [verified:
`luaL_loadbufferx(..., "t")` on `"\x1bLua"` → `attempt to load a binary chunk (mode is 't')`]

**Protecting engine tables.** Scripts share the library tables and API tables of their state.

- Namespace singletons (section 14.1) reject new keys and writes to read-only properties by
  construction. [verified]
- Every usertype gets a `static_new_index` guard so `Vec3.zero = 5` or `Vec3.MyHelper = f` raises
  `cannot assign 'MyHelper': engine types are read-only` instead of silently changing the type for every
  script. [verified] Without the guard, assignments to a usertype's table silently replace or shadow
  members for the whole state (`Vec3.Dot = function() return 5 end` affected every instance). [verified]
- All engine metatables carry `__metatable` (section 11.4), so `getmetatable` returns a name and
  `setmetatable` cannot replace them. [verified]
- Library tables (`math`, `string`, …) stay mutable (standard Lua behaviour). A script that
  monkey-patches them only breaks scripts of its own scene; C++ never calls them.

The sandbox's purpose is: no OS access, no native code, no binary chunks, no access to engine
internals, bounded CPU and memory. It is not a security boundary against hostile code sharing a state
with other scripts of the same project.

### 4.5 Teardown order

[verified] Closing a state while any sol2 object referencing it is alive (a `sol::state_view`, a
`sol::usertype<T>` returned by `new_usertype`, a `sol::table`, `sol::function`…) crashes with an access
violation when that object is destroyed later (its destructor calls `luaL_unref` on the closed state).
Destroying the sol2 objects first closes cleanly with allocator balance 0.

Rules:

1. `LuaContext` declares `m_State` (custom deleter calling `lua_close`) **before** every sol2-holding
   member; C++ destroys members in reverse declaration order.
2. No other object may hold sol2 references into a context. Classes outside `LuaContext` keep plain
   registry refs (`int`, `luaL_ref`/`luaL_unref`), released by their owner while the context is alive
   (`ScriptSystem::OnRuntimeStop` releases everything, then destroys the context).
3. Do not keep `sol::reference`s created from a **coroutine's** `lua_State*` beyond the call: the
   thread may be collected. Store callbacks as `sol::main_function`/`sol::main_object` (they use the
   main thread) or as registry refs. [source: `forward.hpp` `main_*` aliases, `reference.hpp`
   `main_thread`]

---

## 5. Calling Lua safely

### 5.1 Rules

1. **Every engine→Lua interaction runs inside a protected call** (`lua_pcall` or `lua_resume`). Outside
   one, only API functions that cannot raise are allowed: `lua_rawgeti`, `lua_rawget`, `lua_rawequal`,
   `lua_pushnumber`, `lua_pushinteger`, `lua_pushboolean`, `lua_pushlightuserdata`, `lua_pushvalue`,
   `lua_settop`, `lua_type`, `lua_toboolean`, `lua_tointegerx`, `lua_tonumberx`, `lua_checkstack`
   (returns 0 instead of raising). Anything that allocates (strings, tables, userdata) or can call a
   metamethod (`lua_getfield`, `lua_gettable`, `lua_tolstring` on a number) goes inside a protected C
   trampoline (`LuaContext::ProtectedInvoke`).
2. **Reading script-provided tables** (class tables, Properties, collision payloads returned by
   scripts) uses raw access (`lua_rawget`, `lua_next`) unless the read is itself inside a protected
   call; a script can set metatables whose `__index` raises.
3. **No `noexcept` on any bound function that can raise a Lua error or call back into Lua.** [verified]
   `luaL_error` inside a `noexcept` lambda bound with sol2 terminates the process (exit code 3); a
   wrong *argument* type before the call is fine (sol2 checks before calling).
4. **C++ exceptions inside bindings**: only `std::exception`-derived types; sol2's trampoline converts
   them into Lua errors with `what()` [verified: `throw std::runtime_error("boom from C++")` →
   `false, "boom from C++"`]. A non-`std::exception` throw passes through sol2 and is swallowed by
   Lua's `catch (...)` with status `-1` [source: `ldo.c`]; `ProtectedCall` maps any unknown status to
   `"native code raised an unknown exception"`. Engine code does not throw by contract, so this is a
   safety net.
5. **Never `catch (...)` around code that calls Lua.** Lua errors and yields are C++ exceptions of type
   `lua_longjmp*`; catching them breaks Lua. Catch `const std::exception&` only.
6. **Raising errors from bindings**: `ScriptRaise(L, "Entity '{}' was destroyed", name)` formats with
   fmt into a `std::string`, then `lua_pushlstring` + `lua_error`. With C++ Lua, the throw unwinds our
   frame and destroys the string. Do not use `luaL_error` with user text (it interprets `%`).

### 5.2 `ProtectedCall` and the message handler

```cpp
// Calls the function below `argumentCount` arguments on the stack under the message handler and the
// instruction budget. Returns true on success; on failure fills `error` and leaves the stack balanced.
bool LuaContext::ProtectedCall(int argumentCount, int resultCount, ScriptError& error)
{
	lua_State* L = GetState();
	const int base = lua_gettop(L) - argumentCount;    // index of the function
	lua_pushcfunction(L, &LuaErrorHandler::MessageHandler);
	lua_insert(L, base);
	LuaBudgetScope budget(m_Budget, L);                 // arms the budget only for the outermost call
	const int status = lua_pcall(L, argumentCount, resultCount, base);
	if (status == LUA_OK)
	{
		lua_remove(L, base);
		return true;
	}
	LuaErrorHandler::Collect(L, status, m_Budget, error); // reads the handler's result + captured location
	lua_settop(L, base - 1);
	return false;
}
```

`ProtectedInvoke(fn)` runs a C++ lambda inside a protected call (used for anything that allocates):

```cpp
template<typename Fn>
bool LuaContext::ProtectedInvoke(Fn&& fn, ScriptError& error)
{
	lua_State* L = GetState();
	lua_pushcfunction(L, [](lua_State* L) -> int {
		auto& callable = *static_cast<std::remove_reference_t<Fn>*>(lua_touserdata(L, 1));
		lua_remove(L, 1);
		std::string failure;
		try
		{
			return callable(L);                      // returns the number of results it pushed
		}
		catch (const std::exception& exception)      // sol2 registration can throw sol::error
		{
			failure = exception.what();
		}
		lua_pushlstring(L, failure.data(), failure.size());
		return lua_error(L);                         // outside the handler, like sol2's trampoline
	});
	lua_pushlightuserdata(L, &fn);
	return ProtectedCall(1, LUA_MULTRET, error);
}
```

Message handler (runs at the error point, before the stack unwinds):

1. Message: string → as is; otherwise `__tostring` via `luaL_callmeta`; otherwise
   `(error object is a <type> value)` (same policy as `lua.c`'s `msghandler`).
2. Location: walk `lua_getstack(L, level, &ar)` from level 1, `lua_getinfo(L, "Sln", &ar)`; the first
   frame with `ar.currentline > 0` gives `File` (= `ar.source` without the leading `@`, full length) and
   `Line`. If the message starts with `<ar.short_src>:<line>: ` of some Lua frame on the stack (errors
   raised with `error(msg, 2)` point at the caller), that frame wins.
3. Traceback: our own, same layout as `luaL_traceback` but with full chunk names (`ar.source`), at most
   the first 10 and last 11 frames (Lua's `LEVELS1`/`LEVELS2`).
4. The handler stores File/Line/Traceback in the context's pending-error slot and returns the
   message string; `Collect` combines them.

Status handling in `Collect`:

| Status | Meaning | Message |
|--------|---------|---------|
| `LUA_ERRRUN` | runtime error | from handler |
| `LUA_ERRMEM` | allocation failed; **the handler is not called** | `not enough memory` (no location: use the context of the call) |
| `LUA_ERRERR` | the handler itself failed (for example a throwing `__tostring` on the error object) | `error while handling a script error` |
| any other (`-1`) | foreign C++ exception (5.1 rule 4) | `native code raised an unknown exception` |

### 5.3 `ScriptError` and file:line

```cpp
// ScriptError.h
struct ScriptError
{
	std::string Message;     // without the "file:line:" prefix
	std::string File;        // project-relative path, e.g. "Assets/Scripts/Player.lua"; empty if unknown
	int Line = 0;
	std::string Traceback;   // multi-line, full paths
	std::string Context;     // "Player:OnUpdate on entity 'Hero' (1795385630925148461)"
};
```

- Chunk names are `"@" + project-relative path with forward slashes` (`@Assets/Scripts/Player.lua`).
  sol2's `load` uses a non-empty chunk name verbatim. [source: `stack.hpp` `make_chunk_name`]
- [verified] Lua's own messages abbreviate long names to `LUA_IDSIZE` (60):
  `@Assets/Scripts/Enemies/Bosses/FinalBoss/FinalBossPhaseTwoController.lua` became
  `...Enemies/Bosses/FinalBoss/FinalBossPhaseTwoController.lua:2: attempt to index a nil value (upvalue 't')`,
  while `lua_getinfo(..., "S")` returned the full `source`. Hence the handler's structured location;
  the console uses `File`/`Line`, never the message prefix. `Message` is stored with the prefix
  stripped when it matched.
- Logging: `MP_CORE_ERROR` with `{Context}: {File}:{Line}: {Message}` plus the traceback, through
  spdlog's `source_loc` so `LogBuffer` can keep `SourceFile`/`SourceLine` for click-to-open (section 26).
- sol2 argument errors name C++ signatures (`bad argument into 'float(const glm::vec<3,float,0>&, …)'`)
  [verified]. `LuaErrorHandler` replaces known demangled names with Lua names using the map recorded at
  registration (`sol::detail::demangle<T>()` → `"Vec3"`); cosmetic, but it makes messages readable for
  script authors.

### 5.4 Panic

`OnPanic` runs only for an error outside any protected call — an engine bug by rule 5.1/1. It logs
`MP_CORE_CRITICAL("unprotected Lua error: …")`, marks the context `Faulted` and throws `LuaPanic`
(derived from `std::exception`). Every public `LuaContext`/`ScriptSystem` entry that could reach Lua
outside a protected call catches `LuaPanic` at its boundary, stops script execution for that scene and
reports it once. Returning from the panic function would `abort()`. [source: `ldo.c` `luaD_throw`]
A test asserts that no test ever reaches the panic handler.

---

## 6. Runaway protection

### 6.1 Instruction budget

```cpp
void LuaBudget::Hook(lua_State* L, lua_Debug*)
{
	LuaBudget& budget = LuaContext::From(L).GetBudget();
	if (!budget.m_Exceeded)
	{
		budget.m_Remaining -= budget.m_Interval;
		if (budget.m_Remaining > 0)
		{
			if (lua_gethookcount(L) != budget.m_Interval)   // thread escalated in an earlier call
				lua_sethook(L, &LuaBudget::Hook, LUA_MASKCOUNT, budget.m_Interval);
			return;
		}
		budget.m_Exceeded = true;
	}
	// Fire on every instruction from now on: a script that catches this error with pcall is stopped
	// at the first instruction it executes outside that pcall.
	lua_sethook(L, &LuaBudget::Hook, LUA_MASKCOUNT, 1);
	ScriptRaise(L, "script exceeded its instruction budget ({} instructions); possible infinite loop", budget.m_Limit);
}
```

- `LuaBudgetScope` arms the budget (`m_Remaining = m_Limit`, `m_Exceeded = false`) only when entering
  the **outermost** engine→Lua call; nested calls (Lua → C++ → Lua, e.g. `SendMessage`) share it.
- Hooks are per thread; `lua_newthread` copies the creating thread's hook [source: `lstate.c`], so
  coroutines inherit it; the "re-arm" branch heals threads left at count 1.
- [verified] `while true do pcall(function() while true do end end) end` is stopped with
  `script exceeded its instruction budget` (status `LUA_ERRRUN`) when the hook escalates to count 1.
  Without escalation the inner `pcall` would swallow the error forever.
- Interval 10 000 instructions (one C call per 10 000 VM instructions: negligible). Defaults:
  Runtime/Edit 250 million instructions per top-level call (≈ 1 s of pure Lua), Definitions 10 million;
  project setting `Scripting.InstructionBudget` (0 = unlimited); tests use small budgets.
- The count hook only runs during Lua instructions, never inside C functions; long C operations are
  bounded by the memory cap (`string.rep`) or are engine code.

### 6.2 Other limits

- Lua stack: `LUAI_MAXSTACK` = 1 000 000 slots → `stack overflow` error. [source]
- C call depth: `LUAI_MAXCCALLS` = 200 → `C stack overflow` error for recursion through C functions
  (bindings that call Lua: `SendMessage`, `Plugins.Call`, component methods that run scripts).
  [unverified] Each level costs several KiB of native stack in Debug builds (Lua VM + sol2 frames); on
  Windows the default main-thread stack is 1 MiB. Link executables with an 8 MiB main stack on Windows
  (`/STACK:8388608`; Linux/macOS main threads default to 8 MiB) and keep the deep-recursion test in
  section 25, which must end in a Lua error, not a crash. If it fails, lower `LUAI_MAXCCALLS` in
  `LuaUserConfig.h` (it is guarded by `#if !defined`). [source: `llimits.h`]

---

## 7. `require`

Implemented as a C function in `LuaModuleLoader`; Lua's `package` library is not opened.

Why not `package.searchers`: Lua's `require` returns `package.loaded[name]` first, and `package.loaded`
is the registry's `_LOADED` table, which contains `_G` (the **real** globals) and every library. A
script calling `require("_G")` would escape the sandbox. [source: `loadlib.c`, `linit.c`]

Algorithm (`require(name)`):

1. `name` must match `^[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)*$` (no `..`, `/`, `\`, drive
   letters). Otherwise: `require: invalid module name '…'`.
2. Module cache (registry table, keyed by canonical name): hit → return it.
3. Loading set: if `name` is being loaded → `require: circular dependency Scripts.A -> Scripts.B -> Scripts.A`.
4. Candidates: `Assets/<a>/<b>.lua`, then `Assets/<a>/<b>/init.lua`. Resolution goes through the asset
   registry (editor: `EditorAssetManager`; runtime: `RuntimeAssetManager` and `AssetRegistry.yaml`), not
   `fopen`, so exported games work. Matching is **case-exact** against the registered path on every OS;
   a case-insensitive match produces `module 'scripts.utils' not found; did you mean 'Scripts.Utils'?`
   (Windows would otherwise accept a name that fails on Linux).
5. Read the bytes, strip a UTF-8 BOM (`EF BB BF`; `luaL_loadbufferx` does not skip it, unlike
   `luaL_loadfilex`), `luaL_loadbufferx(L, data, size, "@Assets/…", "t")`, give it a **new environment**
   (4.4), `lua_call(L, 0, 1)` with the module name as argument — inside the caller's protected call, so
   errors carry the full traceback through the requiring script.
6. Store the result (`true` if the module returned nothing); record the dependency edge
   requiring-chunk → module for hot reload (section 17).
7. Not found: `module 'Scripts.Utils' not found (looked for Assets/Scripts/Utils.lua, Assets/Scripts/Utils/init.lua)`.

---

## 8. Behaviour scripts

### 8.1 Loading a class

`ScriptClass::Load(LuaContext&, const LuaScript& asset)` (inside one protected invoke):

1. Load the chunk (`@Assets/…`, mode `"t"`, BOM stripped), new environment, set `_ENV`.
2. Set the context's *loading definitions* flag, call the chunk with budget `Definitions`, clear the
   flag. While the flag is set, scene-dependent functions (`Scene.*`, `Physics.*`, entity methods,
   `Audio.PlayOneShot`, …) raise `Scene.CreateEntity cannot be called while Assets/Scripts/Player.lua is
   being loaded; call it from OnCreate or later`. Namespaces themselves stay readable, so the common
   `local Physics = Physics` caching idiom works, and the rule is identical in Definitions, Edit and
   Runtime contexts.
3. The chunk must return a table → otherwise `Assets/Scripts/Player.lua must return a behaviour table (got nil)`.
4. For each lifecycle name (`OnCreate OnStart OnUpdate OnFixedUpdate OnLateUpdate OnEnable OnDisable
   OnDestroy OnCollisionEnter OnCollisionStay OnCollisionExit OnTriggerEnter OnTriggerExit`):
   `lua_getfield(L, classIndex, name)` (honours inheritance through the class's own metatable);
   nil → not implemented; function → `luaL_ref` it and set the bit in `MethodMask`; anything else →
   `Player.OnUpdate must be a function (got number)`. Methods are cached at load: replacing
   `Player.OnUpdate` at runtime does not change dispatch (documented).
5. Validate names: a class must not define `StartCoroutine StopCoroutine StopAllCoroutines IsEnabled
   SetEnabled` (they would be shadowed by engine methods); error names the script.
6. Parse `Properties` (section 9) → `ScriptPropertySchema`.
7. Build the per-class engine tables (8.2) and keep registry refs: class table, `Methods` table,
   instance metatable.

Class name = script file stem (`Player` for `Assets/Scripts/Player.lua`); it is used by
`entity:GetScript("Player")`, error contexts and `__name`. Two scripts with the same stem in different
folders: `GetScript` also accepts the asset path; the stem lookup returns the first by asset path order
and logs a one-time warning about the ambiguity.

A class failing to load is logged once per class (not per instance); its entries get no instances.

### 8.2 Instances

```
instance (plain table)            -- self
  entity    = <Entity>            -- rawset before OnCreate
  transform = <Transform proxy>
  speed = 5, target = <Entity>…   -- property values (section 9.3)
  metatable: InstanceMeta  { __index = BehaviourMethods, __name = "Player" }

BehaviourMethods (per class)      -- engine methods, then the class
  StartCoroutine, StopCoroutine, StopAllCoroutines, IsEnabled, SetEnabled
  metatable: { __index = Class }
```

- Lookups of class methods cost two table hops inside the VM (`__index` tables are handled without a C
  call). A function `__index` would cost a C call on every `self:Foo()`; do not use one.
- The engine never modifies the user's class table or its metatable (user inheritance keeps working:
  `setmetatable(Player, { __index = Base })`).
- `self.enabled` is not provided as a field: plain tables cannot intercept writes without a slow
  `__newindex`. Use `self:IsEnabled()` / `self:SetEnabled(false)`; `SetEnabled` updates
  `ScriptComponent.Scripts[i].Enabled` and calls `OnDisable`/`OnEnable` immediately (Unity semantics).
- Reserved instance keys (properties may not use them): `entity`, `transform`, the five method names.
- Every property value is pushed fresh per instance (vectors and arrays are copied), so instances never
  share mutable userdata or tables.
- Top-level `local`s of a script are shared by all its instances (they are upvalues of the class's
  functions) — document as "statics".

### 8.3 Lifecycle and update order

Matches Architecture §4.5 "Update order":

| When | Calls (only for instances whose class implements the method — `MethodMask`) |
|------|-------------------------------------------------------------------------------|
| Instance creation (scene start in hierarchy order; `Instantiate`, `AddScript`, `AddComponent("Script")`, entity first becoming active) | `OnCreate`; then `OnEnable` if the entry is enabled and the entity active in hierarchy |
| Frame step 2 (pending starts) | `OnStart` for instances created before this frame that are enabled and not yet started |
| Fixed loop, each step | `OnFixedUpdate(dt)` → physics step → collision/trigger callbacks (section 16) |
| Step 4 | `OnUpdate(dt)`, then coroutine resumption (section 15) |
| Step 5 | `OnLateUpdate(dt)` |
| Entity deactivated / entry disabled | `OnDisable` immediately |
| Entity destroyed (end of frame), script removed, runtime stop | `OnDisable` (if enabled), then `OnDestroy` |

- Instances on entities inactive at scene start are created when the entity first becomes active.
- Runtime stop: `OnDisable`/`OnDestroy` in reverse creation order, then the context is destroyed.
- `dt` is the engine's (scaled) timestep; `OnFixedUpdate` gets the fixed timestep.
- Paused: no dispatch. `Step(n)`: n full frames.
- Order between instances: creation order (scene start: hierarchy order as serialized, then component
  order within `ScriptComponent.Scripts`). Deterministic by construction.

### 8.4 Dispatch implementation

```cpp
void ScriptSystem::Dispatch(LifecycleMethod method, float deltaTime)
{
	MP_PROFILE_FUNCTION();

	lua_State* L = m_Context->GetState();
	const size_t count = m_Instances.size();             // instances created during dispatch wait for the next phase
	for (size_t i = 0; i < count; ++i)
	{
		ScriptInstance& instance = m_Instances[i];
		if (!instance.CanReceive(method))                  // faulted, disabled, inactive, pending destroy, not started, no method
			continue;
		if (!lua_checkstack(L, 4))
			return FaultContext("Lua stack exhausted");
		lua_rawgeti(L, LUA_REGISTRYINDEX, instance.Class->GetMethodRef(method));
		lua_rawgeti(L, LUA_REGISTRYINDEX, instance.SelfRef);
		lua_pushnumber(L, deltaTime);
		ScriptError error;
		if (!m_Context->ProtectedCall(2, 0, error))
			Fault(m_Instances[i], method, std::move(error)); // re-index: dispatch may have appended instances
	}
}
```

- No allocation in this path: registry refs and numbers only (safe even at the memory cap).
- `m_Instances` is a `std::vector<ScriptInstance>` in creation order; removal marks instances dead and
  compacts after the frame (never during dispatch). Hold indices, not references, across calls that can
  run scripts (the vector may reallocate when a script instantiates).
- Lifecycle calls that need arguments built in Lua (collision tables) run through `ProtectedInvoke`
  (build the table, then `lua_call` the method inside the same protected call).

### 8.5 Faulting

Any error raised by code running on behalf of an instance — lifecycle methods, coroutines started by it,
its `WaitUntil` predicates, collision callbacks, `SendMessage` targets — **faults** that instance:
it receives no further callbacks of any kind (no `OnDisable`/`OnDestroy` either), its coroutines are
stopped, and the error is logged once with `Context`. The serialized `Enabled` flag is not changed. The
inspector shows the fault during Play; it clears when Play stops. Other instances are unaffected.

Errors in `lua.exec` code and in `Plugins.Call` callees are returned to the caller instead.

### 8.6 Re-entrancy and structural changes

- Scripts can create entities, add scripts, destroy entities and load scenes while another script runs.
  New instances run `OnCreate`/`OnEnable` synchronously (nested call; shared budget); they join
  `OnStart` at the next frame and other phases from the next phase.
- `entity:Destroy()` defers destruction to the end of the frame (Scene rule); the entity's instances stop
  receiving callbacks immediately (requires `Scene::IsPendingDestroy`, section 26), and get
  `OnDisable`/`OnDestroy` when the entity is actually destroyed.
- `Scene.Load` is deferred to the end of the frame; the runtime context is destroyed only at that safe
  point, never inside a Lua call.

---

## 9. Properties

### 9.1 Declaration grammar

```lua
Player.Properties = {
	speed = 5.0,                                                    -- Float (numbers are always Float)
	lives = { type = "Int", default = 3, min = 0, max = 9 },
	jumpImpulse = { default = 6.5, min = 0, max = 20, step = 0.5, tooltip = "Upward impulse" },
	target = { type = "Entity" },                                   -- nil by default
	tint = Color(1, 0.5, 0, 1),                                     -- Color (Color4)
	glow = { type = "Color3", default = Color(1, 1, 1) },
	state = { type = "Enum", values = { "Idle", "Patrol", "Chase" }, default = "Idle" },
	waypoints = { type = "Array", elementType = "Vec3" },           -- default {}
	bullet = { type = "Prefab" },                                   -- asset reference (any AssetType name)
	label = { default = "Hero", displayName = "Display Name", category = "UI", order = 1 },
}
```

| Short form value | Type |
|------------------|------|
| boolean | `Bool` |
| number (integer or float) | `Float` (use the long form for `Int`) |
| string | `String` |
| `Vec2`/`Vec3`/`Vec4`/`Quat` value | same |
| `Color` value | `Color4` |

Long form keys: `type`, `default`, `min`, `max`, `step`, `tooltip`, `displayName`, `category`, `order`,
`hidden`, `readOnly`, `values` (Enum), `elementType` (Array), `assetType` (with `type = "Asset"`).
`type` values: `Bool Int Float String Vec2 Vec3 Vec4 Quat Color Color3 Entity Enum Array Asset` or any
`AssetType` name (`Prefab Material Texture2D AudioClip StaticMesh Scene Model EnvironmentMap Font LuaScript`)
as a shorthand for `Asset`. If `type` is missing it is inferred from `default`; if both are missing →
error.

Validation errors name the script and property and make the class fail to load
(`Assets/Scripts/Player.lua: property 'lives': min (5) is greater than max (3)`): invalid identifier,
reserved name (8.2), lifecycle name, unknown long-form key (warning only), type/default mismatch,
`min > max`, Enum default not in `values`, nested arrays, arrays of Enum/Asset without element info.

### 9.2 Schema

```cpp
struct ScriptPropertyInfo
{
	std::string Name;                 // camelCase, as written
	std::string DisplayName;          // "Jump Impulse" (camelCase split) unless displayName is given
	FieldType Type;                   // reflection FieldType
	FieldType ElementType = FieldType::None;
	Value Default;
	std::optional<double> Min, Max, Step;
	std::string Tooltip, Category;
	std::vector<std::string> EnumNames;
	AssetType AssetFilter = AssetType::None;
	bool Hidden = false, ReadOnly = false;
	int Order = 0;
};

struct ScriptPropertySchema
{
	std::vector<ScriptPropertyInfo> Properties; // sorted by (Order, Name)
};
```

**Order.** A Lua table does not keep declaration order, and with the default hash seed `pairs` order
even changes between runs [verified]. The inspector order is `(order, name)`: explicit `order` first,
then alphabetical. Deterministic, diff-friendly and documented; scanning the source text for
declaration order was rejected as fragile.

Parsing runs inside the class load's protected call, reads the `Properties` table with `lua_next` (raw),
and converts defaults with `LuaValue::ToValue` (section 10). The schema produces "virtual `FieldInfo`s"
(same metadata as reflection fields) so the inspector's generic field drawers render script properties.

### 9.3 Overrides (`ScriptComponent`)

`ScriptComponent.Scripts[i].Properties` (a `Value::Map`) stores only values set by the user; missing
names use the script default, so changing a default in code updates every entity that never overrode
it. Applying overrides at instance creation:

| Stored value | Schema type | Result |
|--------------|-------------|--------|
| same type | — | used |
| `Int` | `Float` | converted |
| `Float` with integral value | `Int` | converted |
| `Color3` ↔ `Color4` | — | alpha dropped / alpha = 1 |
| `Enum` index or name | `Enum` | resolved against `values` |
| other mismatch | — | warning (`Player on 'Hero': property 'speed' is a String in the scene but Float in the script; using the default`), default used |
| name not in schema | — | kept in the map (data is never deleted automatically), warning once, ignored |

Entity values are UUIDs (prefab instantiation remaps them inside the map, section 26). Asset values are
handles. `ScriptPropertySchema::ApplyOverride(ScriptEntry&, name, const Value&) -> Result<void>` is the
single validation path for the inspector command, RPC and `Entity:AddScript(path, properties)`.

### 9.4 Inspector and live values

- Edit mode: the custom `ScriptComponent` drawer asks `ScriptDefinitionCache` for the schema; unknown or
  mismatched stored values are listed separately with a remove button; script load errors are shown
  with file:line.
- Play mode: the drawer shows the instance's live values (`ScriptSystem::GetInstanceProperty(entity,
  scriptIndex, name) -> std::optional<Value>` reads `rawget(self, name)`) and edits write into the
  instance (`SetInstanceProperty`), not into component data (which Play discards).

---

## 10. Value ↔ Lua

`LuaValue::Push(lua_State*, const Value&)` and `LuaValue::ToValue(lua_State*, int index, FieldType
expected) -> Result<Value>` (raw access only; inside protected calls).

| `Value` | Lua | Notes |
|---------|-----|-------|
| `None` | `nil` | |
| `Bool` | boolean | |
| `Int` (int64) | integer | Lua float with an integral value accepted when converting to Int |
| `Float` (double) | number | integers accepted |
| `String` | string | must be valid UTF-8 when converting to `Value` (`Value` feeds YAML/JSON); error names the property |
| `Vec2/Vec3/Vec4/Quat` | `Vec2/Vec3/Vec4/Quat` userdata (copy) | |
| `Color3`, `Color4` | `Color` userdata | Color3 pushes alpha 1 and drops alpha on the way back |
| `Enum` (int64 + type) | string name (`"Point"`) | writes accept the name (exact case) or the integer |
| `Entity` (UUID) | interned `Entity` userdata, `nil` if not found or 0 | |
| `Asset` (handle + type) | `Material` userdata for materials, else `Asset` userdata, `nil` for 0 | writes also accept a path string (`"Assets/Materials/Red.mat"`) |
| `Array` | new sequence table (1-based) | elements converted with the element type |
| `Map` | new table with string keys | Lua → Map sorts keys (deterministic) |

**64-bit IDs.** [verified] Pushing a `uint64_t` above `INT64_MAX` through sol2 raises
`integer value will be misrepresented in lua` (`SOL_SAFE_NUMERICS` precision check); with checks off it
would silently become an inexact float. UUIDs are random 64-bit values, so half of them would fail.
**Entity and asset IDs are strings in Lua** (decimal, as in the YAML files): `entity.id`,
`Scene.GetEntityByID("1795385630925148461")`, `asset.id`. Never bind a function returning `UUID`,
`uint64_t` or `size_t` directly.

---

## 11. Math types

### 11.1 Types

| Lua | C++ | Fields | Constructor |
|-----|-----|--------|-------------|
| `Vec2`, `Vec3`, `Vec4` | `glm::vec2/3/4` | `x y (z w)` | `Vec3()` = 0, `Vec3(s)`, `Vec3(x, y, z)` |
| `Quat` | `glm::quat` | `x y z w` | `Quat()` = identity, `Quat(x, y, z, w)` |
| `Color` | `ScriptColor { float r, g, b, a; }` (distinct C++ type; sol2 maps types 1:1, so it cannot reuse `glm::vec4`) | `r g b a` | `Color()` = (0,0,0,1), `Color(r, g, b, a = 1)` |

- **glm quaternion argument order** [source: `glm/detail/type_quat.hpp`]: storage is `x, y, z, w`, but the
  constructor is `qua(w, x, y, z)` unless `GLM_FORCE_QUAT_DATA_XYZW` is defined. The Lua factory must
  call `glm::quat(w, x, y, z)` (or `glm::quat::wxyz`). A test pins `Quat(1, 2, 3, 4).w == 4`.
- Binding glm members directly (`&glm::vec3::x`, members of anonymous unions) works. [verified]
- Values are `float`: `Vec3(0.1, 0, 0).x` is `0.10000000149012` [verified]. Document (Unity has the same).
- Vector-valued properties return **copies**: `self.transform.translation.x = 5` changes a temporary and
  has no effect (Unity rejects this at compile time; Lua cannot). Assign the whole vector. This goes in
  the "gotchas" part of `Docs/ScriptingAPI.md`.

### 11.2 Binding pattern

```cpp
// Bindings/MathBindings.cpp (sketch; the binder also records metadata, section 18)
auto vec3 = lua.new_usertype<glm::vec3>("Vec3",
	sol::call_constructor, sol::factories(
		[]() { return glm::vec3(0.0f); },
		[](float s) { return glm::vec3(s); },
		[](float x, float y, float z) { return glm::vec3(x, y, z); }),
	"x", &glm::vec3::x, "y", &glm::vec3::y, "z", &glm::vec3::z,
	"magnitude", sol::readonly_property([](const glm::vec3& v) { return glm::length(v); }),
	sol::meta_function::addition, [](const glm::vec3& a, const glm::vec3& b) { return a + b; },
	sol::meta_function::multiplication, sol::overload(
		[](const glm::vec3& a, float s) { return a * s; },
		[](float s, const glm::vec3& a) { return s * a; },
		[](const glm::vec3& a, const glm::vec3& b) { return a * b; }),
	sol::meta_function::to_string, &Vec3ToString,
	"Dot", [](const glm::vec3& a, const glm::vec3& b) { return glm::dot(a, b); });
vec3["zero"] = sol::property([]() { return glm::vec3(0.0f); });     // fresh copy on every read
vec3[sol::meta_function::static_new_index] = &RaiseReadOnlyType;     // Vec3.anything = … → error
```

[verified] behaviours of this exact pattern:

- `Vec3(1, 2, 3)`, `2 * a`, `a * 2`, `a * b`, `a + b`, `tostring(a)`, `Vec3.Dot`, `a.magnitude`, `==`
  (sol2 adds `__eq` automatically when `operator==` exists) all work.
- **`sol::var(value)` is a shared mutable object**: `local z = Vec3.zero; z.x = 5` changed `Vec3.zero`
  for everyone. Use `sol::property([]{ return value; })` for constants (returned a fresh copy).
- With `call_constructor` + factories no automagic `Vec3.new` is added.
- Writing an unknown key on an instance (`v.w = 1`) raises
  `cannot set (new_index) into this object`.
- `pairs(v)` raises a container error (sol2 adds `__pairs` automagically to every usertype). Disable the
  automagic enrollments we do not want so errors are standard Lua ones:
  `sol::automagic_enrollments enrollments; enrollments.pairs_operator = false; enrollments.length_operator = false; enrollments.call_operator = false;`
  passed as the second argument of `new_usertype<T>(name, enrollments)`, then add members with `set`.
  [source: `types.hpp` `automagic_enrollments`, `table_core.hpp` overloads]
- Calling a method without `self` (`a.Dot()` instead of `a:Dot()` / `Vec3.Dot(a, b)`) is a Lua error,
  not a crash (`SOL_SAFE_USERTYPE`).

### 11.3 Surface

| Type | Statics (read-only properties, fresh copies) | Static functions | Instance |
|------|---------------------------------------------|------------------|----------|
| `Vec2` | `zero one up down left right` | `Dot Distance Lerp Min Max Angle` | `x y magnitude sqrMagnitude normalized`, `+ - * / unary- == tostring` |
| `Vec3` | `zero one up(0,1,0) down left(-1,0,0) right forward(0,0,-1) back(0,0,1)` | `Dot Cross Distance Lerp Min Max Angle Project Reflect MoveTowards` | `x y z magnitude sqrMagnitude normalized`, operators as Vec2 |
| `Vec4` | `zero one` | `Dot Lerp Min Max` | `x y z w magnitude normalized`, operators |
| `Quat` | `identity` | `FromEuler(degrees: Vec3)` (Math module's `EulerDegreesToQuat`), `AngleAxis(degrees, axis)`, `LookRotation(forward, up?)`, `Slerp Lerp Inverse Angle Dot` | `x y z w eulerAngles normalized`, `q * q`, `q * v` (rotate), `== tostring` |
| `Color` | `white black red green blue yellow cyan magenta gray clear` | `Lerp` | `r g b a`, `+ - *` (scalar and component-wise), `== tostring` |
| `Mathf` (namespace) | `pi infinity epsilon deg2Rad rad2Deg` | `Abs Sign Clamp Clamp01 Lerp LerpUnclamped InverseLerp LerpAngle MoveTowards SmoothStep Approximately Repeat PingPong Floor Ceil Round Min Max Sqrt Pow Sin Cos Tan Asin Acos Atan Atan2 Exp Log` | — |

`Vec3.forward` is `(0,0,-1)` (Architecture §4.3: −Z forward). Angles are degrees in the API. Mathf
constants are properties and therefore camelCase (AGENTS.md naming rule).

### 11.4 Locking metatables

After registering a usertype, set `__metatable` on its six metatables so `getmetatable(v)` returns the
type name and `setmetatable` fails:

```cpp
template<typename T>
void LockMetatables(lua_State* L, const char* luaName)
{
	for (const std::string* registryName : {
			 &sol::usertype_traits<T>::metatable(), &sol::usertype_traits<const T>::metatable(),
			 &sol::usertype_traits<T*>::metatable(), &sol::usertype_traits<T const*>::metatable(),
			 &sol::usertype_traits<sol::d::u<T>>::metatable() })
	{
		if (luaL_getmetatable(L, registryName->c_str()) == LUA_TTABLE)
		{
			lua_pushstring(L, luaName);
			lua_setfield(L, -2, "__metatable");
		}
		lua_pop(L, 1);
	}
	// plus the metatable of the named type table (lua_getmetatable on the global usertype table)
}
```

[verified] `getmetatable(Vec3(1,2,3))` → `"Vec3"`. Setting `__metatable` through `usertype[...] = "Vec3"`
does **not** compile in sol2 3.5.0 (the storage treats values as callables). Our C-API metatables
(component proxies, environments) set `__metatable` when created.

---

## 12. Entity

C++ payload: `struct ScriptEntity { entt::entity Handle; };` bound as sol2 usertype `Entity` (no
constructor; entities come from the API). The scene is the context's scene (one scene per context), so
it is not stored per entity.

**Interning.** All bindings return entities through `PushEntity`, never by value, so one live entity has
one userdata: `rawequal`, `==` and use as table keys work.

```cpp
void PushEntity(lua_State* L, entt::entity handle)
{
	if (handle == entt::null)
		return lua_pushnil(L);
	const auto key = static_cast<lua_Integer>(entt::to_integral(handle)); // index + version: unique per incarnation
	lua_rawgeti(L, LUA_REGISTRYINDEX, LuaContext::From(L).GetEntityCacheRef()); // weak-valued (__mode = "v")
	if (lua_rawgeti(L, -1, key) != LUA_TNIL)
	{
		lua_remove(L, -2);
		return;
	}
	lua_pop(L, 1);
	sol::stack::push(L, ScriptEntity { handle });
	lua_pushvalue(L, -1);
	lua_rawseti(L, -3, key);
	lua_remove(L, -2);
}
```

Functions returning entities therefore take `sol::this_state` and return `sol::object`/`int` built with
`PushEntity`. `__eq` compares handles (also correct for values that escaped the cache).

**Destruction detection.** Every member except `isValid` resolves the handle with
`scene.IsValid(handle)` (EnTT version check: a recycled slot has a new version) and raises
`attempt to use destroyed entity (id 1795385630925148461, was 'Crate')` otherwise (the name comes from a
small "last known name" map kept for destroyed entities until the end of the scene).

Surface: `id` (string), `name` (rw), `tag` (rw), `layer` (rw, 0–31), `active` (rw, activeSelf),
`activeInHierarchy` (ro), `parent` (rw, `nil` = root; `SetParent(parent, keepWorldTransform = true)`),
`GetChildren()` (new array), `transform` (ro proxy), `isValid` (ro), `GetComponent(name)`,
`AddComponent(name)`, `HasComponent(name)`, `RemoveComponent(name)`, `GetScript(nameOrPath)`
(instance table or nil), `AddScript(pathOrAsset, properties?)`, `SendMessage(method, ...)`,
`Destroy(delay = 0)`, `__tostring` → `Entity('Crate', 1795…)`.

`SendMessage` calls `method` on every enabled, non-faulted instance of the entity in component order,
each in its own protected call (errors fault the target, not the sender), and ignores instances without
the method.

---

## 13. Component proxies

One generic mechanism for every reflected component (Reflection first, Architecture §4.4).

### 13.1 Data

```cpp
struct ComponentProxy          // full userdata, 8 bytes
{
	entt::entity Handle;
	uint32_t ComponentIndex;   // index of the ComponentInfo in ComponentRegistry (stable for the process)
};
```

Per component type, at bind time (from `ComponentRegistry`, skipping `Internal` components):

- a metatable `Melaphyre.Component.<Name>` with `__index`, `__newindex` (C closures), `__eq`,
  `__tostring` (`Rigidbody(entity 'Crate')`), `__name` (Lua uses it in error messages: `attempt to index
  a Rigidbody value`), `__metatable = "<Name>"`, `__pairs` (iterates field names and current values, for
  debugging);
- a **member table** (Lua table, upvalue 1 of both closures): camelCase name → integer
  `fieldIndex` (fields), `-(propertyIndex + 1)` (computed properties), or the method's C closure.

### 13.2 Access

```cpp
int ComponentProxyIndex(lua_State* L)    // upvalue 1: member table, upvalue 2: this metatable
{
	if (!lua_getmetatable(L, 1) || !lua_rawequal(L, -1, lua_upvalueindex(2)))
		return ScriptRaise(L, "invalid component proxy");
	lua_pop(L, 1);
	const auto& proxy = *static_cast<const ComponentProxy*>(lua_touserdata(L, 1));
	lua_pushvalue(L, 2);
	switch (lua_rawget(L, lua_upvalueindex(1)))
	{
		case LUA_TFUNCTION:
			return 1;                                          // method: called with ':' → self = proxy
		case LUA_TNUMBER:
			break;
		default:
			return RaiseUnknownMember(L, proxy, 2);            // "Rigidbody has no member 'masss' (did you mean 'mass'?)"
	}
	const auto memberIndex = lua_tointeger(L, -1);
	const ComponentInfo& info = ComponentRegistry::GetByIndex(proxy.ComponentIndex);
	void* component = ResolveComponentOrRaise(L, proxy, info); // destroyed entity / removed component → Lua error
	RecordCoverage(L, proxy.ComponentIndex, memberIndex, Access::Get);
	return PushMember(L, info, memberIndex, component, proxy.Handle);
}
```

- Name → member is one raw lookup of an interned string in a Lua table; no `std::string` is built. The
  `ComponentInfo` is found by index (no hashing).
- The component pointer is re-resolved on **every** access (EnTT pools move when components are added;
  caching pointers across calls is unsafe). Cost: one sparse-set lookup.
- Field reads/writes go through the reflection getter/setter, with a fast path for scalar/vector
  member fields when `FieldInfo` exposes a byte offset (section 26), avoiding a `Value` round trip.
- Writes go through the **same** reflection set path the editor/RPC use, including the scene's change
  notification (physics must see `rb.mass = 10`). Read-only fields raise `Rigidbody.velocity is read-only`.
- Type errors name the field: `Light.intensity expects a number (got string)`.
- Unknown member suggestions use Levenshtein distance ≤ 2 over the member names.
- `entity:GetComponent("Rigidbody")` looks the name up in a registry table (name → component index) and
  pushes a new proxy (8-byte userdata). Scripts cache proxies in `OnCreate`; proxies stay valid as long
  as the component exists.
- Field names: reflection's PascalCase converted with one shared function `Reflection::ToCamelCase`
  using the acronym rule of .NET's `JsonNamingPolicy.CamelCase` (lower-case the leading run of capitals,
  except the last one when followed by a lower-case letter): `Intensity → intensity`,
  `FieldOfView → fieldOfView`, `SSAOEnabled → ssaoEnabled`, `FXAAEnabled → fxaaEnabled`, `ID → id`.
  C# generic access uses the same function.
- Enum fields read as names (`light.type == "Point"`); writes accept names or integers.
- `Transform` (always present) is the hot path; it uses the same proxy plus computed properties.

### 13.3 Methods and computed properties

Component methods and computed properties come from reflection (`ComponentInfo::Methods`, plus the
computed-property list requested in section 26), so Lua, C# and RPC share them. Initial set:

| Component | Computed properties | Methods |
|-----------|---------------------|---------|
| Transform | `worldPosition` (rw), `worldRotation` (rw), `eulerAngles` (rw, local, degrees), `forward right up` (ro, world), `lossyScale` (ro) | `LookAt(target: Entity|Vec3, worldUp?)`, `Translate(delta, space = "Self")`, `Rotate(eulerDegrees, space = "Self")`, `TransformPoint`, `InverseTransformPoint`, `TransformDirection`, `InverseTransformDirection` |
| Rigidbody | `velocity angularVelocity` (rw), `isSleeping` (ro) | `AddForce(force, mode = "Force")`, `AddTorque`, `AddForceAtPosition`, `MovePosition`, `MoveRotation`, `Sleep`, `WakeUp` |
| CharacterController | `isGrounded velocity` (ro) | `Move(delta)` |
| AudioSource | `isPlaying` (ro) | `Play Pause Stop PlayOneShot(clip, volumeScale = 1)` |
| Camera | — | — (conversions live in the `Camera` namespace and take the camera entity) |

Force modes are the strings `"Force" "Impulse" "Acceleration" "VelocityChange"` (Unity semantics).

---

## 14. API namespaces

### 14.1 Namespace pattern (verified)

Two candidate patterns were tested:

- **Static properties on a usertype table** (`lua.new_usertype<TimeApi>("Time", sol::no_constructor,
  "timeScale", sol::property(get, set))`): reads work, but **writes never call the setter** — the value
  is stored in the table and shadows the property (`Time.timeScale = 0.5` read back 0.5 in Lua while C++
  kept 1; `Time.deltaTime = 1` on a read-only property succeeded silently; `Time.foo = 1` was accepted).
  [verified] Rejected.
- **Singleton instance**: an empty tag type bound as a usertype whose properties take the tag as first
  parameter, and one instance published under the namespace name. Writes call the setter, read-only
  properties raise `sol: cannot write to a readonly property`, new keys raise `cannot set (new_index)
  into this object`, wrong types raise argument errors. [verified] **Use this.**

```cpp
struct TimeNamespace
{
};

void RegisterTimeBindings(LuaApiBinder& binder)
{
	binder.Namespace<TimeNamespace>("Time", "Frame timing and time scale.")
		.ReadOnlyProperty("deltaTime", "number", "Scaled seconds since the last frame.", [](const TimeNamespace&) { return Time::GetDeltaTime(); })
		.Property("timeScale", "number", "Multiplier applied to game time (0 pauses gameplay).",
			[](const TimeNamespace&) { return Time::GetTimeScale(); },
			[](TimeNamespace&, sol::this_state L, double value) { SetTimeScaleOrRaise(L, value); })
		.Function("...", ...);
}
// The binder registers the usertype under an internal name, publishes `TimeNamespace{}` as `Time` in
// the Sandbox and removes the type table from the globals.
```

Functions on a namespace are bound without `self` and called with a dot (`Time.Foo()`, `Physics.Raycast(...)`);
calling with a colon passes the namespace as an extra first argument and fails the argument check.
Enumerations (`Key`, `MouseButton`, `GamepadButton`, `GamepadAxis`, `ForceMode` names) are read-only
tables created with `state_view::new_enum` (read-only shim with `__newindex` failing and a `__pairs`
iterator) [source: `table_core.hpp` `new_enum`].

### 14.2 Initial surface

Normative for Phase 3; extended through the `lua-api` skill. Every member is registered through
`LuaApiBinder` (section 18). "Needs scene" members call `RequireRunningScene`.

| Namespace | Members |
|-----------|---------|
| `print`, `warn` | globals (4.4) |
| `Time` | `deltaTime fixedDeltaTime time unscaledDeltaTime unscaledTime frameCount` (ro), `timeScale` (rw, ≥ 0) |
| `Input` | `IsKeyDown(key) IsKeyPressed(key) IsKeyReleased(key)` (pressed/released = this frame), `IsMouseButtonDown/Pressed/Released(button)`, `mousePosition mouseDelta mouseScroll` (Vec2, ro), `GetAxis("Horizontal"|"Vertical")` (−1…1 from WASD/arrows and the left stick), `IsGamepadConnected(index)`, `IsGamepadButtonDown(index, button)`, `GetGamepadAxis(index, axis)`; enums `Key MouseButton GamepadButton GamepadAxis` generated from `KeyCodes.h`/`MouseCodes.h`/`GamepadCodes.h` (values = GLFW codes) |
| `Debug` | `Log(...) LogWarning(...) LogError(...)` (variadic, like print, with caller file:line), `DrawLine(from, to, color?, duration?)`, `DrawRay(origin, direction, color?, duration?)`, `DrawWireBox(center, size, rotation?, color?, duration?)`, `DrawWireSphere(center, radius, color?, duration?)` → renderer debug-draw queue |
| `Scene` | `CreateEntity(name?, parent?)`, `Instantiate(prefab, position?, rotation?, parent?)`, `FindEntityByName(name)`, `FindEntitiesWithTag(tag)` (array), `GetEntityByID(id: string)`, `Load(sceneNameOrPath)` (deferred), `Destroy(entity, delay?)` (alias of `entity:Destroy`) |
| `Entity` | section 12 |
| components | section 13 |
| `Physics` | `Raycast(origin, direction, maxDistance = inf, layerMask = all) -> hit|nil`, `RaycastAll(...) -> {hit}` (sorted by distance), `SphereCast(origin, radius, direction, maxDistance?, layerMask?) -> hit|nil`, `OverlapSphere(center, radius, layerMask?) -> {Entity}`, `OverlapBox(center, halfExtents, rotation?, layerMask?) -> {Entity}`, `RaycastPlane(origin, direction, planeNormal?, planePoint?) -> Vec3|nil, distance`, `GetLayerMask(...names)`, `NameToLayer`, `LayerToName`, `gravity` (rw Vec3), `queriesHitTriggers` (rw). `hit` = table `{ entity, body, point, normal, distance }`; `layerMask` = integer, layer name or array of names |
| `Audio` | `PlayClipAtPoint(clip: Asset|string, position: Vec3, volume = 1)` (3D), `PlayOneShot(clip, volume = 1)` (2D), `masterVolume` (rw, 0…1) |
| `Camera` | `main` (ro: the primary camera's Entity or nil), `ScreenToWorldRay(screen: Vec2|Vec3, camera?: Entity) -> { origin, direction }|nil`, `WorldToScreenPoint(world: Vec3, camera?) -> Vec3|nil` (x, y pixels from top-left, z = view depth), `ScreenToWorldPoint(screen: Vec3, camera?) -> Vec3|nil`; nil without a camera or with an empty view |
| `Assets` | `Find(reference, type?)` (no import) and `Load(reference, type?)` `-> Asset|Material|nil`, `CreateMaterial(properties?: table|Material) -> Material` (memory asset owned by the running scene) |
| `Material` | every PBR parameter of the material asset as a property (`baseColor metallic roughness normalScale occlusionStrength emissive emissiveIntensity alphaMode alphaCutoff doubleSided tiling offset` + the texture slots as `Asset`), `id`, `name`. **Persistent (project) materials are read-only from scripts**; modify a copy from `Assets.CreateMaterial(base)` (prevents Play-mode edits leaking into edit-mode assets, section 26) |
| `Asset` | `id type path isValid`, `__eq`, `__tostring` |
| `MeshRenderer` | Lua-only methods `GetMaterial(slot?)`, `GetMaterialInstance(slot?)` (Unity's `renderer.material`: one copy per renderer slot), `SetMaterial(slot, material)` |
| `Screen` | `width height` (ro, from the host), `cursorVisible`, `cursorLockMode` (rw: requests to the host) |
| `Application` | `Quit()`, `isEditor platform` (`"Windows" "Linux" "macOS"`), `isPlaying`, `version` (engine), `targetFrameRate` (rw, read by the host) |
| `Prefs` | `GetString(key, default?) SetString GetNumber SetNumber GetBool SetBool HasKey DeleteKey DeleteAll Save()`; per project, YAML in the user data directory (`Prefs/`, the editor's Play mode in `Prefs/Editor/`), atomic writes; invalid entries are skipped, a file that cannot be read or is newer is never overwritten (`Save()` fails), an unparseable one is kept as `<file>.corrupt`; tests redirect the directory |
| `Coroutine` | `WaitForSeconds(s) WaitForFrames(n) WaitUntil(predicate)` (section 15) |
| `Behaviour` | instance methods `StartCoroutine(fn, ...) StopCoroutine(id) StopAllCoroutines() IsEnabled() SetEnabled(b)` (section 8.2) |
| `Plugins` | `Call(name, ...)`, `Has(name)`, `isAvailable`, `unavailableReason` (C# bridge; when .NET is unavailable `Call` raises `C# plugins are not available: <reason>`) |

`Plugins.Call` converts arguments with section 10 into `Value`s, calls `ScriptBridge::Call(name, args)`
and converts the result back; a failure (unknown name, C# exception) becomes a Lua error in the caller
after the managed call has returned (no Lua error ever unwinds through managed frames).

---

## 15. Coroutines

### 15.1 API

```lua
function Player:OnStart()
	self.blink = self:StartCoroutine(function(times)
		for i = 1, times do
			Coroutine.WaitForSeconds(0.25)
			-- …
		end
		Coroutine.WaitUntil(function() return self.ready end)
		Coroutine.WaitForFrames(2)
		coroutine.yield()                  -- one frame, like `yield return null`
	end, 3)
end
```

`StartCoroutine(fn, ...)` returns an integer id. `StopCoroutine(id)`, `StopAllCoroutines()`.

### 15.2 Mechanics

- `StartCoroutine` (a raw C function): `lua_newthread` (anchored with `luaL_ref`), `lua_xmove` the
  function and arguments, and **resume immediately** until the first yield (Unity semantics) — a nested
  resume inside the caller's protected call, sharing its budget.
- Waits are raw C functions (not sol2-wrapped) that yield a tagged instruction [verified pattern]:

```cpp
int WaitForSeconds(lua_State* L)
{
	const double seconds = luaL_checknumber(L, 1);
	if (!lua_isyieldable(L))
		return ScriptRaise(L, "Coroutine.WaitForSeconds can only be used inside a coroutine started with self:StartCoroutine");
	lua_pushlightuserdata(L, &s_WaitForSecondsTag);
	lua_pushnumber(L, std::max(seconds, 0.0));
	return lua_yield(L, 2);   // with C++ Lua this throws through our frame: nothing may need destruction here
}
```

  [verified] Outside a coroutine the check produces the message above; inside, `lua_resume` from C++
  receives `nres == 2`, the tag and the value.
- Scheduler (`LuaCoroutineScheduler`), per frame after `OnUpdate` (Architecture step 4), FIFO in start
  order; coroutines started during this phase are first resumed next frame (iterate with a snapshot
  count). For each: check its wait (`Seconds`: scaled `Time.time >= resumeTime`; `Frames`: frame
  counter; `Until`: call the predicate with `ProtectedCall` — error faults the owner; plain yield: next
  frame), then `lua_resume(thread, L, 0, &resultCount)` under a fresh budget scope.
- Results: `LUA_YIELD` → read the instruction (unknown yielded values = one frame) and `lua_pop(thread, resultCount)`;
  `LUA_OK` → finished; error → build the traceback **from the coroutine's own stack** (it is not
  unwound after an error) with the same walker as the message handler, fault the owner.
- Finishing or stopping: `lua_closethread(thread, L)` (Lua 5.4.6+, runs pending to-be-closed variables;
  `lua_resetthread` is deprecated) [verified: returns `LUA_OK`], `luaL_unref`.
- Stopping rules: owner faulted, owner destroyed, entity deactivated, script removed, `StopCoroutine`,
  runtime stop. `SetEnabled(false)` does **not** stop coroutines (Unity semantics).
- Pause: nothing resumes. `Time.timeScale = 0`: `WaitForSeconds` waits; `WaitForFrames` continues.
- `pcall` inside a coroutine may contain waits (Lua 5.4 `pcall` is yieldable). A wait inside a callback
  invoked from a C++ binding (e.g. inside `SendMessage`) fails with `attempt to yield across a C-call
  boundary` — clean Lua error. Waits in a coroutine created with Lua's `coroutine.create` yield to that
  coroutine's resumer, not to the engine (documented).

---

## 16. Collision events

Physics queues contacts from Jolt threads and hands the main thread an ordered list after each step
(Architecture §4.9). `ScriptSystem` consumes it through an interface the Physics module defines (e.g.
`IPhysicsContactListener`, section 26):

```cpp
struct ContactEvent
{
	ContactEventType Type;      // CollisionEnter, CollisionStay, CollisionExit, TriggerEnter, TriggerExit
	entt::entity A, B;
	glm::vec3 Point, Normal;    // Normal points from B towards A
	glm::vec3 Impulse;          // total impulse applied to A
};
```

For each event, in the given order, for both sides (A then B; for B the other entity is A, the normal
is negated): if the side has instances implementing the method, call it in component order through
`ProtectedInvoke` that builds the argument and `lua_call`s the method:

- Collision methods get a new table `{ entity = other, point = Vec3, normal = Vec3, impulse = Vec3 }`.
- Trigger methods get the other `Entity`.
- Skip a side that became inactive, destroyed (pending) or faulted during earlier callbacks of the same
  batch. `OnCollisionStay` only dispatches when implemented (bit test), so it costs nothing otherwise.
- Physics must deliver events in a deterministic order (sorted by body IDs and event type).

---

## 17. Hot reload (edit mode)

Owner: `ScriptDefinitionCache` (editor only) with a Definitions context.

1. `EditorAssetManager` reports a changed `.lua` file (file watcher thread → `SubmitToMainThread`).
2. Syntax check: `luaL_loadbufferx` only → errors (file:line) go to the console immediately.
3. Re-evaluate the class in the Definitions context (8.1) and also every script that `require`d the
   changed module, transitively (dependency edges from section 7); invalidate those module cache
   entries first.
4. Update `ScriptClassInfo { Schema, MethodMask, Error }` per asset and raise
   `ScriptDefinitionChanged(handle)`; the inspector refreshes. Overrides in scenes are untouched
   (9.3 rules flag stale ones).
5. The Edit context (`lua.exec`) drops its module cache entries for changed modules.
6. Play mode: the runtime context loaded classes from file contents at Play start; a change during Play
   logs once `Assets/Scripts/Player.lua changed; the change applies the next time Play starts` (no live
   swap: deterministic, and matches the "fresh state each Play" rule).

---

## 18. API registry, coverage, annotations and `ScriptingAPI.md`

### 18.1 Registry

```cpp
enum class LuaApiKind
{
	Function = 0, Property, Constant, Method, Constructor, Operator, EnumValue
};

struct LuaApiParameter
{
	std::string Name;
	std::string Type;          // LuaLS type expression: "number", "Vec3", "Entity|nil", "\"Force\"|\"Impulse\""
	bool Optional = false;
};

struct LuaApiMember
{
	std::string Owner;         // "Physics", "Vec3", "Entity", "Rigidbody", "_G"
	std::string Name;          // "Raycast", "x", "__add"
	LuaApiKind Kind;
	bool Static = false;       // Vec3.zero vs v.x
	bool ReadOnly = false;
	std::vector<LuaApiParameter> Parameters;
	std::vector<std::string> Returns;
	std::string Type;          // property / constant type
	std::string Description;   // required, non-empty
	uint32_t CoverageId = 0;   // one id per callable / per property read; a second id for writes
};
```

`LuaApiBinder` is the only way bindings are registered. Each call binds with sol2 **and** records a
`LuaApiMember`, and wraps the callable in a signature-preserving shim that counts calls when coverage
recording is on:

```cpp
// sol2 needs concrete parameter types: never wrap with `auto` parameters.
template<typename Return, typename... Args, typename Callable>
auto WithCoverage(uint32_t coverageId, Callable callable, Return (*)(Args...))
{
	return [coverageId, callable = std::move(callable)](sol::this_state L, Args... args) -> Return {
		LuaContext::From(L).RecordCoverage(coverageId); // one branch when recording is off
		return callable(std::forward<Args>(args)...);
	};
}
```

(`FunctionTraits<Callable>` supplies `Return(*)(Args...)` for lambdas and function pointers;
`sol::this_state` does not consume a Lua argument.) Member pointers are bound as explicit property
lambdas so they can be counted too. Component proxies record coverage in their C closures (section 13).

### 18.2 Surface walker

A test-only walker compares what Lua actually exposes with the registry:

- Sandbox table: every key, recursively into plain tables and enums.
- Usertypes: keys of sol2's storage — `sol::u_detail::maybe_get_usertype_storage<T>(L)->string_keys`
  (an internal API of the pinned version; [verified] it listed `__tostring x y magnitude z __add __mul
  Dot zero one` for the research Vec3). The binder records one type-erased enumerator per usertype.
  `pairs()` cannot be used on usertypes (automagic `__pairs` errors) [verified].
- Component proxies: member tables.
- Constructors and `__call` are not in `string_keys`; they are covered through registry entries.

Fail if anything is bound without a registry entry (missing docs/annotations) or registered but not
reachable.

### 18.3 Coverage test

`TEST_CASE("Lua API coverage")` creates contexts with `RecordApiCoverage = true`, runs **every**
`Melaphyre-Tests/Lua/**/*.test.lua` file itself (independent of the per-file test case, so test order
does not matter), then fails listing each `Owner.Name` (and `(write)` for writable properties) with a
zero count. AGENTS.md: "every bound Lua function/property has a test".

### 18.4 Generated files

`LuaApiDocWriter` renders, from the registry only:

- `Melaphyre/Resources/Scripting/melaphyre.d.lua` — LuaLS/EmmyLua annotations:

```lua
---@meta melaphyre

---@class Vec3
---@field x number
---@field y number
---@field z number
---@field magnitude number Length of the vector. (read-only)
---@operator add(Vec3): Vec3
---@operator mul(number|Vec3): Vec3
---@overload fun(): Vec3
---@overload fun(s: number): Vec3
---@overload fun(x: number, y: number, z: number): Vec3
Vec3 = {}

---Dot product of two vectors.
---@param a Vec3
---@param b Vec3
---@return number
function Vec3.Dot(a, b) end

---@class Behaviour
---@field entity Entity
---@field transform Transform
local Behaviour = {}

---@class Entity
local Entity = {}
---@generic T: Component
---@param name `T`
---@return T|nil
function Entity:GetComponent(name) end
```

  Component classes come from reflection (`FieldType` → LuaLS type: Float → `number`, Int → `integer`,
  Bool → `boolean`, String → `string`, Enum → union of string literals, Entity → `Entity|nil`, Asset →
  `Asset|nil` / `Material|nil`). Namespaces whose name collides with a component class (`Camera`) use a
  `CameraLib` class for the global. The backtick generic (`` `T` ``) is a LuaLS feature
  [unverified with a specific LuaLS version]; if unsupported, emit one `---@overload` per component.
- `Docs/ScriptingAPI.md` — only the region between `<!-- BEGIN GENERATED API -->` and
  `<!-- END GENERATED API -->` is rewritten (per namespace/type: member table with signature, access,
  description); the hand-written introduction (lifecycle, sandbox, gotchas such as vector copies,
  float precision, string IDs, determinism) stays.

`Melaphyre-Tests --generate-lua-api` (custom option of the test runner's `main`) writes both files;
`python Scripts/generate_lua_api.py` builds and runs it. `TEST_CASE("Generated Lua API files are
current")` renders both in memory and compares them byte for byte with the committed files, failing with
the command to run. New projects get a `.luarc.json` pointing LuaLS at `Library/Scripting/` (the editor
copies `melaphyre.d.lua` there when a project opens; the path is machine-independent).

---

## 19. Lua test harness

### 19.1 Test file

```lua
-- Melaphyre-Tests/Lua/Math/Vec3.test.lua
describe("Vec3", function()
	it("adds component-wise", function()
		expect(Vec3(1, 2, 3) + Vec3(1, 1, 1)):toEqual(Vec3(2, 3, 4))
	end)

	it("rejects a number operand", function()
		expect(function() return Vec3.Dot(Vec3(1), 5) end):toFail("expected userdata")
	end)
end)

-- Melaphyre-Tests/Lua/Scene/Coroutine.test.lua
describe("Coroutine.WaitForFrames", function()
	it("resumes after the requested frames", function()
		local hero = Scene.CreateEntity("Hero")
		local behaviour = hero:AddScript("Tests/Scripts/FrameCounter.lua")
		Test.StepFrames(3)                         -- yields to the driver; the scene advances 3 fixed frames
		expect(behaviour.resumedAt):toBe(2)
	end)
end)
```

### 19.2 Harness (`Melaphyre-Tests/Lua/Harness/Harness.lua`)

- Globals added **only** in test contexts (not part of the public API, excluded from registry,
  coverage and annotations): `describe(name, body)`, `it(name, body)`, `beforeEach(fn)`,
  `afterEach(fn)`, `expect(value)` and the `Test` namespace (`StepFrames(n)`, `StepFixed(n)`,
  `InjectKey(key, down)`, `InjectMouseButton`, `InjectMousePosition` → Core input injection, `SetTimeScale`).
- Matchers: `toBe(v)` (`rawequal` or `==`), `toEqual(v)` (`==`, deep for tables), `toBeNear(v, eps = 1e-5)`
  (numbers and vectors), `toBeNil()`, `toBeTruthy()`, `toBeFalsy()`, `toHaveType(name)` (`type` or
  locked metatable name), `toFail(substring?)` (plain substring match of the error message),
  `notToEqual(v)`. A failed expectation raises a table `{ message, file, line }` captured by `it`.
- Each `it` body runs as a coroutine: `Test.StepFrames` yields to the C++ driver, which advances the
  scene with the fixed timestep and resumes the test. Each `it` has its own instruction budget; a
  failing `it` does not stop the others. `beforeEach`/`afterEach` reset scene state.
- Results are returned as a table `{ { suite, name, ok, message, file, line } … }`.

### 19.3 doctest driver (`Melaphyre-Tests/Lua/LuaApiTests.cpp`)

```cpp
TEST_CASE("Lua API tests")
{
	static std::deque<std::string> s_PathStorage;      // doctest keeps the file pointers of reported failures
	for (const std::filesystem::path& file : FindLuaTestFiles(MP_TEST_LUA_DIR)) // sorted, recursive
	{
		const std::string& name = s_PathStorage.emplace_back(ToTestRelativePath(file));
		SUBCASE(name.c_str())
		{
			LuaTestRun run = RunLuaTestFile(file);       // fresh headless scene + Runtime context, fixed dt 1/60, seed 0
			for (const LuaTestResult& result : run.Results)
			{
				if (!result.Passed)
				{
					const std::string& resultFile = s_PathStorage.emplace_back(result.File);
					ADD_FAIL_CHECK_AT(resultFile.c_str(), result.Line, result.Suite << " > " << result.Name << ": " << result.Message);
				}
			}
			CHECK_MESSAGE(run.LoadError.empty(), run.LoadError);
		}
	}
}
```

- doctest's `Subcase` takes a runtime `doctest::String` and `ADD_FAIL_CHECK_AT(file, line, ...)` reports
  at a runtime location [source: `doctest.h` 2.5.3]. doctest re-runs the test case once per leaf
  subcase; only the active one executes, so each file runs once with a fresh state, and
  `--subcase="Math/Vec3.test.lua"` runs one file.
- `MP_TEST_LUA_DIR` is a compile definition pointing at `Melaphyre-Tests/Lua` (tests read sources in
  place; no copy step).
- Deterministic: fixed timestep, `RandomSeed = 0`, fixed hash seed, sorted file order, input only by
  injection, no wall-clock waits.

---

## 20. Threading

- Every `lua_State` is used on the main thread only (AGENTS.md). No locks in the scripting module.
- Inputs from other threads arrive through `Application::SubmitToMainThread` (file watcher, asset
  loads) or explicit queues (physics contacts).
- `LuaContext::From(L)` uses the state's extra space, not thread-local storage, so there is no global
  "current context".
- Tests may create several contexts in one process (sequentially or interleaved); nothing is global
  except immutable registries built at startup.

---

## 21. Performance

- Per-frame dispatch uses the raw C API (8.4); sol2 `protected_function` construction looks up a global
  (`sol.🔩`) and creates registry refs per object [source: `protected_handler.hpp`], so it is not used in
  hot paths.
- Instances without a method cost one bit test per phase (`MethodMask`).
- Component access: one C call, one raw table lookup, one EnTT lookup, one conversion. Scripts should
  cache proxies (`self.rb = self.entity:GetComponent("Rigidbody")` in `OnCreate`).
- Math values are full userdata (one allocation each). Lua 5.4 generational GC is enabled for this
  allocation pattern; measure with the editor profiler before tuning.
- `MP_PROFILE_FUNCTION()` on dispatch phases, class loading and coroutine resumption; per-script timing
  is a later profiler feature.
- Startup: binding the full API per context is expected to take a few milliseconds (measure in the
  benchmark test; Play start creates one context).

---

## 22. Determinism

Reproducible for the same project, inputs and seed:

- Fixed string-hash seed (2.2); `math.random` seed logged and settable (4.3).
- Dispatch, coroutine and collision orders are defined (8.3, 15.2, 16).
- `Time` values come from the engine timestep, never the wall clock.

Not reproducible (document in `ScriptingAPI.md`): `os.time/os.clock/os.date`; `pairs` over tables whose
keys are tables, userdata (including entities) or functions (hashed by address); `tostring(table)`
addresses; `__gc` finalizer timing.

---

## 23. Platform notes

- Identical Lua configuration on every OS except `LUA_USE_POSIX` (Linux/macOS) and luaconf.h's own
  `LUA_USE_WINDOWS`; 64-bit integers and doubles everywhere.
- `os.date` options are the C89 set on every OS (2.2). Locale: the engine never calls
  `setlocale(LC_ALL/LC_NUMERIC)` (Lua's number formatting and parsing use the C library); GLFW only
  touches `LC_CTYPE`, which Lua does not use (5.4 uses its own ctype table, `lctype.c`).
- Module paths are case-exact everywhere (7).
- Chunk names use `/`.
- Stack size note in 6.2.

---

## 24. Pitfalls checklist (sol2 3.5.0, Lua 5.4.9 as C++, MSVC 19.5x, C++20)

1. `SOL_EXCEPTIONS_SAFE_PROPAGATION` with C++ Lua and `lua_pcall` loses exception messages and corrupts
   the error status. [verified]
2. `luaL_error`/`lua_error` inside a `noexcept` binding → `std::terminate`. [verified]
3. `lua_close` before destroying sol2 objects → access violation. [verified]
4. `sol::var` constants are shared mutable objects. [verified]
5. Static properties on usertype tables ignore writes (shadowing). [verified]
6. Assignments to usertype tables replace members for the whole state unless `static_new_index`
   is guarded. [verified]
7. sol2 keeps usertype storage in **globals** (`sol.<T>.♻`); never expose the real globals. [verified]
8. `uint64_t` above `INT64_MAX` cannot be pushed (precision error). [verified]
9. `sol::state` / `open_libraries` create globals (`sol.🔩`, `sol.☢☢`, `base`). [source + verified for `base`]
10. `sol::lua_value` uses a thread-local current state. [source]
11. `sol::protected_function::call<Ret...>` with explicit return types does not check the status; use
    `call<>()` / `operator()` and test `valid()`. [source: `protected_function.hpp`]
12. `safe_script`'s default error policy throws `sol::error` (`script_default_on_error`); never use it in
    engine code (use `load` + our protected call). [source: `state_handling.hpp`]
13. `SOL_ASSERT` customization is broken in 3.5.0. [source]
14. sol2 argument errors name C++ types (map them, 5.3). [verified]
15. References created from a coroutine `lua_State*` must not outlive the call (`main_*` types). [source]
16. `luaL_loadbufferx` does not skip a UTF-8 BOM. [source: `lauxlib.c` only `luaL_loadfilex` skips it]
17. Lua messages truncate chunk names to 60 characters. [verified]
18. Default `pairs` order changes between runs. [verified]
19. `LUA_ERRMEM` does not call the message handler. [source: Lua 5.4 manual, `ldo.c`]
20. MSVC: `/bigobj` for big binding TUs; C5321 from sol2's `u8` literals when not SYSTEM. [verified C5321]
21. Opening `package` would expose `_LOADED._G` through `require`. [source]
22. Function-like macros cannot be defined with MSVC `/D` (forced include instead).

---

## 25. Test plan

C++ tests in `Melaphyre-Tests/Scripting/` (doctest, headless, deterministic):

| Area | Tests |
|------|-------|
| Build config | `static_assert(LUA_VERSION_NUM == 504)`; a TU check that `SOL_USING_CXX_LUA` is on and `SOL_EXCEPTIONS_SAFE_PROPAGATION` is off (`SOL_IS_OFF(SOL_PROPAGATE_EXCEPTIONS)`); a binding throwing `std::runtime_error` yields its message through `pcall` and through `ProtectedCall` |
| Context | creation/teardown with allocator balance 0; two contexts alive at once; no panic reached (counter) |
| Sandbox | exact Sandbox key set (golden list); `io debug package dofile loadfile string.dump os.execute` absent; `require("_G")` fails; `load` of `"\27Lua"` fails; `load` without env cannot see engine internals; `getmetatable(_ENV) == false`; `collectgarbage("stop")` fails; deleting keys of `_G` inside a script does not affect sol2 (types still work) |
| Determinism | two fresh contexts produce the same `pairs` order; same `math.random` sequence for the same seed; seed is logged |
| Errors | file/line for runtime errors, `error(msg, 2)`, errors in C bindings, long paths (> 60 chars), non-string error objects, throwing `__tostring` (`LUA_ERRERR`), memory error (`LUA_ERRMEM`), traceback has full paths, demangled names mapped |
| Budget | infinite loop stopped; loop that catches with `pcall` stopped; budget shared by nested calls; coroutine threads healed after escalation; budget 0 = unlimited |
| Memory | cap error is a script error; usage returns after GC |
| C stack | recursion through `SendMessage` 300 levels deep ends in a Lua error, not a crash |
| require | success, cache, not found message, cycle message, invalid names, case mismatch suggestion, BOM, module env isolation, dependency edges |
| Classes | non-table return, bad lifecycle types, reserved names, method mask, inheritance through user metatables, load error logged once |
| Properties | every type and long-form key; errors for each invalid form; `(order, name)` sort; display names; overrides apply/convert/mismatch/stale; arrays and vectors copied per instance |
| Lifecycle | full callback order on a small scene (recorded into a Lua table): create/enable/start/fixed/update/late/disable/destroy; inactive entities; runtime instantiation mid-frame (no same-phase calls); `SetEnabled`; destroy during dispatch; faulting stops callbacks and coroutines but not other instances |
| Coroutines | each wait kind with fixed dt and time scale; immediate first run; FIFO order; stop rules; errors with traceback from the coroutine stack; waits outside coroutines; yield across C boundary message |
| Entity | interning (`rawequal`), table keys, destroyed detection message, every property/method |
| Components | every reflected field get/set per type (driven from `ComponentRegistry`), read-only, unknown member suggestion, removed component, notifications reach physics (mass change) |
| Collisions | enter/stay/exit/trigger dispatch both sides, normals, skip deactivated, order |
| Value conversion | round trip for every `Value` type; UTF-8 validation; uint64 IDs as strings |
| Hot reload | change a script in a temporary project: schema update, syntax error reported, dependents re-evaluated, overrides preserved, Play-time change logged once |
| Generated files | `melaphyre.d.lua` and `ScriptingAPI.md` up to date |
| Coverage | section 18.3 |
| Lua API | section 19 |

Benchmarks (not in the default test run): 1 000 instances × `OnUpdate`, component field access loop,
Vec3 arithmetic loop — numbers recorded in the Roadmap log when Phase 3 ends.

---

## 26. Cross-module requirements and Architecture deltas

Requirements on other modules (to be agreed with their owners; Scripting adapts in `Lua/` if the
final shape differs):

1. **Reflection**: `ComponentRegistry::GetByIndex(index)` with a stable index; `FieldInfo` optional byte
   offset for plain member fields (fast path); a **computed property** list on `ComponentInfo`
   (`PropertyInfo { Name, Type, Get(Entity) -> Value, Set(Entity, const Value&) -> Result<void> }`) for
   `Transform.worldPosition`, `Rigidbody.velocity`, …; `MethodInfo { Name, Parameters, Return,
   Invoke(Entity, std::span<const Value>) -> Result<Value> }`; one shared `Reflection::ToCamelCase`;
   `Internal` flag on IDComponent, EntityInfoComponent, RelationshipComponent, WorldTransformComponent,
   PrefabInstanceComponent (not scriptable).
2. **Scene**: a single "set field" path that includes change notification (used by editor, RPC, Lua,
   C#); `Scene::IsPendingDestroy(entity)`; a synchronous `ISceneSystem` notification when an entity's
   active-in-hierarchy state changes (for immediate `OnDisable`/`OnEnable`); an `ISceneSystem` hook
   before the fixed loop for pending `OnStart` calls (Architecture step 2); prefab instantiation remaps
   Entity values nested in `Value::Map`/`Array` fields (script property overrides).
3. **Physics**: ordered contact events delivered on the main thread after each step
   (`IPhysicsContactListener` or an `ISceneSystem` callback).
4. **Asset**: path resolution for `require` through both asset managers (case-exact relative paths);
   `LuaScript` asset holds source bytes; persistent assets are read-only to scripts (Material); a
   reflection description of `Material` parameters so the generic proxy can serve `Material` as it
   serves components.
5. **Core/Log**: `LogEntry` gains `SourceFile`/`SourceLine` (copied from spdlog's `source_loc` in
   `LogBuffer::log`), so the console can open script errors.
6. **Project**: settings `Scripting.MemoryLimitMB`, `Scripting.InstructionBudget`,
   `Scripting.RandomSeed` (optional); `Prefs` storage service.
7. **Build**: section 1.1 changes; `/bigobj` (MSVC) on engine and tests; Windows executables linked with
   an 8 MiB main stack after the C-stack test confirms the need.

Architecture deltas to apply (Architecture §4.11 text):

- IDs are strings in Lua (64-bit UUIDs do not fit Lua integers exactly).
- Script properties of number type are Float unless declared `Int`; inspector order is `(order, name)`.
- `self:IsEnabled()/SetEnabled()` instead of an `enabled` field.
- `os.date` accepts the C89 conversion set on every platform.
- Namespace functions are called with `.`; namespaces and engine types are read-only.

Open questions (decide during Phase 3, do not block Phase 2):

- Whether `OnCollisionStay` should be rate-limited (Jolt reports persisted contacts every step).
- Whether Play mode should offer opt-in live reload of scripts (currently: next Play).
