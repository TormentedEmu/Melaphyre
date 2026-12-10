---
name: animation
description: Work with Melaphyre's skeletal animation - glTF skins and clips (import settings, sub-assets), animator controllers (.controller states, parameters, transitions), the Animator component and AnimationSystem (crossfades, root motion, bone attachments), GPU skinning, the edit-mode preview, the animation.* editor commands and Lua tweens - and test it. Use when animating characters, editing controllers, or changing anything under Melaphyre/src/Melaphyre/Animation, the skinning renderer or the animation commands.
---

# Animation

Design and exact semantics: `Docs/Design/Animation.md` (read §4 bones are entities, §5.5 the state
machine and §6 root motion before changing behaviour). Contract: `Docs/Architecture.md` §4.17. A
complete example: `Projects/AnimationDemo` (third-person character, controllers, self-test scene).

## Where things are

| File | What |
|------|------|
| `Asset/Skeleton.h`, `Asset/AnimationClip.h` | Joints with inverse bind matrices; channels (target name path, T/R/S keys, Step/Linear/CubicSpline) |
| `Asset/AnimatorController.h/.cpp` | Controller data, YAML serializer and its limits, `Normalize` (repairs with warnings) |
| `Asset/Importers/GltfImporter.cpp` | Skins (`ReadSkin`, `ImportSkeleton`), clips (`ReadChannel`, `ImportAnimation`), settings |
| `Asset/ModelInstantiator.cpp` | `SkinnedMeshRenderer` with its bone entities, an `Animator` on the model root |
| `Animation/AnimationSampler.*`, `AnimationPose.h` | Sampling, quaternion blending (shortest arc), yaw extraction |
| `Animation/AnimatorStateMachine.*` | The state machine alone (no scene; unit-tested in `AnimationLogicTests.cpp`) |
| `Animation/AnimationSystem.*` | `ISceneSystem` "Animation" (order 200, after scripts): binding, evaluation, write defaults, root motion, the API of the component methods |
| `Animation/AnimationPreview.*` | Edit-mode pose (world matrices only): the preview, and every other Animator's default state at its first frame; the name-path resolver |
| `Animation/AnimationComponentRegistration.cpp` | Animator fields and `MethodInfo`s (Lua, C# `ComponentProxy.Invoke`, RPC) |
| `Renderer/SkinnedMeshCache.*`, `shaders/Scene/Skinning.hlsl` | Compute pre-skinning (one per `SceneRenderer`) |
| `Renderer/RenderScene.cpp` | Joint matrices, posed bounds from `MeshData::JointBounds` |
| `Scripting/TweenRunner.*`, `Scripting/Lua/Bindings/TweenBindings.cpp`, `Math/Easing.*` | Lua tweens |
| `Melaphyre-Editor/src/Commands/Builtin/AnimationCommands.cpp` | `animation.*` commands |
| `Melaphyre-Editor/src/Panels/AnimatorInspector.*`, `Panels/Models/AnimatorModel.*`, `Viewport/SkeletonGizmos.*` | Inspector sections (Create Controller: source model, path, a state per clip), bone lines |
| `Melaphyre-ScriptCore/Source/Animator.cs` | Typed C# wrapper |

## Recipes

**Animate a character in a project** (editor commands, see the `editor-control` skill):

1. `asset.import` a glTF/GLB or an FBX with skins and animations (FBX: every take is a clip; set the import
   setting `FlipFacing`, on either kind, when a character walks backwards: glTF's front is +Z, the engine's -Z). Clips are sub-assets: reference them by name
   (`Assets/Models/Hero.glb#Animation:Walk`); results report the stable key (`#Animation3`). Import
   settings: `ImportSkins`, `ImportAnimations`, `RootMotionNode` (default: the top-most joint of the
   first animated skin). Morph targets are not imported (an info note says so).
2. `animation.createController` with its sections (`Docs/EditorCommands.md` has an example), or step by
   step with `addParameter`, `addState`, `addTransition` (`renameState` and `renameParameter` take the
   transitions, conditions and default state along; in the Inspector a double click on a name renames it); `"fromModel": "Assets/Models/Hero.glb"` starts it
   with a state per clip of the model (Idle, or the first, as the default; `ImportFailed` when the model's
   clips cannot be loaded). Results show what `Normalize` would repair as
   `InvalidValue` errors instead of silently dropping parts.
3. `prefab.instantiate` the model (the root already has an `Animator`: never `component.add` it again);
   `component.set` the root's `Animator` (`Controller`, `RootMotion`, `Speed`); add a
   `CharacterController` to the root for physics. In the windowed editor the Animator card's **Create
   Controller** does steps 2 and 3 at once (`AnimatorModel` finds the model and the place; one atomic
   `editor.batch` of `animation.createController` with `fromModel` and `component.set`, one undo entry); every
   Create menu has Animator Controller (`asset.create {"type": "AnimatorController"}`, which runs
   `animation.createController`).
   Drops (Docs/Design/Editor.md §14.1): a model's clips are listed under Contents in its Inspector; one dropped
   on an entity (Hierarchy row, or a mesh in the Scene view, which reaches the Animator above it) becomes a new
   state of its Animator's controller (`animation.addState` with `unique`), else `<entity>.controller` next to
   the clip's model with the clip as default state plus the Animator (one atomic batch). A controller dropped on
   an entity adds or sets its Animator.
4. Look without playing: `animation.preview {"entity": "Hero", "state": "Walk", "time": 0.5}`, then
   `view.screenshot`; `{"stop": true}` ends it. The preview never changes the scene or its undo history.
5. Play-test deterministically: `play.start {"paused": true}`, `animation.setParameter`, `play.step`,
   `animation.getState` (state, next state, normalized time, parameters).

**State machine rules that surprise**: transitions are tested in list order, any-state transitions
first (also during a crossfade, never to its destination); exit time fires once per loop crossing; a
trigger is consumed by the transition that fires; a transition with no conditions needs `HasExitTime`;
a state without a clip lasts one second and moves no bones. `Play`/`CrossFade` from scripts bypass the
transitions.

**Root motion** is extracted at run time from the root motion node: its horizontal translation and yaw
(in the Animator entity's space) become the frame's delta and the bone stays over the entity; vertical
motion stays in the pose. `Off` leaves the motion in the bone (use in-place clips), `Apply` moves the
entity (through `CharacterController::Move` when it has one, without gravity), `Manual` only reports
`GetDeltaPosition()`/`GetDeltaRotation()` for a script to apply in `OnLateUpdate` (with its gravity and
jumps). Universal Animation Library style `_RM` files carry root motion; their in-place twins do not.

**Attachments**: bones are entities. `animator:GetBone("hand_r")` finds one (breadth-first by name),
`animator:Attach(sword, "hand_r")` parents an entity keeping its local transform as the grip offset;
prefab and duplicate copies remap `SkinnedMeshRenderer.Bones` to the copied bones.

**Tweens** (Lua only): `Tween.To(target, key, to, duration, options)` and `Tween.Value(...)`; see the
`write-lua-scripts` skill.

## Tests

- Import: `Melaphyre-Tests/src/Animation/AnimationImportTests.cpp` with the hand-made files from
  `Melaphyre-Tests/Assets/Synthetic/generate.py` (`skinned.gltf`: Rig > Root > Tip and the skinned Bar;
  clips Bend, Cubic, Late; malformed variants) and the sample's UAL files.
- Runtime: `AnimationLogicTests.cpp` (sampling, state machine), `AnimationSystemTests.cpp` (scenes with
  memory assets: binding, crossfades, write defaults, root motion against a wall), `TweenTests.cpp`.
- GPU: `Renderer/GpuSkinningTests.cpp` (deformed colour and depth, shadows of every light type,
  picking and outlines, culling with posed bounds). Every new pass must draw skinned instances too.
- Lua: `Melaphyre-Tests/Lua/Animation/*.test.lua`; FeatureTest: `Scripts/FeatureTest/Suites/Animation.lua`
  (the `Animated Rig` entity); editor: `Editor/AnimationCommandTests.cpp`, `AnimationInspectorTests.cpp` (also Create Controller and
  `AnimatorModel`), `EditorMenuUiTests.cpp` (Create menus, the Component menu), `AnimationViewportTests.cpp`; the sample's self test runs in `Scripts/test.py`'s "Sample games".

## Pitfalls

- The editor viewport refreshes world transforms before every render (`PrepareScene`), then applies
  the preview: code that wants posed bones in edit mode must run after `ApplyAnimationPreview`.
- Props attached to bones are colliders too when built from preset primitives (Cube, Sphere, ...):
  remove their colliders, or they push their own CharacterController (the character slides away).
- Component methods fail outside play mode (`Animators run while the scene plays`); in C# such
  failures are `InvalidOperationException`s.
- Properties a state stops animating return to the rest pose (write defaults); a bone moved by a
  script in `OnUpdate` is overwritten by the Animator unless no clip animates it.
- Bone names are matched by path from the Animator, then by unique name below it: renaming bones
  or nesting two copies of a rig under one Animator unbinds channels (warned once per clip).
