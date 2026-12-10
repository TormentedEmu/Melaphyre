# Animation design (skinning, clips, animators, tweens)

Design of skeletal animation for Melaphyre: glTF skin and animation import, the `Skeleton`,
`AnimationClip` and `AnimatorController` assets, the `SkinnedMeshRenderer` and `Animator` components,
the `Animation` scene system (sampling, blending, state machine, root motion), GPU skinning in the
`SceneRenderer`, the Lua `Animator` API and Lua tweens, the editor support and the tests. Contract:
Architecture §4.6 (components), §4.7 (assets), §4.8 (renderer), §4.17 (animation).

Contents: 1 Scope · 2 Data model · 3 Import · 4 Bones are entities · 5 Runtime · 6 Root motion ·
7 Attachments · 8 GPU skinning · 9 Edit mode · 10 Scripting · 11 Editor · 12 Errors and limits ·
13 Test plan · 14 Rejected alternatives

---

## 1. Scope

In scope:

- glTF 2.0 skins (joints, inverse bind matrices, skeleton root) and animations (translation,
  rotation and scale channels; `LINEAR`, `STEP` and `CUBICSPLINE` samplers), imported as sub-assets of
  the model. Up to four joint influences per vertex (`JOINTS_0`/`WEIGHTS_0`; further sets are folded
  into the four largest weights).
- Skinned meshes rendered in every pass that draws meshes (depth prepass, cascaded, spot and point
  shadows, forward and transparent colour, picking, selection outline, wireframe) with culling bounds
  that follow the pose.
- Runtime: clip sampling with correct quaternion interpolation, crossfades, an `Animator` with a
  state machine stored as an asset (states, parameters, transitions with conditions, exit time and
  crossfade duration), root motion applied to the entity or its `CharacterController`, and bone
  attachments.
- Lua: the `Animator` component methods and a `Tween` namespace (eased property animation of numbers,
  vectors, colours and quaternions on component fields, script properties and plain tables).
- Editor: Inspector support for the components and the controller asset, commands to edit
  controllers and drive animators, an edit-mode preview, bone lines for the selected character.

Out of scope (documented gaps, Roadmap "Known gaps"): morph targets (glTF `weights` channels and
mesh targets are reported and ignored), blend trees and animation layers/avatar masks, IK, humanoid
retargeting, animation events, curves on arbitrary properties (glTF `KHR_animation_pointer`),
negative playback speeds, a node-graph controller editor, and an "optimized" mode that keeps bones out
of the scene.

## 2. Data model

### 2.1 Assets

| Type | Where | Source | Content |
|------|-------|--------|---------|
| `Skeleton` | `Asset/Skeleton.h` | glTF skin, sub-asset `Skeleton<i>` | joints: name, parent joint (-1 for roots), rest translation/rotation/scale, inverse bind matrix |
| `AnimationClip` | `Asset/AnimationClip.h` | glTF animation, sub-asset `Animation<i>` | duration, channels, root-motion channels |
| `AnimatorController` | `Asset/AnimatorController.h` | `.controller` file (YAML) | parameters, states, default state, transitions |
| skinned mesh | `Asset/StaticMesh.h` (`MeshData`) | glTF mesh used by a skinned node, `Mesh<i>` | per-vertex `Joints` (4 × u16) and `Weights` (4 × float, sum 1), per-joint bind-space bounds |

`AssetType` gains `Skeleton`, `AnimationClip` and `AnimatorController` (appended; names are written to
files). The sub-asset kinds for text references are `Skeleton` and `Animation`
(`Assets/Models/Hero.glb#Animation:Walk_Loop`), like `Mesh`, `Material` and `Texture`.

An `AnimationChannel` targets one node by its **name path** from the model root (the node names of
the glTF scene, root first: `["Armature", "root", "pelvis"]`), animates one property
(`Translation`, `Rotation`, `Scale`) and stores `Times` (seconds, strictly increasing, the first may be
above 0) and `Values` as `vec4` (vectors in `xyz`; quaternions `xyzw`, normalized; `CUBICSPLINE`
stores in-tangent, value, out-tangent per key). The clip's `Duration` is the latest key time of any
channel. `RootTranslationChannel` / `RootRotationChannel` index the channels of the root-motion node
(§6) or are -1.

The controller (YAML, `FileVersion: 1`, PascalCase keys like every engine file):

```yaml
FileVersion: 1
Parameters:
  - { Name: Speed, Type: Float, Default: 0 }
  - { Name: Jump, Type: Trigger }
DefaultState: Idle
States:
  - { Name: Idle, Clip: Assets/Models/Hero.glb#Animation:Idle_Loop, Speed: 1, Loop: true }
  - { Name: Walk, Clip: 1234567890, Speed: 1, Loop: true, SpeedParameter: WalkSpeed }
Transitions:
  - From: Idle
    To: Walk
    Duration: 0.25          # crossfade seconds
    HasExitTime: false
    ExitTime: 1             # normalized time of the source state
    Offset: 0               # normalized start time of the destination
    Conditions:
      - { Parameter: Speed, Mode: Greater, Threshold: 0.1 }
  - { AnyState: true, To: Jump, Duration: 0.1, Conditions: [{ Parameter: Jump, Mode: If }] }
```

Clip references are written as handles and accept text references on load (like scenes). Condition
modes: `If`/`IfNot` (Bool; `If` for Trigger), `Greater`/`Less` (Float, Int), `Equals`/`NotEqual`
(Int). `SpeedParameter` names a Float parameter that multiplies the state's speed.

### 2.2 Components

```cpp
struct SkinnedMeshRendererComponent // Scene/Components.h, registered with the rendering components
{
	AssetHandle Mesh = 0;               // a mesh with joint weights
	AssetHandle Skeleton = 0;           // inverse bind matrices, one per joint
	std::vector<AssetHandle> Materials; // one per submesh
	std::vector<UUID> Bones;            // the entity of each skeleton joint (index = joint index)
	bool CastShadows = true;
	bool ReceiveShadows = true;
};

enum class AnimatorRootMotion { Off = 0, Apply, Manual };
enum class AnimatorUpdateMode { Normal = 0, UnscaledTime };

struct AnimatorComponent // Animation/AnimatorComponent.h
{
	AssetHandle Controller = 0;
	float Speed = 1.0f;                                   // 0..100
	AnimatorRootMotion RootMotion = AnimatorRootMotion::Off;
	AnimatorUpdateMode UpdateMode = AnimatorUpdateMode::Normal;
};
```

`Bones` is an entity array, so `Scene::Copy`, `DuplicateEntity`, prefab instantiation and
`CopyEntityFrom` remap it to the copies like every entity reference.

## 3. Import (`GltfImporter`, version 2)

Settings added to the glTF schema: `ImportSkins` (bool, true: off imports skinned meshes as static
meshes), `ImportAnimations` (bool, true), `RootMotionNode` (string, empty = automatic, §6).

- **Sub-asset table**: `Skeleton<i>` per skin (name: the skin's name, else `Skeleton<i>`) when
  `ImportSkins`; `Animation<i>` per animation (name: the animation's, else `Animation<i>`) when
  `ImportAnimations`. Keys are stable and re-matched by name, then key, like the other kinds.
- **Skeleton**: joints in the skin's order; a joint's parent is the nearest ancestor node that is a
  joint of the same skin (-1 otherwise); rest TRS = the node's local transform (positions scaled by
  `ImportScale`); inverse bind matrices from the accessor (identity when absent, as glTF says; their
  translation scaled by `ImportScale`). Rejected: a skin without joints, more than 65,536 joints, an
  inverse-bind accessor that is not `MAT4` float with one matrix per joint, non-finite matrices.
- **Skinned meshes**: a mesh gets skin data when a node with a skin uses it. `JOINTS_n` (u8/u16) and
  `WEIGHTS_n` (float or normalized u8/u16) are read for every `n` up to eight sets (more fail the
  primitive), one set at a time into a per-vertex accumulator of the four largest weights, which are
  renormalized; a vertex whose weights sum to 0 is bound to joint 0. Joint indices must be below the
  joint count of every skin the mesh is used with (else the primitive fails, like an index out of
  range). The mesh's 2 GiB decoding limit counts skinned vertices at their skin data and the decoding
  scratch (accessors without a buffer view read as zeros, so a tiny file can ask for gigabytes; every
  limit is checked before decoding). `JointBounds[j]` = the bind-space box of the vertices joint `j`
  influences (§8.3).
- **Model description**: a node with a skinned mesh records its skin index; `ModelDescription::Skins`
  lists each skin's skeleton handle and joint node indices. `ModelInstantiator` creates a
  `SkinnedMeshRenderer` (mesh, skeleton, materials, `Bones` = the joint nodes' entities) instead of a
  `MeshRenderer`, and adds an `Animator` (no controller) to the root entity of a model with skins or
  animations. glTF ignores the transform of a skinned mesh's node; the renderer does too (§8.2).
- **Animations**: every channel whose target node is in the instantiated scene graph becomes an
  `AnimationChannel`; `weights` channels (morph targets) are reported once and skipped. Validation
  (the animation fails with a message naming animation, channel and problem): sampler input `SCALAR`
  float, output `VEC3`/`VEC4` float (rotation outputs may be normalized integers, as glTF allows),
  times finite, ≥ 0 and strictly increasing, output count = input count (× 3 for `CUBICSPLINE`),
  values finite, at least one key. Quaternions are normalized; a zero quaternion fails. A clip's keys,
  values and target paths may not exceed 1 GiB in all (checked before each channel is decoded: many
  channels can share one sampler), and a channel's target may be at most 1,024 levels deep (a deeper
  target is an error naming the channel; name paths are built only for targeted nodes). The node graph,
  each mesh's skins and each node's first skin are computed once per parsed file, so importing a file's
  parts stays linear in its size.
- Interpolation follows the glTF specification (Appendix C): `STEP` holds the previous key,
  `LINEAR` lerps vectors and slerps quaternions along the shortest arc, `CUBICSPLINE` evaluates the
  Hermite spline with tangents scaled by the key interval (quaternions renormalized). Before the first
  key the first value holds; after the last key the last value holds.

## 4. Bones are entities

Joints are ordinary entities (the model's node hierarchy, as `ModelInstantiator` already creates):

- Attachments are parenting: drop a sword under `hand_r` in the Hierarchy, or call
  `animator:Attach(sword, "hand_r")` (§7).
- Scripts read and override bones like any transform (`OnLateUpdate` runs after the Animator).
- Prefabs, duplicates and play-mode copies keep working through the generic entity remapping.
- Physics colliders on bones (hit boxes) follow them like any kinematic transform.
- Edit mode shows the stored pose; moving a bone with the gizmo deforms the mesh live.

The cost is one entity per joint (65 for the sample humanoid). `Scene::UpdateWorldTransforms` walks every
entity each frame but recomputes a matrix only when its local transform, parent or parent matrix changed
(Instancing.md §2), so still bones cost a comparison, and the renderer reads bone world matrices by UUID. An internal-pose mode (Unity's "Optimize Game Objects") is a documented extension.

## 5. Runtime (`Melaphyre/Animation`)

### 5.1 Module

`Animation` depends on Scene, Asset and Physics (root motion moves character controllers); the
renderer does not depend on it (it reads `SkinnedMeshRendererComponent`, `Skeleton` and bone
transforms only). Scripting binds the Animator through reflection methods and owns the tweens. The
assets are CPU data in the Asset module, so the glTF importer can create clips and the controller
(`Asset/AnimatorController.h`: data, `AnimatorControllerSerializer`, and
`Asset/Importers/AnimatorControllerImporter`, a built-in importer) is available to every tool.

| File | Role |
|------|------|
| `AnimationSampler` | channel sampling, clip times, quaternion and Hermite helpers (`AnimationMath`) |
| `AnimationPose` | `TransformPose` (T, R, S), blending |
| `AnimatorStateMachine` | parameters, states, transitions, crossfades; pure logic (no scene) |
| `AnimationSystem` | the `ISceneSystem` "Animation" (`Order` 200): binding, evaluation, writing transforms, root motion |
| `AnimatorComponent`, `AnimationComponentRegistration` | the component, its reflection and methods |
| `AnimationPreview` | edit-mode pose preview through world matrices (§9) |

### 5.2 Update order

The system runs in `OnUpdate` with `Order` 200: after the scripts' `OnUpdate` and coroutines (-100)
and plugins (-50), before the scripts' `OnLateUpdate`, physics interpolation (500, late update) and
audio (900, post update). This is Unity's order (Update → Animator → LateUpdate): scripts set
parameters in `OnUpdate`, read the new pose and override bones in `OnLateUpdate`. The time step is the
scaled frame time (`UpdateMode = UnscaledTime`: unscaled) × `Speed`. Animators do not run in Simulate
mode or edit mode.

### 5.3 Binding

On the first update (and when the controller or one of its clips changes version; the checks run only
when the asset manager's generation moved) each clip's channels are bound to entities by name path from
the Animator's entity; a path that does not resolve falls back
to the unique descendant with the channel's node name (clips from another file of the same rig), else
the channel is skipped (warned once per Animator and clip). Bound entities form "target slots"; each
slot's **rest pose** is its local transform when first bound (kept across rebinds). Destroyed targets
are detected before writing (`registry.valid`) and trigger a rebind; so does renaming or reparenting
an entity on a bound path, or any entity that ends up below the Animator (other Animators keep their
bindings).

### 5.4 Evaluation and blending

Each active state samples its clip at its local time (wrapped for looping states, clamped otherwise)
into the slots it animates; slots a clip does not animate take the rest pose. Two states blend with
weights `1 - w` and `w` (translation and scale lerped, rotation nlerp along the shortest arc, which is
exact at the end points and monotonic in between). An interrupted crossfade blends from a **frozen
snapshot** of the last evaluated pose. Only properties animated by an active clip are written
(`TransformComponent` directly, `SetRotation` keeps the Euler hint consistent): bones nobody animates
stay free for scripts. A property that an earlier state animated and the active states do not is
written once more with its rest value, so nothing freezes mid-blend when a crossfade ends (Unity's
"write defaults").

### 5.5 State machine semantics

- Parameters: Float, Int, Bool, Trigger. `Set*`/`Get*` with the wrong type or an unknown name fail with
  an error naming the parameter. Triggers stay set until a transition consumes them or `ResetTrigger`.
- Each update: advance the current (and destination) state by `dt × state speed × SpeedParameter`
  (the parameter clamped to [0, 100]), advance a crossfade (finishing makes the destination current),
  then evaluate transitions. State times are doubles, exact enough for weeks of play.
- Any-state transitions are evaluated first, every update (also during a crossfade, which they then
  interrupt), but never towards the current destination. The current state's transitions are evaluated
  only when no crossfade runs, in list order; the first that passes fires.
- A transition passes when all its conditions hold and, with `HasExitTime`, the source state's
  normalized time crosses `ExitTime` this update (`ExitTime < 1` on a looping state: every loop
  crosses `ExitTime + k`; otherwise once the time reaches it). A transition without exit time and
  without conditions is invalid (import warning, ignored).
- Firing consumes the transition's trigger parameters; the destination starts at `Offset` (normalized);
  `Duration` 0 switches at once.
- `Play(state, normalizedTime)` switches at once; `CrossFade(state, duration, normalizedTime)` starts a
  crossfade (from a snapshot when one is running).
- Normalized time = state time / clip duration, not wrapped (1.5 = halfway through the second loop).
  A state without a (loadable) clip lasts one second and moves no bones (in a crossfade it blends
  towards the rest pose). A clip shorter than 1 ms plays as a still pose: its state lasts one second
  and has no root motion (looping it would multiply its motion by thousands per frame).

## 6. Root motion

The root-motion node is the `RootMotionNode` import setting, else the root joint of the first skin
whose joints the clip animates, else none. Its translation and rotation channels are the clip's root
channels.

With `RootMotion = Apply` or `Manual` the Animator extracts, per active state, the root node's motion
since the previous update **in the Animator entity's space**: the horizontal part (local X and Z) of
the translation delta and the rotation about local Y (swing-twist decomposition). Loops add the
end-minus-start motion per wrap. The node itself is pinned to its first-frame horizontal position and
yaw, so the character stays on the entity. Deltas of blended states are weighted like the pose.
Vertical motion stays in the pose (jumps animate the body, gravity belongs to the controller). Clips made to
lift the character themselves then jump twice in a game whose script lifts it too; the import setting
`VerticalRootMotion: Drop` (glTF, FBX) keeps the root-motion node at its resting height in every clip of the file
(`RootMotionSettings`). It is not for rigs whose root joint is the hips, whose crouches need the motion.

- `Apply`: an entity with a `CharacterController` (and a running physics scene) moves through
  `PhysicsScene::MoveCharacter(delta, dt)` (collide and slide); otherwise the local translation moves
  (converted to the parent's space). The yaw rotates the entity about its local Y.
- `Manual`: nothing moves; `GetDeltaPosition()` (world space) and `GetDeltaRotation()` report the
  motion of the last update for scripts (`controller:Move(animator:GetDeltaPosition() + gravity)`).
- `Off`: the root node keeps its animated motion (the character walks away from the entity and snaps
  back at each loop with `_RM` clips: use in-place clips).

## 7. Attachments

`animator:GetBone(name)` returns the first entity named `name` in the Animator's subtree (breadth
first), or nil. `animator:Attach(entity, bone)` parents the entity under that bone keeping its local
transform as the offset (so a prefab's authored grip offset is kept). Detaching is
`entity:SetParent(nil)`. In the editor, drag the object onto the bone in the Hierarchy.

## 8. GPU skinning

### 8.1 Approach: compute pre-skinning

Each frame, each `SceneRenderer` skins every extracted skinned renderer once with a compute shader
(`Scene/Skinning.hlsl`) into per-instance vertex buffers (positions + the 52-byte attribute stream,
the engine's normal vertex layout). Every pass then draws the instance like a static mesh: the existing
prepass, shadow, forward, transparent, pick, outline and wireframe pipelines need no permutations, and
a mesh drawn into four cascades and six cube faces is skinned once. (Unreal's skin cache, Godot 4 and
Unity's compute skinning work the same way.)

- `GpuMesh` of a skinned mesh: its position and attribute buffers can also be read as raw buffers,
  and a `Skin` buffer holds per vertex 4 × u16 joints and 4 × unorm16 weights (16 bytes).
- Instance buffers (per renderer and entity): positions and attributes, vertex buffers with raw UAVs,
  created when first needed, rebuilt when the mesh changes, released when the entity is no longer
  extracted. The instance's `GpuMesh` shares the source's index buffer and submeshes.
- The shader blends four 3 × 4 skinning matrices; normals use the cofactor of the blended matrix
  (correct under non-uniform scale, sign-corrected for mirroring), tangents the matrix itself; UVs and
  colours are copied. Joint indices are clamped to the skeleton's joint count (a mismatched mesh and
  skeleton never reads out of bounds; the CPU warns).
- Meshes beyond 65,535 × 64 vertices are skinned in several dispatches (`BaseVertex`), because Vulkan
  guarantees only 65,535 thread groups per dimension.
- Culling follows the final winding, det(rendererWorld) × det(skin) of the first joint placed by a
  bone (a mirrored renderer whose bones are not, or a mirrored armature), while normals keep the
  renderer's mirroring flag. Skeletons whose bones mirror differently from one another are not
  supported.

### 8.2 Joint matrices

On the CPU, during extraction: `skin_j = boneWorld_j × inverseBind_j` and the uploaded matrix is
`inverse(rendererWorld) × skin_j` (the renderer's own transform cancels out, as glTF requires). A
missing bone entity uses the bind pose (identity). All instances' matrices go into one structured
buffer (3 × float4 per joint) written with **one** `writeBuffer` per frame; it grows by doubling.
Each dispatch reads its range through push constants (`JointOffset`, `JointCount`, `VertexCount`).

### 8.3 Bounds

`JointBounds[j]` (bind space) transformed by `skin_j` contains every vertex position that joint
contributes to; a skinned vertex is a weighted average of those positions, so the union of the
transformed boxes contains the deformed mesh (conservative, exact for rigid parts). The world box is
used for frustum culling, shadow-caster culling, the cascade fit and outline selection.

## 9. Edit mode

Animators do not run in edit mode, but the Scene and Game views show every active one in the **first frame of
its controller's default state** (`AnimationPreview::ApplyDefaultPoses`), so characters stand as the game
will start them instead of with spread arms, and what is attached to a bone is seen in its hand. Animators without a
controller or clip show the stored pose (the imported rest pose, or bones the user moved), and so does one with
an animated bone among the selected entities: a bone somebody edits stands where its transform says. Gizmos,
framing and rectangle selection ask `EditorContext::GetShownWorldTransform` for where things are shown.

The Animator's Inspector offers a **preview**: choose a state, play or
scrub its time. `AnimationPreview` samples the state's clip and writes the bones' (and their
descendants') `WorldTransformComponent` matrices after the editor's transform update and calls
`Invalidate()` on each (the transform update keeps a matrix whose inputs did not change, so without it a
written matrix would survive) — runtime-only data, so the preview never changes the scene, its undo history
or its files, and the next frame without the preview restores the default pose. The preview stops on play, scene change or when its entity goes
away. Command: `animation.preview` (§11).

## 10. Scripting

### 10.1 Animator (component methods)

Reflection `MethodInfo`s on the `Animator` component (so Lua, C# `ComponentProxy.Invoke` and remote
control share them): `Play(State, NormalizedTime?)`, `CrossFade(State, Duration, NormalizedTime?)`,
`SetFloat/GetFloat`, `SetInteger/GetInteger`, `SetBool/GetBool`, `SetTrigger`, `ResetTrigger`,
`GetCurrentState()`, `GetNextState()` ("" without a crossfade), `IsInTransition()`,
`GetNormalizedTime()`, `HasState(State)`, `GetBone(Name)`, `Attach(Entity, Bone)`,
`GetDeltaPosition()`, `GetDeltaRotation()`. They fail (Lua error) when the scene is not playing, the
entity has no Animator, no controller is assigned, or a name is unknown. C#: the typed `Animator`
wrapper in `Melaphyre.ScriptCore` calls them.

### 10.2 Tweens

`Tween.To(target, key, to, duration, options?)` animates `target[key]` — a component field
(`entity.transform`, `entity:GetComponent("Light")`), a behaviour's property or a plain table — from
its current value to `to`; `Tween.Value(from, to, duration, onUpdate, options?)` calls `onUpdate(v)`.
Values: numbers, `Vec2`, `Vec3`, `Vec4`, `Color` (lerp) and `Quat` (slerp). `options` is an easing
name or a table `{ ease, delay, loops (-1 = forever), yoyo, unscaled, onComplete }`. Tweens run in the
scene's script system after `OnUpdate` and coroutines; writes go through the target's own `__newindex`
(component writes notify systems through `Scene::SetComponentField`). A tween whose write fails (its
entity was destroyed) stops with a warning. The returned `Tween` has `Stop()`, `Complete()`
(jumps to the end, runs `onComplete`), `Pause()`, `Resume()`, `isPlaying` and `progress`;
`Tween.StopAll(target?)`; `Tween.Ease(name, t)` evaluates an easing (Penner's set: Linear, In/Out/InOut
× Sine, Quad, Cubic, Quart, Quint, Expo, Circ, Back, Elastic, Bounce).

## 11. Editor

- Inspector (`Panels/AnimatorInspector`): the generic drawers cover both components (`Bones` is an
  entity list). Below the Animator card, edit mode shows the preview (state, Play/Pause, Stop, a time
  slider; `animation.preview`), play mode the live state (with the crossfade's destination), the
  normalized time and the parameters, edited through `animation.setParameter` (a Trigger is a Set
  button). An Animator without a controller (every instantiated model with skins or clips gets one,
  §3) shows **Create Controller** instead (for one entity, like the card's other sections; disabled in
  play mode): it makes `<model>.controller` next to the model the entity was instantiated from
  (`AnimatorModel`: the model file of the nearest skinned renderer below the Animator, else of the
  nearest mesh renderer whose model has clips, else of the nearest mesh renderer, skipping other
  Animators' subtrees) with one state per clip of the model; without a model, an empty
  `<entity>.controller` where the Create menus put new assets (the Project browser's folder, Assets
  while it searches). Names are free names (`Hero 1.controller`). The file is created and assigned by
  one atomic `editor.batch` (`animation.createController` with `fromModel`, then `component.set`): one
  undo entry ("Create Animator Controller"), and nothing is left when a step fails, which is notified;
  the new file is pinged in the Project browser. `fromModel` (`ControllerFromModel`, also on
  `asset.create`) makes one state per clip in the model's order and the default state `Idle` (any
  case), else a clip with "idle" as a word of its name (`Sword_Idle`, `NPCIdle`, not `Sidle`), else
  the first. It runs with the commands, between frames, so loading the model never stalls a drawn
  frame, and a model whose clips cannot be loaded is an `ImportFailed` error naming it, never an empty
  controller. Every Create menu (the Project browser's, the main menu's Assets ▸ Create) offers
  Animator Controller: `asset.create { type: AnimatorController }`, which runs
  `animation.createController` (one implementation, one undo entry). Selecting a `.controller` asset
  shows its parameters (defaults, add, remove), states (default state, clip picker over every clip of
  the project, speed, loop, add, remove) and transitions (crossfade, exit time, conditions whose modes
  follow the parameter's type, add, remove); every change is one of the commands below (a drag is held
  while it lasts and sent once when it ends: one write, one undo entry), and the view reads the file
  again when its asset version changes (undo, redo, external edits). A parameter's or a state's name is
  renamed in place: a double click turns it into a text field with the name selected; Enter, a click
  elsewhere or anything else that ends the typing renames it (`renameState`, `renameParameter`; the
  spaces around the text are left out; an empty or unchanged text changes nothing; a name in use is
  refused with a notice), Escape keeps the name. A field whose row went away while it was typed into
  (the state removed by a command) is dropped; one whose Inspector was hidden renames. A graph editor
  is out of scope.
- Drops (Unity's, `AssetDropModel`; Editor.md §14.1): a model's animation clips are listed under
  Contents in its Inspector and can be dragged out. A clip dropped on a Hierarchy row, or on a mesh in the
  Scene view (which hands it to the nearest Animator at or above the picked renderer, an imported
  character's root), becomes a new state of that Animator's controller (`animation.addState` with
  `unique`: "Walk 1" when "Walk" is taken; the controller is never replaced). Without a controller (or an
  Animator) it makes `<entity>.controller` next to the clip's model (else in the Create menus' folder,
  else Assets) under a free name, with the clip as its default state, and adds or sets the Animator: one
  atomic `editor.batch`, one undo entry. Several clips in one drop become states of one new controller.
  An animator controller dropped on an entity adds an Animator with it or sets the Animator's controller.
  Clip drops are refused in play mode (controllers are edited in edit mode only).
- Scene view: skinned meshes render deformed by their bones in every view mode; selecting a skinned
  renderer, or an Animator above skinned renderers, draws its bones as lines from each bone to its
  parent (on top, like the other gizmos).
- Commands (`animation.*`; edits of `.controller` files record the file with `TouchFile` first, so
  each is one undo entry, and re-import it): `createController` (`fromModel`: a state per clip of a
  model; also reached as `asset.create { type: AnimatorController, values, fromModel }`),
  `getController`, `setController`
  (replaces whole sections: `Parameters`, `States`, `DefaultState`, `Transitions`; `getController`'s
  output goes back unchanged), `addState` (`unique` numbers a taken name; the result names the state),
  `removeState` (and its transitions), `renameState` (the default state and both ends of its
  transitions follow; the result counts them), `addParameter`,
  `removeParameter` (its conditions, and transitions left with no condition and no exit time),
  `renameParameter` (its conditions and the states whose speed it scales follow), both renames refusing a
  name in use (`AlreadyExists`) and answering the name it already has without a write; scripts that name
  a state or a parameter are text the editor does not follow,
  `addTransition`, `removeTransition`; edits that `Normalize` would repair (unknown states or
  parameters, invalid condition modes, Int defaults that are not whole) fail with `InvalidValue`
  instead. Play mode: `play`, `setParameter`, `getState`. Edit mode: `preview`.

## 12. Errors and limits

- Import: every malformed input is an import error or warning naming the animation/skin/channel; no
  assertion depends on file contents. Limits: 65,536 joints per skin, eight influence sets, 2^28 keys
  per accessor (`GltfAccessors`), 1 GiB of keys per clip, channel targets 1,024 levels deep, clip
  durations up to 1e6 s; out-of-range numbers in `.controller` files and commands are clamped (with a
  warning, or an `InvalidValue` error in commands) before any float conversion.
- Runtime: missing controllers, clips or bones are warned once per Animator and skipped; non-finite
  parameter values are refused; time steps are clamped to [0, 1 s] per update.
- Rendering: meshes with skin data but no skeleton (or a skeleton with fewer joints than the mesh
  uses) render with clamped joints and a one-time warning; renderers without a mesh are skipped.

## 13. Test plan

- Unit (`Melaphyre-Tests/src/Animation`): sampling (step, linear, cubic spline, quaternion shortest
  arc, before/after the keys), pose blending, state machine (conditions, exit time crossings, triggers,
  any-state, crossfade weights, interruption, Play/CrossFade, errors), controller YAML round trip and
  validation, glTF import (hand-made files from `Synthetic/generate.py` and the UAL humanoid),
  malformed files, model instantiation, the system in a running scene (bones move, crossfades, root
  motion to transforms and character controllers, attachments, rebinding, destroyed targets), skinning
  bounds, easing, tweens.
- GPU: a bent two-joint bar renders deformed (pixels where only the bent pose covers), its shadow
  moves with the pose (directional, spot and point lights), picking returns the skinned entity at the
  deformed position, culling keeps a mesh visible that only its pose brings into view.
- Lua: `Animation/Animator.test.lua`, `Animation/Tween.test.lua`; the FeatureTest's `Animation` suite
  covers every member for `--api-coverage`.
- Editor: every `animation.*` command through the registry with undo/redo (`createController`'s
  `fromModel`, its failure for a model that cannot be loaded, `asset.create`'s AnimatorController). UI
  harness (`AnimationInspectorTests.cpp`, `EditorMenuUiTests.cpp`): the preview and the controller
  editor; Create Controller on an instantiated model (states, default state, place, one undo entry),
  on an entity without a model (the Create menus' folder), for a model that cannot be loaded (nothing
  made, notified), when the assignment fails (rolled back), in play mode (disabled, says why), and its
  tooltip; every Create menu's Animator Controller; `AnimatorModel` and `ControllerFromModel` rules.
  Clip and controller drops (`AssetDropUiTests.cpp`, `AssetDropModel` cases in `EditorModelTests.cpp`):
  a new controller named after the entity with the clip as its default state (one undo entry, undone
  whole), new states of an existing controller ("Late 1"), the Scene view's drop on a character's mesh
  reaching its root's Animator, refusals on empty space and in play mode.
- Sample: `Projects/AnimationDemo` self-test in the "Sample games" suite.

## 14. Rejected alternatives

- **Vertex-shader skinning**: a skinned permutation of every mesh vertex shader plus a joint-matrix
  binding in every pass layout; skinning repeats per pass and per shadow face. Pre-skinning costs one
  dispatch and 64 bytes per vertex per instance and leaves the passes untouched.
- **Internal pose with exposed bones**: smaller scenes, but attachments, scripts and physics would need
  a second notion of "bone"; non-joint node animation (doors, props in glTF) needs entities anyway.
- **Root motion baked out at import**: would require re-importing to switch a character between
  in-place and root-motion playback; runtime extraction keeps one clip usable both ways.
