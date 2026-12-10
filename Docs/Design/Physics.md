# Physics design (Jolt Physics v5.7.0)

Implementation-ready design for `Melaphyre/Physics` (Architecture §4.9). It is written against the
vendored Jolt in `Melaphyre/vendor/JoltPhysics` (v5.7.0, upstream `cf16769bb0ed`); every API named
here was read in that copy. Claims marked **[verified]** were exercised on 2026-12-04 with a
throwaway MSVC 14.52 build of the vendored Jolt (Release, options from §2) under
`build/research/` (since deleted); results are quoted in §20. Claims marked **[unverified]** could
not be checked on this machine (Linux/macOS behaviour, mostly).

Contents: 1 Scope · 2 Build integration · 3 Module layout · 4 Global initialization ·
5 PhysicsScene · 6 Layers · 7 Bodies from components · 8 The fixed step · 9 Runtime changes ·
10 Contact and trigger events · 11 Queries · 12 Character controller · 13 Rigidbody API ·
14 Determinism · 15 Threading · 16 Errors and limits · 17 Editor collider wireframes ·
18 Platform and compiler notes · 19 Pitfalls · 20 Verification log · 21 Test plan ·
22 Contract changes this design needs

---

## 1. Scope

In scope for Phase 2: global Jolt setup, one `JPH::PhysicsSystem` per running scene, the 32-layer
collision matrix, bodies built from `RigidbodyComponent` + `Box/Sphere/Capsule/MeshColliderComponent`
(Unity semantics), triggers, kinematic movement, transform write-back with render interpolation,
runtime component/scale/hierarchy changes, contact and trigger events dispatched on the main thread,
ray/shape casts and overlaps, `CharacterControllerComponent` on `JPH::CharacterVirtual`, editor
collider wireframes, deterministic fixed stepping.

Out of scope (documented extension points): soft bodies, vehicles, ragdolls (joints exist since
2026-12-07, designed in [`Joints.md`](Joints.md); a ragdoll is built joint by joint), height fields (terrain is a 1.0 non-goal), Jolt's GPU compute/hair, network rollback.

Unity semantics are the reference. Deviations are called out explicitly as **Deviation**.

## 2. Build integration

Jolt is consumed through its own `Build/CMakeLists.txt` (`cmake_minimum_required(3.20)`, accepted by
CMake 4), from `Melaphyre/vendor/CMakeLists.txt` with the `mp_vendor_option()` (INTERNAL cache
entries) and `mp_configure_vendor_target()` (warnings off, `SYSTEM`, "Vendor" folder) helpers of
`cmake/MelaphyreVendor.cmake`. The options below must be set before `add_subdirectory(JoltPhysics/Build Jolt)`.

**Status when this was written:** the Phase 1 vendor CMake (in progress, uncommitted) already sets
`JPH_BUILD_SHARED_LIBS`, `DOUBLE_PRECISION`, `INTERPROCEDURAL_OPTIMIZATION`,
`USE_STATIC_MSVC_RUNTIME_LIBRARY`, `ENABLE_ALL_WARNINGS`, `ENABLE_INSTALL`, `ENABLE_OBJECT_STREAM`,
`GENERATE_DEBUG_SYMBOLS`, `OVERRIDE_CXX_FLAGS` (all `OFF`), the four compute options `OFF`, the
x86-64-v2 instruction set options and the Ninja SSE4 definitions exactly as recommended here. Physics
still has to add `FLOATING_POINT_EXCEPTIONS_ENABLED`, `PROFILER_IN_DEBUG_AND_RELEASE` and
`DEBUG_RENDERER_IN_DEBUG_AND_RELEASE` (`OFF`) and the Release assert definition.

| Option | Value | Why |
|---|---|---|
| `USE_STATIC_MSVC_RUNTIME_LIBRARY` | `OFF` | Default `ON` sets `CMAKE_MSVC_RUNTIME_LIBRARY` to `/MT` for Jolt; the engine uses `/MD` → LNK2038 runtime mismatch. |
| `INTERPROCEDURAL_OPTIMIZATION` | `OFF` | When `ON`, Jolt is built with LTO and *every consumer* must enable IPO too (comment in `Build/CMakeLists.txt`). |
| `ENABLE_ALL_WARNINGS` | `OFF` | Vendored code is built without warnings (vendor/README). |
| `FLOATING_POINT_EXCEPTIONS_ENABLED` | `OFF` | When `ON` (MSVC Debug/Release) every Jolt worker thread runs with div-by-zero/invalid/overflow FP exceptions **unmasked for its whole life** (`JobSystemThreadPool::ThreadMain` → `FPExceptionsEnable`). Our contact listener and combine callbacks run on those threads; a single NaN-producing glm call there becomes a hardware exception (crash). |
| `PROFILER_IN_DEBUG_AND_RELEASE` | `OFF` | We do not consume Jolt's profiler; keeps feature bits identical across configs. |
| `DEBUG_RENDERER_IN_DEBUG_AND_RELEASE` | `OFF` | Wireframes come from component data (§17), not Jolt's `DebugRenderer`. |
| `ENABLE_OBJECT_STREAM` | `OFF` | No `ObjectStream` serialization is used. |
| `ENABLE_INSTALL` | `OFF` | |
| `JPH_USE_DX12`, `JPH_USE_VK`, `JPH_USE_MTL`, `JPH_USE_CPU_COMPUTE` | `OFF` | Compute/hair is unused. `JPH_USE_VK=ON` would `find_package(Vulkan)`, compile shaders with `dxc` at build time and add Vulkan include dirs PUBLIC; `JPH_USE_DX12=ON` links d3d12 libs. |
| `USE_AVX512`, `USE_AVX2`, `USE_AVX`, `USE_FMADD`, `USE_F16C`, `USE_LZCNT`, `USE_TZCNT` | `OFF` | Baseline **x86-64-v2** (SSE4.2 + POPCNT). These options add PUBLIC `/arch:AVX2` (MSVC, Visual Studio generators only) or `-mavx2 -mfma ...` (GCC/Clang) to every consumer, and a game would die with an illegal instruction on CPUs without them. Current Windows 11 releases already require SSE4.2/POPCNT, so v2 costs no Windows audience. Raising the baseline later is a one-line change plus a startup CPU check. |
| `USE_SSE4_1`, `USE_SSE4_2` | `ON` (default) | See the Ninja pitfall below. |
| `CROSS_PLATFORM_DETERMINISTIC` | `OFF` | Same-binary determinism is all we need (§14); `ON` costs ~8 %. |
| `DOUBLE_PRECISION` | `OFF` | Engine math is float (glm). |
| `OBJECT_LAYER_BITS` | `16` (default) | Our encoding uses 7 bits (§6). |
| `CPP_RTTI_ENABLED`, `CPP_EXCEPTIONS_ENABLED` | `OFF` (default) | Jolt uses neither. Mixing `/GR-` Jolt with `/GR` engine code is supported; never `dynamic_cast`/`typeid` a Jolt type. |
| `USE_ASSERTS` | `OFF` | Adds `JPH_ENABLE_ASSERTS` for *all* configs including Dist. Instead, after `add_subdirectory`: `target_compile_definitions(Jolt PUBLIC $<$<CONFIG:Release>:JPH_ENABLE_ASSERTS>)` (Debug already gets asserts through `JPH_DEBUG`, `Core.h` line 13). |
| `GENERATE_DEBUG_SYMBOLS` | `OFF` (Phase 1 choice) | Debug information then follows the engine configuration. When `ON` it adds `/Zi`; CMake adds `/FS` for Ninja so parallel PDB writes still work **[verified]**. |
| `OVERRIDE_CXX_FLAGS` | `OFF` (Phase 1 choice) | Keeps the engine's optimization flags (`ON` appends `/GS- /Gy /Oi /Ot` to Release). |

Additions for Physics, next to the existing Jolt block of `Melaphyre/vendor/CMakeLists.txt`:

```cmake
mp_vendor_option(FLOATING_POINT_EXCEPTIONS_ENABLED OFF)
mp_vendor_option(PROFILER_IN_DEBUG_AND_RELEASE OFF)
mp_vendor_option(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF)
# ... existing options, add_subdirectory(JoltPhysics/Build Jolt), mp_configure_vendor_target(Jolt) ...
target_compile_definitions(Jolt PUBLIC $<$<CONFIG:Release>:JPH_ENABLE_ASSERTS>)
```

The existing block already handles the generator pitfall: Jolt emits `JPH_USE_SSE4_1/2` for MSVC only
under Visual Studio generators (it tests `CMAKE_VS_PLATFORM_NAME`), so with Ninja an MSVC build
silently falls back to SSE2 unless the definitions are added by hand **[verified]**;
`mp_configure_vendor_target` makes the include directories `SYSTEM` (consumers get `-external:I` /
`-isystem`) **[verified]**. The engine library links `Jolt` (`PRIVATE` is enough while Jolt headers stay
out of public engine headers).

**ABI rule.** Jolt encodes its configuration in `JPH_VERSION_ID` (feature bits for
`JPH_DOUBLE_PRECISION`, `JPH_CROSS_PLATFORM_DETERMINISTIC`, `JPH_FLOATING_POINT_EXCEPTIONS_ENABLED`,
`JPH_PROFILE_ENABLED`, `JPH_EXTERNAL_PROFILE`, `JPH_DEBUG_RENDERER`, `JPH_DISABLE_TEMP_ALLOCATOR`,
`JPH_DISABLE_CUSTOM_ALLOCATOR`, `JPH_OBJECT_LAYER_BITS`, `JPH_ENABLE_ASSERTS`, `JPH_OBJECT_STREAM`;
`Core/Core.h`). `RegisterTypes()` compares the caller's ID with the library's and calls
`std::abort()` on mismatch (`RegisterTypes.cpp:73`). Every translation unit that includes a Jolt
header must therefore receive Jolt's PUBLIC compile definitions: link `Jolt` to every target whose
sources include Jolt headers (the engine library, and any test target that includes Jolt headers
directly). `PhysicsSystem::Init` additionally checks `JPH::VerifyJoltVersionID()` and fails with an
error log instead of reaching the abort.

Other build notes:

- Jolt.cmake sets `CMAKE_CXX_STANDARD 17` for its own directory; mixing C++17 Jolt objects with the
  C++20 engine is fine.
- Jolt's `Build/CMakeLists.txt` uses directory-scoped `add_compile_options` (`/fp:fast`, `/GR-`,
  `/Zc:__cplusplus`, `/MP` ...) and `add_link_options(/SUBSYSTEM:WINDOWS)`; they apply to the Jolt
  target only (a static library, so the link option is inert).
- Our `Dist` configuration is unknown to Jolt: it gets no `JPH_DEBUG`/asserts, uses
  `CMAKE_CXX_FLAGS_DIST` inherited from the top level. Make sure the top level defines those flags
  before `add_subdirectory`.
- Never put Jolt headers in `mppch.h`. Jolt's `Core.h` includes `<winapifamily.h>` on Windows, which
  would leak an OS header into every engine TU (AGENTS: OS headers only under `Platform/`).
- Public engine headers must not include Jolt (see §3); Jolt types appear only in `.cpp` files and
  private headers under `Physics/Jolt/`.
- On Linux/macOS Jolt adds PUBLIC `-pthread` (and, on x86-64, `-msse4.2 -mpopcnt -mfpmath=sse`).
- Apply the engine's warning flags (`/W4 /WX`, `-Wall -Wextra -Wpedantic -Werror`) per engine target,
  never through `CMAKE_CXX_FLAGS`, or the Jolt directory inherits them.

## 3. Module layout

`Melaphyre/src/Melaphyre/Physics/` (namespace `Melaphyre`, Hazel style, PascalCase files):

| File | Contents | Includes Jolt |
|---|---|---|
| `PhysicsComponents.h` | `RigidbodyComponent`, `BoxColliderComponent`, `SphereColliderComponent`, `CapsuleColliderComponent`, `MeshColliderComponent`, `CharacterControllerComponent` (fields exactly as Architecture §4.6) | no |
| `PhysicsComponentRegistration.cpp` | `RegisterPhysicsComponents()` (reflection, field metadata, methods such as `Rigidbody.AddForce`) | no |
| `PhysicsTypes.h` | `ForceMode`, `QueryTriggerInteraction`, `CollisionFlags`, `RaycastHit`, `CollisionEvent`, `TriggerEvent`, `ContactEventMask`, `IPhysicsContactHandler`, `LayerMask` helpers | no |
| `CollisionMatrix.h/.cpp` | 32×32 symmetric bit matrix, YAML-independent | no |
| `PhysicsSystem.h/.cpp` | Global init/shutdown (static facade, §4) | `.cpp` only |
| `PhysicsScene.h/.cpp` | `ISceneSystem` per running scene, public scene API (§5, §11, §13) — pimpl `struct PhysicsSceneData` | `.cpp` only |
| `ColliderGeometry.h/.cpp` | Effective collider dimensions from component + world scale, wireframe line generation (§7.3, §17). Pure math, unit-testable without Jolt | no |
| `PhysicsSetup.h/.cpp` | `GetPhysicsSetupNotes`: what an entity's physics components will do that is rarely meant (§17.1), for editors | no |
| `Jolt/JoltUtils.h` | glm ↔ Jolt conversions | yes |
| `Jolt/JoltLayers.h/.cpp` | Object-layer encoding, `BroadPhaseLayerInterface`, `ObjectVsBroadPhaseLayerFilter`, `ObjectLayerPairFilter` | yes |
| `Jolt/JoltBodyRecord.h` | `BodyRecord`, `ColliderSlot` (per-body data reachable from `Body::GetUserData()`) | yes |
| `Jolt/JoltShapeFactory.h/.cpp` | Components → `JPH::Shape` (compound, scaling, mass properties) | yes |
| `Jolt/JoltShapeCache.h/.cpp` | Cooked `MeshShape`/`ConvexHullShape` per mesh asset, owned by `PhysicsSystem` | yes |
| `Jolt/JoltContactListener.h/.cpp` | `JPH::ContactListener` writing raw events, friction/restitution combine functions | yes |
| `Jolt/JoltQueryFilters.h` | Layer-mask, trigger and character filters | yes |
| `Jolt/JoltCharacter.h/.cpp` | `CharacterVirtual` wrapper for `CharacterControllerComponent` | yes |

`Jolt/` files are private to the module: nothing outside `Melaphyre/Physics/` includes them.
`PhysicsScene.h` exposes entity-based APIs and plain structs (glm, `Entity`, `UUID`).

Never write `using namespace JPH;`: Jolt has its own `JPH::PhysicsSystem` and `JPH::PhysicsScene`
(a serialization helper, `Physics/PhysicsScene.h`) that collide with our class names.

## 4. Global initialization (`PhysicsSystem`)

Jolt has process-wide state (`JPH::Factory::sInstance`, `JPH::Trace`, `JPH::AssertFailed`, the
allocator hooks, `PhysicsMaterial::sDefault`, the collision dispatch tables). `PhysicsSystem` is
therefore a static facade (Hazel style, file-static `Scope<PhysicsSystemData> s_Data`), initialized once per
process by `Application` (editor, runtime, headless, tests) and shut down after every scene is gone.

```cpp
struct PhysicsSystemSpecification
{
	int32_t WorkerThreads = -1;           // -1 = auto (below), 0 = only the calling thread runs jobs
};

class PhysicsSystem
{
public:
	static bool Init(const PhysicsSystemSpecification& specification);   // false + error log on failure
	static void Shutdown();
	static bool IsInitialized();
	static uint32_t GetAssertFailureCount();   // Jolt asserts seen since Init (tests require 0)
};
```

Private accessors (declared in `Jolt/JoltSystemAccess.h`, used by `PhysicsScene`): `JPH::JobSystem&
GetJobSystem()`, `JoltShapeCache& GetShapeCache()`.

Init sequence (`PhysicsSystem.cpp`):

```cpp
static void JoltTrace(const char* format, ...)
{
	char buffer[1024];
	va_list args;
	va_start(args, format);
	std::vsnprintf(buffer, sizeof(buffer), format, args);   // called from worker threads: no shared buffer
	va_end(args);
	MP_CORE_WARN("[Jolt] {}", buffer);
}

#ifdef JPH_ENABLE_ASSERTS
static bool JoltAssertFailed(const char* expression, const char* message, const char* file, JPH::uint line)
{
	MP_CORE_ERROR("[Jolt] Assertion '{}' failed: {} ({}:{})", expression, message ? message : "", file, line);
	s_AssertFailureCount.fetch_add(1, std::memory_order_relaxed);
	return Platform::IsDebuggerAttached();   // true = JPH_BREAKPOINT; never break without a debugger (tests)
}
#endif

bool PhysicsSystem::Init(const PhysicsSystemSpecification& specification)
{
	MP_CORE_ASSERT(!s_Data, "PhysicsSystem initialized twice");
	if (!JPH::VerifyJoltVersionID())
	{
		MP_CORE_ERROR("Jolt was compiled with different defines than the engine (JPH_VERSION_ID mismatch)");
		return false;
	}
	JPH::RegisterDefaultAllocator();                 // malloc/free/aligned; must precede everything else
	JPH::Trace = JoltTrace;
	JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = JoltAssertFailed;)
	s_Data = CreateScope<PhysicsSystemData>();
	s_Data->Factory = CreateScope<JPH::Factory>();
	JPH::Factory::sInstance = s_Data->Factory.get();
	JPH::RegisterTypes();                            // after the factory and the allocator
	s_Data->JobSystem = CreateScope<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers,
		ResolveWorkerThreadCount(specification.WorkerThreads));
	return true;
}

void PhysicsSystem::Shutdown()
{
	// Every PhysicsScene must be destroyed first (asserted through a live-scene counter).
	s_Data->ShapeCache.Clear();                      // release cached JPH::Ref<Shape> before UnregisterTypes
	s_Data->JobSystem.reset();                       // joins the worker threads
	JPH::UnregisterTypes();                          // also releases PhysicsMaterial::sDefault
	JPH::Factory::sInstance = nullptr;
	s_Data.reset();
}
```


**Worker threads.** `JobSystemThreadPool(maxJobs, maxBarriers, numThreads)`; concurrency is
`numThreads + 1` because the thread calling `PhysicsSystem::Update` also executes jobs while
waiting. Auto rule: `std::clamp(int(std::thread::hardware_concurrency()) - 2, 1, 8)` (leave the main
thread and the audio/resource threads a core; game-sized scenes rarely gain from more than ~8
workers, an untested heuristic to revisit in the Phase 5 performance pass; `hardware_concurrency()`
may return 0 → 1 worker). Expose a `--physics-threads N` CLI
override. Tests use `WorkerThreads = 0` for single-threaded, debuggable runs; results are identical
to multi-threaded runs (§14, **[verified]**). Use `JPH::cMaxPhysicsJobs` (2048) and
`JPH::cMaxPhysicsBarriers` (8) from `PhysicsSettings.h`.

**Temp allocator.** One per `PhysicsScene` (not thread-safe; used by `PhysicsSystem::Update`,
`CharacterVirtual::*Update`, `StaticCompoundShapeSettings::Create(TempAllocator&)`):
`JPH::TempAllocatorImplWithMallocFallback(16 * 1024 * 1024)`. Do **not** use `TempAllocatorImpl`:
it calls `std::abort()` when the arena overflows (`TempAllocator.h:71`). The fallback variant
switches to malloc **[verified: 1 KiB arena survived 64 bodies × 30 steps]**.

**Shape cache.** `JoltShapeCache` (global, main thread only) maps `(AssetHandle mesh, bool convex)` →
cooked `JPH::RefConst<JPH::Shape>` (unscaled). Shapes are the only Jolt objects that may be shared
between `JPH::PhysicsSystem`s (Jolt docs, "Working With Multiple Physics Systems"). Entries are
dropped when the mesh asset is reloaded (subscribe to the asset manager's reload notification) and on
`Shutdown`.

## 5. `PhysicsScene` (one per running scene)

Created by the `SceneSystemRegistry` for runtime and simulate mode; never for edit mode.

```cpp
struct PhysicsSceneSpecification          // filled from ProjectSettings::Physics
{
	glm::vec3 Gravity{ 0.0f, -9.81f, 0.0f };
	CollisionMatrix Matrix;                  // all layers collide by default
	bool QueriesHitTriggers = true;          // Unity Physics.queriesHitTriggers
	uint32_t MaxBodies = 65536;
	uint32_t MaxBodyPairs = 65536;
	uint32_t MaxContactConstraints = 10240;
	uint32_t TempAllocatorBytes = 16 * 1024 * 1024;
	int32_t CollisionSteps = 1;              // Jolt is stable at 60 Hz with 1 step
	float FixedTimestep = 1.0f / 60.0f;      // fallback dt for Move() outside a known frame time
};
```

Construction order inside `PhysicsSceneData` (members are destroyed in reverse order; the filter
objects must outlive `JPH::PhysicsSystem`, whose `Init` documents "the instance needs to stay alive"):

1. `JoltBroadPhaseLayerInterface`, `JoltObjectVsBroadPhaseLayerFilter`, `JoltObjectLayerPairFilter`
   (holds the scene's `CollisionMatrix` copy).
2. `JoltContactListener`.
3. `Scope<JPH::TempAllocatorImplWithMallocFallback>`.
4. `Scope<JPH::PhysicsSystem>`:
   `Init(MaxBodies, 0 /*auto mutexes*/, MaxBodyPairs, MaxContactConstraints, bp, objVsBp, pairs)`,
   `SetGravity`, `SetContactListener(&listener)`, `SetCombineFriction(&CombineFriction)`,
   `SetCombineRestitution(&CombineRestitution)`. Keep `PhysicsSettings` defaults
   (10 velocity / 2 position iterations, sleeping on, `mTimeBeforeSleep = 0.5`).
5. Body records (`std::map<UUID, Scope<BodyRecord>>`, ordered for determinism) and character
   records; `std::unordered_map<entt::entity, BodyRecord*>` for O(1) lookup;
   `std::unordered_map<uint32_t /*BodyID*/, BodyRecord*>` for event resolution.

`OnRuntimeStart` builds every body (§7.6) in UUID order, adds them in two batches
(`AddBodiesPrepare`/`AddBodiesFinalize`, one with `EActivation::DontActivate` for static bodies, one
with `EActivation::Activate` for the rest) and calls `OptimizeBroadPhase()` once (Jolt docs: adding
bodies one at a time leaves an inefficient broadphase). `OnRuntimeStop` removes and destroys all
bodies (`RemoveBodies` + `DestroyBodies`), destroys characters, then the `JPH::PhysicsSystem`.

## 6. Layers

### 6.1 Encoding

The 16-bit `JPH::ObjectLayer` packs the user layer (`EntityInfoComponent::Layer`, 0–31) and a body
class (2 bits):

```cpp
enum class BodyClass : uint8_t
{
	Static = 0,         // static solids (no Rigidbody); never active
	Moving = 1,         // dynamic/kinematic rigidbodies, character inner bodies
	StaticSensor = 2    // triggers of entities without Rigidbody (kinematic, always-active sensors, §7.5)
};

constexpr JPH::ObjectLayer MakeObjectLayer(uint32_t userLayer, BodyClass bodyClass)
{
	return JPH::ObjectLayer((userLayer << 2) | uint32_t(bodyClass));
}
constexpr uint32_t GetUserLayer(JPH::ObjectLayer layer) { return uint32_t(layer) >> 2; }
constexpr BodyClass GetBodyClass(JPH::ObjectLayer layer) { return BodyClass(uint32_t(layer) & 3u); }
```

The task brief asked for "user layer × static/moving"; the third class exists because Unity's
static triggers must (a) detect sleeping bodies, which requires an active kinematic sensor, and
(b) not interact with static geometry or with other static triggers. A dedicated class lets the
broadphase reject those pairs before any narrow-phase work **[verified, probe K]**.

### 6.2 Broadphase layers

Three trees: `NonMoving = 0` (class Static), `Moving = 1` (class Moving), `StaticSensor = 2`.

```cpp
class JoltBroadPhaseLayerInterface final : public JPH::BroadPhaseLayerInterface
{
public:
	JPH::uint GetNumBroadPhaseLayers() const override { return 3; }
	JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override
	{
		switch (GetBodyClass(layer))
		{
			case BodyClass::Static:       return BroadPhaseLayers::NonMoving;
			case BodyClass::Moving:       return BroadPhaseLayers::Moving;
			case BodyClass::StaticSensor: return BroadPhaseLayers::StaticSensor;
		}
		return BroadPhaseLayers::NonMoving;
	}
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
	// Pure virtual only when Jolt's profiler is compiled in (BroadPhaseLayer.h:74).
	const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override;
#endif
};

class JoltObjectVsBroadPhaseLayerFilter final : public JPH::ObjectVsBroadPhaseLayerFilter
{
public:
	bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer tree) const override
	{
		switch (GetBodyClass(layer))
		{
			case BodyClass::Moving: return true;                                // statics, movers, static triggers
			case BodyClass::Static:
			case BodyClass::StaticSensor: return tree == BroadPhaseLayers::Moving; // only movers matter
		}
		return false;
	}
};
```

### 6.3 Pair filter and the collision matrix

```cpp
class JoltObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter
{
public:
	bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override
	{
		if (!m_Matrix.Collides(GetUserLayer(a), GetUserLayer(b)))
			return false;
		return GetBodyClass(a) == BodyClass::Moving || GetBodyClass(b) == BodyClass::Moving;
	}
	CollisionMatrix& GetMatrix() { return m_Matrix; }
private:
	CollisionMatrix m_Matrix;
};
```

`CollisionMatrix` stores `std::array<uint32_t, 32> Rows` (bit `j` of row `i` = layers `i` and `j`
collide); `SetCollides(i, j, value)` always writes both `(i, j)` and `(j, i)` because Jolt requires
`ShouldCollide(A, B) == ShouldCollide(B, A)` (Architecture.md of Jolt, "Collision Filtering").
`ProjectSettings::Physics::CollisionMatrix` is loaded as 32 unsigned integers; the loader warns and
symmetrizes (logical AND) asymmetric input.

The filter is read concurrently by Jolt workers during `Update`; it is written only on the main
thread between updates (`PhysicsScene::SetIgnoreLayerCollision`, Unity's
`Physics.IgnoreLayerCollision`), so no synchronization is needed. Jolt finds broadphase pairs for
active bodies every step, so a matrix change takes effect at the next step: existing contacts between
newly ignored layers receive `OnContactRemoved` in that step and the bodies pass through each other
**[verified, probe O]**. Changing an entity's `Layer` calls `BodyInterface::SetObjectLayer` (§9),
with the same next-step effect **[verified]**. Bodies that are asleep are not re-paired until they
wake, so activate the bodies of an affected layer when the matrix changes at runtime.

Rules the class bits encode (all **[verified]** with the probe): static–static, static–static-trigger
and static-trigger–static-trigger pairs never reach the narrow phase; any pair with a mover is
tested. Jolt then applies its own motion-type rule (`Body::sFindCollidingPairsCanCollide`,
`Body.inl:30`): at least one body dynamic, or a kinematic body meets a sensor, or one body has
`CollideKinematicVsNonDynamic`.

## 7. Bodies from components

### 7.1 Who owns a body (Unity's "attached rigidbody")

- An entity with `RigidbodyComponent` owns one **moving body** containing its own colliders and the
  colliders of every active descendant that has neither a `RigidbodyComponent` nor a
  `CharacterControllerComponent` (the walk stops at such descendants: they own their subtree).
  This is Unity's compound-across-children behaviour. **Contract change**: Architecture §4.9 only
  mentions same-entity compounds (§22).
- An entity with colliders, no `RigidbodyComponent`, and no ancestor that owns a moving body is
  **static** (Unity semantics) and owns up to two bodies: a static **solid body** for its non-trigger
  colliders and a **trigger body** for its trigger colliders (§7.5).
- An entity with `CharacterControllerComponent` owns a `CharacterVirtual` (§12). A
  `RigidbodyComponent` or collider on the same entity is ignored with a warning (Unity warns too).
- A `RigidbodyComponent` without any collider gets a `JPH::EmptyShape` (mass 1, inertia identity,
  scaled by the mass override) and still simulates **[verified: falls 4.9 m in 1 s]**.
- Inactive entities (`IsActiveInHierarchy() == false`) contribute nothing.

### 7.2 `BodyRecord`

```cpp
struct ColliderSlot                    // one per collider component that is part of the body
{
	UUID ColliderEntity;
	ColliderType Type;                 // Box, Sphere, Capsule, Mesh
	bool IsTrigger = false;
	float Friction = 0.6f;
	float Restitution = 0.0f;
	const JPH::Shape* ChildShape = nullptr;   // compound child pointer (query/character trigger filtering)
};

struct BodyRecord
{
	UUID OwnerEntity;
	JPH::BodyID Body;                  // solid or moving body
	JPH::BodyID TriggerBody;           // static entities with trigger colliders only
	BodyKind Kind;                     // Static, Dynamic, Kinematic
	std::vector<ColliderSlot> Slots;   // index == compound child user data
	bool HasMixedTriggers = false;     // moving body with solid and trigger slots
	ContactEventMask EventMask = ContactEventMask::All;
	// Sync state (main thread only)
	RigidbodyComponent CachedRigidbody;            // field diffing (§9)
	std::vector<ColliderSnapshot> CachedColliders;
	glm::vec3 CachedWorldScale{ 1.0f };
	uint32_t CachedLayer = 0;
	Pose LastSyncedWorldPose;          // pose we last read from or wrote to the transform
	Pose PreviousPose, CurrentPose;    // interpolation (dynamic only)
	std::optional<Pose> PendingMoveTarget;          // MovePosition/MoveRotation
	bool Failed = false;               // creation failed; retried only after a component change
};
```

`BodyCreationSettings::mUserData = reinterpret_cast<uint64_t>(BodyRecord*)`. A pointer (not an
index) is required because Jolt's friction/restitution combine functions are plain function pointers
without a context argument (`ContactConstraintManager::CombineFunction`), so per-collider material
data must be reachable from `const JPH::Body&`. Records are individually heap-allocated
(`Scope<BodyRecord>`), never moved while a body references them, and destroyed only after their
bodies. Character inner bodies point at their character record the same way.

Do not store Jolt SIMD types (`JPH::Vec3`, `JPH::Quat`, `JPH::RVec3`, 16-byte aligned) in engine
structs: MSVC `/W4` emits C4324 ("structure was padded due to alignment specifier") and `/WX` turns it
into an error. Store glm values and convert at the call site (`Jolt/JoltUtils.h`):

```cpp
inline JPH::Vec3 ToJolt(const glm::vec3& v) { return JPH::Vec3(v.x, v.y, v.z); }
inline JPH::RVec3 ToJoltR(const glm::vec3& v) { return JPH::RVec3(v.x, v.y, v.z); }
inline JPH::Quat ToJolt(const glm::quat& q) { return JPH::Quat(q.x, q.y, q.z, q.w); }   // Jolt: x,y,z,w
inline glm::vec3 FromJolt(JPH::Vec3Arg v) { return { v.GetX(), v.GetY(), v.GetZ() }; }
inline glm::quat FromJolt(JPH::QuatArg q) { return glm::quat::wxyz(q.GetW(), q.GetX(), q.GetY(), q.GetZ()); }
```

glm 1.0.3's four-argument `glm::quat` constructor is `(w, x, y, z)` unless
`GLM_FORCE_QUAT_DATA_XYZW` is defined (`type_quat.hpp:82`); `glm::quat::wxyz` is unambiguous either
way.

### 7.3 Shapes per collider

World scale `S` = scale decomposed from the collider entity's world matrix (lossy for sheared
hierarchies, like Unity's `lossyScale`). Primitive dimensions are **baked** into the leaf shape;
cooked mesh shapes are shared and scaled with `ScaledShape`.

| Collider | Leaf shape | Rules |
|---|---|---|
| Box | `JPH::BoxShapeSettings(halfExtent, convexRadius)` | `halfExtent = 0.5 · Size · abs(S)` (component-wise). Half extents of 0 are valid (flat box, convex radius clamps to 0) **[verified]**; negative sizes are clamped to 0 with a warning. `convexRadius = min(JPH::cDefaultConvexRadius /*0.05*/, 0.2 · minHalfExtent)`: Jolt only clamps the radius to the smallest half extent, which turns a 10 cm cube into a sphere. |
| Sphere | `JPH::SphereShapeSettings(r)` | `r = Radius · max(abs(S.x), abs(S.y), abs(S.z))` (Unity). `r ≤ 0` → collider skipped with a warning (Jolt: "Invalid radius"). |
| Capsule | `JPH::CapsuleShapeSettings(halfCylinder, r)` | Y axis. `r = Radius · max(abs(S.x), abs(S.z))`, `h = Height · abs(S.y)` (total), `halfCylinder = max(0, h/2 − r)`. Use the *settings* `Create()`: with `halfCylinder == 0` it returns a `SphereShape` (`CapsuleShape.cpp:54`) **[verified]**; the direct `CapsuleShape(halfHeight, r)` constructor asserts `halfHeight > 0`. |
| Mesh, `Convex = false` | cached `JPH::MeshShape` → `cached->ScaleShape(S)` | Static and kinematic bodies only. Triggers, dynamic rigidbodies and bodies that need `CollideKinematicVsNonDynamic` use the convex hull instead (warning once per entity, Unity requires convex there too). |
| Mesh, `Convex = true` | cached `JPH::ConvexHullShape` → `ScaleShape(S)` | Hull of all mesh positions. |

Scale validity: Jolt's `Shape::ScaleShape` errors only when the whole vector is zero; a single zero
component is silently replaced with `cMinScale = 1e-6` (`Shape.cpp:233`, `ScaleHelpers.h:39`)
**[verified]**. The engine therefore checks `abs(S.i) < 1e-6` itself: boxes accept it (flat), every
other collider is skipped with a warning naming the entity (Architecture checklist: zero/negative
scale). Negative scale is supported: primitives use `abs(S)`, `ScaledShape` handles inside-out meshes
and hulls.

Center offset: the compound child position is `Center ⊙ S` (signed, so mirroring works).

Mesh cooking (`JoltShapeCache`), from the `StaticMesh` CPU data (all submeshes concatenated):

```cpp
JPH::VertexList vertices;                    // JPH::Array<JPH::Float3>
JPH::IndexedTriangleList triangles;          // JPH::Array<JPH::IndexedTriangle>; IndexedTriangle(i0, i1, i2)
// ... fill from StaticMesh positions/indices (glTF front faces are CCW, which is what Jolt expects) ...
JPH::MeshShapeSettings settings(std::move(vertices), std::move(triangles));   // runs Sanitize()
JPH::Shape::ShapeResult result = settings.Create();
```

`MeshShapeSettings` removes degenerate/duplicate triangles; triangles are one-sided for simulation
(`MeshShape.h`), and `mActiveEdgeCosThresholdAngle` defaults to cos 5°. An empty mesh fails with
"Need triangles to create a mesh shape!" → collider skipped with an error log.

Convex hull: `JPH::ConvexHullShapeSettings(const JPH::Array<JPH::Vec3>& points, JPH::cDefaultConvexRadius)`.
The builder stops at `cMaxPointsInHull = 256` vertices and accepts the approximation
(`MaxVerticesReached`, `ConvexHullShape.cpp:59`), so dense meshes work. Degenerate input (coplanar or
collinear points) fails → fall back to a `BoxShape` of the mesh bounds and log a warning with the
entity and mesh names. Hull points are stored relative to the hull's center of mass:
`GetPoint(i) + GetCenterOfMass()` gives mesh-space positions (needed by the wireframes in §17).

**Requirement on the Asset module:** `StaticMesh` must keep CPU positions and indices for its whole
lifetime (Architecture §4.7 already keeps CPU data for headless use) and expose them per submesh.

### 7.4 Assembling the body shape

All slots go through one `JPH::StaticCompoundShapeSettings`:

```cpp
JPH::StaticCompoundShapeSettings compound;
for (uint32_t slot = 0; slot < slots.size(); ++slot)
	compound.AddShape(ToJolt(childPosition[slot]), ToJolt(childRotation[slot]), leaf[slot], slot); // user data = slot
JPH::Shape::ShapeResult result = compound.Create(tempAllocator);
```

`StaticCompoundShapeSettings::Create` picks the cheapest form itself: one child without offset → the
leaf, one child with offset → `RotatedTranslatedShape` (the Center case), two or more →
`StaticCompoundShape` (`StaticCompoundShape.cpp:24`) **[verified]**. Child user data survives only
in the compound case, so slot resolution special-cases single-collider bodies:

```cpp
uint32_t ResolveSlot(const BodyRecord& record, const JPH::Shape* root, const JPH::SubShapeID& id)
{
	if (record.Slots.size() <= 1)
		return 0;
	const JPH::Shape* shape = root;
	while (shape->GetType() == JPH::EShapeType::Decorated)       // OffsetCenterOfMassShape (§7.4)
		shape = static_cast<const JPH::DecoratedShape*>(shape)->GetInnerShape();
	const auto* compound = static_cast<const JPH::CompoundShape*>(shape);
	JPH::SubShapeID remainder;
	return compound->GetCompoundUserData(compound->GetSubShapeIndexFromID(id, remainder));
}
```

Never call this on sub-shape IDs from `OnContactRemoved` (they refer to the previous step's shape)
or for a body whose record changed shape since the ID was produced (§10.1, §10.3).

Descendant colliders of a rigidbody: for each slot compute `rel = inverse(bodyWorldRT) ·
colliderWorld` (`bodyWorldRT` = the body entity's world position/rotation without scale), decompose
`rel` into `(t, r, s)`; child position `= t + r · (Center ⊙ s)`, rotation `= r`, and the leaf is
built with scale `s`.

**Mass properties** (dynamic and kinematic bodies):

- All slots solid: `mOverrideMassProperties = EOverrideMassProperties::CalculateInertia`,
  `mMassPropertiesOverride.mMass = Mass` (inertia from the shapes' default density, scaled to `Mass`).
- Mixed solid/trigger: triggers must not shift the center of mass or inertia (PhysX excludes
  trigger shapes from mass computations, so Unity does too — **[unverified]** against Unity itself,
  chosen as the physically meaningful behaviour). Build `solid` (solid slots only) and `full`
  (all slots); `JPH::MassProperties mass = solid->GetMassProperties(); mass.ScaleToMass(Mass);`;
  body shape `= JPH::OffsetCenterOfMassShapeSettings(solid->GetCenterOfMass() -
  full->GetCenterOfMass(), full).Create()`; `mOverrideMassProperties = MassAndInertiaProvided`,
  `mMassPropertiesOverride = mass`.
- Only triggers or no collider: `CalculateInertia` on the full (or empty) shape.
- `Mass` is clamped to `[1e-6, 1e9]` with a warning once per entity (Jolt asserts
  `mMass > 0` in `MotionProperties::SetMassProperties`).

`StaticCompoundShape` recenters children around the compound's center of mass; Jolt keeps the body
*origin* (`Body::GetPosition`) at the entity position, so write-back needs no COM correction.

### 7.5 Triggers

- **Static entity triggers** → separate trigger body: `EMotionType::Kinematic`, `mIsSensor = true`,
  class `StaticSensor`, added with `EActivation::Activate`. Jolt keeps active sensors awake forever
  (`Body::UpdateSleepStateInternal` returns `CannotSleep` for sensors) and an active sensor keeps
  reporting contacts with *sleeping* bodies **[verified, probe D]**. A `Static` sensor would lose the
  contact (and we would emit a false exit) as soon as the overlapping body sleeps (Jolt docs,
  "Sensors"). No `CollideKinematicVsNonDynamic`: Unity sends no trigger messages between a static
  trigger and static colliders.
- **Rigidbody with only trigger colliders** → the moving body itself is a sensor (`mIsSensor =
  true`). Kinematic: set `mCollideKinematicVsNonDynamic = true` so it detects static colliders (Unity
  sends trigger messages for kinematic-trigger vs static collider) **[verified, probe K]**, unless
  the body contains a `MeshShape` (mesh-vs-mesh is unsupported in Jolt and asserts "Unsupported shape
  pair", `CollisionDispatch.cpp:23`).
- **Rigidbody with solid and trigger colliders** (one body, the trigger moves exactly with it):
  `HasMixedTriggers = true`, `mUseManifoldReduction = false` (manifold reduction merges contacts of
  different sub-shapes with similar normals, which would lose the trigger sub-shape ID; `Body.h`
  `SetUseManifoldReduction` docs), and the contact listener sets `ioSettings.mIsSensor = true` for
  every `OnContactAdded`/`OnContactPersisted` whose sub-shape on either side resolves to a trigger
  slot. Jolt then creates no contact constraint (`ContactConstraintManager.cpp:914`) and the CCD
  path ignores the contact as well (`PhysicsSystem.cpp:2080`) **[verified, probe E: the solid box
  rests on the floor while the larger trigger sphere passes into it]**. Turning a sensor contact into a
  solid one is not allowed (Jolt asserts), only the reverse.
- Sensors only support `EMotionQuality::Discrete` (`PhysicsSystem.cpp:1664`): `ContinuousCollision`
  is ignored on sensor bodies.

### 7.6 `BodyCreationSettings` mapping

`JPH::BodyCreationSettings settings(shape, ToJoltR(worldPosition), ToJolt(worldRotation), motionType, objectLayer);`

| Setting | Value |
|---|---|
| `mMotionType` | Static entity → `Static` (solid body) / `Kinematic` (trigger body); `IsKinematic` → `Kinematic`; else `Dynamic`. Dynamic with all six axes frozen → `Kinematic` + warning once (Jolt: `EAllowedDOFs::None` "is not valid and will crash"). |
| `mObjectLayer` | `MakeObjectLayer(EntityInfo.Layer, class)` |
| `mUserData` | `BodyRecord*` |
| `mIsSensor` | §7.5 |
| `mCollideKinematicVsNonDynamic` | §7.5 |
| `mUseManifoldReduction` | `!HasMixedTriggers` |
| `mAllowedDOFs` | `EAllowedDOFs::All` minus `TranslationX/Y/Z` for `FreezePosition` and `RotationX/Y/Z` for `FreezeRotation`. Jolt locks are **world-space** axes (changed in v5.0, APIChanges 20240216), like PhysX/Unity. Dynamic only. |
| `mMotionQuality` | `ContinuousCollision && !sensor ? LinearCast : Discrete`. LinearCast does "time stealing" (a fast body stops at the first hit for the rest of the step) and does not protect against fast *rotation* (Jolt docs, CCD). |
| `mLinearDamping`, `mAngularDamping` | Component values; negative → 0 with a warning (`MotionProperties` asserts ≥ 0). Jolt integrates `v *= max(0, 1 − c·dt)`, Unity `v *= 1/(1 + c·dt)`: close for small values. |
| `mGravityFactor` | `UseGravity ? 1 : 0` |
| `mOverrideMassProperties`, `mMassPropertiesOverride` | §7.4 |
| `mFriction`, `mRestitution` | First slot's values (informational: our combine functions read the slots) |
| `mAllowSleeping` | `true` (Unity bodies sleep); sensors never sleep anyway |
| `mMaxLinearVelocity`, `mMaxAngularVelocity` | Jolt defaults (500 m/s, 0.25·π·60 rad/s) |

`BodyInterface::CreateBody(settings)` returns `nullptr` when `MaxBodies` is exhausted → error log
naming the entity and the limit, `record.Failed = true`, no physics for that entity (§16).

### 7.7 Friction and restitution

Unity's default `PhysicMaterial` combine mode is Average for both values; Jolt's defaults are
geometric mean and max (Jolt docs, "Friction and Restitution"). Install Unity-compatible combine
functions (called from worker threads; they only read immutable-during-update data):

```cpp
static float CombineFriction(const JPH::Body& a, const JPH::SubShapeID& sa, const JPH::Body& b, const JPH::SubShapeID& sb)
{
	return 0.5f * (SlotOf(a, sa).Friction + SlotOf(b, sb).Friction);
}
```

`SlotOf` = `reinterpret_cast<const BodyRecord*>(body.GetUserData())` + `ResolveSlot` (§7.4). Bodies
without a record (none exist today) fall back to `body.GetFriction()`. Combined values must not be
negative (Jolt docs): component fields are clamped to `[0, ∞)` for friction and `[0, 1]` for
restitution.

## 8. The fixed step

`PhysicsScene::OnFixedUpdate(Timestep fixedDt)` runs inside the scene's fixed loop after the scripts'
`OnFixedUpdate` (Architecture §4.5 update order). World transforms must be current when it starts
(Architecture: recomputed for dirty subtrees "before physics").

```text
OnFixedUpdate(fixedDt):
 1. ApplyStructuralChanges()   pending creations/removals/rebuilds (§9), batched, in UUID order
 2. SyncFieldsFromComponents() diff cached component fields → setters (§9.2)
 3. SyncPosesFromTransforms(fixedDt)
      static solid/trigger bodies : world pose changed → SetPositionAndRotation(DontActivate)
                                    + ActivateBodiesInAABox(old ∪ new bounds)
      kinematic bodies            : PendingMoveTarget            → MoveKinematic(target, fixedDt), WriteBack = true
                                    transform pose != LastSyncedWorldPose (user edit, bitwise compare)
                                                                 → MoveKinematic(transform pose, fixedDt),
                                                                   LastSyncedWorldPose = transform pose
                                    otherwise, velocity != 0     → SetLinearAndAngularVelocity(0, 0)
      dynamic bodies              : transform pose != LastSyncedWorldPose (user edit, bitwise compare)
                                    → SetPositionAndRotation(Activate), PreviousPose = CurrentPose = new pose
                                    PendingMoveTarget → SetPositionAndRotation(Activate), keep PreviousPose
 4. m_Listener.BeginStep()
 5. JPH::EPhysicsUpdateError error = system.Update(fixedDt, CollisionSteps, &tempAllocator, &jobSystem)
    error != None → rate-limited warning naming the limit to raise (§16)
 6. WriteBackPoses()           for each dynamic, non-sleeping record and each kinematic record with WriteBack
                               (UUID order, parents before children):
                                 PreviousPose = CurrentPose; CurrentPose = body pose;
                                 if !Interpolate → write CurrentPose to TransformComponent now
                               records that fell asleep: PreviousPose = CurrentPose (stop interpolating)
 7. ProcessContactEvents()     §10: resolve, sort, dispatch to IPhysicsContactHandler(s)
```

A kinematic body moved by `MovePosition` must be written back (step 6), otherwise the next step
would see the stale transform as a user edit and move the body back.

Step 3 details:

- **Kinematic bodies keep their velocity.** `MoveKinematic` only sets a velocity
  (`Body::MoveKinematic`, `Body.cpp:81`); if no new target arrives the body keeps moving
  **[verified, probe B: x = 1 after the move, x = 2 one step later]**. Step 3 therefore zeroes the
  velocity of kinematic bodies whose target did not change.
- Transform-driven kinematic bodies follow `TransformComponent` edits (Architecture: "Kinematic bodies
  follow transform edits (MoveKinematic)"). With a 30 fps script and 60 Hz physics the platform moves
  the whole delta in the first step and rests in the second; `Rigidbody.MovePosition` from
  `OnFixedUpdate` gives smooth motion, exactly as in Unity.
- Moving a static body never wakes sleeping neighbours by itself; Jolt docs ("Sleeping") recommend
  `ActivateBodiesInAABox`. Use the default broadphase/object-layer filters for the box query.
- `SetPositionAndRotation` on a dynamic body keeps its velocity (Unity keeps velocity on a transform
  teleport).

Write-back (step 6): `BodyInterface::GetPositionAndRotation(id, pos, rot)` returns the body origin
(not the COM). Convert to the entity's local space with the parent's current world matrix
(`local = inverse(parentWorld) · world`, scale unchanged); record `LastSyncedWorldPose` = the world
pose written, so step 3 of the next step sees "no user edit". Iterate dynamic records rather than
`PhysicsSystem::GetActiveBodies` when determinism of write order matters; the active list's order is
non-deterministic (Jolt docs, "Deterministic Simulation").

**Render interpolation.** After the frame's fixed steps and **before** the scripts' `OnUpdate` (as Unity
does: a camera that follows a body sees it where this frame draws it), the scene calls physics with
`alpha = accumulator / fixedDt` (`ISceneSystem::OnAfterFixedUpdates`). While the fixed steps run (`OnBeforeFixedUpdate` to
`OnAfterFixedUpdates`) the same records' transforms show the simulated pose, which is what Unity's scripts
see in `FixedUpdate`: the usual `MovePosition(transform.position + velocity * dt)` went at half its speed
while they showed the interpolated one.

```cpp
void PhysicsScene::Interpolate(float alpha)
{
	for (BodyRecord* record : m_InterpolatedRecords)          // dynamic + MovePosition-driven kinematic
	{
		Pose pose;
		pose.Position = glm::mix(record->PreviousPose.Position, record->CurrentPose.Position, alpha);
		pose.Rotation = glm::slerp(record->PreviousPose.Rotation, record->CurrentPose.Rotation, alpha);
		WriteWorldPose(*record, pose);          // also updates LastSyncedWorldPose (exact value written)
	}
}
```

Unity writes interpolated poses into `Transform` too, while `Rigidbody.position` returns the
simulation pose; our `Rigidbody` getters read the body, not the transform. When no fixed step ran
this frame `alpha` still advances, so motion stays smooth at high frame rates. Teleports reset
`PreviousPose` (no smear).

## 9. Runtime changes

### 9.1 Structural changes

`OnComponentAdded/Removed` (Rigidbody, any collider, CharacterController), `OnEntityCreated`,
activation changes and parent changes mark the affected **owner** dirty (for a collider entity: the
owner found by walking up to the nearest `Rigidbody`/`CharacterController` ancestor, else itself).
Dirty owners are processed at the next fixed step (step 1), not inside the callback: callbacks can
fire in the middle of a script, and batching keeps the order deterministic. Like Unity with
`autoSyncTransforms = false`, a collider added this frame is invisible to queries until the next step.

| Change | Action |
|---|---|
| Body class or motion type family changes (static ↔ rigidbody, triggers appear/disappear on a static entity, Rigidbody added/removed) | Destroy and recreate the body/bodies (Jolt cannot turn a static body without `mAllowDynamicOrKinematic` into a moving one). Preserve linear/angular velocity when a moving body is recreated as moving. |
| Collider set, collider fields affecting geometry (`Size`, `Center`, `Radius`, `Height`, `Mesh`, `Convex`, `IsTrigger` on a rigidbody), world scale, descendant relative transform | Rebuild the shape → `BodyInterface::SetShape(id, shape, false /*keep our mass*/, EActivation::Activate)`; then reapply mass properties under `JPH::BodyLockWrite` (`MotionProperties::SetMassProperties(allowedDOFs, mass)`). `SetShape` keeps the body origin fixed while the COM moves (`Body::UpdateCenterOfMassInternal`) and invalidates the body's contact cache. Passing `true` would recompute mass from density and drop the override. |
| Entity destroyed / deactivated | `RemoveBodies` + `DestroyBodies` (destroyed) or `RemoveBody` only (deactivated; re-`AddBody` on activation), `ActivateBodiesInAABox(old bounds)` so stacks fall (Jolt does not wake neighbours on removal), emit `Exit` events to surviving partners (§10.3). |
| `EntityInfo.Layer` | `BodyInterface::SetObjectLayer(id, MakeObjectLayer(layer, class))` |

`OnEntityDestroyed` must run before EnTT storage is released; the scene defers runtime destruction to
the end of the frame (Architecture §4.5), outside `PhysicsSystem::Update`, so removing bodies there
is safe.

### 9.2 Field changes without notifications

Reflection setters (inspector during Play, Lua, C#) do not notify systems. `SyncFieldsFromComponents`
compares each record's cached `RigidbodyComponent`/collider fields with the live components (a few
dozen floats per body per step) and applies only differences:

| Field | Jolt call |
|---|---|
| `Mass`, `FreezePosition`, `FreezeRotation` | `BodyLockWrite` → `GetMotionProperties()->SetMassProperties(newDOFs, massFromShape.ScaleToMass(Mass))`, then `BodyInterface::SetLinearAndAngularVelocity(current)` so velocity on newly locked axes is masked (`LockTranslation`/`LockAngular`). All six frozen → recreate as kinematic. |
| `LinearDamping`, `AngularDamping` | `BodyLockWrite` → `SetLinearDamping`/`SetAngularDamping` (not on `BodyInterface`) |
| `UseGravity` | `BodyInterface::SetGravityFactor(id, 0 or 1)` |
| `IsKinematic` | `BodyInterface::SetMotionType(id, Kinematic/Dynamic, EActivation::Activate)`; on → zero the velocity first (otherwise it keeps moving, §8); also update `CollideKinematicVsNonDynamic` (`BodyLockWrite` → `Body::SetCollideKinematicVsNonDynamic`) and `InvalidateContactCache`. A non-convex mesh slot forces a shape rebuild (§7.3). |
| `ContinuousCollision` | `BodyInterface::SetMotionQuality` |
| `Interpolate` | record flag only |
| `Friction`, `Restitution` | record slot only (read by the combine functions next step) |

## 10. Contact and trigger events

### 10.1 Listener rules (Jolt 5.7, `ContactListener.h`)

- Callbacks run on Jolt worker threads, concurrently, while **all bodies are locked**: use only the
  `const JPH::Body&` arguments and `...NoLock` interfaces; any locking call deadlocks. Never modify
  physics state. All callbacks for one body pair are serialized.
- `OnContactAdded`/`OnContactPersisted`: body 1 has the smaller `BodyID` (not necessarily the
  dynamic one) **[verified]**. `inManifold.mWorldSpaceNormal` points from body 1 towards body 2
  ("direction along which to move body 2 out of collision"); contact points are relative to
  `mBaseOffset` (`GetWorldSpaceContactPointOn1/2(i)`). Velocities are pre-solve; the impulse is
  unknown at this point.
- At most one Added/Persisted/Removed per body/sub-shape pair per collision step; a `LinearCast`
  body may get Added then Persisted in the same step.
- `OnContactRemoved(const JPH::SubShapeIDPair&)` gets **only** the two `BodyID`s and `SubShapeID`s.
  The bodies may already be removed and destroyed; Removed callbacks for a body removed between
  steps arrive in the *next* `Update` **[verified, probe J]**, by which time the `BodyID` index may
  even be reused with a new sequence number. Sub-shape IDs refer to the previous step's shape. Do
  not touch bodies in this callback.
- Sleep: when a body falls asleep its contacts receive `OnContactRemoved` in the *following* step,
  with the body inactive **[verified, probe C/D]**; contacts with active (kinematic) sensors
  persist. Waking a sleeping body that still touches something produces `OnContactAdded` in the
  same step, even if it is launched away in that step (contacts are found at the start of the step)
  **[verified, probe M]**.
- Pairs with a body removed via `RemoveBody` produce no callback during `RemoveBody` itself.

### 10.2 Raw capture (worker threads)

```cpp
enum class RawContactPhase : uint8_t { Added = 0, Persisted, Removed };

struct RawContact
{
	RawContactPhase Phase;                    // Added, Persisted, Removed
	uint32_t Body1, Body2;                    // BodyID::GetIndexAndSequenceNumber()
	uint32_t SubShape1, SubShape2;            // SubShapeID::GetValue()
	const BodyRecord* Record1 = nullptr;      // Added/Persisted only
	const BodyRecord* Record2 = nullptr;
	uint16_t Slot1 = 0, Slot2 = 0;            // resolved against the current shapes (Added/Persisted)
	bool IsTrigger = false;
	glm::vec3 Point{ 0.0f }, Normal{ 0.0f };  // world, normal from 1 to 2
	glm::vec3 RelativeVelocity{ 0.0f };       // v2 - v1 (COM velocities)
	float NormalImpulse = 0.0f;               // EstimateCollisionResponse, Added only, on request
};
```

`JoltContactListener` appends into a pre-sized `std::vector<RawContact>` through
`std::atomic<uint32_t>` slot reservation (no lock); reservations beyond capacity go to a
mutex-protected overflow vector, and after the step the main thread grows the primary buffer to the
next power of two so the steady state does no heap work (AGENTS: no per-frame heap churn).

Per callback:

1. Read both records from `GetUserData()`, resolve `Slot1/Slot2` and compute `IsTrigger =
   body1.IsSensor() || body2.IsSensor() || slot1.IsTrigger || slot2.IsTrigger`. For mixed bodies set
   `ioSettings.mIsSensor = true` when a trigger slot is involved. This step always runs, in Added
   **and** Persisted (Jolt rebuilds `ContactSettings` every step), whether or not anyone listens.
2. Recording: skip Added/Persisted when neither record's event mask wants this kind of event
   (bodies nobody listens to cost nothing beyond the call). Consequence: an entity that gains a
   mask while already touching gets no `Enter` for that existing contact.
3. Solid contacts between two non-dynamic bodies (possible with `CollideKinematicVsNonDynamic`)
   produce no collision events (Unity: kinematic vs static/kinematic sends no collision messages):
   keep the raw contact only if it is a trigger contact.
4. Added solid contacts with a `CollisionEnter` listener on either side:
   `JPH::CollisionEstimationResult estimate; JPH::EstimateCollisionResponse(body1, body2, manifold,
   estimate, ioSettings, physicsSettings.mMinVelocityForRestitution, 10);` and
   `NormalImpulse = Σ estimate.mContactImpulse` (5.7 signature takes `ContactSettings`, APIChanges
   20261018). Collision `Stay` events carry `NormalImpulse = 0` (documented limitation: Jolt exposes no
   solved impulses).
5. Removed: store BodyIDs/SubShapeIDs only.

No logging, no allocation (except overflow), no glm normalization of possibly-zero vectors in
callbacks.

### 10.3 Main-thread pair tracking

Events are per **entity pair and kind** (collision vs trigger), Unity's granularity is per collider
pair but our entities hold at most one collider per type; contacts between several slots of the same
two entities are aggregated.

State (main thread):

- `std::unordered_map<SubShapeKey, PairRef> m_SubShapeContacts` keyed by the 4-tuple
  `(Body1, SubShape1, Body2, SubShape2)`, storing the entity pair/kind resolved at Added time.
  Removed callbacks are resolved through this map only (never against current shapes, §10.1); unknown
  keys (bodies removed earlier, cache overflow) are ignored.
- `std::unordered_map<PairKey, PairState>` with `PairState { int Count; bool Dormant; bool
  TouchedThisStep; CollisionData Last; }`, `PairKey = (min(UUID), max(UUID), kind)`.

After `Update`:

```text
for each raw Added:     sub-shape entry insert; pair.Count++;
                        if pair was Dormant → Dormant = false (no Enter: Unity sends none on wake)
                        else if Count == 1 → Enter
for each raw Persisted: pair.TouchedThisStep = true (unknown key → treat as Added)
for each raw Removed:   look up and erase the sub-shape entry; pair.Count--
                        if Count == 0:
                           both bodies still exist && both inactive now (IsActive false or static)
                              → Dormant = true            (fell asleep: Unity sends no Exit)
                           else → Exit
for each Dormant pair:  if either body is active now and no Added arrived this step → Exit
for each Count>0 pair:  Stay if TouchedThisStep and the non-trigger side is awake
                        (Unity sends no Stay for sleeping bodies; active sensors keep reporting)
```

Removing a body (entity destroyed, deactivated, collider removed, body recreated) immediately emits
`Exit` for each of its pairs to the **surviving** entity and erases the pair and sub-shape entries.
**Deviation:** Unity sends no `OnTriggerExit`/`OnCollisionExit` when a collider is disabled or
destroyed; that is a well-known source of stuck counters, so we notify the survivor. The destroyed
side receives nothing. A body recreated because of a structural change re-enters on its next
contact (Exit then Enter), which matches Unity's behaviour when colliders are re-enabled.

### 10.4 Dispatch

Events of one step are sorted by `(EntityA UUID, EntityB UUID, kind, phase)` and delivered to the
registered `IPhysicsContactHandler`s (the Lua scripting system, the C# bridge) on the main thread,
inside `OnFixedUpdate`, after the step: Architecture order "physics step → contact/trigger
callbacks". Physics does not include Scripting (module map); Scripting registers itself:

```cpp
enum class ContactPhase : uint8_t { Enter = 0, Stay, Exit };

struct CollisionEvent
{
	ContactPhase Phase;
	Entity EntityA, EntityB;          // collider owners
	Entity BodyEntityA, BodyEntityB;  // rigidbody owners (== collider owner for static entities)
	glm::vec3 Point{ 0.0f };          // world
	glm::vec3 Normal{ 0.0f };         // from A to B; flip for B's view
	glm::vec3 RelativeVelocity{ 0.0f };
	glm::vec3 Impulse{ 0.0f };        // Normal * NormalImpulse (Enter only)
};

struct TriggerEvent { ContactPhase Phase; Entity TriggerEntity, OtherEntity; Entity OtherBodyEntity; };

class IPhysicsContactHandler
{
public:
	virtual ~IPhysicsContactHandler() = default;
	virtual void OnCollision(const CollisionEvent& event) = 0;
	virtual void OnTrigger(const TriggerEvent& event) = 0;
};
```

In Unity, scripts on a Rigidbody's object also receive the messages of the colliders on its child
objects. The scripting layer therefore delivers each event to the collider owner and, if different,
to the body owner, with the normal flipped for the B side (Unity's `ContactPoint.normal` points away
from the other collider).
For a trigger contact, `TriggerEntity` is the side whose slot is a trigger (both if both are).

Handlers may call any physics API (forces, queries, `Destroy` — deferred by the scene, adding
components — deferred to the next step). Dispatch iterates a buffer swapped out before the loop so
re-entrant calls are safe.

`PhysicsScene::SetContactEventMask(Entity, ContactEventMask)` (bits: `CollisionEnter`,
`CollisionStay`, `CollisionExit`, `TriggerEnter`, `TriggerStay`, `TriggerExit`) lets Scripting
declare which callbacks an entity's behaviours define; it is read by the worker-thread filter in
§10.2. Default: all bits for entities with scripts, none otherwise.

## 11. Queries

All queries run on the main thread outside `Update`, use the locking `NarrowPhaseQuery`
(`PhysicsSystem::GetNarrowPhaseQuery()`), and return deterministic results.

```cpp
constexpr uint32_t AllLayers = 0xFFFFFFFFu;

struct RaycastHit
{
	Entity HitEntity;           // collider owner
	Entity BodyEntity;          // rigidbody owner or HitEntity
	glm::vec3 Point{ 0.0f };
	glm::vec3 Normal{ 0.0f };
	float Distance = 0.0f;
};

bool     Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, RaycastHit& outHit, uint32_t layerMask = AllLayers, QueryTriggerInteraction triggers = QueryTriggerInteraction::UseGlobal) const;
uint32_t RaycastAll(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, std::vector<RaycastHit>& outHits, uint32_t layerMask = AllLayers, QueryTriggerInteraction triggers = QueryTriggerInteraction::UseGlobal) const;
bool     SphereCast(const glm::vec3& origin, float radius, const glm::vec3& direction, float maxDistance, RaycastHit& outHit, uint32_t layerMask = AllLayers, QueryTriggerInteraction triggers = QueryTriggerInteraction::UseGlobal) const;
uint32_t OverlapSphere(const glm::vec3& center, float radius, std::vector<Entity>& outEntities, uint32_t layerMask = AllLayers, QueryTriggerInteraction triggers = QueryTriggerInteraction::UseGlobal) const;
uint32_t OverlapBox(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation, std::vector<Entity>& outEntities, uint32_t layerMask = AllLayers, QueryTriggerInteraction triggers = QueryTriggerInteraction::UseGlobal) const;
```

Input validation (invalid input is never an assertion): `direction` is normalized; zero length,
NaN/Inf origin, `maxDistance ≤ 0`, `radius ≤ 0` or non-finite values → return no hit and log a
warning (rate-limited, with the caller-visible API name). `maxDistance = +∞` (Unity's default) is
clamped to `MaxQueryDistance = 1e5 m`; Jolt expects a finite `direction · length` and precision is
poor beyond ~5 km anyway (Jolt docs, "Big Worlds").

Filters (`Jolt/JoltQueryFilters.h`):

- `LayerMaskObjectLayerFilter : JPH::ObjectLayerFilter` — `ShouldCollide(layer)`:
  `(mask >> GetUserLayer(layer)) & 1`.
- `QueryBroadPhaseFilter : JPH::BroadPhaseLayerFilter` — all trees, minus `StaticSensor` when
  triggers are excluded.
- `QueryBodyFilter : JPH::BodyFilter` — `ShouldCollideLocked(const JPH::Body& body)`:
  `!body.IsSensor()` when triggers are excluded.
- `QueryShapeFilter : JPH::ShapeFilter` — only for mixed rigidbodies: uses `mBodyID2` to find the
  record and rejects `inShape2` pointers equal to a trigger slot's `ChildShape`; implement both
  `ShouldCollide` overloads (ray/point and shape-vs-shape).

`UseGlobal` resolves to `PhysicsSceneSpecification::QueriesHitTriggers` (Unity default `true`).

Raycast:

```cpp
JPH::RRayCast ray(ToJoltR(origin), ToJolt(direction * distance));
JPH::RayCastSettings settings;
settings.SetBackFaceMode(JPH::EBackFaceMode::IgnoreBackFaces);   // Physics.queriesHitBackfaces = false
settings.mTreatConvexAsSolid = false;     // Unity: a ray starting inside a collider does not hit it [verified]
JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> collector;
query.CastRay(ray, settings, collector, broadPhaseFilter, objectLayerFilter, bodyFilter, shapeFilter);
// Normal: lock the hit body and ask the shape (RayCastResult has no normal)
JPH::BodyLockRead lock(system.GetBodyLockInterface(), collector.mHit.mBodyID);
JPH::RVec3 point = ray.GetPointOnRay(collector.mHit.mFraction);
JPH::Vec3 normal = lock.GetBody().GetWorldSpaceSurfaceNormal(collector.mHit.mSubShapeID2, point);
```

`Distance = fraction · distance`. `RaycastAll` uses
`JPH::ClosestHitPerBodyCollisionCollector<JPH::CastRayCollector>` (one hit per body, the closest)
**[verified: 3 raw hits through two bodies → 2]**, then sorts by `(fraction, BodyID)` — Jolt only
guarantees consistent *content*, not order (Jolt docs, "Deterministic Simulation").
**Deviation:** Unity returns one hit per collider; a rigidbody with several collider entities
reports its closest collider once.

`SphereCast`: `JPH::RShapeCast::sFromWorldTransform(&sphere, JPH::Vec3::sOne(),
JPH::RMat44::sTranslation(origin), direction · distance)` with a stack `JPH::SphereShape` (hold it in a
`JPH::RefConst`/stack object for the call; `ShapeCast` does not own the shape), `JPH::ShapeCastSettings`
(`mBackFaceModeTriangles = IgnoreBackFaces`, `mReturnDeepestPoint = false`), a closest-hit collector
that **ignores hits with `mFraction == 0`** (Unity's SphereCast does not report colliders that
overlap at the start), base offset = origin. Point = `mContactPointOn2 + baseOffset`, normal =
`-mPenetrationAxis.Normalized()` (guard zero length).

Overlaps: `NarrowPhaseQuery::CollideShape(shape, JPH::Vec3::sOne(), centerOfMassTransform,
JPH::CollideShapeSettings{}, baseOffset = center, collector, filters...)` with
`JPH::AllHitCollisionCollector<JPH::CollideShapeCollector>`; collect unique collider owners
(resolve the sub-shape slot per hit), sort by UUID. Non-convex meshes only report surface
intersections (a sphere fully inside a closed mesh is not found), like Unity.

## 12. Character controller (`CharacterControllerComponent` → `JPH::CharacterVirtual`)

### 12.1 Creation

```cpp
JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings();   // RefTarget: Jolt ref-counting
settings->mShape = capsule;                       // CapsuleShapeSettings(halfCylinder, r).Create(), §7.3 scale rules
settings->mShapeOffset = ToJolt(Center * glm::abs(scale));
settings->mUp = JPH::Vec3::sAxisY();
settings->mMaxSlopeAngle = JPH::DegreesToRadians(SlopeLimit);
// Contacts below the centre of the bottom hemisphere can support the character (plane in character space):
float bottomSphereY = settings->mShapeOffset.GetY() - halfCylinder;
settings->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -bottomSphereY);
settings->mInnerBodyShape = capsule;              // makes the controller visible to bodies, sensors and queries
settings->mInnerBodyLayer = MakeObjectLayer(layer, BodyClass::Moving);
settings->mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;     // default
JPH::Ref<JPH::CharacterVirtual> character = new JPH::CharacterVirtual(settings, ToJoltR(worldPosition),
	JPH::Quat::sIdentity(), reinterpret_cast<uint64_t>(record), &physicsSystem);
```

- The inner body is a kinematic body created by the `CharacterVirtual` constructor with
  `mAllowSleeping = false`, positioned at `position + rotation · mShapeOffset + padding · up`, user
  data = the character's user data **[verified: inner body valid, user data propagated]**. It is
  moved with `SetPositionAndRotation` (teleport) on every character update, so it pushes nothing by
  velocity; `CharacterVirtual` applies its own impulses to dynamic bodies (`mMass = 70`,
  `mMaxStrength = 100 N`, Jolt defaults).
- Rotation stays identity: Unity's controller capsule is always upright. **Deviation:** `Center`
  is not rotated with the entity.
- The inner body is what other bodies, triggers and queries see; trigger events for characters come
  from the regular contact listener (kinematic inner body vs sensor), so the
  `CharacterContactListener` sensor reports are ignored (no duplicates).
- Create characters in UUID order; the inner body's `BodyID` comes from creation order, which matters
  for determinism (`CharacterVirtualSettings::mInnerBodyIDOverride` docs).

### 12.2 `Move(displacement)`

Unity's `CharacterController.Move` moves immediately (synchronous collide-and-slide) and returns
collision flags; it applies no gravity by itself.

```cpp
CollisionFlags PhysicsScene::MoveCharacter(Entity entity, const glm::vec3& displacement)
{
	float dt = Time::IsInFixedUpdate() ? Time::GetFixedDeltaTime() : Time::GetDeltaTime();   // §22
	if (dt <= 0.0f) dt = m_Specification.FixedTimestep;
	SyncCharacterTeleport(record);                    // transform edited since the last move → SetPosition
	character.SetLinearVelocity(ToJolt(displacement / dt));
	JPH::CharacterVirtual::ExtendedUpdateSettings update;
	update.mWalkStairsStepUp = JPH::Vec3(0.0f, StepHeight, 0.0f);
	update.mStickToFloorStepDown = JPH::Vec3(0.0f, -StepHeight, 0.0f);
	character.ExtendedUpdate(dt, ToJolt(gravity), update, broadPhaseFilter, objectLayerFilter,
		characterBodyFilter, characterShapeFilter, tempAllocator);
	WriteCharacterPose(record);                       // entity transform = character position immediately
	return ComputeCollisionFlags(character);          // from GetActiveContacts()
}
```

- `ExtendedUpdate` = `Update` + stair walking + stick-to-floor. It must run on the main thread
  outside `PhysicsSystem::Update` (it uses locking queries and `BodyInterface`).
- Filters: `DefaultBroadPhaseLayerFilter`/`DefaultObjectLayerFilter` built from the character's object
  layer (Jolt's `PhysicsSystem::GetDefault...Filter(layer)`), a body filter that rejects sensors (they
  never block, Jolt reports them only as non-colliding contacts) and the query shape filter of §11
  (trigger slots of mixed rigidbodies are part of non-sensor bodies and would otherwise block the
  character).
- **Moving ground** (`RideMovingGround`, on by default; Unreal's movement base, which Unity's controller has
  no equal of): before its own move the character is carried by how far the entity it stood on moved since,
  about the point it touched (and turned with it about the vertical). The entity's transform, not the body's
  velocity: a platform moved by a transform edit has all its velocity in one step and none in the next, and
  moves run in `OnUpdate`, between steps. The two moves are separate, so `GetVelocity` and the collision
  flags are relative to the ground; `GetGroundVelocity` is the ground's own, for scripts that keep it in a
  jump. Rising ground pushes the character by itself; sinking ground is followed by the character's own
  move, because Jolt takes a character that sinks more slowly than its ground for one leaving it. Other
  characters are not ridden, and a character whose transform was edited (a respawn, a parent that moves it)
  starts over.
- `isGrounded = GetGroundState() == EGroundState::OnGround` after the move. `OnSteepGround` (slope
  steeper than `SlopeLimit`) reports not grounded, so game code can apply sliding.
- `CollisionFlags` (Unity semantics): for each `GetActiveContacts()` entry with `mHadCollision &&
  !mWasDiscarded`: `n = mContactNormal` (points towards the character): `n·up ≥ cos(SlopeLimit)` →
  `Below`; `n·up ≤ -0.5` → `Above`; else `Sides` (since v5.3 `mHadCollision` is also true for sensor
  contacts; skip `mIsSensorB`, APIChanges 20250108).
- Scale or field changes: `CharacterVirtual::SetShape(newShape, FLT_MAX, filters..., tempAllocator)`
  (with `FLT_MAX` no penetration test is made and the switch always succeeds; a finite depth makes it
  return false when the new shape would overlap more) plus `SetShapeOffset`; `mInnerBodyShape`
  cannot change after construction → recreate the character when the inner shape changes (keep
  position and velocity).

## 13. Rigidbody API

Entity-based methods on `PhysicsScene` (exposed through reflection methods, Lua and C#). Calls on an
entity without a body log a rate-limited warning and do nothing. All `BodyInterface` calls below
are the locking variants (main thread, between steps).

| API | Jolt |
|---|---|
| `AddForce(f, Force)` | `AddForce(id, f)` (accumulated, consumed by the next step) |
| `AddForce(f, Acceleration)` | `AddForce(id, f · mass)`; skipped when all translation axes are frozen (inverse mass 0) |
| `AddForce(f, Impulse)` | `AddImpulse(id, f)` (immediate velocity change) |
| `AddForce(f, VelocityChange)` | `AddLinearVelocity(id, f)` (allowed-DOF masking applies) |
| `AddForceAtPosition(f, p, mode)` | `AddForce(id, f, p)` / `AddImpulse(id, f, p)` |
| `AddTorque(t, Force)` / `(t, Impulse)` | `AddTorque` / `AddAngularImpulse` |
| `AddTorque(t, Acceleration)` | queue `Δω = t · fixedDt`, applied at the next step with `AddLinearAndAngularVelocity(id, 0, Δω)` (no inverse of a possibly singular inertia) |
| `AddTorque(t, VelocityChange)` | `AddLinearAndAngularVelocity(id, 0, t)` |
| `Get/SetLinearVelocity`, `Get/SetAngularVelocity` | `GetLinearVelocity`/`SetLinearVelocity` (`SetLinearVelocityClamped` internally, activates the body); velocities are of the COM |
| `MovePosition(p)`, `MoveRotation(q)` | `PendingMoveTarget`, applied in §8 step 3 (kinematic: `MoveKinematic`, dynamic: teleport keeping interpolation history) |
| `Sleep()`, `WakeUp()`, `IsSleeping()` | `DeactivateBody`, `ActivateBody`, `!IsActive` |
| `Physics.gravity` get/set | `JPH::PhysicsSystem::GetGravity/SetGravity` |

Forces added from `OnUpdate` accumulate until the next fixed step, as in Unity. Static entities have
no API (Unity: no Rigidbody).

Kinematic bodies: `BodyInterface::AddForce`/`AddImpulse`/`AddTorque` already ignore non-dynamic
bodies (`if (body.IsDynamic() ...)`, `BodyInterface.cpp:705`), but `SetLinearVelocity`,
`AddLinearVelocity` and `AddLinearAndAngularVelocity` accept any non-static body and would move a
kinematic body (and §8 step 3 would zero that velocity again next step). Unity ignores velocity
writes on kinematic rigidbodies, so every velocity-writing API checks `Kind == Dynamic` first and
otherwise logs a warning once per entity and does nothing. Kinematic bodies move only through
transforms and `MovePosition`/`MoveRotation`.

## 14. Determinism

Jolt is deterministic for the same binary when every state-changing API is called in the same order
(Jolt docs, "Deterministic Simulation"); it is also independent of the worker count
**[verified: `SaveState` bytes identical for 0 vs 7 worker threads and across runs, 240 steps of a
36-box pyramid hit by a ball]**. Engine rules:

1. Fixed `dt` from project settings, constant `CollisionSteps`, no wall-clock input.
2. Create, remove and modify bodies in **UUID order** (records live in an ordered `std::map`), and
   batch structural changes at the start of the step. `BodyID`s then match between runs.
3. Never iterate `GetActiveBodies()` or an `unordered_map` to issue Jolt calls; never let event,
   query or callback order leak into simulation input. Sort contact events (§10.4) and query results
   (§11).
4. No floating-point exceptions or FP-environment changes on worker threads (`FLOATING_POINT_EXCEPTIONS_ENABLED=OFF`).
5. Interpolated poses are written to transforms but never read back as physics input: `LastSyncedWorldPose`
   holds the exact written value and step 3 compares bitwise.
6. Characters update when scripts call `Move` (script order is deterministic) and are created in UUID
   order.
7. Cross-platform/compiler determinism is **not** provided (`CROSS_PLATFORM_DETERMINISTIC=OFF`).

## 15. Threading model

| Thread | Physics work |
|---|---|
| Main | Everything public: scene sync, `PhysicsSystem::Update` (blocks; also executes jobs), write-back, event dispatch, queries, character moves, all `BodyInterface`/`BodyLock*` use. |
| Jolt workers (`JobSystemThreadPool`, named "Worker N") | Simulation jobs; `JoltContactListener` callbacks; combine functions. They read `BodyRecord`s and the pair filter, which the main thread does not mutate while `Update` runs, and write only the raw-event buffer (atomic slot reservation / mutex overflow). |

Data crosses threads only through the raw-event buffer (AGENTS: explicit queues). `IsMainThread()`
asserts guard every public `PhysicsScene` method. Scripting never sees Jolt threads.

## 16. Errors and limits

| Situation | Handling |
|---|---|
| `VerifyJoltVersionID()` false | `PhysicsSystem::Init` returns false with an error; the application reports "physics unavailable" and scenes run without physics systems (no crash). |
| Shape creation error (`ShapeResult::HasError()`) | Error log with entity, collider type and `GetError()`; the collider is skipped (or hull → AABB box fallback, §7.3). |
| `CreateBody` returns `nullptr` | Error naming the entity and `MaxBodies`; `record.Failed`. |
| `EPhysicsUpdateError::ManifoldCacheFull` / `ContactConstraintsFull` | Warning at most once per second: "raise Physics.MaxContactConstraints"; contacts were dropped. |
| `BodyPairCacheFull` | Same with `MaxBodyPairs`. |
| NaN/Inf in a transform, zero-length direction, non-finite force | Rejected at the API/sync boundary with a warning; never passed to Jolt (Jolt asserts `!IsNaN` and NaNs poison the broadphase). |
| Jolt assert (Debug/Release) | Logged as error with file:line; counted; breaks only under a debugger; tests fail when the count is non-zero. |
| Jolt `Trace` | Warning log (`[Jolt] ...`). |
| Temp arena exhausted | Silent malloc fallback (`TempAllocatorImplWithMallocFallback`); consider a debug-only high-water-mark log. |

## 17. Editor collider wireframes

`ColliderGeometry` (no Jolt dependency) generates line segments from component data and world
matrices, so the Scene view shows colliders in edit mode, play mode and simulate mode alike
(Architecture §4.8 overlays):

```cpp
struct WireLine { glm::vec3 Start; glm::vec3 End; };

void AppendBoxCollider(const BoxColliderComponent& box, const glm::mat4& world, std::vector<WireLine>& out);
void AppendSphereCollider(const SphereColliderComponent& sphere, const glm::mat4& world, uint32_t segments, std::vector<WireLine>& out);
void AppendCapsuleCollider(const CapsuleColliderComponent& capsule, const glm::mat4& world, uint32_t segments, std::vector<WireLine>& out);
void AppendMeshCollider(const MeshColliderComponent& mesh, const StaticMesh& source, const glm::mat4& world, std::vector<WireLine>& out);
void AppendCharacterController(const CharacterControllerComponent& controller, const glm::mat4& world, uint32_t segments, std::vector<WireLine>& out);
```

- The geometry uses **the same effective dimensions as §7.3** (one shared function
  `ComputeEffectiveCollider(component, worldScale)`), so the wireframe shows what Jolt simulates:
  sphere radius × max abs(scale), capsule radius × max(abs(S.x), abs(S.z)), height × abs(S.y), upright character
  capsule.
- Non-convex mesh: unique triangle edges of the source mesh (cache the edge list per mesh asset).
  Convex mesh: faces of the cached `ConvexHullShape` (`GetNumFaces`, `GetFaceVertices`,
  `GetPoint(i) + GetCenterOfMass()`), so the outline matches the simulated hull (≤ 256 vertices).
- The editor colours lines (`ColliderWireColors`: solid green, trigger blue, failed/skipped collider red)
  and submits them to the renderer's debug-line pass; Physics never includes Renderer (module map).
- In play mode the world matrices already contain interpolated poses.
- `AppendSceneColliderWireframes` outlines every active entity (the Scene view's "Collider outlines"
  toggle); `AppendSubtreeColliderWireframes(root)` one entity and what is below it, skipping inactive
  branches: the editor always draws that for its selection (`ColliderGizmos`), which is how a collider or a
  Character Controller is sized against its model.

### 17.1 Setup notes

`GetPhysicsSetupNotes(entity)` (`PhysicsSetup.h`, no Jolt) lists what the simulation accepts on one entity
and what is rarely meant, each with the component it is about and a sentence for the person setting it up.
The rules are the simulation's own (§6: `PlanOwner`, `BuildShape`), read from the components, so the notes
are right before the scene runs:

| Component | When | Why it matters |
|---|---|---|
| Rigidbody | no solid collider on its entity or its active descendants, down to the next Rigidbody or Character Controller (trigger colliders do not count) | the body gets an `EmptyShape`: nothing can touch it; a dynamic one with gravity (and Y not frozen) falls without end |
| CharacterController | a Rigidbody or a collider on the same entity | they are ignored (the runtime warns once, `CharacterExtraComponents`) |
| MeshCollider | not convex, and a trigger or part of a dynamic body | its convex hull is used (the runtime warns once, `NonConvexMesh`) |

The editor's Inspector shows them on the component's card (Docs/Design/Editor.md §13.2). The simulation
itself stays quiet about a Rigidbody without colliders: bodies held by joints and debris that only falls
are made that way on purpose, and a warning per entity would bury real ones.

## 18. Platform and compiler notes

- **MSVC**: C4324 on structs holding Jolt SIMD types (§7.2). Jolt sources build with `/fp:fast`,
  `/GR-`, no `/EHsc`; our callbacks must not throw (an exception crossing Jolt frames compiled without
  unwinding info is undefined) — callbacks are `noexcept` in spirit: no throwing calls inside.
- **Ninja + MSVC**: SSE4 defines missing unless added manually (§2) **[verified]**.
- **GCC/Clang**: Jolt adds `-ffp-contract=off` for its own sources when `USE_FMADD=OFF`; PUBLIC
  `-msse4.2 -mpopcnt -mfpmath=sse -pthread` on x86-64 reach the engine too (harmless and consistent)
  **[unverified on this machine]**.
- **macOS (Apple Silicon)**: NEON path, no flags; Intel Macs supported by current macOS have SSE4.2
  **[unverified]**.
- **Linux**: thread names via `prctl` (Jolt), nothing else platform-specific **[unverified]**.
- `JPH_BREAKPOINT` is `__debugbreak()` (MSVC), `int $0x3` (x86 GCC/Clang) or `__builtin_trap()`:
  any of them kills a process without a debugger, hence the assert handler in §4.

## 19. Pitfalls (summary)

1. `TempAllocatorImpl` aborts on overflow → use `TempAllocatorImplWithMallocFallback`.
2. `MoveKinematic` sets a velocity that persists → zero it when there is no new target.
3. Static sensors forget sleeping bodies → static triggers are kinematic, always-active sensors.
4. `OnContactRemoved` carries no bodies, arrives a step late for removed bodies, may reference reused
   body indices and stale sub-shape IDs → resolve through the 4-tuple map only.
5. Contact callbacks: no locking interfaces (deadlock), no writes, no exceptions, multi-threaded.
6. `CombineFunction` has no user context → `mUserData` must be a pointer to stable per-body data.
7. `StaticCompoundShapeSettings::Create` collapses 1-child compounds (leaf or `RotatedTranslatedShape`)
   → handle single-collider bodies without compound user data.
8. `ScaleShape` silently clamps zero components to 1e-6 → validate scale yourself.
9. `CapsuleShape` constructor asserts on zero height; `CapsuleShapeSettings::Create` makes a sphere.
10. `BoxShape` convex radius only clamps to the smallest half extent → small boxes become spheres
    unless the radius is reduced (§7.3).
11. `ConvexHullShape` points are COM-relative; hulls cap at 256 vertices.
12. Mesh vs mesh is unsupported (assert in Debug, silently no collision in Release) → meshes only on
    static and kinematic bodies that never set `CollideKinematicVsNonDynamic`.
13. `EAllowedDOFs::None` crashes → all-frozen dynamic bodies become kinematic.
14. `SetShape(..., true, ...)` recomputes mass from density → pass `false` and set mass yourself.
15. Manifold reduction loses sub-shape IDs → off for bodies with trigger and solid slots.
16. Sensors cannot use `LinearCast`.
17. `GetBroadPhaseLayerName` is pure virtual only with Jolt's profiler → guard the override.
18. Jolt's feature-bit check aborts on define mismatch → link `Jolt` (PUBLIC defs) to every TU that
    includes Jolt headers.
19. `using namespace JPH` collides with our `PhysicsSystem`/`PhysicsScene`.
20. Ninja + MSVC silently builds Jolt for SSE2 → add the SSE4 defines.
21. Default static MSVC runtime and IPO in Jolt's CMake break linking/consumers → turn both off.
22. Mixing RTTI settings is fine, but never `dynamic_cast` Jolt types.
23. A ray starting inside a convex shape hits at fraction 0 by default → `mTreatConvexAsSolid = false`.
24. `RayCastResult` has no normal → `Body::GetWorldSpaceSurfaceNormal` under a read lock.
25. Removing bodies does not wake neighbours; moving statics does not either → `ActivateBodiesInAABox`.

## 20. Verification log (2026-12-04, MSVC 14.52, Release, Jolt options of §2, 7 workers unless noted)

| Probe | Result |
|---|---|
| Version/ABI | `VerifyJoltVersionID() == true` with PUBLIC defines from the `Jolt` target; `-DJPH_ENABLE_ASSERTS -DJPH_OBJECT_LAYER_BITS=16` propagated, `-external:I` from `SYSTEM TRUE`. No `JPH_USE_SSE4_*`/`/arch` with Ninja. |
| A. Compound creation | 1 child at origin → `Box`; 1 child offset → `RotatedTranslated`; 2 children → `StaticCompound`, child user data 3/9 preserved, COM = mass-weighted (0.313). `CapsuleShapeSettings(0, 0.5).Create()` valid (sphere). Flat box valid with convex radius 0. `ScaleShape((2,0,1))` valid (clamped). |
| B. MoveKinematic | x = 1.0000 after the step, x = 2.0000 after a further step without a target. |
| C/D. Sleep | Body slept at step 29 (0.5 s); that step: 4 persisted, 0 removed. Next step: 2 removed (floor, static sensor), 2 persisted (two kinematic sensors), kinematic sensor still active. Static-trigger vs static-trigger: no contact. Body ordering `body1 < body2` held. |
| E. Mixed compound | Solid box + larger trigger sphere child: rests at y = 0.480 (box on floor, sphere ignored) via `ioSettings.mIsSensor`. |
| F. Ray inside box | Solid: hit at fraction 0; `mTreatConvexAsSolid=false`: no hit. |
| G. Determinism | `SaveState` 5130 bytes identical for 0 vs 7 workers and across runs. |
| H. CharacterVirtual | Lands at y = 0.000, `OnGround`, inner body valid, inner body user data = character user data. |
| I. Temp allocator | 1 KiB `TempAllocatorImplWithMallocFallback`, 64 bodies × 30 steps: no abort. |
| J. Body removal | 0 callbacks during `RemoveBody`; 1 `OnContactRemoved` in the next `Update`. |
| K. Kinematic flags | Kinematic sensor with `CollideKinematicVsNonDynamic` vs static: Added; two `StaticSensor`-class kinematic sensors: none. |
| L. EmptyShape | Dynamic body with `CalculateInertia`, mass 5: falls 4.9 m in 1 s. |
| M. Wake | Small force on a sleeping box on the floor: Added in the same step; launched upward: still Added in that step. |
| N. Ray per body | 3 hits through 2 bodies (one compound) → `ClosestHitPerBodyCollisionCollector` 2 hits, normals correct. |
| O. Matrix at runtime | Clearing the bits of two layers: `OnContactRemoved` in the next step, the box falls through the floor (y = −0.839 after 0.5 s). `SetObjectLayer` to an ignored layer: removed in the next step. |
| Asserts | 0 Jolt asserts in all probes (asserts enabled). |

## 21. Test plan

Framework: doctest in `Melaphyre-Tests/Physics/`, registered with CTest. A test-process fixture
calls `PhysicsSystem::Init({ .WorkerThreads = 0 })` once and `Shutdown()` at exit; every test case
checks `PhysicsSystem::GetAssertFailureCount()` did not grow. Scenes are built in code (no files),
stepped with `fixedDt = 1/60` through the same entry points the scene uses
(`OnRuntimeStart`, `OnFixedUpdate`, the interpolation hook). No sleeps, no wall clock, no randomness
(or seeded). Tests that include Jolt headers link `Jolt`.

Helper: `PhysicsTestWorld` creates a `Scene`, adds entities with components, owns the `PhysicsScene`
and exposes `Step(n)`, `GetBodyPose(entity)`, a recording `IPhysicsContactHandler`.

#### Pure (no Jolt)

- `CollisionMatrix`: default all-on; `SetCollides` symmetric; YAML round-trip and asymmetric-input
  symmetrization.
- Object-layer encoding: round trips for all 32 layers × 3 classes; class rules of the pair filter
  (static–static false, static–sensor false, sensor–sensor false, mover–anything true, matrix
  respected).
- `ComputeEffectiveCollider`: Unity scale rules for box/sphere/capsule/character (non-uniform,
  negative, zero components), capsule collapsing to sphere, convex-radius rule.
- `ColliderGeometry` wireframes: line counts and extreme points for unit primitives under
  translation/rotation/scale; edges of a two-triangle quad mesh.

#### Bodies and shapes

- Static entity with each collider type creates a static body in the NonMoving tree; trigger-only
  static entity creates a kinematic sensor; solid + trigger static entity creates two bodies.
- Rigidbody aggregation: children's colliders join the parent body; a child with its own Rigidbody
  does not; deactivating a child removes its slot (shape rebuilt).
- Mass override: dynamic box with `Mass = 10` → `GetInverseMass() == 0.1` (read under a lock).
  Mixed solid/trigger body: COM equals the solid-only COM.
- Freeze flags: `FreezePosition.y` keeps y constant under gravity; all six frozen → kinematic plus
  warning; runtime toggle masks existing velocity.
- `UseGravity = false` floats; damping reduces speed; `ContinuousCollision` stops a 300 m/s sphere at
  a 1 cm wall that the discrete version tunnels through.
- Zero scale component: sphere skipped with warning, box flat and still collides.
- Mesh collider: non-convex static floor; non-convex on a dynamic body falls back to hull with a
  warning; empty mesh logs an error and skips; degenerate hull falls back to a box.

#### Sync and write-back

- Dynamic body falls: after `n` steps y matches free fall within 1e-4 before contact.
- Interpolation: with alpha = 0.5 the transform lies halfway between the last two poses; a teleport
  resets history (no smear).
- Script teleport of a dynamic body (transform edit) moves the body and keeps velocity.
- Kinematic platform moved by transform: body follows; next step without edit → velocity zero (the
  regression test for pitfall 2); `MovePosition` interpolates.
- Moving a static floor wakes a sleeping box on it; destroying the floor wakes it too.
- Child dynamic body under a moving parent writes the correct local transform.

#### Runtime changes

- Add a `BoxCollider` at runtime → body appears at the next step (not before); remove it → body
  gone, survivor gets `Exit`.
- Change `Size`, `Radius`, scale at runtime → shape rebuilt, body origin unchanged, mass preserved.
- Toggle `IsKinematic` both ways; toggle `IsTrigger` on a static entity (body class change); change
  `Layer` → filtering changes next step; `SetIgnoreLayerCollision` at runtime.
- Exceeding `MaxBodies` (set to 4 in the test) logs an error and leaves the extra entity body-less.

#### Events

Use a recording handler and assert exact event sequences.

- Box dropped on floor: one `CollisionEnter` (normal ≈ +Y towards the box side, impulse > 0), `Stay`
  every step until sleep, **no Exit when it falls asleep**, then `Exit` after an upward launch.
- Trigger volume (static entity): dynamic sphere passes through → `TriggerEnter`, `Stay`s, `TriggerExit`.
  A body that falls asleep inside → no `Exit`, no `Stay` while asleep; woken and pushed out → `Exit`.
- Kinematic-rigidbody trigger overlapping a static wall → `TriggerEnter` (CollideKinematicVsNonDynamic).
- Static trigger vs static collider, static trigger vs static trigger → no events.
- Mixed rigidbody (solid + trigger child): trigger child produces trigger events and no collision
  response; the solid part collides.
- Destroying an entity inside a trigger → `TriggerExit` for the trigger owner, nothing for the
  destroyed entity.
- Event masks: entity without mask bits receives nothing; other entities unaffected.
- Event order is identical across two runs and across 0 vs 4 worker threads (compare serialized
  event logs).
- Handler calls `AddForce` and destroys an entity during dispatch → no crash, changes visible next step.

#### Queries

- Raycast hit point/normal/distance on box, sphere, capsule, mesh; ray starting inside a collider
  ignores it; layer mask excludes layers; triggers included/excluded by `QueryTriggerInteraction`
  and by the global setting (static trigger body, rigidbody sensor and mixed trigger child cases).
- `RaycastAll` sorted by distance, one hit per body; `SphereCast` ignores initial overlaps;
  `OverlapSphere/Box` unique, UUID-sorted results.
- Invalid inputs (zero direction, NaN, negative radius) return no hit and warn; infinite distance
  works.

#### Character controller

- Lands and becomes grounded on a floor; `Move` slides along a wall (`Sides` flag), climbs a 0.25 m
  step with `StepHeight = 0.3` but not a 0.5 m step; slope steeper than `SlopeLimit` → not grounded.
- Dynamic box pushed by the character; character enters a trigger → `TriggerEnter` once (no
  duplicates from the character listener); raycast hits the character.
- Teleport via transform; scale change rebuilds the shape.

#### Determinism

- 300-step scene (stack + projectile + kinematic mover + trigger + character driven by scripted
  inputs): hash of all poses and the serialized event log identical across two runs, across 0 vs 4
  workers, and with `PhysicsSystem::SaveState` byte comparison (`JPH::StateRecorderImpl::GetData()`).

#### FeatureTest and Lua (Phase 3–4)

Every physics component appears in
`Projects/FeatureTest/Assets/Scenes/FeatureTest.scene`; Lua tests cover `Rigidbody:*`,
`Physics.*`, `CharacterController:*` and all collision/trigger callbacks
(`Melaphyre-Tests/Lua/Physics*.lua`).

## 22. Contract changes this design needs

To be applied to `Docs/Architecture.md` in the same change as the implementation (Architecture: "when
code and this document disagree, fix one of them"):

1. **§4.9**: colliders on descendants without their own Rigidbody join the nearest ancestor
   Rigidbody's compound (Unity's attached rigidbody); static entities own a solid body and/or a
   kinematic trigger body; contact events go to collider and body owners; survivors get `Exit` when a
   partner is destroyed (deviation from Unity).
2. **§4.5 `ISceneSystem`** needs hooks the current list lacks:
   - an interpolation hook (built as `OnAfterFixedUpdates`, before the scripts' `OnUpdate`), with
     `alpha = accumulator / fixedDt` (step 6 of the update order);
   - `OnEntityActiveChanged(Entity, bool activeInHierarchy)` and `OnEntityParentChanged(Entity)`
     (body ownership and inactive-entity rules; polling every entity's hierarchy each step is the
     fallback, at O(entities × depth));
   - the guarantee that world transforms are current when `OnFixedUpdate` runs.
3. **Time**: `Time::IsInFixedUpdate()` (character `Move` picks the matching delta).
4. **§4.13 `ProjectSettings::Physics`**: `CollisionMatrix` as 32 unsigned integers (symmetrized on
   load), `QueriesHitTriggers` (default true), optional `MaxBodies`, `MaxBodyPairs`,
   `MaxContactConstraints`.
5. **§4.7 Asset**: `StaticMesh` keeps CPU positions/indices per submesh at runtime, and the asset
   manager reports reloads so the shape cache can invalidate entries.
6. **Scripting/C#**: register an `IPhysicsContactHandler` and set per-entity `ContactEventMask` from
   the callbacks a behaviour defines.
7. **Core**: an `IsMainThread()` query (for example on `Application`) for the threading asserts.
   `Platform::IsDebuggerAttached()` (used by the Jolt assert handler so asserts break only under a
   debugger) already exists in `Core/Platform.h`.

## 23. Implementation notes (Phase 2)

What the implementation (`Melaphyre/src/Melaphyre/Physics/`) does differently from the plan above,
and why. Architecture §4.9 describes the result.

- **Components and registration** stay where Phase 1 put them (`Scene/Components.h`,
  `Scene/Registration/GameplayComponents.cpp`). The physics module adds the component methods with
  `ComponentRegistry::AddMethod` (new, Reflection) from `RegisterPhysicsMethods()`, called by
  `Engine::Initialize`; methods exist even when physics is disabled and then fail with "requires a
  running scene with physics".
- **Scene hooks** (§22.2, Phase 5): structural changes arrive as notifications instead of being
  polled every step: `ISceneSystem::OnEntityActiveChanged`, `OnEntityParentChanged` and EnTT
  construct/destroy signals of the physics components queue entities (or subtrees) that
  `JoltScene::ProcessStructureChanges` re-resolves at the next step (O(changes)); destruction uses
  `OnEntityDestroyed`. Contact pairs are indexed by body and by entity, so removing a body visits
  only its own contacts. (Phase 2 polled every physics entity's hierarchy each step.) Render interpolation runs in `OnAfterFixedUpdates`; the
  physics system's `Order` (500) puts it after scripting, which gives the §4.5 order (scripts'
  fixed update → physics step).
- **Change detection**: user transform edits are detected by comparing the owner's freshly computed
  world matrix bitwise with the one physics last read or wrote (`BodyRecord::LastWorld`); scale
  changes use a relative tolerance (1e-5) because a rotating body's decomposed scale wobbles in the
  last bits; descendant colliders compare the product of the local matrices below the owner.
- **Shapes**: every rigidbody gets explicit mass properties (`MassAndInertiaProvided`; volume-less
  shapes such as meshes and flat boxes use a box of their bounds). A degenerate convex hull (points
  on a line; Jolt builds flat hulls for coplanar points) falls back to a box of the bounds. Mesh
  data comes from a `MeshColliderProvider` callback (`MeshColliderData.h`), not from `StaticMesh`.
- **Characters**: `CharacterVirtual::SetInnerBodyShape` exists in 5.7, so shape changes never
  recreate the character. `Move` takes an optional time step (no `Time::IsInFixedUpdate`).
- **Events**: trigger Stay is delivered too (mask bit `TriggerStay`); the default event mask is
  `All` for every entity, and nothing is recorded while no `IPhysicsContactHandler` is registered.
  Shape rebuilds keep contacts alive (pairs are suspended and re-found in the next step, Exit only
  if they are not). Exits caused by destroying an entity are dispatched from `OnEntityDestroyed`.
  Colliders of a destroyed child are skipped by queries until the owner's body is rebuilt.
- **Kinematic toggles** use `SetMotionType` in place (contacts survive); only bodies with a
  non-convex mesh are recreated (dynamic needs the hull).
- **Manifold reduction** is off for every body whose slots differ in entity, trigger flag or
  material (not only for mixed trigger bodies, §7.5): Jolt merges manifolds by normal and keeps one
  sub-shape pair, which would hide the contacts of a compound's other colliders.
- **Static trigger bodies** are kinematic, so they get explicit mass properties too (a flat trigger
  has no volume and Jolt asserts on a zero mass).
- **Contact processing** handles each sub-shape pair's callbacks in arrival order (a sequence number
  from the listener's atomic slot), so collision sub-steps and continuous collision (several
  callbacks per pair and step) are deterministic; pairs keep a contact count across the solid and
  trigger bodies of a static entity. Events of one pair are delivered in the order they arose
  (stable sort by pair), so a recreated body's Exit precedes its new Enter.
- **Edits win over physics writes**: render interpolation skips (and stops interpolating) bodies
  whose transform changed since physics last wrote it; the next step teleports them.
- **API input bounds**: vector arguments must be finite and no longer than 1e12 (Jolt squares
  lengths, and larger values overflow to infinity); forces scaled by the mass are checked again.
- **Tests**: `Melaphyre-Tests/src/Physics/` (64 cases) run with the engine's default worker count;
  the determinism tests re-initialize Jolt with 0 and 4 workers and compare pose and event logs
  byte for byte.
