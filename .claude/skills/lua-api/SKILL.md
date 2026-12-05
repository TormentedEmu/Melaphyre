---
name: lua-api
description: Add or change a Lua scripting binding in Melaphyre (namespace function or property, usertype member, enum, component method, or a whole binding module from another engine module) together with its documentation, LuaLS annotations and API-coverage tests. Use whenever the Lua API changes, a component gains a MethodInfo, or the "generated Lua API files" / "every bound Lua function" tests fail.
---

# Change the Lua API

Every binding goes through `LuaApiBinder` (`Melaphyre/src/Melaphyre/Scripting/Lua/LuaApiBinder.h`).
It binds (sol2 or the C API) **and** records the member in the `LuaApiRegistry`: signature,
description, coverage ids. Three tests depend on the registry:

| Test | Fails when |
|------|-----------|
| `Scripting: generated Lua API files are current` | `melaphyre.d.lua` or the generated region of `Docs/ScriptingAPI.md` differs from the registry |
| `Scripting: every bound Lua function and property is exercised by a Lua test` | a function, property read, property write or enum is never used by `Melaphyre-Tests/Lua/**/*.test.lua` |
| `Scripting: the bound Lua surface matches the API registry` | something was bound without the binder (or recorded but not bound) |

## 1. Bind it

Pick the file under `Scripting/Lua/Bindings/` (one per namespace; they compile in parallel) or, for
another module, a binding module (step 4). Use named functions in an anonymous namespace (lambdas as
call arguments are mangled by clang-format).

```cpp
// Namespace (read-only userdata proxy; called with a dot).
binder.Namespace("Time", "Frame timing of the running scene (seconds).")
	.Property("deltaTime", "number", "Scaled seconds since the last frame.", &DeltaTime)
	.Property("timeScale", "number", "Multiplier of game time.", &GetTimeScale, &SetTimeScale)
	.Function("Foo", "(value: number, mode?: \"A\"|\"B\"): Vec3", "What it does.", &Foo)
	.RawFunction("Wait", "(seconds: number)", "Yields.", &WaitCFunction) // lua_CFunction, no upvalues
	.Constant("pi", "number", "π.", std::numbers::pi);

// Usertype (instances and a type table). Call Finish() last.
auto type = binder.Type<ScriptThing>("Thing", "Description.");
type.Property("size", "number", "Size.", &GetSize, &SetSize);  // getter(const T&), setter(T&, v)
type.Method("Grow", "(amount: number): number", "Grows.", &Grow); // first parameter is the instance
type.StaticFunction("Make", "(): Thing", "Creates one.", &Make);  // Thing.Make()
type.Constant("default", "Thing", "Fresh copy on every read.", &MakeDefault);
type.Operator(sol::meta_function::addition, "__add", "(other: Thing): Thing", "Sum.", &Add);
type.Finish();

binder.Enum("Key", "Keyboard keys.", values); // span of { name, value }

// A Lua-only component method (returns script objects, needs per-scene state): after
// RegisterComponentBindings; the proxy comes first as a sol::stack_object.
binder.ComponentMethod("MeshRenderer", "GetMaterial", "(slot?: integer): Material|nil", "...", &GetMaterial);
//   Entity entity = ResolveComponentProxy(L, self.stack_index(), "MeshRenderer", "MeshRenderer:GetMaterial");

// The shape of a plain table the API passes or returns (documented, not bound).
binder.GetRegistry().AddType("RaycastHit", LuaApiTypeKind::Table, "What a physics query hit.");
binder.RecordMember("RaycastHit", "point", LuaApiKind::Field, {}, "Vec3", "Where the ray hit.", true);
```

Rules:

- **Signatures** use LuaLS syntax without `self`: `(a: Vec3, b?: number): number`, overloads separated
  by `;`, `...` for variadics. Give every parameter a name (`(other: Vec3)` for operators).
- **Descriptions** are required, one or two sentences, user-facing (they become docs and tooltips).
- Names: namespaces and functions PascalCase, properties camelCase, enum values PascalCase.
- Callables take concrete types (never `auto`). For instance members the instance comes **first**
  and `sol::this_state` (to reach `LuaContext::From(state)`) comes **last**: sol2 uses the first
  parameter to tell instance properties from static ones.
- Errors: `ScriptRaise(L, "Thing.size must be positive (got {})", value)` for bad input — never
  assertions, never `luaL_error` with user text, never `noexcept` on anything that can raise.
  `std::exception`s thrown inside a bound callable become Lua errors (the binder wraps it).
- Scene-dependent members start with `LuaContext::RequireScene(L, "Thing.Grow")` (raises without a
  running scene or while a script's top level is being evaluated).
- Return entities as `LuaEntityRef`/`LuaEntityList` (interned userdata); push values built with the C
  API and return `sol::stack_count(n)`; never return `uint64_t` IDs (they become strings).
- Code that runs on behalf of the caller uses the `lua_State*` it received (it may be a coroutine):
  `context.LoadChunk(L, ...)`, `context.ProtectedInvokeOn(L, ...)`.
- A component's name that is already a Lua type or namespace is documented as `<Name>Component`
  (`Transform`, `Camera`): such a namespace must be registered **before** `RegisterComponentBindings`
  (see `RegisterBuiltinLuaApi`), or the registry and the annotations collide.
- Asset arguments go through `ResolveAssetArgument` (Asset, Material, id string or reference text)
  and asset results through `PushAssetReference` (a `Material` for materials, else an `Asset`).
- Host-dependent behaviour (screen size, cursor, scene switching, frame rate, quit) goes through
  `ScriptEngine`'s host services with a sensible headless default, never through renderer or
  window code.

## 2. Components need no binding code

Every non-`Hidden` component is reachable with `entity:GetComponent("Name")`: reflected fields in
camelCase (`Reflection` PascalCase via `ToLuaFieldName`: `SSAOEnabled` → `ssaoEnabled`) and every
`MethodInfo` in `ComponentInfo::Methods` as `component:Method(...)`. Add methods where the component
is registered (the module that implements it), with parameter names and a description; they appear
in the docs and the coverage test automatically.

## 3. Test it in Lua

Add or extend a file in `Melaphyre-Tests/Lua/<Area>/<Name>.test.lua`:

```lua
describe("Thing", function()
	it("grows", function()
		local thing = Thing.Make()
		expect(thing:Grow(2)):toBe(3)
		expect(function() thing.size = -1 end):toFail("must be positive")
	end)

	it("moves over frames", function()
		local entity = Scene.CreateEntity("Mover")
		local mover = entity:AddScript("Assets/Scripts/Mover.lua", { speed = 2 })
		Test.StepFrames(30)                   -- the scene advances 30 fixed steps of 1/60 s
		expect(entity.transform.position.x):toBeNear(1, 1e-4)
	end)
end)
```

- Matchers: `toBe`, `toEqual` (deep), `notToEqual`, `toBeNear(v, eps)` (numbers, vectors, Quat,
  Color), `toBeNil`, `toBeTruthy`, `toBeFalsy`, `toHaveType(name)`, `toFail(fragment)`;
  `beforeEach`/`afterEach` per `describe`.
- The test-only `Test` table: `StepFrames(n)`, `InjectKey/InjectMouseButton/InjectMousePosition/
  InjectMouseScroll/InjectGamepadButton/InjectGamepadAxis/ReleaseGamepad`, `LogContains(text)`,
  `MakePrefab(entity, path?)`, `MakeAudioClip(seconds)`, `MakeScene()`, `AddScript(path, source)`,
  `Collide(self, other, phase)`, `Trigger(self, other, phase)`, `Fault(entity, index)`,
  `ComponentNames()`, `QuitRequests()` (count, last exit code), `SetEditor(b)`, `DebugLineCount()`, `InstanceCount()`,
  `SetScreenSize(w, h)` (the host reports 800 x 600), `CursorRequests()` (count, visible, lock mode),
  `SetSceneHost(installed, fails?)`, `SceneLoads()` (count, last id), `VoiceCount()`,
  `AssetVersion(asset)`, `MaterialCount()` (see `LuaTestRunner.cpp`). Host state and `Make*` assets
  are reset after each file.
- Tests of one file share one scene: place colliders, cameras and the like where other tests of the
  file do not look, or destroy them in `afterEach`.
- Helper behaviours and modules live in `Melaphyre-Tests/Lua/Scripts/` and are available as
  `Assets/Scripts/<path>`. Per-frame input (`GetKeyDown`) must be sampled by a behaviour during the
  frame (`Scripts/InputProbe.lua`).
- Test bodies run as coroutines; to test "outside a coroutine" go through a message handler
  (`entity:SendMessage`).
- Behaviour that only C++ can observe (logs, faults, hot reload) goes into
  `Melaphyre-Tests/src/Scripting/*.cpp` with `ScriptingFixture`.

## 4. A binding module from another engine module

```cpp
void RegisterNavigationLuaBindings(LuaApiBinder& binder)
{
	binder.Namespace("Navigation", "Paths on the running scene's navigation mesh.")
		.Function("FindPath", "(from: Vec3, to: Vec3): Vec3[]|nil", "...", &FindPath);
}
// At engine start (Engine::Initialize, after ScriptEngine::Initialize):
ScriptEngine::AddBindingModule({ "Navigation", &RegisterNavigationLuaBindings });
```

The module's TU includes `Melaphyre/Scripting/Lua/LuaApiBinder.h` (sol2: keep it out of headers).
A module that fails to register is logged and skipped; scripts keep running. Modules the module map
lets Scripting depend on (Scene, Asset, Physics, Audio) are bound by the built-in files instead
(`Bindings/PhysicsBindings.cpp`, `AudioBindings.cpp`, `MaterialBindings.cpp`, ...), so tests and
tools always have them.

## 5. Regenerate and verify

```sh
python Scripts/build.py --target Melaphyre-Tests
build/windows-msvc/bin/Debug/Melaphyre-Tests --no-skip --test-case="Scripting: write the generated Lua API files"
python Scripts/test.py --filter "Scripting*"
```

Commit the regenerated `Melaphyre/Resources/Scripting/melaphyre.d.lua` and `Docs/ScriptingAPI.md`.
Only the region between the `GENERATED API` markers is rewritten; edit the hand-written part above it
when behaviour changes (sandbox, lifecycle, gotchas).
