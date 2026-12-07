# Physics joints design

Design of Melaphyre's joints: six components that connect a rigidbody to another body or to the world through
Jolt constraints, their lifetime next to the bodies they connect, limits, motors and springs, breaking, the
scripting, C#, editor and command surfaces and the tests. Contract: Architecture §4.6 (components) and §4.9
(physics); the physics module's design is `Design/Physics.md`.

Contents: 1 Scope · 2 Components · 3 Simulation · 4 Lifetime · 5 Breaking · 6 Editor and commands · 7 Scripting
and C# · 8 Errors and limits · 9 Test plan · 10 Rejected alternatives

---

## 1. Scope

Goals (an independent review: "no joints; doors, ropes, hinges and ragdolls are common needs, and Jolt already
supports them"):

- Fixed, Hinge (limits, motor, spring), Slider (limits, motor), Distance (minimum and maximum, spring), Point
  (ball and socket) and SwingTwist (cone and twist limits, for ragdolls) joints as reflected components, so
  scene files, prefabs, copies, the Inspector, remote control, Lua and C# come from the registry.
- Each joint connects its entity's rigidbody to `ConnectedBody` (an entity) or to the world, with a break force
  and torque that end it with an event to Lua and C#.
- Joints are made and removed with their bodies, survive scene save and load, Play mode and component edits in
  Play mode, and Jolt never holds a constraint to a body that no longer exists.
- Deterministic, like the rest of physics: a chain simulates the same with and without worker threads.

Non-goals for 1.0 (Roadmap "Known gaps"): configurable six-degree-of-freedom joints, soft limits on hinges and
sliders (distance joints have them),
swing twist motors, joints between characters, vehicle and ragdoll helpers (a ragdoll is built joint by joint),
breaking by impulse thresholds per axis, joint projection, and editing anchors with handles in the Scene view
(the overlay draws them; the Inspector and `joints.create` move them).

## 2. Components

`Physics/JointComponents.h`, registered by `Physics/JointComponentRegistration.cpp` (category Physics). Every
joint has the `JointSettings` fields:

| Field | Default | Meaning |
|-------|---------|---------|
| `ConnectedBody` | none | an entity with a Rigidbody (or colliders of its own); none = the world |
| `Anchor` | (0, 0, 0) | where the joint attaches, in the entity's local space (scaled like its colliders) |
| `AutoConfigureConnectedAnchor` | true | the connected anchor is where `Anchor` is when the joint is made |
| `ConnectedAnchor` | (0, 0, 0) | otherwise: in the connected entity's local space (world space for the world) |
| `BreakForce`, `BreakTorque` | 0 | newtons and newton metres that break the joint; 0 = unbreakable |
| `EnableCollision` | false | whether the two bodies still collide with each other |

| Component | Own fields (defaults) |
|-----------|----------------------|
| `FixedJoint` | none |
| `HingeJoint` | `Axis (1,0,0)`; `UseLimits`, `MinAngle -90` (−180 to 0), `MaxAngle 90` (0 to 180); `UseMotor`, `MotorTargetVelocity 0` (°/s), `MotorMaxTorque 100`; `UseSpring`, `SpringTargetAngle 0`, `SpringFrequency 2` (Hz), `SpringDamping 0.5`; `FrictionTorque 0`. Method `GetAngle` |
| `SliderJoint` | `Axis (1,0,0)`; `UseLimits`, `MinDistance -1` (≤ 0), `MaxDistance 1` (≥ 0); `UseMotor`, `MotorTargetVelocity 0` (m/s), `MotorMaxForce 1000`; `FrictionForce 0`. Method `GetPosition` |
| `DistanceJoint` | `MinDistance 0`, `MaxDistance -1` (negative = the distance when the joint is made), `SpringFrequency 0` (0 = rigid), `SpringDamping 0`; `AutoConfigureConnectedAnchor` defaults to **false** (coinciding anchors would be 0 m apart). Method `GetDistance` |
| `PointJoint` | none |
| `SwingTwistJoint` | `TwistAxis (1,0,0)`, `SwingAxis (0,1,0)`, `NormalConeAngle 45`, `PlaneConeAngle 45` (half angles, 0 to 180), `TwistMinAngle -45`, `TwistMaxAngle 45`, `FrictionTorque 0` |

Every joint has `IsConnected()` (the constraint exists), `GetForce()` and `GetTorque()` (what the last step
applied: what the break limits test). Angles, positions and motors follow Unity's sign: positive turns the
joint's entity about its axis by the right-hand rule, relative to what it is connected to. One entity may have
one joint of each type (components are unique per entity).

## 3. Simulation (`Physics/Jolt/JoltSceneJoints.cpp`)

Each joint is a Jolt `TwoBodyConstraint` (Fixed, Hinge, Slider, Distance, Point and SwingTwist constraints) made
in world space. The connected body (or `Body::sFixedToWorld`) is Jolt's body 1 and the joint's own body is body
2, because Jolt measures body 2 relative to body 1: that gives the Unity signs above without negating limits
and motors.

- **Frames.** The joint's own frame (Jolt's body 2) comes from the component every time (`Anchor` and the axes
  through the body's pose and scale). The connected frame (Jolt's body 1) is computed once, where the own frame
  is when the joint is first made (or from `ConnectedAnchor`), and kept in the connected entity's local space
  (`JointFrames::ConnectedPoint`, `ConnectedAxis`, `ConnectedNormal`): a joint rebuilt later (a collider edit
  rebuilt a body) keeps its rest pose, its hinge angle zero and its distances instead of re-anchoring at the
  current poses. Frames are made again when frame fields change (connected body, anchors, axes) or when the
  connected entity disappears (the joint then holds on to the world where it is). `EnableCollision` is not a
  frame field: changing it makes the constraint and its collision pair again with the frames it has.
- **Axes.** A hinge or slider's normal (its angle zero) is a fixed perpendicular of its axis; a swing twist's
  plane axis is `SwingAxis` made perpendicular to `TwistAxis`.
- **Limits, motors, springs, friction** are set on the live constraint (`SetLimits`, motor state and target,
  spring settings, friction), without a rebuild, and wake both bodies. A hinge's motor wins over its spring (one
  Jolt motor); the spring is a position motor with the frequency and damping given. Hinge limits are clamped to
  [−180, 0] and [0, 180] (Jolt's ranges), slider limits to ≤ 0 and ≥ 0.
- **Collision.** `EnableCollision = false` (the default, as in Unity) puts both bodies in a collision group with
  `JoltJointCollisionFilter`, a counted set of body pairs that may not collide; only joined bodies get the
  filter, so other collisions pay nothing.
- **Order.** `SyncJoints` runs in each fixed step after the bodies are made, rebuilt and moved
  (`ApplyStructuralChanges`, `SyncRigidbodyFields`, `SyncTransforms`) and before `PhysicsSystem::Update`; joints
  are kept in a map by (entity UUID, type), so constraints are made and checked in the same order every run.
  A step visits joint entities only (the six component views) and compares each component with the values its
  constraint was made from.

## 4. Lifetime

Jolt constraints keep `Body*` pointers, so a constraint must never outlive a body:

- `DetachJointsOfBody` removes every constraint using a body **before** the body is removed (`RemoveJoltBody`,
  characters' inner bodies) or reshaped (`ReplaceShape`: constraints keep points relative to the old centre of
  mass). The joint records stay; the next `SyncJoints` (in the same step for rebuilds) makes the constraints
  again with the kept frames.
- `Stop` removes every constraint before the bodies. Destroying an entity destroys its bodies at once (with
  their constraints); a joint whose component or entity went away is dropped at the next step.
- A joint without a body pauses: its entity inactive, its Rigidbody missing, the connected entity inactive or
  without a body of its own. It acts again when both bodies exist. Only the inactive cases are silent: a missing
  Rigidbody and an active connected entity without a body of its own (no Rigidbody, no collider outside a
  Rigidbody's hierarchy, or a CharacterController) warn once (§8).
- Scene files and Play mode copy the components like any other (reflection); a scene that starts makes every
  joint at its first step from the authored poses.

## 5. Breaking

After each `Update`, joints with a break limit read their constraint's total impulses (Jolt's
`GetTotalLambda*`), divided by the step: what acts along or across an axis makes the force (a slider's limit
and motor included), what turns makes the torque (a hinge's limit and motor included). Past `BreakForce` or `BreakTorque` the constraint is removed at once and the break queued. After the
step's contact events, every contact handler gets `OnJointBreak(JointBreakEvent)` (entity, type, connected
entity, force, torque) in (entity, type) order; then the joint's component is removed through
`Scene::RemoveComponent` (systems hear about it), like Unity's `OnJointBreak` followed by the joint's
destruction. `IPhysicsContactHandler::WantsContacts` lets handlers that only want breaks (the C# bridge) keep
contact recording off.

## 6. Editor and commands

- **Inspector**: the generic reflection drawer; hinges show Limits, Motor and Spring sections with their toggle
  (reflection groups), `ConnectedBody` is an entity field.
- **Gizmos** (`Physics/JointWireframes`): with the collider overlay (`ShowColliders`, `view.setOptions
  {colliders}`) every joint draws a cross at its anchor, its axis, a hinge's limit arc, and a cross and a line to
  a connected anchor elsewhere, in orange, from the components and current transforms (edit, play and simulate
  mode).
- **Commands**: `joints.create {entity, type, connectedBody?, anchor?, axis?, connectedAnchor?, values?}` adds
  (or replaces) a joint from world positions and directions (undoable); `joints.list {entities?}` returns every
  joint with world anchors and, in play mode, `connected`, `force`, `torque` and `angle` or `position`.
  `component.add`/`component.set` edit joints like other components.

## 7. Scripting and C#

- Lua: components by name (`entity:AddComponent("HingeJoint")`, fields in camelCase), the methods above, and the
  behaviour callback `OnJointBreak(info)` with `info.joint` (the component name), `info.connectedBody` (an Entity
  or nil), `info.force`, `info.torque`, delivered to the joint entity's behaviours (disabled ones too, like
  collision messages) through `ScriptPhysicsBridge`.
- C#: `ComponentProxy` for fields and methods (`entity.GetComponent("HingeJoint")?.Invoke<float>("GetAngle")`),
  and `Plugin.OnJointBreak(JointBreak)` through `ManagedApi::OnEngineEvent("JointBreak", json)`
  (`PluginPhysicsBridge`, interop version 3).

## 8. Errors and limits

| Input | Handling |
|-------|----------|
| A joint on an entity without a Rigidbody | one warning; the joint does nothing |
| Connected to itself | one warning; the joint does nothing |
| `ConnectedBody` naming an entity that does not exist | one warning; the joint holds on to the world |
| `ConnectedBody` naming an active entity without a body of its own (no Rigidbody, no collider outside a Rigidbody's hierarchy, or a CharacterController) | one warning; the joint does nothing until the entity has a body |
| Non-finite values, a zero axis, `MinDistance > MaxDistance`, `TwistMinAngle > TwistMaxAngle` (structs written directly; reflection already clamps ranges and rejects non-finite numbers) | one warning naming the field; no constraint until fixed |
| Scripts and commands | reflection errors name the field; methods name the joint and argument count |

## 9. Test plan

- `Melaphyre-Tests/src/Physics/JointTests.cpp`: a motorized door stops at its limit and turns back (an edit in
  place), a pendulum's period within 2 % of 2π√(L/g), a chain of point joints keeps its links, a joint breaks
  with the event and loses its component while a stronger one holds about the weight, constraints follow
  rebuilt bodies (same angle), activation, a destroyed connected entity, removal and destruction, collision
  between joined bodies only with `EnableCollision` (and an `EnableCollision` edit in play keeps the angle),
  slider limits and motor, rope distance, swing twist cone, invalid joints reported (the field named, a
  connected entity without a body), the methods through reflection, determinism with 0 and 4 workers, the
  gizmos.
- `Melaphyre-Tests/Lua/Physics/Joints.test.lua`: fields, every method and `OnJointBreak` from Lua.
- `Editor/JointCommandTests.cpp`: `joints.create` and `joints.list`, undo, play-mode state.
- `Plugins/PluginLifecycleTests.cpp`: C# `OnJointBreak` and a joint method through `ComponentProxy`.
- `Projects/FeatureTest` (`Suites/Joints.lua` and authored joints): every field, method and the callback.

## 10. Rejected alternatives

- **One generic joint component** (Unity's ConfigurableJoint): every axis and drive in one component is hard to
  edit and to validate; the six common joints cover doors, ropes, drawers and ragdolls with fields that mean
  something.
- **Re-anchoring at the current poses on every rebuild**: simpler, but a collider edit or a reactivation in Play
  mode would move a door's zero angle or a rope's length. Frames are kept per joint instead.
- **Keeping broken joints as disabled components**: a second state to inspect and re-enable; Unity removes them,
  and Play mode restores the scene anyway.
- **A collision group filter on every body**: one virtual call per broadphase pair for scenes without joints; only
  joined bodies get it.
