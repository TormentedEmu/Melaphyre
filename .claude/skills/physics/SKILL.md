---
name: physics
description: Work on Melaphyre's physics module (Jolt Physics) — bodies from Rigidbody/collider/CharacterController components, joints (hinges, sliders, distance, point, fixed, swing twist; breaking), the fixed step, contact events, queries, component methods, mesh colliders, wireframes — and write deterministic physics tests. Use when changing anything under Melaphyre/src/Melaphyre/Physics or adding physics behaviour.
---

# Physics (Jolt)

Contract: `Docs/Architecture.md` §4.9. Design, Jolt facts and the verification log:
`Docs/Design/Physics.md` (read §19 "Pitfalls" before touching Jolt calls).

## Map

| File | What |
|------|------|
| `Physics/PhysicsSystem.h` | Global init/shutdown (Engine::Initialize), worker threads, mesh provider, scene-system registration |
| `Physics/PhysicsScene.h` | The `ISceneSystem` + the whole public API (queries, rigidbody, character, events, introspection) |
| `Physics/PhysicsTypes.h` | `ForceMode`, `RaycastHit`, `CollisionEvent`, `TriggerEvent`, `ContactEventMask`, `IPhysicsContactHandler` |
| `Physics/PhysicsMethods.cpp` | `Rigidbody.*` / `CharacterController.*` `MethodInfo`s (`ComponentRegistry::AddMethod`) |
| `Physics/ColliderGeometry.h` | Pure math: effective collider sizes (Unity scale rules), wireframe lines |
| `Physics/ColliderWireframes.h` | Collider outlines for the editor: one entity, an entity's subtree (the selection), the whole scene |
| `Physics/PhysicsSetup.h` | `GetPhysicsSetupNotes`: what an entity's components will do that is rarely meant (the Inspector's notes) |
| `Physics/MeshColliderData.h` | The mesh provider interface the asset system plugs into |
| `Physics/Jolt/JoltScene*.cpp` | Implementation: lifecycle and step, structure (notifications, build, rebuild), sync, events, characters |
| `Physics/Jolt/JoltBodyRecord.h` | `BodyRecord` (per owner entity), `JoltBody` (per Jolt body, `Body::GetUserData`), slots |
| `Physics/Jolt/JoltContactListener.*` | Worker-thread contact capture (lock-free buffer), friction/restitution combine |
| `Physics/JointComponents.h`, `JointComponentRegistration.cpp` | The six joint components and their methods (`Docs/Design/Joints.md`) |
| `Physics/Jolt/JoltSceneJoints.cpp`, `JoltJointRecord.h` | Joints as constraints: sync, rebuild, breaks, no-collision filter |
| `Physics/JointWireframes.h` | Joint gizmos (anchors, axes, limit arcs) |

Only `Physics/` may include `Physics/Jolt/*` or Jolt headers (tests may, for white-box checks).
Never `using namespace JPH` (`JPH::PhysicsSystem`/`JPH::PhysicsScene` collide with ours).

## The step (`JoltScene::Step`)

1. `ProcessStructureChanges` — only the entities the scene reported since the last step
   (`OnEntityActiveChanged`, `OnEntityParentChanged` → whole subtree, EnTT construct/destroy signals
   of the six physics components; a Rigidbody/CharacterController change queues its subtree):
   owner (nearest Rigidbody up the hierarchy, not past a CharacterController), active state,
   component set → dirty owners. `Start` scans everything once (`ScanStructure`). Never add a
   per-step walk over all physics entities: new structural inputs need a notification.
2. `DetectShapeChanges` — collider fields (bitwise), owner scale (tolerance), relative transforms
   of descendant colliders → dirty; friction/restitution are patched in place.
3. `ApplyStructuralChanges` — per dirty owner, in UUID order: create, `SetShape` in place (same
   layout), recreate (layout or type changed), or destroy.
4. `SyncRigidbodyFields` — mass, freeze axes, damping, gravity, kinematic, CCD, layer.
5. `SyncTransforms` — transform edits (bitwise vs `LastWorld`): static → move + wake, kinematic →
   `MoveKinematic`, dynamic → teleport; `MovePosition` targets; zero stale kinematic velocity.
6. `PhysicsSystem::Update` (Jolt workers run here and only here).
   Scripts see the simulated pose of interpolated bodies in their `OnFixedUpdate`
   (`PhysicsScene::OnBeforeFixedUpdate` → `ShowSimulatedPoses`) and the frame's rendered pose from
   `OnUpdate` on (`OnAfterFixedUpdates` → `Interpolate`).
7. `SyncJoints` runs before the update (after the bodies); `CheckJointBreaks` after it, then
   `WriteBack` (parents first), `ProcessContacts`, `Dispatch`, `DispatchJointBreaks`.

Rules that keep it deterministic: Jolt calls in UUID order (records live in a `std::map`), raw
contacts sorted before processing, events sorted by (A, B, kind, phase), query results sorted.
`LastWorld` is the world matrix as physics last read or wrote it: never compare poses with a
tolerance to detect user edits.

## Characters

`JoltScene::MoveCharacter` (called by `CharacterController.Move`): `RideGround` carries the character by how
far the entity it stood on moved since its last move (its transform, never the body's velocity), then the
character's own move runs, then `UpdateGround` remembers the new ground. Ground that sinks is followed by the
own move (Jolt takes a character slower than its sinking ground for one that leaves it); ground that rises
pushes by itself. Other characters are never ridden; a teleport (`PlaceCharacter`) drops the ground.

## Adding a feature

- New per-body behaviour: read the component in `SyncRigidbodyFields` (diff against
  `CachedRigidbody`) or treat it as geometry in `DetectShapeChanges` if it changes the shape.
- New public API: declare it on `PhysicsScene`, implement it in `PhysicsScene.cpp` (or
  `PhysicsSceneQueries.cpp`), validate input (finite numbers, valid entity) with
  `WarnRateLimited`, never assert on input. Add a `MethodInfo` in `PhysicsMethods.cpp` when
  scripts/RPC need it.
- Anything touched from the contact listener must be immutable during `Update` (worker threads):
  `JoltBody::Slots`, flags, `EventMask`. Mutate them only on the main thread between steps.
- Jolt SIMD types (`JPH::Vec3`, `Quat`, `MassProperties`, `ShapeCastResult`) never become members
  of our structs (MSVC C4324 with /WX): store glm values or the scalar fields.

## Tests

`Melaphyre-Tests/src/Physics/`, helpers in `PhysicsTestUtils.h`:

```cpp
PhysicsTestWorld world;                       // a Scene + PhysicsScene (custom spec optional)
Entity floor = world.CreateStaticBox("Floor", glm::vec3(0, -0.5f, 0), glm::vec3(20, 1, 20), 1000);
Entity box = world.CreateDynamicBox("Box", glm::vec3(0, 2, 0), glm::vec3(1), 2000);  // fixed UUIDs fix event A/B order
world.Start();
REQUIRE(world.StepUntilSleeping(box));        // Step(n): one fixed step (1/60) per frame
CHECK(world.GetBodyPosition(box).y == doctest::Approx(0.5f).epsilon(0.01));
CHECK(world.GetEvents().Count(false, ContactPhase::Enter, "Floor", "Box") == 1);
```

- The world fails the test if Jolt asserted (and prints the assert messages).
- `GetBodyPosition` is the simulated pose; transforms of `Interpolate` bodies lag one step (alpha
  is 0 after a frame of exactly one step). Set `Interpolate = false` to test transforms directly.
- `LogCapture` checks warnings; `ScopedFakeMeshProvider` serves meshes 1–4; `ScopedPhysicsWorkers`
  re-initializes Jolt with a worker count (determinism tests compare 0 and 4 workers).
- Run: `python Scripts/test.py --no-build --filter "Physics*,Character*,ColliderGeometry*,CollisionMatrix*,JoltLayers*"`
  or `Melaphyre-Tests --test-suite=Physics`.

## Joints

- A joint is a component on the entity with the `Rigidbody`; `ConnectedBody` names another body
  (or none: the world). Place joints in world space with `joints.create` (anchor, axis) and read what
  they do with `joints.list` in play mode or the component methods (`GetAngle`, `GetForce`, ...).
- Hinge angles and slider positions are the joint entity's relative to the connected body, from the
  pose the joint was made in; limits clamp to -180..0 / 0..180 degrees (min / max).
- Never keep a `JPH::Body*` or constraint across steps outside `JointRecord`; anything that removes or
  reshapes a body calls `DetachJointsOfBody` first.
- Tests: `Melaphyre-Tests/src/Physics/JointTests.cpp` (door, pendulum, chain, breaking, springs,
  determinism), `Lua/Physics/Joints.test.lua`, the FeatureTest `Joints` suite.

## Common problems

| Symptom | Cause | Fix |
|---------|-------|-----|
| Test fails with "Assertion 'mCachedMotionType == EMotionType::Dynamic'" | `GetInverseMass()` on a kinematic body | `GetInverseMassUnchecked()`, or check `IsDynamic()` |
| A body jitters back each step | the transform was compared with a tolerance, or written without refreshing `LastWorld` | write through `WriteWorldPose` |
| Collider change ignored | field not compared in `CompareSource`/`SameGeometry` | add it there |
| Activation/parent/component change ignored | the change bypassed the scene's notifications (a new structural input) | report it through `ISceneSystem` hooks or the component signals (`ConnectComponentSignals`); `GetLastStructureCheckCount()` shows what a step re-resolved |
| `RegisterTypes` aborts at startup | a TU includes Jolt without Jolt's PUBLIC definitions | link `Jolt` to that target |
| Events missing for an entity | its `ContactEventMask`, or no handler registered (nothing is recorded without one) | |
| A body falls through the floor | its Rigidbody has no solid collider on its entity or active children (an `EmptyShape`; legal, so the simulation is silent) | add a collider; the Inspector's note says so (`GetPhysicsSetupNotes`) |

A rule that makes the simulation ignore or replace something a person set up (a new warning in `PlanOwner`
or `BuildShape`) belongs in `GetPhysicsSetupNotes` too, with a test that checks the note against what the
simulation then does (`PhysicsSetupTests.cpp`): the editor shows it before the scene runs.
