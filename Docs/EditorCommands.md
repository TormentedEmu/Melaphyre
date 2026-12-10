# Editor commands

<!-- Generated from the command registry; do not edit. Regenerate with:
     Melaphyre-Editor --dump-commands-md Docs/EditorCommands.md -->

Every editor operation is a command (`family.action`) with a JSON Schema for its parameters and result. The same 196 commands are reachable from the JSON-RPC server, `melaphyre call`, batch files (`--exec`, `melaphyre batch`, `editor.batch`) and the MCP server (tool name: `.` replaced by `_`, e.g. `entity_create`). Design: [Design/RemoteControl.md](Design/RemoteControl.md); how to drive the editor: the `editor-control` skill.

Conventions: ids and handles are decimal strings; vectors are arrays; rotations are Euler degrees; colors are `[r, g, b, a]` or `"#RRGGBB"`; enums are names; component fields keep their PascalCase names. Mutating commands in play mode act on the play-mode copy and return `"transient": true`. Errors carry `data.name` and usually `data.hint`.

Parameter names: `path` is where something new is made or written (`material.create`, `asset.write`, `scene.save`, `prefab.create`); something that exists is referenced by a parameter named after its kind: `asset` (`asset.info`, `asset.read`, `asset.duplicate`), `material` (`material.set`, `material.assign`), `prefab`, `script`, `entity` or `entities`, `component`. `entity`, `entities` and `instance` (and `asset` and `assets`) may be used for one another where a command has only one of them. Where a command aims at either an entity or a place, `target` is an entity and `point` a world position (`entity.lookAt`).

Flags: **undoable** (one undo entry, `editor.undo`), **readOnly**, **destructive**, **idempotent**, **requiresProject**, **network** (uses the internet), **nonTransactional** (switches project, scene or play state: not allowed inside an atomic `editor.batch`), **requiresViewport** (needs the scene renderer). Mode: **any**, **editOnly** (fails in play mode), **playOnly**.

## Families

| Family | Commands |
|---|---|
| [animation](#animation) | `animation.addParameter`, `animation.addState`, `animation.addTransition`, `animation.createController`, `animation.getController`, `animation.getState`, `animation.play`, `animation.preview`, `animation.removeParameter`, `animation.removeState`, `animation.removeTransition`, `animation.renameParameter`, `animation.renameState`, `animation.setController`, `animation.setParameter` |
| [asset](#asset) | `asset.cache`, `asset.clearCache`, `asset.create`, `asset.delete`, `asset.dependencies`, `asset.duplicate`, `asset.find`, `asset.getImportSettings`, `asset.import`, `asset.importStatus`, `asset.info`, `asset.list`, `asset.move`, `asset.read`, `asset.reimport`, `asset.rename`, `asset.setImportSettings`, `asset.waitForImports`, `asset.write` |
| [audio](#audio) | `audio.mixer`, `audio.removeBus`, `audio.setBus`, `audio.setVolume` |
| [build](#build) | `build.export`, `build.run` |
| [component](#component) | `component.add`, `component.call`, `component.copy`, `component.get`, `component.list`, `component.remove`, `component.reset`, `component.set`, `component.setField` |
| [debug](#debug) | `debug.continue`, `debug.evaluate`, `debug.getBreakpoints`, `debug.getState`, `debug.pause`, `debug.scopes`, `debug.setBreakpoints`, `debug.setExceptionBreakpoints`, `debug.setVariable`, `debug.source`, `debug.stackTrace`, `debug.startAdapter`, `debug.stepIn`, `debug.stepOut`, `debug.stepOver`, `debug.stopAdapter`, `debug.threads`, `debug.variables` |
| [editor](#editor) | `editor.batch`, `editor.commands`, `editor.describe`, `editor.history`, `editor.info`, `editor.notify`, `editor.openWindow`, `editor.quit`, `editor.redo`, `editor.screenshot`, `editor.select`, `editor.selection`, `editor.setLayout`, `editor.undo` |
| [entity](#entity) | `entity.copy`, `entity.create`, `entity.destroy`, `entity.duplicate`, `entity.find`, `entity.get`, `entity.lookAt`, `entity.paste`, `entity.rename`, `entity.reorder`, `entity.setActive`, `entity.setLayer`, `entity.setParent`, `entity.setTag`, `entity.setTransform` |
| [hdri](#hdri) | `hdri.apply`, `hdri.categories`, `hdri.download`, `hdri.info`, `hdri.search` |
| [input](#input) | `input.clear`, `input.gamepad`, `input.key`, `input.mouseButton`, `input.mouseMove`, `input.scroll`, `input.sequence`, `input.state` |
| [inputActions](#inputActions) | `inputActions.control`, `inputActions.get`, `inputActions.override`, `inputActions.removeAction`, `inputActions.setAction`, `inputActions.setMap`, `inputActions.state` |
| [joints](#joints) | `joints.create`, `joints.list` |
| [lod](#lod) | `lod.recalculateBounds`, `lod.setup`, `lod.state` |
| [log](#log) | `log.clear`, `log.read` |
| [lua](#lua) | `lua.api`, `lua.attach`, `lua.check`, `lua.detach`, `lua.exec`, `lua.setProperty` |
| [material](#material) | `material.assign`, `material.create`, `material.get`, `material.set` |
| [navigation](#navigation) | `navigation.bake`, `navigation.findPath`, `navigation.info` |
| [network](#network) | `network.connect`, `network.disconnect`, `network.launchClient`, `network.start`, `network.status` |
| [particles](#particles) | `particles.pause`, `particles.play`, `particles.restart`, `particles.state`, `particles.stop` |
| [play](#play) | `play.pause`, `play.start`, `play.state`, `play.step`, `play.stop`, `play.wait` |
| [prefab](#prefab) | `prefab.apply`, `prefab.create`, `prefab.info`, `prefab.instantiate`, `prefab.revert`, `prefab.unpack` |
| [profiler](#profiler) | `profiler.capture`, `profiler.clear`, `profiler.getFrame`, `profiler.getScripts`, `profiler.getState`, `profiler.getSummary`, `profiler.load`, `profiler.save`, `profiler.select`, `profiler.setOptions`, `profiler.start`, `profiler.stop` |
| [project](#project) | `project.create`, `project.getSettings`, `project.info`, `project.open`, `project.recover`, `project.refresh`, `project.save`, `project.setSettings` |
| [scene](#scene) | `scene.get`, `scene.info`, `scene.list`, `scene.new`, `scene.open`, `scene.save` |
| [ui](#ui) | `ui.create`, `ui.layout`, `ui.setAnchors`, `ui.setRect` |
| [view](#view) | `view.frame`, `view.getCamera`, `view.getStats`, `view.pick`, `view.screenshot`, `view.setCamera`, `view.setGameResolution`, `view.setOptions` |

## animation

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `animation.addParameter` | Adds a Float, Int, Bool or Trigger parameter that transitions test and scripts set. | undoable, requiresProject | editOnly |
| `animation.addState` | Adds a state that plays a clip. | undoable, requiresProject | editOnly |
| `animation.addTransition` | Adds a transition from a state (or any state) to another, with conditions, exit time and crossfade duration. | undoable, requiresProject | editOnly |
| `animation.createController` | Creates a .controller file (states, parameters and transitions of Animators), optionally with contents or with a state per clip of a model. | undoable, requiresProject | editOnly |
| `animation.getController` | Returns a controller's parameters, states, default state and transitions. | readOnly, idempotent, requiresProject | any |
| `animation.getState` | Returns a playing Animator's current and next state, normalized time and parameter values. | readOnly | playOnly |
| `animation.play` | Switches a playing Animator to a state, at once or with a crossfade. |  | playOnly |
| `animation.preview` | Poses an Animator in edit mode with one of its controller's states (playing or at a time) without changing the scene; stop ends it. |  | editOnly |
| `animation.removeParameter` | Removes a parameter, its conditions, and transitions left without conditions or exit time. | undoable, requiresProject | editOnly |
| `animation.removeState` | Removes a state and the transitions from and to it. | undoable, requiresProject | editOnly |
| `animation.removeTransition` | Removes the transition at an index of the controller's list. | undoable, requiresProject | editOnly |
| `animation.renameParameter` | Renames a parameter; the conditions that test it and the states whose speed it scales follow the new name. | undoable, requiresProject | editOnly |
| `animation.renameState` | Renames a state; the default state and the transitions from and to it follow the new name. | undoable, requiresProject | editOnly |
| `animation.setController` | Replaces sections of a controller (Parameters, States, DefaultState, Transitions) and saves it. | undoable, idempotent, requiresProject | editOnly |
| `animation.setParameter` | Sets a parameter of a playing Animator: a number (Float, Int), a boolean (Bool), or true / false to set or reset a Trigger. |  | playOnly |

### animation.addParameter

**Add an animator parameter.** Adds a Float, Int, Bool or Trigger parameter that transitions test and scripts set.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `controller` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `name` | string [1..] | yes |  |  |
| `type` | "Float" \| "Int" \| "Bool" \| "Trigger" | yes |  |  |
| `default` | number |  |  | Float and Int values; Bool 0 or 1. |

Result:

```json
{
  "type": "object",
  "properties": {
    "controller": {
      "$ref": "#/$defs/AssetInfo"
    },
    "values": {
      "type": "object"
    }
  },
  "required": [
    "controller",
    "values"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `ReadOnly`, `InvalidFile`, `InvalidValue`, `AlreadyExists`, `IoError`, `ImportFailed` (and `InvalidParams`).

### animation.addState

**Add an animator state.** Adds a state that plays a clip.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `controller` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `name` | string [1..] | yes |  |  |
| `clip` | AssetRef |  |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `speed` | number [0..100] |  | `1.0` |  |
| `loop` | boolean |  | `true` |  |
| `speedParameter` | string |  |  |  |
| `default` | boolean |  | `false` | Make it the state the Animator starts in. |
| `unique` | boolean |  | `false` | When a state has the name, number it ("Walk 1", "Walk 2", ...) instead of failing, as a clip dropped on an Animator does. |

Result:

```json
{
  "type": "object",
  "properties": {
    "controller": {
      "$ref": "#/$defs/AssetInfo"
    },
    "values": {
      "type": "object"
    },
    "state": {
      "type": "string",
      "description": "The new state's name."
    }
  },
  "required": [
    "controller",
    "values",
    "state"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `ReadOnly`, `InvalidFile`, `InvalidValue`, `AlreadyExists`, `IoError`, `ImportFailed` (and `InvalidParams`).

Example — Add a clip as a state, numbered when the name is taken:

```json
{"controller":"Assets/Animation/Hero.controller","name":"Walk","clip":"Assets/Models/Hero.glb#Animation:Walk","unique":true}
```

### animation.addTransition

**Add an animator transition.** Adds a transition from a state (or any state) to another, with conditions, exit time and crossfade duration.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `controller` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `to` | string | yes |  |  |
| `from` | string |  |  |  |
| `anyState` | boolean |  | `false` |  |
| `duration` | number [0..60] |  | `0.25` | Crossfade seconds. |
| `hasExitTime` | boolean |  | `false` |  |
| `exitTime` | number [0..1000000] |  | `1.0` | Normalized time of the source state. |
| `offset` | number [0..1] |  | `0.0` |  |
| `conditions` | object[] [..64] |  |  | [{Parameter, Mode: If\|IfNot\|Greater\|Less\|Equals\|NotEqual, Threshold}] |

Result:

```json
{
  "type": "object",
  "properties": {
    "controller": {
      "$ref": "#/$defs/AssetInfo"
    },
    "values": {
      "type": "object"
    },
    "index": {
      "type": "integer"
    }
  },
  "required": [
    "controller",
    "values",
    "index"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `ReadOnly`, `InvalidFile`, `InvalidValue`, `IoError`, `ImportFailed` (and `InvalidParams`).

Example — Jump from anywhere:

```json
{"controller":"Assets/Animation/Hero.controller","anyState":true,"to":"Jump","duration":0.1,"conditions":[{"Parameter":"Jump","Mode":"If"}]}
```

### animation.createController

**Create an animator controller.** Creates a .controller file (states, parameters and transitions of Animators), optionally with contents or with a state per clip of a model.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `path` | ProjectPath | yes |  | Project-relative path with '/' separators, e.g. "Assets/Scenes/Main.scene". |
| `fromModel` | AssetRef |  |  | A model (.glb, .gltf, .fbx): one state per animation clip (at most 1024), in the model's order, and Idle (any case), else a clip with "idle" as a word of its name, else the first as the default state. Sections in `values` replace these (a `States` section without `DefaultState` starts at its first state). A model whose clips cannot be loaded fails (ImportFailed) instead of making an empty controller. |
| `values` | object |  |  | Controller sections (each optional, replaced whole): Parameters [{Name, Type: Float\|Int\|Bool\|Trigger, Default}], States [{Name, Clip: AssetRef, Speed, Loop, SpeedParameter}], DefaultState, Transitions [{From \| AnyState: true, To, Duration, HasExitTime, ExitTime, Offset, Conditions [{Parameter, Mode: If\|IfNot\|Greater\|Less\|Equals\|NotEqual, Threshold}]}]. |
| `overwrite` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "controller": {
      "$ref": "#/$defs/AssetInfo"
    },
    "values": {
      "type": "object"
    }
  },
  "required": [
    "controller",
    "values"
  ],
  "additionalProperties": false
}
```

Errors: `AlreadyExists`, `InvalidValue`, `AssetNotFound`, `TypeMismatch`, `PathOutsideProject`, `PathOutsideAssets`, `ProtectedPath`, `ReadOnly`, `IoError`, `ImportFailed` (and `InvalidParams`).

Example — A state per clip of a model:

```json
{"path":"Assets/Models/Hero.controller","fromModel":"Assets/Models/Hero.glb"}
```

Example — Idle and walk:

```json
{"path":"Assets/Animation/Hero.controller","values":{"Parameters":[{"Name":"Speed","Type":"Float"}],"States":[{"Name":"Idle","Clip":"Assets/Models/Hero.glb#Animation:Idle"},{"Name":"Walk","Clip":"Assets/Models/Hero.glb#Animation:Walk"}],"Transitions":[{"From":"Idle","To":"Walk","Duration":0.2,"Conditions":[{"Parameter":"Speed","Mode":"Greater","Threshold":0.1}]},{"From":"Walk","To":"Idle","Duration":0.2,"Conditions":[{"Parameter":"Speed","Mode":"Less","Threshold":0.1}]}]}}
```

### animation.getController

**Get an animator controller.** Returns a controller's parameters, states, default state and transitions.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `controller` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |

Result:

```json
{
  "type": "object",
  "properties": {
    "controller": {
      "$ref": "#/$defs/AssetInfo"
    },
    "values": {
      "type": "object"
    }
  },
  "required": [
    "controller",
    "values"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `ReadOnly`, `InvalidFile` (and `InvalidParams`).

### animation.getState

**Get an animator's state.** Returns a playing Animator's current and next state, normalized time and parameter values.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |

Result:

```json
{
  "type": "object",
  "properties": {
    "state": {
      "type": "string"
    },
    "nextState": {
      "type": "string"
    },
    "normalizedTime": {
      "type": "number"
    },
    "inTransition": {
      "type": "boolean"
    },
    "parameters": {
      "type": "object"
    }
  },
  "required": [
    "state",
    "nextState",
    "normalizedTime",
    "inTransition",
    "parameters"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentMissing`, `InvalidValue`, `WrongPlayMode` (and `InvalidParams`).

### animation.play

**Play an animator state.** Switches a playing Animator to a state, at once or with a crossfade.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `state` | string | yes |  |  |
| `crossFade` | number [0..60] |  | `0.0` | Crossfade seconds (0: at once). |
| `normalizedTime` | number [0..1000000] |  | `0.0` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "state": {
      "type": "string"
    },
    "inTransition": {
      "type": "boolean"
    }
  },
  "required": [
    "state",
    "inTransition"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentMissing`, `InvalidValue`, `WrongPlayMode` (and `InvalidParams`).

### animation.preview

**Preview an animator state.** Poses an Animator in edit mode with one of its controller's states (playing or at a time) without changing the scene; stop ends it.

The preview writes only the bones' cached world matrices: the scene, its files and the undo history stay as they are, and the pose disappears with the preview (also on play, or when the entity goes away). Scene and Game views and screenshots show it.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef |  |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `state` | string |  |  | Default: the controller's default state. |
| `time` | number [0..1000000] |  |  | Seconds into the state (its speed applies). |
| `playing` | boolean |  |  | Advance the time with the editor's frames. |
| `stop` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "active": {
      "type": "boolean"
    },
    "entity": {
      "$ref": "#/$defs/EntityInfo"
    },
    "state": {
      "type": "string"
    },
    "time": {
      "type": "number"
    },
    "length": {
      "type": "number"
    },
    "playing": {
      "type": "boolean"
    }
  },
  "required": [
    "active"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentMissing`, `InvalidValue` (and `InvalidParams`).

Example — Show the walk cycle halfway:

```json
{"entity":"Hero","state":"Walk","time":0.5}
```

### animation.removeParameter

**Remove an animator parameter.** Removes a parameter, its conditions, and transitions left without conditions or exit time.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `controller` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `name` | string | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "controller": {
      "$ref": "#/$defs/AssetInfo"
    },
    "values": {
      "type": "object"
    },
    "removedTransitions": {
      "type": "integer"
    }
  },
  "required": [
    "controller",
    "values",
    "removedTransitions"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `ReadOnly`, `InvalidFile`, `NotFound`, `IoError`, `ImportFailed` (and `InvalidParams`).

### animation.removeState

**Remove an animator state.** Removes a state and the transitions from and to it.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `controller` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `name` | string | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "controller": {
      "$ref": "#/$defs/AssetInfo"
    },
    "values": {
      "type": "object"
    },
    "removedTransitions": {
      "type": "integer"
    }
  },
  "required": [
    "controller",
    "values",
    "removedTransitions"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `ReadOnly`, `InvalidFile`, `NotFound`, `IoError`, `ImportFailed` (and `InvalidParams`).

### animation.removeTransition

**Remove an animator transition.** Removes the transition at an index of the controller's list.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `controller` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `index` | integer [0..4095] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "controller": {
      "$ref": "#/$defs/AssetInfo"
    },
    "values": {
      "type": "object"
    }
  },
  "required": [
    "controller",
    "values"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `ReadOnly`, `InvalidFile`, `NotFound`, `IoError`, `ImportFailed` (and `InvalidParams`).

### animation.renameParameter

**Rename an animator parameter.** Renames a parameter; the conditions that test it and the states whose speed it scales follow the new name.

Scripts that name the parameter (animator:SetFloat("Speed", 1)) are not changed. Renaming a parameter to the name it has changes nothing.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `controller` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `name` | string | yes |  |  |
| `newName` | string [1..] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "controller": {
      "$ref": "#/$defs/AssetInfo"
    },
    "values": {
      "type": "object"
    },
    "renamedConditions": {
      "type": "integer",
      "description": "How many conditions tested the parameter."
    }
  },
  "required": [
    "controller",
    "values",
    "renamedConditions"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `ReadOnly`, `InvalidFile`, `InvalidValue`, `NotFound`, `AlreadyExists`, `IoError`, `ImportFailed` (and `InvalidParams`).

### animation.renameState

**Rename an animator state.** Renames a state; the default state and the transitions from and to it follow the new name.

Scripts that name the state (animator:Play("Run")) are not changed. Renaming a state to the name it has changes nothing.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `controller` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `name` | string | yes |  |  |
| `newName` | string [1..] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "controller": {
      "$ref": "#/$defs/AssetInfo"
    },
    "values": {
      "type": "object"
    },
    "renamedTransitions": {
      "type": "integer",
      "description": "How many transitions named the state."
    }
  },
  "required": [
    "controller",
    "values",
    "renamedTransitions"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `ReadOnly`, `InvalidFile`, `InvalidValue`, `NotFound`, `AlreadyExists`, `IoError`, `ImportFailed` (and `InvalidParams`).

Example — Call the imported clip's state Run:

```json
{"controller":"Assets/Animation/Hero.controller","name":"CharacterArmature|Run","newName":"Run"}
```

### animation.setController

**Set animator controller sections.** Replaces sections of a controller (Parameters, States, DefaultState, Transitions) and saves it.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `controller` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `values` | object | yes |  | Controller sections (each optional, replaced whole): Parameters [{Name, Type: Float\|Int\|Bool\|Trigger, Default}], States [{Name, Clip: AssetRef, Speed, Loop, SpeedParameter}], DefaultState, Transitions [{From \| AnyState: true, To, Duration, HasExitTime, ExitTime, Offset, Conditions [{Parameter, Mode: If\|IfNot\|Greater\|Less\|Equals\|NotEqual, Threshold}]}]. |

Result:

```json
{
  "type": "object",
  "properties": {
    "controller": {
      "$ref": "#/$defs/AssetInfo"
    },
    "values": {
      "type": "object"
    }
  },
  "required": [
    "controller",
    "values"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `ReadOnly`, `InvalidFile`, `InvalidValue`, `IoError`, `ImportFailed` (and `InvalidParams`).

Example — Make walking faster:

```json
{"controller":"Assets/Animation/Hero.controller","values":{"States":[{"Name":"Idle","Clip":"Assets/Models/Hero.glb#Animation:Idle"},{"Name":"Walk","Clip":"Assets/Models/Hero.glb#Animation:Walk","Speed":1.4}]}}
```

### animation.setParameter

**Set an animator parameter.** Sets a parameter of a playing Animator: a number (Float, Int), a boolean (Bool), or true / false to set or reset a Trigger.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `name` | string | yes |  |  |
| `value` | number \| boolean | yes |  | A number (Float, Int) or a boolean (Bool, Trigger). |

Result:

```json
{
  "type": "object",
  "properties": {
    "name": {
      "type": "string"
    },
    "type": {
      "type": "string"
    }
  },
  "required": [
    "name",
    "type"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentMissing`, `InvalidValue`, `WrongPlayMode` (and `InvalidParams`).

## asset

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `asset.cache` | Reports the project's import cache (Library/ImportCache): artifacts, size, limit and this session's hits, misses and rejected artifacts. | readOnly, idempotent, requiresProject | any |
| `asset.clearCache` | Deletes every artifact of the import cache; assets import from their files on their next load. Loaded assets stay loaded. | idempotent, requiresProject, nonTransactional | any |
| `asset.create` | Creates a folder, scene, material, Lua script, surface shader, prefab or animator controller, optionally with contents. | undoable, requiresProject | editOnly |
| `asset.delete` | Deletes files or folders (with their .meta files); undo brings them back with the same handles. | undoable, destructive, requiresProject | editOnly |
| `asset.dependencies` | Lists what uses an asset: assets whose files read it and entities of the open scene that reference it. | readOnly, idempotent | any |
| `asset.duplicate` | Copies an asset file next to the original ("Name 1.ext"); the copy gets new handles and the same import settings. | undoable, requiresProject | editOnly |
| `asset.find` | Finds assets anywhere in the project by file or sub-asset name (wildcards * and ?) and type. | readOnly, idempotent, requiresProject | any |
| `asset.getImportSettings` | Returns an asset's import settings and the importer's schema (names, kinds, defaults, choices, ranges). | readOnly, idempotent, requiresProject | any |
| `asset.import` | Copies files or a folder from outside the project into an Assets folder and imports them. | requiresProject, nonTransactional | editOnly |
| `asset.importStatus` | Reports background imports: worker threads, requested, queued, running and finished jobs, the files in progress, and the imports completed and failed since the project opened. | readOnly, idempotent | any |
| `asset.info` | Returns an asset's path, type, size, modification time, import settings and sub-assets (and a surface shader's properties and compile errors). | readOnly, idempotent | any |
| `asset.list` | Lists the files and folders under a project folder (default Assets) with their asset handles and types. | readOnly, idempotent, requiresProject | any |
| `asset.move` | Moves files or folders into another folder (created when missing); handles and references stay valid. | undoable, requiresProject | editOnly |
| `asset.read` | Reads a project file (a script, scene, material, data file) as UTF-8 text or base64. | readOnly, idempotent, requiresProject | any |
| `asset.reimport` | Imports assets again from their files (after outside changes or for a fresh import). | idempotent, requiresProject, nonTransactional | editOnly |
| `asset.rename` | Renames a file or folder in place (the extension is kept when the new name has none); handles and references stay valid. | undoable, requiresProject | editOnly |
| `asset.setImportSettings` | Changes the import settings of an asset, of several or of a folder's (merge patch, PascalCase names from asset.getImportSettings) and re-imports them. | undoable, idempotent, requiresProject | editOnly |
| `asset.waitForImports` | Waits until every background import has finished and its asset is swapped in, so scripts and agents read consistent state; returns the final status and whether it timed out. | readOnly, idempotent | any |
| `asset.write` | Writes a text or binary file in the project (a Lua script, a JSON data file, ...), registering or re-importing it. | undoable, idempotent, requiresProject | editOnly |

### asset.cache

**Import cache.** Reports the project's import cache (Library/ImportCache): artifacts, size, limit and this session's hits, misses and rejected artifacts.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "enabled": {
      "type": "boolean"
    },
    "directory": {
      "type": "string",
      "description": "Project-relative folder (Library/ImportCache)."
    },
    "artifacts": {
      "type": "integer"
    },
    "bytes": {
      "type": "integer"
    },
    "maxBytes": {
      "type": "integer",
      "description": "Above this size the least recently used artifacts are deleted."
    },
    "hits": {
      "type": "integer",
      "description": "Imports answered from the cache this session."
    },
    "misses": {
      "type": "integer"
    },
    "writes": {
      "type": "integer"
    },
    "rejected": {
      "type": "integer",
      "description": "Damaged artifacts found and deleted (the assets were imported again)."
    },
    "uncacheable": {
      "type": "integer",
      "description": "Results beyond the artifact format's limits, not stored (imported every time)."
    },
    "writeFailures": {
      "type": "integer"
    }
  },
  "required": [
    "enabled"
  ],
  "additionalProperties": false
}
```

### asset.clearCache

**Clear the import cache.** Deletes every artifact of the import cache; assets import from their files on their next load. Loaded assets stay loaded.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "deletedArtifacts": {
      "type": "integer"
    },
    "deletedBytes": {
      "type": "integer"
    }
  },
  "required": [
    "deletedArtifacts",
    "deletedBytes"
  ],
  "additionalProperties": false
}
```

Errors: `Unsupported`, `IoError` (and `InvalidParams`).

### asset.create

**Create an asset.** Creates a folder, scene, material, Lua script, surface shader, prefab or animator controller, optionally with contents.

Paths are project-relative inside Assets; the extension is added when missing (.scene, .mat, .lua, .hlsl, .prefab, .controller). Scene: `template` Basic (default) or Empty. Material: `values` as material.set. LuaScript: `content`, or `template` Behaviour (default, a commented skeleton) or Empty. SurfaceShader (.hlsl): `content`, or `template` Surface (default, a commented example that compiles) or Empty; the result's `shader` holds its properties and compile errors. Prefab: `content` is prefab YAML (from a .prefab file); default: one empty root entity. Use prefab.create to turn scene entities into a prefab. AnimatorController: `values` as animation.createController (Parameters, States, DefaultState, Transitions) and `fromModel` (a state per clip of a model); default: an empty controller.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `type` | "Folder" \| "Scene" \| "Material" \| "LuaScript" \| "SurfaceShader" \| "Prefab" \| "AnimatorController" | yes |  |  |
| `path` | ProjectPath | yes |  | Project-relative path with '/' separators, e.g. "Assets/Scenes/Main.scene". |
| `template` | "Basic" \| "Empty" \| "Behaviour" \| "Surface" |  |  |  |
| `content` | string [..8388608] |  |  |  |
| `values` | object |  |  | Material properties, or an animator controller's sections. |
| `fromModel` | AssetRef |  |  | AnimatorController: a model whose animation clips become the states (animation.createController's fromModel). |
| `overwrite` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "handle": {
      "type": [
        "string",
        "null"
      ]
    },
    "path": {
      "type": "string"
    },
    "type": {
      "$ref": "#/$defs/AssetType"
    },
    "shader": {
      "type": [
        "object",
        "null"
      ]
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "handle",
    "path",
    "type",
    "shader"
  ],
  "additionalProperties": false
}
```

Errors: `AlreadyExists`, `PathOutsideProject`, `PathOutsideAssets`, `ProtectedPath`, `IoError`, `InvalidValue`, `InvalidFile`, `AssetNotFound`, `TypeMismatch`, `ImportFailed`, `NotAllowed`, `ReadOnly` (and `InvalidParams`).

Example — An unlit material:

```json
{"type":"Material","path":"Assets/Materials/Glow.mat","values":{"ShadingModel":"Unlit","BaseColor":"#40C0FF"}}
```

Example — A surface shader:

```json
{"type":"SurfaceShader","path":"Assets/Shaders/Glow.hlsl"}
```

Example — A behaviour script:

```json
{"type":"LuaScript","path":"Assets/Scripts/Player.lua"}
```

Example — A red material:

```json
{"type":"Material","path":"Assets/Materials/Red.mat","values":{"BaseColor":"#FF2020","Roughness":0.4}}
```

Example — An empty animator controller:

```json
{"type":"AnimatorController","path":"Assets/Animation/Hero.controller"}
```

### asset.delete

**Delete assets.** Deletes files or folders (with their .meta files); undo brings them back with the same handles.

Any project file or folder, inside the asset folder or not (Screenshots/), except the asset folder itself, folders holding the open scene, and the files the editor manages: Library/ and the project file (ProtectedPath).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `assets` | AssetRef[] [1..1000] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "deleted": {
      "type": "array",
      "items": {
        "type": "string"
      }
    }
  },
  "required": [
    "deleted"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `ReadOnly`, `NotAllowed`, `IoError`, `ProtectedPath`, `PathOutsideProject` (and `InvalidParams`).

### asset.dependencies

**Asset usages.** Lists what uses an asset: assets whose files read it and entities of the open scene that reference it.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `asset` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |

Result:

```json
{
  "type": "object",
  "properties": {
    "assets": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/AssetInfo"
      }
    },
    "entities": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    }
  },
  "required": [
    "assets",
    "entities"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound` (and `InvalidParams`).

### asset.duplicate

**Duplicate an asset.** Copies an asset file next to the original ("Name 1.ext"); the copy gets new handles and the same import settings.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `asset` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `name` | string [1..] |  |  | File name of the copy (default: "<Name> 1.<ext>"). |

Result:

```json
{
  "type": "object",
  "properties": {
    "handle": {
      "type": [
        "string",
        "null"
      ]
    },
    "path": {
      "type": "string"
    },
    "type": {
      "$ref": "#/$defs/AssetType"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "handle",
    "path",
    "type"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `AlreadyExists`, `ReadOnly` (and `InvalidParams`).

### asset.find

**Find assets.** Finds assets anywhere in the project by file or sub-asset name (wildcards * and ?) and type.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `name` | string [1..] | yes |  | Name pattern, e.g. "*Wood*" or "Player.lua". |
| `type` | AssetType |  |  | Folder and File (a file no importer handles) appear in listings only. |
| `limit` | integer [1..10000] |  | `100` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "assets": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/AssetInfo"
      }
    },
    "total": {
      "type": "integer"
    }
  },
  "required": [
    "assets",
    "total"
  ],
  "additionalProperties": false
}
```

### asset.getImportSettings

**Get import settings.** Returns an asset's import settings and the importer's schema (names, kinds, defaults, choices, ranges).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `asset` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |

Result:

```json
{
  "type": "object",
  "properties": {
    "importer": {
      "type": "string"
    },
    "importSettings": {
      "type": "object"
    },
    "schema": {
      "type": "array",
      "items": {
        "type": "object"
      }
    }
  },
  "required": [
    "importer",
    "importSettings",
    "schema"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `ReadOnly` (and `InvalidParams`).

### asset.import

**Import files.** Copies files or a folder from outside the project into an Assets folder and imports them.

For models, textures, audio and fonts made elsewhere. Not undoable (like Unity's imports); delete the result with asset.delete. `.meta` files in the source are not copied.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `source` | string [1..] | yes |  | Absolute path of a file or folder. |
| `folder` | ProjectPath |  | `"Assets"` | Project-relative path with '/' separators, e.g. "Assets/Scenes/Main.scene". |
| `overwrite` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "assets": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/AssetInfo"
      }
    }
  },
  "required": [
    "assets"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `AlreadyExists`, `ImportFailed`, `IoError`, `PathOutsideAssets` (and `InvalidParams`).

### asset.importStatus

**Import status.** Reports background imports: worker threads, requested, queued, running and finished jobs, the files in progress, and the imports completed and failed since the project opened.

Background imports run only in the windowed editor (headless editors import at once). Use asset.waitForImports to wait for them.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "threads": {
      "type": "integer",
      "description": "Import worker threads (0: imports run on the main thread when needed)."
    },
    "pending": {
      "type": "boolean",
      "description": "Imports are requested, queued, running or not yet applied."
    },
    "requested": {
      "type": "integer",
      "description": "Files asked for this frame, queued at the next frame."
    },
    "queued": {
      "type": "integer"
    },
    "running": {
      "type": "integer"
    },
    "finished": {
      "type": "integer",
      "description": "Jobs done, applied at the next frame (or by asset.waitForImports)."
    },
    "completed": {
      "type": "integer",
      "description": "Assets swapped in since the project opened."
    },
    "failed": {
      "type": "integer",
      "description": "Background imports that failed since the project opened (see the log)."
    },
    "files": {
      "type": "array",
      "items": {
        "type": "string"
      },
      "description": "Files in progress, in submission order."
    }
  },
  "required": [
    "threads",
    "pending",
    "requested",
    "queued",
    "running",
    "finished",
    "completed",
    "failed",
    "files"
  ],
  "additionalProperties": false
}
```

### asset.info

**Asset information.** Returns an asset's path, type, size, modification time, import settings and sub-assets (and a surface shader's properties and compile errors).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `asset` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |

Result:

```json
{
  "type": "object",
  "properties": {
    "handle": {
      "type": [
        "string",
        "null"
      ]
    },
    "path": {
      "type": "string"
    },
    "type": {
      "$ref": "#/$defs/AssetType"
    },
    "size": {
      "type": "integer"
    },
    "modified": {
      "type": [
        "string",
        "null"
      ]
    },
    "state": {
      "type": "string",
      "enum": [
        "Unloaded",
        "Importing",
        "Loaded",
        "Missing",
        "Failed"
      ]
    },
    "importSettings": {
      "type": "object"
    },
    "subAssets": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/AssetInfo"
      }
    },
    "readOnly": {
      "type": "boolean"
    },
    "shader": {
      "type": [
        "object",
        "null"
      ],
      "description": "SurfaceShader assets: compiled, properties and errors (file:line: message); null otherwise."
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "handle",
    "path",
    "type",
    "size",
    "modified",
    "state",
    "importSettings",
    "subAssets",
    "readOnly",
    "shader"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound` (and `InvalidParams`).

### asset.list

**List assets.** Lists the files and folders under a project folder (default Assets) with their asset handles and types.

Any project folder works: files outside the asset folder (README.md, Screenshots/) are listed with type `File`. "." lists the project folder itself. The files the editor manages are never listed (Library/, the project file), nor hidden folders such as .git.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `folder` | ProjectPath |  | `"Assets"` | A project folder, "." for the project folder itself. |
| `recursive` | boolean |  | `true` |  |
| `type` | AssetType |  |  | Only assets of this type. |
| `search` | string |  |  | Case-insensitive part of the path. |
| `includeSubAssets` | boolean |  | `false` | Also list the meshes, materials and textures inside models. |
| `limit` | integer [1..100000] |  | `1000` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "assets": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/AssetInfo"
      }
    },
    "folders": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "total": {
      "type": "integer"
    },
    "truncated": {
      "type": "boolean"
    }
  },
  "required": [
    "assets",
    "folders",
    "total",
    "truncated"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `PathOutsideProject`, `ProtectedPath` (and `InvalidParams`).

### asset.move

**Move assets.** Moves files or folders into another folder (created when missing); handles and references stay valid.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `assets` | AssetRef[] [1..1000] | yes |  |  |
| `folder` | ProjectPath | yes |  | Project-relative path with '/' separators, e.g. "Assets/Scenes/Main.scene". |

Result:

```json
{
  "type": "object",
  "properties": {
    "assets": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/AssetInfo"
      }
    }
  },
  "required": [
    "assets"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `AlreadyExists`, `PathOutsideProject`, `PathOutsideAssets`, `ProtectedPath`, `ReadOnly`, `InvalidValue` (and `InvalidParams`).

### asset.read

**Read a file.** Reads a project file (a script, scene, material, data file) as UTF-8 text or base64.

Any file of the project, inside the asset folder or not (README.md, Screenshots/shot.png), except the files the editor manages: Library/ and the project file (ProtectedPath).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `asset` | AssetRef | yes |  | An asset reference or the project path of any file. |
| `encoding` | "utf8" \| "base64" |  | `"utf8"` |  |
| `maxBytes` | integer [1..33554432] |  | `1048576` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "path": {
      "type": "string"
    },
    "content": {
      "type": "string"
    },
    "encoding": {
      "type": "string",
      "enum": [
        "utf8",
        "base64"
      ]
    },
    "size": {
      "type": "integer"
    },
    "truncated": {
      "type": "boolean"
    }
  },
  "required": [
    "path",
    "content",
    "encoding",
    "size",
    "truncated"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `InvalidFile`, `ReadOnly`, `ProtectedPath`, `PathOutsideProject` (and `InvalidParams`).

### asset.reimport

**Reimport assets.** Imports assets again from their files (after outside changes or for a fresh import).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `assets` | AssetRef[] [1..1000] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "reimported": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/AssetInfo"
      }
    }
  },
  "required": [
    "reimported"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `ImportFailed` (and `InvalidParams`).

### asset.rename

**Rename an asset.** Renames a file or folder in place (the extension is kept when the new name has none); handles and references stay valid.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `asset` | AssetRef | yes |  | An asset reference or a folder path. |
| `name` | string [1..255] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "handle": {
      "type": [
        "string",
        "null"
      ]
    },
    "path": {
      "type": "string"
    },
    "type": {
      "$ref": "#/$defs/AssetType"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "handle",
    "path",
    "type"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `AlreadyExists`, `InvalidValue`, `ReadOnly` (and `InvalidParams`).

### asset.setImportSettings

**Change import settings.** Changes the import settings of an asset, of several or of a folder's (merge patch, PascalCase names from asset.getImportSettings) and re-imports them.

Name exactly one of `asset`, `assets` or `folder`. `folder` takes every asset below it whose importer has all the named settings, and leaves the others alone; `assets` fails when one of them lacks a setting. Nothing changes unless every value is valid for every asset.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `asset` | AssetRef |  |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `assets` | AssetRef[] [1..1000] |  |  |  |
| `folder` | ProjectPath |  |  | A folder below Assets, for example Assets/Textures. |
| `settings` | object | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "importSettings": {
      "type": "object",
      "description": "The settings of the asset, or of the first of several."
    },
    "updated": {
      "type": "array",
      "items": {
        "type": "string"
      },
      "description": "The files changed."
    }
  },
  "required": [
    "importSettings",
    "updated"
  ],
  "additionalProperties": false
}
```

Errors: `InvalidParams`, `AssetNotFound`, `NotFound`, `FieldNotFound`, `InvalidValue`, `ImportFailed` (and `InvalidParams`).

Example — A texture as a normal map:

```json
{"asset":"Assets/Textures/Bricks_N.png","settings":{"Usage":"Normal"}}
```

Example — Compress every texture of a folder:

```json
{"folder":"Assets/Textures","settings":{"Compression":"Normal"}}
```

### asset.waitForImports

**Wait for imports.** Waits until every background import has finished and its asset is swapped in, so scripts and agents read consistent state; returns the final status and whether it timed out.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `timeout` | number [0..3600] |  | `120.0` | Seconds to wait at most. |

Result:

```json
{
  "type": "object",
  "properties": {
    "threads": {
      "type": "integer",
      "description": "Import worker threads (0: imports run on the main thread when needed)."
    },
    "pending": {
      "type": "boolean",
      "description": "Imports are requested, queued, running or not yet applied."
    },
    "requested": {
      "type": "integer",
      "description": "Files asked for this frame, queued at the next frame."
    },
    "queued": {
      "type": "integer"
    },
    "running": {
      "type": "integer"
    },
    "finished": {
      "type": "integer",
      "description": "Jobs done, applied at the next frame (or by asset.waitForImports)."
    },
    "completed": {
      "type": "integer",
      "description": "Assets swapped in since the project opened."
    },
    "failed": {
      "type": "integer",
      "description": "Background imports that failed since the project opened (see the log)."
    },
    "files": {
      "type": "array",
      "items": {
        "type": "string"
      },
      "description": "Files in progress, in submission order."
    },
    "timedOut": {
      "type": "boolean"
    }
  },
  "required": [
    "threads",
    "pending",
    "requested",
    "queued",
    "running",
    "finished",
    "completed",
    "failed",
    "files",
    "timedOut"
  ],
  "additionalProperties": false
}
```

Example — Wait up to a minute:

```json
{"timeout":60}
```

### asset.write

**Write a file.** Writes a text or binary file in the project (a Lua script, a JSON data file, ...), registering or re-importing it.

The usual way to author Lua scripts: write them, check them with lua.check, attach them with lua.attach. Scripts changed while playing apply at the next play.start. `.meta` files and Library/ cannot be written.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `path` | ProjectPath | yes |  | Project-relative path with '/' separators, e.g. "Assets/Scenes/Main.scene". |
| `content` | string [..50331648] | yes |  |  |
| `encoding` | "utf8" \| "base64" |  | `"utf8"` |  |
| `overwrite` | boolean |  | `true` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "handle": {
      "type": [
        "string",
        "null"
      ]
    },
    "path": {
      "type": "string"
    },
    "type": {
      "$ref": "#/$defs/AssetType"
    },
    "bytes": {
      "type": "integer"
    },
    "shader": {
      "type": [
        "object",
        "null"
      ],
      "description": "Surface shaders (.hlsl): compiled, properties and errors after the write."
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "handle",
    "path",
    "type",
    "bytes",
    "shader"
  ],
  "additionalProperties": false
}
```

Errors: `AlreadyExists`, `PathOutsideProject`, `ProtectedPath`, `InvalidValue`, `ReadOnly`, `IoError`, `ImportFailed` (and `InvalidParams`).

Example — A Lua behaviour:

```json
{"path":"Assets/Scripts/Spinner.lua","content":"local Spinner = {}\nSpinner.Properties = { speed = 90.0 }\nfunction Spinner:OnUpdate(dt)\n\tself.transform:Rotate(Vec3(0, self.speed * dt, 0))\nend\nreturn Spinner\n"}
```

## audio

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `audio.mixer` | Returns the project's audio buses and, in play mode, the running mixer: volumes (moving during fades), mutes, solos and the gain each bus gives its sounds. | readOnly, idempotent, requiresProject | any |
| `audio.removeBus` | Removes a bus from the project's mixer (its child buses move to its parent) and saves the project. Master cannot be removed. | undoable, requiresProject | editOnly |
| `audio.setBus` | Adds a bus to the project's mixer or replaces the bus with the same name, and saves the project. | undoable, idempotent, requiresProject | editOnly |
| `audio.setVolume` | Sets a bus's runtime volume in play mode, at once or with a fade, like a game's settings slider; play stop restores the project's volumes. | requiresProject | playOnly |

### audio.mixer

**Get the audio mixer.** Returns the project's audio buses and, in play mode, the running mixer: volumes (moving during fades), mutes, solos and the gain each bus gives its sounds.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "buses": {
      "type": "array",
      "items": {
        "type": "object"
      }
    },
    "runtime": {
      "type": "array",
      "items": {
        "type": "object"
      }
    }
  },
  "required": [
    "buses"
  ],
  "additionalProperties": false
}
```

### audio.removeBus

**Remove an audio bus.** Removes a bus from the project's mixer (its child buses move to its parent) and saves the project. Master cannot be removed.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `name` | string [1..] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "removed": {
      "type": "string"
    },
    "reparented": {
      "type": "array",
      "items": {
        "type": "string"
      }
    }
  },
  "required": [
    "removed",
    "reparented"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `NotAllowed`, `IoError` (and `InvalidParams`).

### audio.setBus

**Add or change an audio bus.** Adds a bus to the project's mixer or replaces the bus with the same name, and saves the project.

The bus is validated like the project file (unique names, an existing parent, no cycles, volumes up to +20 dB, at most 8 effects). AudioSources pick a bus with their OutputBus field; Audio.PlayOneShot and Audio.PlayClipAtPoint take one as their last argument.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `bus` | object | yes |  | An audio bus as in the project file. |

Result:

```json
{
  "type": "object",
  "properties": {
    "bus": {
      "type": "object"
    },
    "created": {
      "type": "boolean"
    }
  },
  "required": [
    "bus",
    "created"
  ],
  "additionalProperties": false
}
```

Errors: `InvalidValue`, `IoError` (and `InvalidParams`).

Example — Ambience under Effects at -6 dB:

```json
{"bus":{"Name":"Ambience","Parent":"Effects","Volume":-6}}
```

Example — Muffle Effects with a low-pass filter:

```json
{"bus":{"Name":"Effects","Effects":[{"Type":"LowPass","Cutoff":800}]}}
```

### audio.setVolume

**Set a bus volume while playing.** Sets a bus's runtime volume in play mode, at once or with a fade, like a game's settings slider; play stop restores the project's volumes.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `bus` | string [1..] | yes |  |  |
| `volume` | number |  |  | Decibels (clamped to -80..+20). |
| `mute` | boolean |  |  |  |
| `solo` | boolean |  |  |  |
| `fade` | number [0..3600] |  | `0.0` | Seconds of unscaled time to reach the volume. |

Result:

```json
{
  "type": "object",
  "properties": {
    "buses": {
      "type": "array",
      "items": {
        "type": "object"
      }
    }
  },
  "required": [
    "buses"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `InvalidValue` (and `InvalidParams`).

## build

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `build.export` | Exports the open project as a standalone game (runtime, resources, assets, plugins) and verifies it with a headless run. | destructive, requiresProject | editOnly |
| `build.run` | Starts an exported game (default: the last build.export of this session), detached or waiting for it with its log and output. |  | any |

### build.export

**Export the game.** Exports the open project as a standalone game (runtime, resources, assets, plugins) and verifies it with a headless run.

`outputDir` must be absolute and outside the project: a missing or empty folder, or an earlier export (it holds `.melaphyre-export`). `clean` empties only such an earlier export. The runtime must be built from the editor's sources: a runtime whose build identity (`Melaphyre-Runtime --version`) differs, or that has none, fails with BuildFailed naming both identities and the rebuild command. With `verify` the exported game runs headless for `verifyFrames` frames and writes a verification report; the run passes only with exit code 0 and a complete report (same build and game, start scene loaded, every frame run, no script faults, engine errors or validation messages). Otherwise BuildVerificationFailed carries `problems`, the report and the game's log. Save the scene first: the export reads the project's files. Runs synchronously (the editor waits).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `outputDir` | string [1..4096] | yes |  | Absolute folder for the game, outside the project: missing, empty, or an earlier export (it holds .melaphyre-export). |
| `configuration` | "Dist" \| "Release" |  | `"Dist"` | The engine build to ship: Dist (optimized, logs to file only) or Release. |
| `clean` | boolean |  | `false` | Empty an earlier export's folder first (never a folder without .melaphyre-export). |
| `bundleDotNet` | boolean |  | `false` | Ship the .NET runtime with a game that has C# plugins (about 80 MB), so players need not install it. |
| `verify` | boolean |  | `true` | Run the exported game headless afterwards. |
| `verifyFrames` | integer [1..10000] |  | `120` | Frames of the verification run. |
| `runtimeDirectory` | string [1..4096] |  |  | An engine build folder holding Melaphyre-Runtime to ship instead of the configuration's build next to the editor (custom engine builds); absolute. |

Result:

```json
{
  "type": "object",
  "properties": {
    "executable": {
      "type": "string"
    },
    "outputDir": {
      "type": "string"
    },
    "sizeBytes": {
      "type": "integer"
    },
    "durationSeconds": {
      "type": "number"
    },
    "configuration": {
      "type": "string",
      "enum": [
        "Dist",
        "Release",
        "Debug"
      ]
    },
    "identity": {
      "type": "string",
      "description": "The build identity of the shipped runtime: the editor's own (version+sources[.dirty.digest])."
    },
    "fileCount": {
      "type": "integer"
    },
    "archiveBytes": {
      "type": "integer",
      "description": "The game's asset archive (Game/Assets.mpak), part of sizeBytes."
    },
    "assets": {
      "type": "object",
      "properties": {
        "largest": {
          "type": "array",
          "items": {
            "type": "object",
            "properties": {
              "path": {
                "type": "string"
              },
              "type": {
                "type": "string"
              },
              "bytes": {
                "type": "integer"
              }
            },
            "required": [
              "path",
              "type",
              "bytes"
            ],
            "additionalProperties": false
          },
          "description": "The files of Assets/ that take the most of the archive, compressed, at most 20."
        },
        "byType": {
          "type": "array",
          "items": {
            "type": "object",
            "properties": {
              "type": {
                "type": "string"
              },
              "files": {
                "type": "integer"
              },
              "bytes": {
                "type": "integer"
              }
            },
            "required": [
              "type",
              "files",
              "bytes"
            ],
            "additionalProperties": false
          },
          "description": "Every kind of asset, the largest first (Other: files that are no assets)."
        }
      },
      "required": [
        "largest",
        "byType"
      ],
      "additionalProperties": false,
      "description": "What takes the space: where to start making the game smaller (asset.setImportSettings: Compression, MaxSize, MaxTriangles)."
    },
    "plugins": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "dotNet": {
      "type": [
        "string",
        "null"
      ],
      "description": "The version of the .NET runtime shipped with the plugins (bundleDotNet); null: players need it installed."
    },
    "verification": {
      "type": [
        "object",
        "null"
      ],
      "properties": {
        "passed": {
          "type": "boolean",
          "description": "Exit code 0 and a complete report: same build identity and game, start scene loaded, every frame run, no script faults, engine errors, runtime failures or validation messages."
        },
        "exitCode": {
          "type": "integer"
        },
        "frames": {
          "type": "integer",
          "description": "Frames requested (verifyFrames)."
        },
        "framesRun": {
          "type": [
            "integer",
            "null"
          ],
          "description": "Frames the game ran with its scene, from its report."
        },
        "timedOut": {
          "type": "boolean"
        },
        "problems": {
          "type": "array",
          "items": {
            "type": "string"
          },
          "description": "Why the verification failed; empty when it passed."
        },
        "report": {
          "type": [
            "object",
            "null"
          ],
          "description": "The game's verification report (Melaphyre-Runtime --verify-report): build, game, startScene {reference, loaded, name}, frames, requestedFrames, scriptFaults, engineErrors, runtimeFailures, validation {enabled, messages}, quit {requested, exitCode}, exitCode."
        },
        "log": {
          "type": "array",
          "items": {
            "type": "string"
          },
          "description": "The game's log (every configuration logs, Dist only to its file), the last 1000 lines."
        },
        "output": {
          "type": "array",
          "items": {
            "type": "string"
          },
          "description": "What the game printed (stdout, then stderr); Dist games print nothing."
        }
      },
      "required": [
        "passed",
        "exitCode",
        "frames",
        "framesRun",
        "timedOut",
        "problems",
        "report",
        "log",
        "output"
      ],
      "additionalProperties": false
    }
  },
  "required": [
    "executable",
    "outputDir",
    "sizeBytes",
    "durationSeconds",
    "configuration",
    "identity",
    "fileCount",
    "archiveBytes",
    "assets",
    "plugins",
    "dotNet",
    "verification"
  ],
  "additionalProperties": false
}
```

Errors: `BuildFailed`, `BuildVerificationFailed`, `IoError`, `NotAllowed`, `Cancelled`, `Unsupported` (and `InvalidParams`).

Example — Export and verify:

```json
{"outputDir":"D:/Builds/MyGame"}
```

### build.run

**Run the exported game.** Starts an exported game (default: the last build.export of this session), detached or waiting for it with its log and output.

Only games made by build.export run (their folder holds `.melaphyre-export`). Without `wait` the game starts detached and the result has its `pid` and `logFile`, where its log goes: `<user log directory>/<executable name>.log` (Windows `%LOCALAPPDATA%\Melaphyre\Logs`, Linux `$XDG_STATE_HOME/Melaphyre/Logs` or `~/.local/state/Melaphyre/Logs`, macOS `~/Library/Logs/Melaphyre`) unless `args` pass `--log-file`. With `wait` the editor waits up to `timeoutSeconds` and returns the exit code, `log` (the game's log, captured with `--log-file`; the only output of a Dist game) and `output` (what it printed). Pass `["--headless", "--frames", "120"]` or `["--test", "--headless"]` for automated checks.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `executable` | string [1..4096] |  |  | Absolute path of the exported game's executable. |
| `args` | (string [..4096])[] [..64] |  |  | Command-line arguments for the game. |
| `wait` | boolean |  | `false` |  |
| `timeoutSeconds` | number [1..3600] |  | `300` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "executable": {
      "type": "string"
    },
    "pid": {
      "type": "integer",
      "description": "Without wait."
    },
    "logFile": {
      "type": [
        "string",
        "null"
      ],
      "description": "Without wait: the file the game logs to (null when the system has no user log directory)."
    },
    "exitCode": {
      "type": "integer",
      "description": "With wait."
    },
    "timedOut": {
      "type": "boolean"
    },
    "log": {
      "type": [
        "array",
        "null"
      ],
      "items": {
        "type": "string"
      },
      "description": "With wait: the game's log, the last 1000 lines (null for games exported before log capture)."
    },
    "output": {
      "type": "array",
      "items": {
        "type": "string"
      },
      "description": "With wait: what the game printed (stdout, then stderr); Dist games print nothing."
    }
  },
  "required": [
    "executable"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `NotAllowed`, `IoError`, `Timeout` (and `InvalidParams`).

Example — Verify the last export:

```json
{"args":["--headless","--frames","120"],"wait":true}
```

## component

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `component.add` | Adds a component (with optional field values) to entities. | undoable | any |
| `component.call` | Calls a component method (e.g. Rigidbody.AddForce, GetVelocity); most need play mode. | undoable | any |
| `component.copy` | Copies a component's values from one entity to others (adding it where missing, unless addIfMissing is false). | undoable | any |
| `component.get` | Returns the field values of one component of an entity. | readOnly, idempotent | any |
| `component.list` | Lists the component types with their fields (type, default, range, enum names, asset type) and methods. | readOnly, idempotent | any |
| `component.remove` | Removes a component from entities. | undoable, destructive | any |
| `component.reset` | Resets a component of entities to its default values. | undoable, idempotent | any |
| `component.set` | Sets fields of a component on entities; every value is validated before anything changes. | undoable, idempotent | any |
| `component.setField` | Sets one field, or one element inside a field, given as a path: "Translation/1", "Materials/0", "Scripts/0/Properties/speed". | undoable, idempotent | any |

### component.add

**Add component.** Adds a component (with optional field values) to entities.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `component` | string [1..] | yes |  | Component type, e.g. "Rigidbody" (see component.list). |
| `values` | object |  |  | { Field: value } |
| `ifMissing` | boolean |  | `false` | Skip entities that already have it instead of failing. |

Result:

```json
{
  "type": "object",
  "properties": {
    "added": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "skipped": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "added",
    "skipped"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentTypeNotFound`, `ComponentAlreadyPresent`, `NotAllowed`, `FieldNotFound`, `InvalidValue` (and `InvalidParams`).

Example — A rigidbody of 2 kg:

```json
{"entities":["Crate"],"component":"Rigidbody","values":{"Mass":2}}
```

### component.call

**Call a component method.** Calls a component method (e.g. Rigidbody.AddForce, GetVelocity); most need play mode.

component.list shows each component's methods and parameter types. Arguments are positional, in the method's parameter order; trailing optional ones may be left out.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `component` | string [1..] | yes |  |  |
| `method` | string [1..] | yes |  |  |
| `args` | any[] [..16] |  |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "result": {},
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "result"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentTypeNotFound`, `ComponentMissing`, `NotFound`, `InvalidValue` (and `InvalidParams`).

Example — Push a body up:

```json
{"entity":"Ball","component":"Rigidbody","method":"AddForce","args":[[0,10,0],"Impulse"]}
```

### component.copy

**Copy component values.** Copies a component's values from one entity to others (adding it where missing, unless addIfMissing is false).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `source` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `targets` | EntityRef[] [1..10000] | yes |  |  |
| `component` | string [1..] | yes |  |  |
| `addIfMissing` | boolean |  | `true` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "updated": {
      "type": "integer"
    },
    "added": {
      "type": "integer"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "updated",
    "added"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentTypeNotFound`, `ComponentMissing` (and `InvalidParams`).

### component.get

**Get component.** Returns the field values of one component of an entity.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `component` | string [1..] | yes |  |  |
| `fields` | string[] |  |  | Only these fields. |

Result:

```json
{
  "type": "object",
  "properties": {
    "component": {
      "type": "string"
    },
    "values": {
      "type": "object"
    }
  },
  "required": [
    "component",
    "values"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentTypeNotFound`, `ComponentMissing`, `FieldNotFound` (and `InvalidParams`).

### component.list

**List component types.** Lists the component types with their fields (type, default, range, enum names, asset type) and methods.

Field names are PascalCase and are what component.set and entity.create take. Types: Bool, Int, Float, String, Vec2/Vec3/Vec4, Color3/Color4 ([r,g,b(,a)] or "#RRGGBB"), Enum (a name), Entity (an EntityRef), Asset (an AssetRef of assetType), Array, Map.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `name` | string |  |  | Only this component type. |
| `includeHidden` | boolean |  | `false` | Also the internal ones (ID, EntityInfo, Relationship, PrefabInstance). |

Result:

```json
{
  "type": "object",
  "properties": {
    "components": {
      "type": "array",
      "items": {
        "type": "object"
      }
    }
  },
  "required": [
    "components"
  ],
  "additionalProperties": false
}
```

Errors: `ComponentTypeNotFound` (and `InvalidParams`).

Example — The Light component:

```json
{"name":"Light"}
```

### component.remove

**Remove component.** Removes a component from entities.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `component` | string [1..] | yes |  |  |
| `ifPresent` | boolean |  | `false` | Skip entities without it instead of failing. |

Result:

```json
{
  "type": "object",
  "properties": {
    "removed": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "skipped": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "removed",
    "skipped"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentTypeNotFound`, `ComponentMissing`, `NotAllowed` (and `InvalidParams`).

### component.reset

**Reset component.** Resets a component of entities to its default values.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `component` | string [1..] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "updated": {
      "type": "integer"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "updated"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentTypeNotFound`, `ComponentMissing` (and `InvalidParams`).

### component.set

**Set component fields.** Sets fields of a component on entities; every value is validated before anything changes.

Numbers outside a field's range are clamped (the result shows the stored values). Rotations are Euler degrees; colors [r,g,b,a] or "#RRGGBBAA"; enums by name; entity fields take an EntityRef; asset fields an AssetRef or null.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `component` | string [1..] | yes |  | Component type name, e.g. "Light" (see component.list). |
| `values` | object | yes |  | Field name (PascalCase, e.g. "Intensity") -> value in the field's JSON form. |

Result:

```json
{
  "type": "object",
  "properties": {
    "updated": {
      "type": "integer"
    },
    "values": {
      "type": "object",
      "description": "The first entity's component after the change."
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "updated",
    "values"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentTypeNotFound`, `ComponentMissing`, `FieldNotFound`, `InvalidValue`, `TypeMismatch`, `ReadOnly` (and `InvalidParams`).

Example — Brighter, warmer light:

```json
{"entities":["Directional Light"],"component":"Light","values":{"Intensity":3,"Color":"#FFE0B0"}}
```

### component.setField

**Set one field.** Sets one field, or one element inside a field, given as a path: "Translation/1", "Materials/0", "Scripts/0/Properties/speed".

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `component` | string [1..] | yes |  |  |
| `field` | string [1..] | yes |  | Field name, then JSON Pointer tokens: "Size/0". "-" appends to an array. |
| `value` | any | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "updated": {
      "type": "integer"
    },
    "value": {
      "description": "The first entity's field after the change."
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "updated",
    "value"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentTypeNotFound`, `ComponentMissing`, `FieldNotFound`, `InvalidValue`, `ReadOnly` (and `InvalidParams`).

Example — Raise only Y:

```json
{"entities":["Player"],"component":"Transform","field":"Translation/1","value":2.5}
```

## debug

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `debug.continue` | Continues a stopped game; with wait, runs the game (frames back to back) until it stops again or the frames or game time run out. | requiresProject, debuggerSafe | playOnly |
| `debug.evaluate` | Evaluates a Lua expression (or runs statements) in a frame of the stopped game, with its locals, upvalues and varargs visible and assignable. | debuggerSafe | any |
| `debug.getBreakpoints` | Lists the breakpoints (all, or one script's) with where they bound and how often they were hit. | readOnly, idempotent | any |
| `debug.getState` | Returns whether the game is stopped in the Lua debugger, where and why (with the innermost frames), and the breakpoint, exception and adapter settings. | readOnly, idempotent | any |
| `debug.pause` | Stops the game at the next line any script runs; with wait, runs frames until that happens. | requiresProject, debuggerSafe | playOnly |
| `debug.scopes` | Lists the scopes of a frame (Locals, Varargs, Upvalues, Globals) with their variable references. | readOnly, idempotent | any |
| `debug.setBreakpoints` | Replaces the breakpoints of one script: lines, with optional conditions, hit conditions and logpoints. | idempotent, debuggerSafe | any |
| `debug.setExceptionBreakpoints` | Stops the game where a script error is raised: errors nothing catches (uncaught), or also those pcall catches (all). | idempotent, debuggerSafe | any |
| `debug.setVariable` | Assigns the value of a Lua expression to a variable of the stopped game: a local, upvalue or global of a frame, or a field of a table or object. | debuggerSafe | any |
| `debug.source` | Returns a script's text as the game runs it (or as the project has it before it ran) and the lines that hold code (where breakpoints bind). | readOnly, idempotent | any |
| `debug.stackTrace` | Returns the frames of a stopped thread: function, script, line, and the entity and behaviour each frame runs for. | readOnly, idempotent | any |
| `debug.startAdapter` | Starts the Debug Adapter Protocol server on 127.0.0.1 so VS Code (or another DAP client) can attach to the editor's Lua debugger. | idempotent, debuggerSafe | any |
| `debug.stepIn` | Runs to the next line, entering calls. | requiresProject, debuggerSafe | playOnly |
| `debug.stepOut` | Runs until the stopped function returns, to the next line of its caller. | requiresProject, debuggerSafe | playOnly |
| `debug.stepOver` | Runs to the next line of the stopped function (calls run through; a wait in a coroutine stops when that coroutine resumes). | requiresProject, debuggerSafe | playOnly |
| `debug.stopAdapter` | Stops the Debug Adapter Protocol server (a connected client is disconnected; a stopped game continues). | idempotent, debuggerSafe | any |
| `debug.threads` | Lists the Lua threads of the stopped game: the main thread and the coroutines (with their behaviours). | readOnly, idempotent | any |
| `debug.variables` | Lists variables: a scope of a frame (default: the innermost frame's Locals) or the children of a table or object, expanded up to `depth` levels. | readOnly, idempotent | any |

### debug.continue

**Continue.** Continues a stopped game; with wait, runs the game (frames back to back) until it stops again or the frames or game time run out.

Without `wait` the answer is the debugger's state at once. With `wait` the answer comes when the game stops (`stopped: true` with the stop: where, why, the innermost frames) or the limit is reached (`stopped: false`); this works whether or not the game was stopped, so it is how an agent runs to a breakpoint. Waits need a caller that can be answered later (JSON-RPC, MCP, the CLI); the Debugger panel continues without waiting.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `wait` | object |  |  | Run the game until it stops in the debugger, or until the frames or game time are used up; the answer comes then. |

Result:

```json
{
  "type": "object",
  "properties": {
    "stopped": {
      "type": "boolean",
      "description": "With wait: whether the game stopped."
    },
    "reason": {
      "type": "string",
      "description": "With wait: a stop reason (breakpoint, step, pause, exception, break), or frames, seconds, playEnded."
    },
    "state": {
      "type": "string",
      "description": "Without wait: the debugger's state, as debug.getState returns it."
    },
    "frames": {
      "type": "integer"
    },
    "frame": {
      "type": "integer",
      "description": "The play frame the game stopped in."
    },
    "playing": {
      "type": "boolean"
    },
    "stop": {
      "type": [
        "object",
        "null"
      ],
      "description": "Where and why it stopped, with the innermost frames (as debug.getState's stop); null while it runs."
    }
  }
}
```

Errors: `NotAllowed`, `WrongPlayMode` (and `InvalidParams`).

Example — Run until a breakpoint, at most 10 seconds of game time:

```json
{"wait":{"seconds":10}}
```

### debug.evaluate

**Evaluate.** Evaluates a Lua expression (or runs statements) in a frame of the stopped game, with its locals, upvalues and varargs visible and assignable.

Breakpoints do not stop inside the evaluation, and the script instruction budget bounds it. Assignments (`speed = 10`, `self.health = 100`) change the running game. Results come with a `reference` to expand tables and objects with debug.variables.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `expression` | string [1..65536] | yes |  |  |
| `frame` | integer [1..] |  |  | Default: the innermost Lua frame of the stop. |

Result:

```json
{
  "type": "object",
  "properties": {
    "value": {
      "type": "string"
    },
    "type": {
      "type": "string"
    },
    "results": {
      "type": "integer"
    },
    "reference": {
      "type": "integer"
    }
  },
  "required": [
    "value",
    "type",
    "results"
  ],
  "additionalProperties": false
}
```

Errors: `NotAllowed`, `InvalidValue`, `LuaError` (and `InvalidParams`).

Example — A local and a field of self:

```json
{"expression":"speed * 2, self.entity.name"}
```

### debug.getBreakpoints

**List breakpoints.** Lists the breakpoints (all, or one script's) with where they bound and how often they were hit.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `script` | string [1..] |  |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "breakpoints": {
      "type": "array",
      "items": {
        "type": "object"
      }
    }
  },
  "required": [
    "breakpoints"
  ],
  "additionalProperties": false
}
```

### debug.getState

**Debugger state.** Returns whether the game is stopped in the Lua debugger, where and why (with the innermost frames), and the breakpoint, exception and adapter settings.

`state` is `stopped`, `running` (play mode with scripts) or `idle`. While stopped, the game is frozen in the middle of a frame: only read-only commands and the debug.* commands run.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "state": {
      "type": "string",
      "enum": [
        "stopped",
        "running",
        "idle"
      ]
    },
    "stop": {
      "type": [
        "object",
        "null"
      ]
    }
  },
  "required": [
    "state",
    "stop"
  ]
}
```

### debug.pause

**Pause scripts.** Stops the game at the next line any script runs; with wait, runs frames until that happens.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `wait` | object |  |  | Run the game until it stops in the debugger, or until the frames or game time are used up; the answer comes then. |

Result:

```json
{
  "type": "object",
  "properties": {
    "stopped": {
      "type": "boolean",
      "description": "With wait: whether the game stopped."
    },
    "reason": {
      "type": "string",
      "description": "With wait: a stop reason (breakpoint, step, pause, exception, break), or frames, seconds, playEnded."
    },
    "state": {
      "type": "string",
      "description": "Without wait: the debugger's state, as debug.getState returns it."
    },
    "frames": {
      "type": "integer"
    },
    "frame": {
      "type": "integer",
      "description": "The play frame the game stopped in."
    },
    "playing": {
      "type": "boolean"
    },
    "stop": {
      "type": [
        "object",
        "null"
      ],
      "description": "Where and why it stopped, with the innermost frames (as debug.getState's stop); null while it runs."
    }
  }
}
```

Errors: `NotAllowed`, `WrongPlayMode` (and `InvalidParams`).

Example — Stop in the next script that runs:

```json
{"wait":{"frames":60}}
```

### debug.scopes

**Frame scopes.** Lists the scopes of a frame (Locals, Varargs, Upvalues, Globals) with their variable references.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `frame` | integer [1..] |  |  | A frame id from debug.stackTrace (default: the innermost Lua frame). |

Result:

```json
{
  "type": "object",
  "properties": {
    "frame": {
      "type": "integer"
    },
    "scopes": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "reference": {
            "type": "integer"
          }
        },
        "required": [
          "name",
          "reference"
        ]
      }
    }
  },
  "required": [
    "frame",
    "scopes"
  ],
  "additionalProperties": false
}
```

Errors: `NotAllowed`, `InvalidValue` (and `InvalidParams`).

### debug.setBreakpoints

**Set breakpoints.** Replaces the breakpoints of one script: lines, with optional conditions, hit conditions and logpoints.

A breakpoint binds to its line or the next line with code; one that cannot bind is `verified: false` with a `message`. `condition` is a Lua expression read in the frame; `hitCondition` is N or ==N (the Nth hit), >=N, >N or %N (every Nth; N, ==N and %N need 1 or more); `logMessage` makes a logpoint that logs (with {expression} parts) and never stops. An empty list removes the script's breakpoints; breakpoints sent again unchanged keep their ids and hit counts. The Debugger panel and a debug adapter client share these breakpoints (the client hears of changes made here).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `script` | string [1..] | yes |  | A script path, e.g. Assets/Scripts/Player.lua. |
| `breakpoints` | object[] [..1000] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "script": {
      "type": "string"
    },
    "breakpoints": {
      "type": "array",
      "items": {
        "type": "object"
      }
    }
  },
  "required": [
    "script",
    "breakpoints"
  ],
  "additionalProperties": false
}
```

Errors: `InvalidValue` (and `InvalidParams`).

Example — Stop on line 12 when the player has no health:

```json
{"script":"Assets/Scripts/Player.lua","breakpoints":[{"line":12,"condition":"self.health <= 0"}]}
```

Example — Log the speed every frame without stopping:

```json
{"script":"Assets/Scripts/Player.lua","breakpoints":[{"line":20,"logMessage":"speed = {self.speed}"}]}
```

### debug.setExceptionBreakpoints

**Break on errors.** Stops the game where a script error is raised: errors nothing catches (uncaught), or also those pcall catches (all).

The stop happens before the stack unwinds, so the frames and locals of the error are there to inspect. Off by default.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `uncaught` | boolean |  | `false` | Errors no pcall catches (they would stop a behaviour). |
| `all` | boolean |  | `false` | Every error, also those caught by pcall/xpcall. |

Result:

```json
{
  "type": "object",
  "properties": {
    "uncaught": {
      "type": "boolean"
    },
    "all": {
      "type": "boolean"
    }
  },
  "required": [
    "uncaught",
    "all"
  ],
  "additionalProperties": false
}
```

### debug.setVariable

**Set a variable.** Assigns the value of a Lua expression to a variable of the stopped game: a local, upvalue or global of a frame, or a field of a table or object.

Pass `reference` (a scope's or a table's) or `frame` and `scope`, and the variable's `name` as debug.variables lists it ([1] for indices). `value` is a Lua expression read in the frame: `10`, `"text"`, `Vec3(0, 1, 0)`, `other`.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `name` | string [1..] | yes |  |  |
| `value` | string [1..65536] | yes |  |  |
| `reference` | integer [1..] |  |  |  |
| `frame` | integer [1..] |  |  |  |
| `scope` | string [1..] |  | `"Locals"` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "variable": {
      "type": "object"
    }
  },
  "required": [
    "variable"
  ],
  "additionalProperties": false
}
```

Errors: `NotAllowed`, `InvalidValue`, `LuaError`, `NotFound` (and `InvalidParams`).

Example — Give the player full health:

```json
{"name":"health","value":"100"}
```

### debug.source

**Script source.** Returns a script's text as the game runs it (or as the project has it before it ran) and the lines that hold code (where breakpoints bind).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `script` | string [1..] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "script": {
      "type": "string"
    },
    "text": {
      "type": "string"
    },
    "codeLines": {
      "type": "array",
      "items": {
        "type": "integer"
      }
    },
    "running": {
      "type": "boolean"
    },
    "error": {
      "type": "string"
    }
  },
  "required": [
    "script",
    "text",
    "codeLines",
    "running"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound` (and `InvalidParams`).

### debug.stackTrace

**Stack trace.** Returns the frames of a stopped thread: function, script, line, and the entity and behaviour each frame runs for.

Frame ids (for debug.variables, debug.evaluate) are valid until the game continues. Native frames (bindings, pcall) have no script.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `thread` | integer [1..] |  |  | Default: the thread that stopped. |
| `start` | integer [0..] |  | `0` |  |
| `levels` | integer [0..10000] |  | `0` | 0: every frame. |

Result:

```json
{
  "type": "object",
  "properties": {
    "thread": {
      "type": "integer"
    },
    "frames": {
      "type": "array",
      "items": {
        "type": "object"
      }
    },
    "total": {
      "type": "integer"
    }
  },
  "required": [
    "thread",
    "frames",
    "total"
  ],
  "additionalProperties": false
}
```

Errors: `NotAllowed`, `InvalidValue` (and `InvalidParams`).

### debug.startAdapter

**Start the debug adapter.** Starts the Debug Adapter Protocol server on 127.0.0.1 so VS Code (or another DAP client) can attach to the editor's Lua debugger.

Local connections only, one client at a time. A client's evaluate runs any Lua in the game: start it only on your own machine. Preferences > Network > Lua Debug Adapter starts it with the editor.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `port` | integer [0..65535] |  | `4711` | 0: a free port. |

Result:

```json
{
  "type": "object",
  "properties": {
    "port": {
      "type": "integer"
    },
    "running": {
      "type": "boolean"
    }
  },
  "required": [
    "port",
    "running"
  ],
  "additionalProperties": false
}
```

Errors: `IoError` (and `InvalidParams`).

### debug.stepIn

**Step in.** Runs to the next line, entering calls.

Only while the game is stopped. `thread` (from debug.threads) steps another coroutine: the step ends when that coroutine runs its next line. Without `wait` the answer is the debugger's state at once; with `wait` it comes when the game stops again (usually at once, within the same frame).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `thread` | integer [1..] |  |  | The thread to step (default: the stopped one). |
| `wait` | object |  |  | Run the game until it stops in the debugger, or until the frames or game time are used up; the answer comes then. |

Result:

```json
{
  "type": "object"
}
```

Errors: `NotAllowed`, `WrongPlayMode` (and `InvalidParams`).

Example — Step and wait for the next line:

```json
{"wait":{"frames":1}}
```

### debug.stepOut

**Step out.** Runs until the stopped function returns, to the next line of its caller.

Only while the game is stopped. `thread` (from debug.threads) steps another coroutine: the step ends when that coroutine runs its next line. Without `wait` the answer is the debugger's state at once; with `wait` it comes when the game stops again (usually at once, within the same frame).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `thread` | integer [1..] |  |  | The thread to step (default: the stopped one). |
| `wait` | object |  |  | Run the game until it stops in the debugger, or until the frames or game time are used up; the answer comes then. |

Result:

```json
{
  "type": "object"
}
```

Errors: `NotAllowed`, `WrongPlayMode` (and `InvalidParams`).

Example — Step and wait for the next line:

```json
{"wait":{"frames":1}}
```

### debug.stepOver

**Step over.** Runs to the next line of the stopped function (calls run through; a wait in a coroutine stops when that coroutine resumes).

Only while the game is stopped. `thread` (from debug.threads) steps another coroutine: the step ends when that coroutine runs its next line. Without `wait` the answer is the debugger's state at once; with `wait` it comes when the game stops again (usually at once, within the same frame).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `thread` | integer [1..] |  |  | The thread to step (default: the stopped one). |
| `wait` | object |  |  | Run the game until it stops in the debugger, or until the frames or game time are used up; the answer comes then. |

Result:

```json
{
  "type": "object"
}
```

Errors: `NotAllowed`, `WrongPlayMode` (and `InvalidParams`).

Example — Step and wait for the next line:

```json
{"wait":{"frames":1}}
```

### debug.stopAdapter

**Stop the debug adapter.** Stops the Debug Adapter Protocol server (a connected client is disconnected; a stopped game continues).

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "running": {
      "type": "boolean"
    }
  },
  "required": [
    "running"
  ],
  "additionalProperties": false
}
```

### debug.threads

**Stopped threads.** Lists the Lua threads of the stopped game: the main thread and the coroutines (with their behaviours).

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "threads": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "id": {
            "type": "integer"
          },
          "name": {
            "type": "string"
          }
        },
        "required": [
          "id",
          "name"
        ],
        "additionalProperties": false
      }
    }
  },
  "required": [
    "threads"
  ],
  "additionalProperties": false
}
```

### debug.variables

**Variables.** Lists variables: a scope of a frame (default: the innermost frame's Locals) or the children of a table or object, expanded up to `depth` levels.

Pass `reference` (from a scope, a variable or an evaluation) for its children, or `frame` and `scope`. Tables list their entries (sorted: indices, then names) and their metatable; engine objects (entities, components, vectors) their properties. References are valid until the game continues. `depth` (0-3) inlines children (at most 50 per level).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `reference` | integer [1..] |  |  |  |
| `frame` | integer [1..] |  |  |  |
| `scope` | string [1..] |  | `"Locals"` |  |
| `filter` | "all" \| "indexed" \| "named" |  | `"all"` |  |
| `start` | integer [0..] |  | `0` |  |
| `count` | integer [0..100000] |  | `0` | 0: up to 2000. |
| `depth` | integer [0..3] |  | `0` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "variables": {
      "type": "array",
      "items": {
        "type": "object"
      }
    },
    "reference": {
      "type": "integer"
    }
  },
  "required": [
    "variables"
  ],
  "additionalProperties": false
}
```

Errors: `NotAllowed`, `InvalidValue`, `NotFound` (and `InvalidParams`).

Example — The innermost frame's locals with one level of children:

```json
{"depth":1}
```

## editor

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `editor.batch` | Runs several commands in order; atomic batches (default) are all-or-nothing and one undo step. |  | any |
| `editor.commands` | Lists every command (optionally one family) with its summary and flags, or with full schemas. | readOnly, idempotent | any |
| `editor.describe` | Returns one command's description, parameter and result schemas, errors and examples. | readOnly, idempotent | any |
| `editor.history` | Lists the undo history: entry names, the current position and whether the scene has unsaved changes. | readOnly | any |
| `editor.info` | Returns the editor's version and build identity, mode, process id, open project and play state. | readOnly, idempotent | any |
| `editor.notify` | Shows a message to the person at the editor as a toast and logs it (headless: logs it). | readOnly | any |
| `editor.openWindow` | Opens an editor panel (and focuses it unless focus is false). Windowed editor only. | idempotent, debuggerSafe | any |
| `editor.quit` | Ends the editor process after answering; refuses unsaved changes unless saved or forced. | nonTransactional, debuggerSafe | any |
| `editor.redo` | Redoes changes undone with editor.undo. | nonTransactional | any |
| `editor.screenshot` | Captures the whole editor window (menus, toolbar, panels, popups) as drawn in the last frame, as a PNG. | readOnly | any |
| `editor.select` | Selects entities or assets (replace, add, remove or toggle); with neither, clears the selection. | idempotent, debuggerSafe | any |
| `editor.selection` | Returns the selected entities or assets. | readOnly, idempotent | any |
| `editor.setLayout` | Arranges the editor's panels with a layout preset (Default, Tall, Wide, 2 by 3). Windowed editor only. | idempotent, debuggerSafe | any |
| `editor.undo` | Undoes the last changes (scene, assets, settings); in play mode, the play-mode changes. | nonTransactional | any |

### editor.batch

**Run a batch.** Runs several commands in order; atomic batches (default) are all-or-nothing and one undo step.

Each step is `{id?, method, params?}`. A string parameter that is exactly `"${<id>.<path>}"` is replaced by that earlier result's value (`"${player.id}"`, `"${list.entities.0.id}"`); inside longer strings the value is inserted as text; `$${` writes a literal `${`.

`atomic: true` (default): the first failing step rolls everything back and the batch fails with that step's error (`data.failedStep`, `data.results`); the batch is one undo entry. Steps that switch the project, scene or play state (flag nonTransactional) are refused. Saving with `scene.save` inside is allowed.

`atomic: false`: steps run one by one as separate undo entries; a failure stops the batch (or is skipped with `continueOnError`) and the result lists every step's outcome with `failed > 0`. Use it for setups that create projects, open scenes or play.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `steps` | object[] [1..1000] | yes |  |  |
| `atomic` | boolean |  | `true` |  |
| `continueOnError` | boolean |  | `false` | With atomic: false, run the remaining steps after a failure. |
| `undoName` | string [..256] |  |  | Name of the undo entry of an atomic batch. |

Result:

```json
{
  "type": "object",
  "properties": {
    "results": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "method": {
            "type": "string"
          },
          "ok": {
            "type": "boolean"
          },
          "result": {
            "type": "object"
          },
          "error": {
            "type": "object"
          }
        },
        "required": [
          "method",
          "ok"
        ],
        "additionalProperties": false
      }
    },
    "succeeded": {
      "type": "integer"
    },
    "failed": {
      "type": "integer"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "results",
    "succeeded",
    "failed"
  ],
  "additionalProperties": false
}
```

Errors: `NotAllowed` (and `InvalidParams`).

Example — Create a player and give it a rigidbody:

```json
{"steps":[{"id":"player","method":"entity.create","params":{"name":"Player","preset":"Capsule","position":[0,1,0]}},{"method":"component.add","params":{"entities":["${player.id}"],"component":"Rigidbody","values":{"Mass":2}}}]}
```

### editor.commands

**List commands.** Lists every command (optionally one family) with its summary and flags, or with full schemas.

The live catalogue, including commands added by plugins. Use `editor.describe` for one command's description, schemas, errors and examples. The static catalogue is also in Docs/EditorCommands.md.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `family` | string |  |  | Only this family, e.g. "entity". |
| `includeSchemas` | boolean |  | `false` | Add each command's params and result schemas. |

Result:

```json
{
  "type": "object",
  "properties": {
    "commands": {
      "type": "array",
      "items": {
        "type": "object"
      }
    },
    "defs": {
      "type": "object",
      "description": "The shared $defs, with includeSchemas."
    }
  },
  "required": [
    "commands"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound` (and `InvalidParams`).

Example — Every entity command:

```json
{"family":"entity"}
```

### editor.describe

**Describe a command.** Returns one command's description, parameter and result schemas, errors and examples.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `name` | string [1..] | yes |  | Command name, e.g. "entity.create" ("entity_create" also works). |

Result:

```json
{
  "type": "object"
}
```

Errors: `NotFound` (and `InvalidParams`).

Example — Describe entity.create:

```json
{"name":"entity.create"}
```

### editor.history

**Undo history.** Lists the undo history: entry names, the current position and whether the scene has unsaved changes.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `limit` | integer [1..1000] |  | `50` | Newest entries to return. |

Result:

```json
{
  "type": "object",
  "properties": {
    "entries": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "index": {
            "type": "integer"
          },
          "name": {
            "type": "string"
          },
          "source": {
            "type": "string"
          },
          "applied": {
            "type": "boolean"
          }
        },
        "required": [
          "index",
          "name",
          "source",
          "applied"
        ],
        "additionalProperties": false
      }
    },
    "position": {
      "type": "integer",
      "description": "Entries before this index are applied."
    },
    "canUndo": {
      "type": "boolean"
    },
    "canRedo": {
      "type": "boolean"
    },
    "dirty": {
      "type": "boolean"
    }
  },
  "required": [
    "entries",
    "position",
    "canUndo",
    "canRedo",
    "dirty"
  ],
  "additionalProperties": false
}
```

### editor.info

**Editor information.** Returns the editor's version and build identity, mode, process id, open project and play state.

The first call of a session: it tells whether a project is open (`project` is null otherwise), which scene is open and whether the scene renderer is available for `view.*` commands.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "editorVersion": {
      "type": "string"
    },
    "buildIdentity": {
      "type": "string",
      "description": "version+sources[.dirty.digest] of the sources this editor was built from; exports need a runtime with the same identity."
    },
    "buildConfiguration": {
      "type": "string",
      "enum": [
        "Debug",
        "Release",
        "Dist"
      ]
    },
    "protocolVersion": {
      "type": "integer"
    },
    "mode": {
      "type": "string",
      "enum": [
        "gui",
        "headless"
      ]
    },
    "pid": {
      "type": "integer"
    },
    "project": {
      "type": [
        "object",
        "null"
      ],
      "properties": {
        "name": {
          "type": "string"
        },
        "path": {
          "type": "string"
        }
      },
      "required": [
        "name",
        "path"
      ],
      "additionalProperties": false
    },
    "scene": {
      "type": "object",
      "properties": {
        "name": {
          "type": "string"
        },
        "path": {
          "type": "string"
        },
        "dirty": {
          "type": "boolean"
        }
      },
      "required": [
        "name",
        "path",
        "dirty"
      ],
      "additionalProperties": false
    },
    "playState": {
      "$ref": "#/$defs/PlayState"
    },
    "viewport": {
      "type": "object",
      "properties": {
        "available": {
          "type": "boolean"
        }
      },
      "required": [
        "available"
      ],
      "additionalProperties": false
    },
    "commandCount": {
      "type": "integer"
    }
  },
  "required": [
    "editorVersion",
    "buildIdentity",
    "buildConfiguration",
    "protocolVersion",
    "mode",
    "pid",
    "project",
    "scene",
    "playState",
    "viewport",
    "commandCount"
  ],
  "additionalProperties": false
}
```

### editor.notify

**Notify.** Shows a message to the person at the editor as a toast and logs it (headless: logs it).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `message` | string [1..500] | yes |  |  |
| `title` | string [..100] |  |  |  |
| `severity` | "info" \| "success" \| "warning" \| "error" |  | `"info"` |  |
| `durationSeconds` | number [0..60] |  |  | 0 or absent: 4 s for info and success, 8 s for warnings; errors stay until dismissed. |

Result:

```json
{
  "type": "object",
  "properties": {},
  "additionalProperties": false
}
```

### editor.openWindow

**Open a window.** Opens an editor panel (and focuses it unless focus is false). Windowed editor only.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `window` | string (15 names) | yes |  |  |
| `focus` | boolean |  | `true` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "window": {
      "type": "string"
    }
  },
  "required": [
    "window"
  ],
  "additionalProperties": false
}
```

Errors: `ViewUnavailable` (and `InvalidParams`).

Example — Show the console:

```json
{"window":"Console"}
```

### editor.quit

**Quit the editor.** Ends the editor process after answering; refuses unsaved changes unless saved or forced.

`save: "all"` saves the open scene first. `force: true` quits anyway and writes the unsaved scene to `Library/Recovery/` (listed by project.info, restored with project.recover). Play mode is stopped first.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `save` | "none" \| "all" |  | `"none"` |  |
| `force` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "recoveryWritten": {
      "type": "boolean"
    }
  },
  "required": [
    "recoveryWritten"
  ],
  "additionalProperties": false
}
```

Errors: `UnsavedChanges` (and `InvalidParams`).

### editor.redo

**Redo.** Redoes changes undone with editor.undo.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `steps` | integer [1..100] |  | `1` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "redone": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "canUndo": {
      "type": "boolean"
    },
    "canRedo": {
      "type": "boolean"
    },
    "dirty": {
      "type": "boolean"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "redone",
    "canUndo",
    "canRedo",
    "dirty"
  ],
  "additionalProperties": false
}
```

Errors: `Busy` (and `InvalidParams`).

### editor.screenshot

**Screenshot of the editor.** Captures the whole editor window (menus, toolbar, panels, popups) as drawn in the last frame, as a PNG.

Use it to check the editor's UI itself; view.screenshot renders the Game or Scene view alone. Windowed editor only (ViewUnavailable when headless). `path` is absolute or project-relative (folders are created).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `path` | string [1..] |  |  | Also write the PNG here. |
| `returnData` | boolean |  | `true` | Include the image bytes (base64) in the result. |

Result:

```json
{
  "type": "object",
  "properties": {
    "mimeType": {
      "type": "string",
      "enum": [
        "image/png",
        "image/jpeg"
      ]
    },
    "width": {
      "type": "integer"
    },
    "height": {
      "type": "integer"
    },
    "data": {
      "type": "string",
      "contentEncoding": "base64",
      "description": "The image bytes, when returnData is true."
    },
    "path": {
      "type": "string",
      "description": "The written file, when a path was given."
    }
  },
  "required": [
    "mimeType",
    "width",
    "height"
  ],
  "additionalProperties": false
}
```

Errors: `ViewUnavailable`, `GpuUnavailable`, `IoError`, `ProtectedPath` (and `InvalidParams`).

Example — Save the editor's look:

```json
{"path":"Screenshots/editor.png","returnData":false}
```

### editor.select

**Select.** Selects entities or assets (replace, add, remove or toggle); with neither, clears the selection.

The selection is what the future UI highlights and what `entity.duplicate`-style UI actions use; commands never depend on it. Pass `entities` or `assets`, not both.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [..10000] |  |  |  |
| `assets` | AssetRef[] [..10000] |  |  |  |
| `mode` | "replace" \| "add" \| "remove" \| "toggle" |  | `"replace"` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "kind": {
      "type": "string",
      "enum": [
        "none",
        "entities",
        "assets"
      ]
    },
    "entities": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "assets": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/AssetInfo"
      }
    },
    "active": {
      "type": [
        "string",
        "null"
      ],
      "description": "Id or handle of the active (last selected) item."
    }
  },
  "required": [
    "kind",
    "entities",
    "assets",
    "active"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AssetNotFound` (and `InvalidParams`).

Example — Select the player:

```json
{"entities":["Player"]}
```

### editor.selection

**Get the selection.** Returns the selected entities or assets.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "kind": {
      "type": "string",
      "enum": [
        "none",
        "entities",
        "assets"
      ]
    },
    "entities": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "assets": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/AssetInfo"
      }
    },
    "active": {
      "type": [
        "string",
        "null"
      ],
      "description": "Id or handle of the active (last selected) item."
    }
  },
  "required": [
    "kind",
    "entities",
    "assets",
    "active"
  ],
  "additionalProperties": false
}
```

### editor.setLayout

**Set the window layout.** Arranges the editor's panels with a layout preset (Default, Tall, Wide, 2 by 3). Windowed editor only.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `name` | string [1..64] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "name": {
      "type": "string"
    }
  },
  "required": [
    "name"
  ],
  "additionalProperties": false
}
```

Errors: `ViewUnavailable`, `NotFound` (and `InvalidParams`).

Example — The default layout:

```json
{"name":"Default"}
```

### editor.undo

**Undo.** Undoes the last changes (scene, assets, settings); in play mode, the play-mode changes.

Every undoable command is one step; an atomic `editor.batch` is one step. Returns the names of the undone steps (empty when there was nothing to undo).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `steps` | integer [1..100] |  | `1` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "undone": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "canUndo": {
      "type": "boolean"
    },
    "canRedo": {
      "type": "boolean"
    },
    "dirty": {
      "type": "boolean"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "undone",
    "canUndo",
    "canRedo",
    "dirty"
  ],
  "additionalProperties": false
}
```

Errors: `Busy` (and `InvalidParams`).

## entity

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `entity.copy` | Returns entities with their descendants as scene YAML, for entity.paste (here or in another scene). | readOnly, idempotent | any |
| `entity.create` | Creates an entity: empty, a primitive (Cube, Sphere, ...) or a preset (Camera, PointLight, TextScreen, Sprite, ...), optionally with component values. | undoable | any |
| `entity.destroy` | Destroys entities and their descendants. | undoable, destructive | any |
| `entity.duplicate` | Copies entities with their descendants (new ids, internal references remapped), placed right after the originals. | undoable | any |
| `entity.find` | Finds entities by name (wildcards * and ?, case-insensitive), tag, component, layer or subtree. | readOnly, idempotent | any |
| `entity.get` | Returns an entity: identity, hierarchy, tag, layer, prefab link, world transform and component values. | readOnly, idempotent | any |
| `entity.lookAt` | Rotates an entity so its forward (-Z) points at another entity or a world point. | undoable, idempotent | any |
| `entity.paste` | Adds the entities of scene YAML (from entity.copy) with new ids; references inside the pasted set are remapped. | undoable | any |
| `entity.rename` | Renames an entity. | undoable, idempotent | any |
| `entity.reorder` | Moves an entity to another position among its siblings (0 = first). | undoable, idempotent | any |
| `entity.setActive` | Sets entities active or inactive (inactive entities and their children do not update, render or simulate). | undoable, idempotent | any |
| `entity.setLayer` | Sets the layer (0-31) of entities: physics collision filtering and camera culling. | undoable, idempotent | any |
| `entity.setParent` | Moves entities under a new parent (null: to the scene root), keeping their world transform by default. | undoable | any |
| `entity.setTag` | Sets the tag of entities (the tag must be defined in the project settings). | undoable, idempotent | any |
| `entity.setTransform` | Sets an entity's position, rotation and/or scale, in local (default) or world space. | undoable, idempotent | any |

### entity.copy

**Copy entities.** Returns entities with their descendants as scene YAML, for entity.paste (here or in another scene).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "yaml": {
      "type": "string"
    },
    "count": {
      "type": "integer"
    }
  },
  "required": [
    "yaml",
    "count"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound` (and `InvalidParams`).

### entity.create

**Create entity.** Creates an entity: empty, a primitive (Cube, Sphere, ...) or a preset (Camera, PointLight, TextScreen, Sprite, ...), optionally with component values.

Primitives get a MeshRenderer with the built-in mesh and a collider (Cube: BoxCollider, Sphere: SphereCollider, Capsule/Cylinder: CapsuleCollider, others: MeshCollider). `components` adds components or updates the preset's ones: `{"Light": {"Intensity": 3}, "Rigidbody": {}}` (component.list shows the fields). Without `position` the entity is created at the origin. Returns `{id, name, path, components}`: use the id in later calls.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `name` | string [1..256] |  |  | Entity name. Default: the preset's name. |
| `preset` | string (22 names) |  | `"Empty"` |  |
| `parent` | EntityRef |  |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `siblingIndex` | integer [0..] |  |  |  |
| `position` | Vec3 |  |  | Local position. Default [0, 0, 0]. |
| `rotation` | Euler |  |  | Rotation as Euler degrees [x, y, z] (applied X, then Y, then Z about fixed axes) or a quaternion [x, y, z, w]. |
| `scale` | Vec3 |  |  | [x, y, z] |
| `components` | { <name>: object } |  |  | Component name -> { Field: value }, added or updated after the preset. |
| `tag` | string [1..] |  |  |  |
| `layer` | integer [0..31] |  |  |  |
| `active` | boolean |  | `true` |  |
| `select` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "string"
    },
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string"
    },
    "components": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "id",
    "name",
    "path",
    "components"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentTypeNotFound`, `FieldNotFound`, `InvalidValue`, `TypeMismatch`, `NotFound` (and `InvalidParams`).

Example — A red point light:

```json
{"name":"Lamp","preset":"PointLight","position":[0,3,0],"components":{"Light":{"Color":[1,0.2,0.2],"Intensity":5}}}
```

Example — A physics crate:

```json
{"name":"Crate","preset":"Cube","position":[0,5,0],"components":{"Rigidbody":{"Mass":2}}}
```

### entity.destroy

**Destroy entities.** Destroys entities and their descendants.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "destroyed": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "count": {
      "type": "integer",
      "description": "Including descendants."
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "destroyed",
    "count"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound` (and `InvalidParams`).

### entity.duplicate

**Duplicate entities.** Copies entities with their descendants (new ids, internal references remapped), placed right after the originals.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..1000] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "entities": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "entities"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound` (and `InvalidParams`).

### entity.find

**Find entities.** Finds entities by name (wildcards * and ?, case-insensitive), tag, component, layer or subtree.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `name` | string |  |  | Name pattern, e.g. "Enemy*". |
| `tag` | string |  |  |  |
| `component` | string |  |  | Entities with this component. |
| `layer` | integer [0..31] |  |  |  |
| `activeOnly` | boolean |  | `false` | Only entities active in the hierarchy. |
| `under` | EntityRef |  |  | Only descendants of this entity. |
| `limit` | integer [1..10000] |  | `100` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "entities": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "total": {
      "type": "integer"
    }
  },
  "required": [
    "entities",
    "total"
  ],
  "additionalProperties": false
}
```

Errors: `ComponentTypeNotFound`, `EntityNotFound` (and `InvalidParams`).

Example — Every enemy:

```json
{"name":"Enemy*"}
```

### entity.get

**Get entity.** Returns an entity: identity, hierarchy, tag, layer, prefab link, world transform and component values.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `components` | string[] |  |  | Only these components (default: all). |
| `includeChildren` | boolean |  | `false` | Also return the children's details. |

Result:

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "string"
    },
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string"
    },
    "active": {
      "type": "boolean"
    },
    "activeInHierarchy": {
      "type": "boolean"
    },
    "tag": {
      "type": "string"
    },
    "layer": {
      "type": "integer"
    },
    "parent": {
      "anyOf": [
        {
          "$ref": "#/$defs/EntityInfo"
        },
        {
          "type": "null"
        }
      ]
    },
    "children": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "prefab": {
      "type": [
        "object",
        "null"
      ],
      "properties": {
        "asset": {
          "anyOf": [
            {
              "$ref": "#/$defs/AssetInfo"
            },
            {
              "type": "null"
            }
          ]
        },
        "sourceEntity": {
          "type": "string"
        }
      },
      "required": [
        "asset",
        "sourceEntity"
      ],
      "additionalProperties": false
    },
    "components": {
      "type": "object",
      "description": "{ Component: { Field: value } }"
    },
    "world": {
      "$ref": "#/$defs/Transform"
    },
    "childDetails": {
      "type": "array",
      "items": {
        "type": "object"
      }
    }
  },
  "required": [
    "id",
    "name",
    "path",
    "active",
    "activeInHierarchy",
    "tag",
    "layer",
    "parent",
    "children",
    "prefab",
    "components",
    "world"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentTypeNotFound` (and `InvalidParams`).

### entity.lookAt

**Look at.** Rotates an entity so its forward (-Z) points at another entity or a world point.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `target` | EntityRef |  |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `point` | Vec3 |  |  | [x, y, z] |
| `up` | Vec3 |  | `[0,1,0]` | [x, y, z] |

Result:

```json
{
  "type": "object",
  "properties": {
    "local": {
      "$ref": "#/$defs/Transform"
    },
    "world": {
      "$ref": "#/$defs/Transform"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "local",
    "world"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `InvalidValue` (and `InvalidParams`).

### entity.paste

**Paste entities.** Adds the entities of scene YAML (from entity.copy) with new ids; references inside the pasted set are remapped.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `yaml` | string [1..8388608] | yes |  |  |
| `parent` | EntityRef |  |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `position` | Vec3 |  |  | Local position of every pasted root. |

Result:

```json
{
  "type": "object",
  "properties": {
    "entities": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "entities"
  ],
  "additionalProperties": false
}
```

Errors: `InvalidFile`, `EntityNotFound` (and `InvalidParams`).

### entity.rename

**Rename entity.** Renames an entity.

Names need not be unique, but references by name need a unique one. Names cannot contain '/' (it separates entity paths); names that are all digits can only be referenced by id.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `name` | string [1..256] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "string"
    },
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "id",
    "name",
    "path"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `InvalidValue` (and `InvalidParams`).

### entity.reorder

**Reorder entity.** Moves an entity to another position among its siblings (0 = first).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `siblingIndex` | integer [0..] | yes |  | Clamped to the last position. |

Result:

```json
{
  "type": "object",
  "properties": {
    "entity": {
      "$ref": "#/$defs/EntityInfo"
    },
    "siblingIndex": {
      "type": "integer"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "entity",
    "siblingIndex"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound` (and `InvalidParams`).

### entity.setActive

**Activate or deactivate.** Sets entities active or inactive (inactive entities and their children do not update, render or simulate).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `active` | boolean | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "entities": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "entities"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound` (and `InvalidParams`).

### entity.setLayer

**Set layer.** Sets the layer (0-31) of entities: physics collision filtering and camera culling.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `layer` | integer [0..31] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "entities": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "entities"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound` (and `InvalidParams`).

### entity.setParent

**Set parent.** Moves entities under a new parent (null: to the scene root), keeping their world transform by default.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `parent` | EntityRef \| null | yes |  | The new parent, or null for the scene root. |
| `siblingIndex` | integer [0..] |  |  | Where the moved entities go among the new parent's children that are not moved (0 = before the first; clamped to after the last); they stay together in the given order. Default: after the last child. |
| `keepWorldTransform` | boolean |  | `true` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "entities": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "entities"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `InvalidHierarchy` (and `InvalidParams`).

### entity.setTag

**Set tag.** Sets the tag of entities (the tag must be defined in the project settings).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `tag` | string [1..] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "entities": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "entities"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `NotFound` (and `InvalidParams`).

### entity.setTransform

**Set transform.** Sets an entity's position, rotation and/or scale, in local (default) or world space.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `position` | Vec3 |  |  | [x, y, z] |
| `rotation` | Euler |  |  | Rotation as Euler degrees [x, y, z] (applied X, then Y, then Z about fixed axes) or a quaternion [x, y, z, w]. |
| `scale` | Vec3 |  |  | [x, y, z] |
| `space` | "local" \| "world" |  | `"local"` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "local": {
      "$ref": "#/$defs/Transform"
    },
    "world": {
      "$ref": "#/$defs/Transform"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "local",
    "world"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `InvalidValue` (and `InvalidParams`).

Example — Move up and turn:

```json
{"entity":"Player","position":[0,2,0],"rotation":[0,90,0]}
```

## hdri

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `hdri.apply` | Sets the scene's sky light (created when missing) to an HDRI asset, downloading a Poly Haven HDRI first when given an id. | undoable, network | editOnly |
| `hdri.categories` | Lists Poly Haven's HDRI categories with their sizes. | readOnly, network | any |
| `hdri.download` | Downloads a Poly Haven HDRI (.hdr) into the project (default Assets/HDRI/<id>_<resolution>.hdr), verified by size and MD5. | requiresProject, network, nonTransactional | editOnly |
| `hdri.info` | Returns one HDRI's details and its downloadable .hdr files (resolution, size). | readOnly, network | any |
| `hdri.search` | Searches Poly Haven's free (CC0) HDRI skies by text and category; the catalogue is cached for 12 hours. | readOnly, network | any |

### hdri.apply

**Light the scene with an HDRI.** Sets the scene's sky light (created when missing) to an HDRI asset, downloading a Poly Haven HDRI first when given an id.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `asset` | AssetRef |  |  | An .hdr asset already in the project. |
| `id` | string [1..] |  |  | A Poly Haven id (downloaded first). |
| `resolution` | "1k" \| "2k" \| "4k" \| "8k" |  | `"2k"` |  |
| `intensity` | number [0..] |  |  |  |
| `rotation` | number |  |  | Degrees about +Y. |
| `createSkyLight` | boolean |  | `true` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "skyLight": {
      "$ref": "#/$defs/EntityInfo"
    },
    "environment": {
      "$ref": "#/$defs/AssetInfo"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "skyLight",
    "environment"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `TypeMismatch`, `ComponentMissing`, `NetworkError`, `HttpError`, `IntegrityError` (and `InvalidParams`).

Example — Poly Haven sky:

```json
{"id":"kloofendal_48d_partly_cloudy_puresky"}
```

### hdri.categories

**HDRI categories.** Lists Poly Haven's HDRI categories with their sizes.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `refresh` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "categories": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "count": {
            "type": "integer"
          }
        },
        "required": [
          "name",
          "count"
        ],
        "additionalProperties": false
      }
    }
  },
  "required": [
    "categories"
  ],
  "additionalProperties": false
}
```

Errors: `NetworkError`, `HttpError` (and `InvalidParams`).

### hdri.download

**Download an HDRI.** Downloads a Poly Haven HDRI (.hdr) into the project (default Assets/HDRI/<id>_<resolution>.hdr), verified by size and MD5.

Already downloaded files are reused unless `overwrite`. Assets/HDRI/Credits.txt records the source. Use the result as a SkyLight's Environment, or call hdri.apply.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `id` | string [1..] | yes |  |  |
| `resolution` | "1k" \| "2k" \| "4k" \| "8k" |  | `"2k"` |  |
| `folder` | ProjectPath |  | `"Assets/HDRI"` | Project-relative path with '/' separators, e.g. "Assets/Scenes/Main.scene". |
| `overwrite` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "handle": {
      "type": [
        "string",
        "null"
      ]
    },
    "path": {
      "type": "string"
    },
    "type": {
      "$ref": "#/$defs/AssetType"
    },
    "bytes": {
      "type": "integer"
    }
  },
  "required": [
    "handle",
    "path",
    "type",
    "bytes"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `NetworkError`, `HttpError`, `IntegrityError`, `IoError`, `ImportFailed`, `PathOutsideAssets` (and `InvalidParams`).

Example — A 2k sunset sky:

```json
{"id":"kloofendal_48d_partly_cloudy_puresky"}
```

### hdri.info

**HDRI details.** Returns one HDRI's details and its downloadable .hdr files (resolution, size).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `id` | string [1..] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "string"
    },
    "name": {
      "type": "string"
    },
    "categories": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "tags": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "authors": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "maxResolution": {
      "type": "array",
      "items": {
        "type": "integer"
      }
    },
    "downloadCount": {
      "type": "integer"
    },
    "published": {
      "type": "integer",
      "description": "Unix seconds."
    },
    "thumbnailUrl": {
      "type": "string"
    },
    "downloaded": {
      "type": "array",
      "items": {
        "type": "string"
      },
      "description": "Project files of this HDRI already downloaded."
    },
    "files": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "resolution": {
            "type": "string"
          },
          "size": {
            "type": "integer"
          },
          "url": {
            "type": "string"
          }
        },
        "required": [
          "resolution",
          "size",
          "url"
        ],
        "additionalProperties": false
      }
    }
  },
  "required": [
    "id",
    "name",
    "categories",
    "tags",
    "authors",
    "maxResolution",
    "downloadCount",
    "published",
    "thumbnailUrl",
    "downloaded",
    "files"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `NetworkError`, `HttpError` (and `InvalidParams`).

### hdri.search

**Search HDRIs.** Searches Poly Haven's free (CC0) HDRI skies by text and category; the catalogue is cached for 12 hours.

Words must all appear in the id, name, tags or categories. Download one with hdri.download, or download and light the scene with hdri.apply. Powered by Poly Haven (https://polyhaven.com); HDRIs are CC0.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `query` | string |  |  | e.g. "sunset clear" |
| `category` | string |  |  | e.g. "outdoor", "skies", "indoor" (hdri.categories lists them). |
| `sort` | "popular" \| "newest" \| "name" |  | `"popular"` |  |
| `offset` | integer [0..] |  | `0` |  |
| `limit` | integer [1..100] |  | `24` |  |
| `refresh` | boolean |  | `false` | Fetch the catalogue again. |

Result:

```json
{
  "type": "object",
  "properties": {
    "total": {
      "type": "integer"
    },
    "results": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "categories": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "tags": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "authors": {
            "type": "array",
            "items": {
              "type": "string"
            }
          },
          "maxResolution": {
            "type": "array",
            "items": {
              "type": "integer"
            }
          },
          "downloadCount": {
            "type": "integer"
          },
          "published": {
            "type": "integer",
            "description": "Unix seconds."
          },
          "thumbnailUrl": {
            "type": "string"
          },
          "downloaded": {
            "type": "array",
            "items": {
              "type": "string"
            },
            "description": "Project files of this HDRI already downloaded."
          }
        },
        "required": [
          "id",
          "name",
          "categories",
          "tags",
          "authors",
          "maxResolution",
          "downloadCount",
          "published",
          "thumbnailUrl",
          "downloaded"
        ],
        "additionalProperties": false
      }
    },
    "fetchedAt": {
      "type": "string"
    },
    "offline": {
      "type": "boolean",
      "description": "The network failed; results come from the cache."
    },
    "credit": {
      "type": "string"
    }
  },
  "required": [
    "total",
    "results",
    "fetchedAt",
    "offline",
    "credit"
  ],
  "additionalProperties": false
}
```

Errors: `NetworkError`, `HttpError` (and `InvalidParams`).

Example — Sunsets:

```json
{"query":"sunset","limit":5}
```

## input

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `input.clear` | Drops scheduled input events and releases every key, button and injected gamepad. | idempotent, nonTransactional | playOnly |
| `input.gamepad` | Presses a gamepad button or sets an axis on an injected gamepad slot. | nonTransactional | playOnly |
| `input.key` | Presses, releases or taps a key in the game (play mode); applies at the next frame (+ delay). | nonTransactional | playOnly |
| `input.mouseButton` | Presses, releases or clicks (tap) a mouse button in the game. | nonTransactional | playOnly |
| `input.mouseMove` | Moves the game's mouse cursor to a position (Game view pixels, top-left origin) or by a delta. | nonTransactional | playOnly |
| `input.scroll` | Scrolls the game's mouse wheel (positive dy scrolls up). | nonTransactional | playOnly |
| `input.sequence` | Schedules many input events by frame offset (relative to the next frame); with step: true, also runs those frames. | nonTransactional | playOnly |
| `input.state` | Returns what the game's input sees in the current frame: keys and mouse buttons down, mouse position, gamepads. | readOnly, idempotent | playOnly |

### input.clear

**Clear input.** Drops scheduled input events and releases every key, button and injected gamepad.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {},
  "additionalProperties": false
}
```

Errors: `WrongPlayMode` (and `InvalidParams`).

### input.gamepad

**Gamepad input.** Presses a gamepad button or sets an axis on an injected gamepad slot.

Pass `button` (with `action`) or `axis` (with `value` in [-1, 1]). An injected slot ignores real hardware until input.clear.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `index` | integer [0..15] |  | `0` |  |
| `button` | GamepadButtonName |  |  |  |
| `action` | "press" \| "release" \| "tap" |  | `"tap"` | tap = press now, release `frames` frames later. |
| `frames` | integer [1..600] |  | `1` | How many frames a tap holds the key. |
| `axis` | GamepadAxisName |  |  |  |
| `value` | number [-1..1] |  |  |  |
| `delay` | integer [0..100000] |  | `0` | Frames to wait after the next frame. |

Result:

```json
{
  "type": "object",
  "properties": {
    "applyAtFrame": {
      "type": "integer",
      "description": "Play frame (play.state frame) the event applies at."
    },
    "releaseAtFrame": {
      "type": "integer"
    }
  },
  "required": [
    "applyAtFrame"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode`, `InvalidValue` (and `InvalidParams`).

### input.key

**Key input.** Presses, releases or taps a key in the game (play mode); applies at the next frame (+ delay).

The game reads it through Input.GetKey/GetKeyDown/GetKeyUp. Combine with play.step to run the frames. Key names match the Lua Key enum.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `key` | KeyName | yes |  | Key name as in the Lua Key enum: "A".."Z", "D0".."D9", "Space", "Enter", "Escape", "Left", "Right", "Up", "Down", "LeftShift", "F1"... |
| `action` | "press" \| "release" \| "tap" |  | `"tap"` | tap = press now, release `frames` frames later. |
| `frames` | integer [1..600] |  | `1` | How many frames a tap holds the key. |
| `delay` | integer [0..100000] |  | `0` | Frames to wait after the next frame. |

Result:

```json
{
  "type": "object",
  "properties": {
    "applyAtFrame": {
      "type": "integer",
      "description": "Play frame (play.state frame) the event applies at."
    },
    "releaseAtFrame": {
      "type": "integer"
    }
  },
  "required": [
    "applyAtFrame"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode`, `InvalidValue` (and `InvalidParams`).

Example — Tap space:

```json
{"key":"Space"}
```

### input.mouseButton

**Mouse button input.** Presses, releases or clicks (tap) a mouse button in the game.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `button` | MouseButtonName | yes |  |  |
| `action` | "press" \| "release" \| "tap" |  | `"tap"` | tap = press now, release `frames` frames later. |
| `frames` | integer [1..600] |  | `1` | How many frames a tap holds the key. |
| `delay` | integer [0..100000] |  | `0` | Frames to wait after the next frame. |

Result:

```json
{
  "type": "object",
  "properties": {
    "applyAtFrame": {
      "type": "integer",
      "description": "Play frame (play.state frame) the event applies at."
    },
    "releaseAtFrame": {
      "type": "integer"
    }
  },
  "required": [
    "applyAtFrame"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode` (and `InvalidParams`).

### input.mouseMove

**Mouse move.** Moves the game's mouse cursor to a position (Game view pixels, top-left origin) or by a delta.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `x` | number | yes |  |  |
| `y` | number | yes |  |  |
| `relative` | boolean |  | `false` |  |
| `delay` | integer [0..100000] |  | `0` | Frames to wait after the next frame. |

Result:

```json
{
  "type": "object",
  "properties": {
    "applyAtFrame": {
      "type": "integer",
      "description": "Play frame (play.state frame) the event applies at."
    },
    "releaseAtFrame": {
      "type": "integer"
    }
  },
  "required": [
    "applyAtFrame"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode`, `InvalidValue` (and `InvalidParams`).

### input.scroll

**Mouse scroll.** Scrolls the game's mouse wheel (positive dy scrolls up).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `dx` | number |  | `0` |  |
| `dy` | number | yes |  |  |
| `delay` | integer [0..100000] |  | `0` | Frames to wait after the next frame. |

Result:

```json
{
  "type": "object",
  "properties": {
    "applyAtFrame": {
      "type": "integer",
      "description": "Play frame (play.state frame) the event applies at."
    },
    "releaseAtFrame": {
      "type": "integer"
    }
  },
  "required": [
    "applyAtFrame"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode` (and `InvalidParams`).

### input.sequence

**Input sequence.** Schedules many input events by frame offset (relative to the next frame); with step: true, also runs those frames.

Event types: key {key, action}, mouseButton {button, action}, mouseMove {x, y, relative?}, scroll {dx?, dy}, gamepadButton {index?, button, action}, gamepadAxis {index?, axis, value}. `action` is press, release or tap (tap: press and release `frames` frames later, default 1).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `events` | object[] [1..10000] | yes |  |  |
| `step` | boolean |  | `false` | Run the frames now (until one frame after the last event). |

Result:

```json
{
  "type": "object",
  "properties": {
    "scheduled": {
      "type": "integer"
    },
    "lastFrame": {
      "type": "integer"
    },
    "state": {
      "$ref": "#/$defs/PlayState"
    }
  },
  "required": [
    "scheduled",
    "lastFrame",
    "state"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode`, `InvalidValue` (and `InvalidParams`).

Example — Walk right for half a second, then jump:

```json
{"events":[{"frame":0,"type":"key","key":"D","action":"press"},{"frame":30,"type":"key","key":"D","action":"release"},{"frame":30,"type":"key","key":"Space"}],"step":true}
```

### input.state

**Input state.** Returns what the game's input sees in the current frame: keys and mouse buttons down, mouse position, gamepads.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "keys": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "mouseButtons": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "mouse": {
      "$ref": "#/$defs/Vec2"
    },
    "gamepads": {
      "type": "array",
      "items": {
        "type": "object"
      }
    }
  },
  "required": [
    "keys",
    "mouseButtons",
    "mouse",
    "gamepads"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode` (and `InvalidParams`).

## inputActions

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `inputActions.control` | Play mode: enables or disables action maps, starts or cancels an interactive rebind, and returns the live state. | requiresProject | playOnly |
| `inputActions.get` | Returns the project's input action maps (or one map) and the player's binding overrides. | readOnly, idempotent, requiresProject | any |
| `inputActions.override` | Rebinds one slot of an action for the player (saved in the user data directory, like a rebind in the game), or removes the override with path null. | requiresProject | any |
| `inputActions.removeAction` | Removes an action from a map, or the whole map when no action is given, and saves the project. | undoable, requiresProject | editOnly |
| `inputActions.setAction` | Adds an action to a map (creating the map) or replaces the action with the same name, and saves the project. | undoable, idempotent, requiresProject | editOnly |
| `inputActions.setMap` | Creates an action map, renames it or sets whether it is enabled when a scene starts, and saves the project. | undoable, idempotent, requiresProject | editOnly |
| `inputActions.state` | Returns every action's value in the play scene's current frame, the map enable flags and the rebind status. | readOnly, idempotent, requiresProject | playOnly |

### inputActions.control

**Control live input actions.** Play mode: enables or disables action maps, starts or cancels an interactive rebind, and returns the live state.

`rebind` {action, slot, cancel?, devices?} waits for the next control injected with input.* (or pressed in the Game view) and makes it the slot's override; `cancelRebind` stops a waiting one. Map changes last until Play stops.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `enableMaps` | string[] [..64] |  |  |  |
| `disableMaps` | string[] [..64] |  |  |  |
| `rebind` | object |  |  |  |
| `cancelRebind` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "maps": {
      "type": "object"
    },
    "actions": {
      "type": "array",
      "items": {
        "type": "object"
      }
    },
    "rebind": {
      "type": "object"
    }
  },
  "required": [
    "maps",
    "actions",
    "rebind"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode`, `NotFound`, `InvalidValue` (and `InvalidParams`).

Example — Rebind Jump's first slot:

```json
{"rebind":{"action":"Player/Jump","slot":0}}
```

### inputActions.get

**Get input actions.** Returns the project's input action maps (or one map) and the player's binding overrides.

Control paths: Keyboard/<Key> (W, Space, LeftShift; Shift, Control, Alt, Super for either side), Mouse/<Left|Right|Middle|Button3..7|Delta|DeltaX|DeltaY|Scroll|ScrollX|ScrollY>, Gamepad/<A|B|X|Y|LeftBumper|...|DpadUp|LeftX|LeftY|RightX|RightY|LeftTrigger|RightTrigger|LeftStick|RightStick>. Sticks and mouse Y read +Y up. Overrides are the player's rebound controls (<user data>/Prefs/<project>.input.yaml), keyed "Map/Action/slot" (slots count every binding part from 0).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `map` | string |  |  | Only this map. |

Result:

```json
{
  "type": "object",
  "properties": {
    "maps": {
      "type": "array",
      "items": {
        "type": "object"
      }
    },
    "overrides": {
      "type": "object"
    }
  },
  "required": [
    "maps",
    "overrides"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound` (and `InvalidParams`).

### inputActions.override

**Set a player binding override.** Rebinds one slot of an action for the player (saved in the user data directory, like a rebind in the game), or removes the override with path null.

Works in edit and play mode (overrides are shared by every scene). A path equal to the project's removes the override. `slot` counts every binding part from 0 (see inputActions.get).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `action` | string | yes |  | "Map/Action" or "Action". |
| `slot` | integer [0..127] | yes |  |  |
| `path` | string \| null | yes |  | A control path, or null to remove the override. |

Result:

```json
{
  "type": "object",
  "properties": {
    "bindings": {
      "type": "array",
      "items": {
        "type": "object"
      }
    },
    "overrides": {
      "type": "object"
    }
  },
  "required": [
    "bindings",
    "overrides"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `InvalidValue` (and `InvalidParams`).

Example — Jump on J:

```json
{"action":"Player/Jump","slot":0,"path":"Keyboard/J"}
```

### inputActions.removeAction

**Remove an input action or map.** Removes an action from a map, or the whole map when no action is given, and saves the project.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `map` | string | yes |  |  |
| `action` | string |  |  | The action; omit to remove the map. |

Result:

```json
{
  "type": "object",
  "properties": {
    "removed": {
      "type": "string",
      "description": "\"Map\" or \"Map/Action\"."
    }
  },
  "required": [
    "removed"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `IoError` (and `InvalidParams`).

### inputActions.setAction

**Add or change an input action.** Adds an action to a map (creating the map) or replaces the action with the same name, and saves the project.

The action is validated like the project file: names without '/', known control paths, composite parts that are buttons, 2D controls only on Vector2 actions. `index` places a new action (default: last); a replaced action keeps its place.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `map` | string [1..64] | yes |  |  |
| `action` | object | yes |  | An input action as in the project file. |
| `index` | integer [0..255] |  |  | Position of a new action in the map. |

Result:

```json
{
  "type": "object",
  "properties": {
    "map": {
      "type": "string"
    },
    "action": {
      "type": "object"
    },
    "created": {
      "type": "boolean"
    }
  },
  "required": [
    "map",
    "action",
    "created"
  ],
  "additionalProperties": false
}
```

Errors: `InvalidValue`, `IoError` (and `InvalidParams`).

Example — WASD movement:

```json
{"map":"Player","action":{"Name":"Move","Type":"Vector2","Bindings":[{"Composite":"Vector2","Up":"Keyboard/W","Down":"Keyboard/S","Left":"Keyboard/A","Right":"Keyboard/D"},{"Path":"Gamepad/LeftStick","DeadZone":0.15}]}}
```

Example — Sprint while Shift is held:

```json
{"map":"Player","action":{"Name":"Sprint","Type":"Button","Bindings":[{"Path":"Keyboard/W","Modifier":"Keyboard/Shift"}]}}
```

### inputActions.setMap

**Add or change an action map.** Creates an action map, renames it or sets whether it is enabled when a scene starts, and saves the project.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `map` | string [1..64] | yes |  |  |
| `enabled` | boolean |  |  | Enabled when a scene starts (scripts enable and disable maps while it plays). |
| `rename` | string [1..64] |  |  | A new name. |

Result:

```json
{
  "type": "object",
  "properties": {
    "map": {
      "type": "object"
    },
    "created": {
      "type": "boolean"
    }
  },
  "required": [
    "map",
    "created"
  ],
  "additionalProperties": false
}
```

Errors: `InvalidValue`, `IoError` (and `InvalidParams`).

### inputActions.state

**Get live input actions.** Returns every action's value in the play scene's current frame, the map enable flags and the rebind status.

Drive input with input.key, input.gamepad, ... and play.step, then read the actions here.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "maps": {
      "type": "object"
    },
    "actions": {
      "type": "array",
      "items": {
        "type": "object"
      }
    },
    "rebind": {
      "type": "object"
    }
  },
  "required": [
    "maps",
    "actions",
    "rebind"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode` (and `InvalidParams`).

## joints

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `joints.create` | Adds a joint component to an entity with a Rigidbody, placed from world positions, connected to another body or to the world. | undoable | any |
| `joints.list` | Returns every joint of the open scene (or of the given entities) with its type, connected body and world anchors; in play mode also whether it acts, its force, torque and angle or position. | readOnly, idempotent | any |

### joints.create

**Create a joint.** Adds a joint component to an entity with a Rigidbody, placed from world positions, connected to another body or to the world.

type: Fixed, Hinge, Slider, Distance, Point or SwingTwist (the HingeJoint, ... components). `anchor` is a world position (default: the entity's origin); `axis` a world direction for hinges, sliders and swing twist joints (default +X in the entity's space). Distance joints get the connected anchor at `connectedAnchor` (a world position; default the connected entity's origin, or the anchor for the world). `values` sets other fields by name ("UseLimits", "MaxAngle", "BreakForce", ...). Replaces an existing joint of the same type. Joints act from the next physics step.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `type` | "Fixed" \| "Hinge" \| "Slider" \| "Distance" \| "Point" \| "SwingTwist" | yes |  |  |
| `connectedBody` | EntityRef |  |  | An entity with a Rigidbody; omit for the world. |
| `anchor` | number[] [3..3] |  |  |  |
| `axis` | number[] [3..3] |  |  |  |
| `connectedAnchor` | number[] [3..3] |  |  |  |
| `values` | object |  |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "entity": {
      "$ref": "#/$defs/EntityInfo"
    },
    "type": {
      "type": "string"
    },
    "connectedBody": {
      "anyOf": [
        {
          "$ref": "#/$defs/EntityInfo"
        },
        {
          "type": "null"
        }
      ]
    },
    "anchor": {
      "type": "array",
      "items": {
        "type": "number"
      },
      "description": "World position of the anchor."
    },
    "connectedAnchor": {
      "type": "array",
      "items": {
        "type": "number"
      },
      "description": "World position of the connected anchor (when not configured automatically)."
    },
    "connected": {
      "type": "boolean",
      "description": "Play mode: the constraint exists."
    },
    "force": {
      "type": "number",
      "description": "Play mode: newtons in the last step."
    },
    "torque": {
      "type": "number",
      "description": "Play mode: newton metres in the last step."
    },
    "angle": {
      "type": "number",
      "description": "Play mode, hinges: degrees from the start orientation."
    },
    "position": {
      "type": "number",
      "description": "Play mode: slider metres from the start, or the distance joint's length."
    },
    "transient": {
      "type": "boolean",
      "description": "Play mode: the joint is gone when play stops."
    }
  },
  "required": [
    "entity",
    "type",
    "connectedBody",
    "anchor"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AmbiguousReference`, `ComponentMissing`, `InvalidValue`, `FieldNotFound` (and `InvalidParams`).

Example — A door hinged at its left edge:

```json
{"entity":"Door","type":"Hinge","anchor":[-0.5,1,0],"axis":[0,1,0],"values":{"UseLimits":true,"MinAngle":0,"MaxAngle":100}}
```

Example — A chain link hanging from the previous one:

```json
{"entity":"Link2","type":"Point","connectedBody":"Link1","anchor":[0,4.5,0]}
```

### joints.list

**List joints.** Returns every joint of the open scene (or of the given entities) with its type, connected body and world anchors; in play mode also whether it acts, its force, torque and angle or position.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..1024] |  |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "joints": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "type": {
            "type": "string"
          },
          "connectedBody": {
            "anyOf": [
              {
                "$ref": "#/$defs/EntityInfo"
              },
              {
                "type": "null"
              }
            ]
          },
          "anchor": {
            "type": "array",
            "items": {
              "type": "number"
            },
            "description": "World position of the anchor."
          },
          "connectedAnchor": {
            "type": "array",
            "items": {
              "type": "number"
            },
            "description": "World position of the connected anchor (when not configured automatically)."
          },
          "connected": {
            "type": "boolean",
            "description": "Play mode: the constraint exists."
          },
          "force": {
            "type": "number",
            "description": "Play mode: newtons in the last step."
          },
          "torque": {
            "type": "number",
            "description": "Play mode: newton metres in the last step."
          },
          "angle": {
            "type": "number",
            "description": "Play mode, hinges: degrees from the start orientation."
          },
          "position": {
            "type": "number",
            "description": "Play mode: slider metres from the start, or the distance joint's length."
          }
        },
        "required": [
          "entity",
          "type",
          "connectedBody",
          "anchor"
        ],
        "additionalProperties": false
      }
    }
  },
  "required": [
    "joints"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AmbiguousReference` (and `InvalidParams`).

## lod

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `lod.recalculateBounds` | Sets the Size and LocalReferencePoint of LOD groups from the bounds of every level's meshes. | undoable | any |
| `lod.setup` | Gives an entity a LODGroup: from its children named <name>_LOD<n> (Unity's convention), or from explicit levels of renderer entities; then recalculates its bounds. | undoable | any |
| `lod.state` | The level each LOD group shows from the main camera (the Game view's), with its screen-relative height and the quality settings applied. | readOnly, idempotent | any |

### lod.recalculateBounds

**Recalculate LOD group bounds.** Sets the Size and LocalReferencePoint of LOD groups from the bounds of every level's meshes.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "groups": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "levels": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "screenRelativeHeight": {
                  "type": "number"
                },
                "renderers": {
                  "type": "array",
                  "items": {
                    "$ref": "#/$defs/EntityInfo"
                  }
                }
              },
              "required": [
                "screenRelativeHeight",
                "renderers"
              ],
              "additionalProperties": false
            }
          },
          "size": {
            "type": "number"
          },
          "localReferencePoint": {
            "$ref": "#/$defs/Vec3"
          },
          "forceLOD": {
            "type": "integer"
          }
        },
        "required": [
          "entity",
          "levels",
          "size",
          "localReferencePoint",
          "forceLOD"
        ],
        "additionalProperties": false
      }
    }
  },
  "required": [
    "groups"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentMissing`, `InvalidValue` (and `InvalidParams`).

### lod.setup

**Set up a LOD group.** Gives an entity a LODGroup: from its children named <name>_LOD<n> (Unity's convention), or from explicit levels of renderer entities; then recalculates its bounds.

Without `levels`, two or more children named `<name>_LOD0`, `_LOD1`, ... become the levels (each shows the renderers in its subtree; a descendant that is a LOD group, or has `_LOD<n>` children itself, is listed as a nested group instead of its subtree) with default screen-relative heights (0.5, 0.25, ... halving; the last 0.01). With `levels`, each entry lists its renderers (or nested LOD groups, culled while the level is hidden) and optionally its height (the same defaults otherwise). An existing LODGroup is replaced. Thresholds and ForceLOD change with component.setField.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `levels` | object[] [1..8] |  |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "entity": {
      "$ref": "#/$defs/EntityInfo"
    },
    "levels": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "screenRelativeHeight": {
            "type": "number"
          },
          "renderers": {
            "type": "array",
            "items": {
              "$ref": "#/$defs/EntityInfo"
            }
          }
        },
        "required": [
          "screenRelativeHeight",
          "renderers"
        ],
        "additionalProperties": false
      }
    },
    "size": {
      "type": "number"
    },
    "localReferencePoint": {
      "$ref": "#/$defs/Vec3"
    },
    "forceLOD": {
      "type": "integer"
    }
  },
  "required": [
    "entity",
    "levels",
    "size",
    "localReferencePoint",
    "forceLOD"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `InvalidValue` (and `InvalidParams`).

Example — From children Tree_LOD0, Tree_LOD1, Tree_LOD2:

```json
{"entity":"Tree"}
```

### lod.state

**LOD levels shown.** The level each LOD group shows from the main camera (the Game view's), with its screen-relative height and the quality settings applied.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [..10000] |  |  | Default: every LOD group of the scene. |

Result:

```json
{
  "type": "object",
  "properties": {
    "camera": {
      "type": [
        "object",
        "null"
      ],
      "properties": {
        "id": {
          "type": "string",
          "description": "UUID as a decimal string; use it in later calls."
        },
        "name": {
          "type": "string"
        },
        "path": {
          "type": "string",
          "description": "Absolute hierarchy path, \"/Parent/Child\"."
        }
      },
      "required": [
        "id",
        "name",
        "path"
      ],
      "additionalProperties": false
    },
    "lodBias": {
      "type": "number"
    },
    "groups": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "level": {
            "type": "integer",
            "description": "-1: none (culled, or no camera)"
          },
          "screenRelativeHeight": {
            "type": [
              "number",
              "null"
            ],
            "description": "Times lodBias; null when the camera is at the group's reference point"
          }
        },
        "required": [
          "entity",
          "level",
          "screenRelativeHeight"
        ],
        "additionalProperties": false
      }
    }
  },
  "required": [
    "camera",
    "lodBias",
    "groups"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentMissing` (and `InvalidParams`).

## log

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `log.clear` | Removes every entry from the log buffer (sequence numbers keep counting). | idempotent | any |
| `log.read` | Returns log entries after a sequence number (script errors, warnings, prints), optionally filtered by level, text or logger. | readOnly, idempotent | any |

### log.clear

**Clear the log.** Removes every entry from the log buffer (sequence numbers keep counting).

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "nextSeq": {
      "type": "integer"
    }
  },
  "required": [
    "nextSeq"
  ],
  "additionalProperties": false
}
```

### log.read

**Read the log.** Returns log entries after a sequence number (script errors, warnings, prints), optionally filtered by level, text or logger.

Poll with `since` = the previous `nextSeq` to see only new entries; to read only what comes after now, remember `latestSeq` and pass it as `since` later. `dropped` is true when entries after `since` were already overwritten (the buffer keeps the newest 8192). Script errors are logged with file:line and a traceback.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `since` | integer [0..] |  | `0` | Return entries with a larger sequence number. |
| `limit` | integer [1..5000] |  | `200` |  |
| `levels` | ("trace" \| "debug" \| "info" \| "warn" \| "error" \| "critical")[] |  |  | Only these levels. |
| `search` | string |  |  | Case-insensitive text the message must contain. |
| `logger` | "Core" \| "App" |  |  | Core: engine messages and script errors; App: the editor, remote commands and script output (print, Debug.Log). |

Result:

```json
{
  "type": "object",
  "properties": {
    "entries": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "seq": {
            "type": "integer"
          },
          "time": {
            "type": "string"
          },
          "level": {
            "type": "string"
          },
          "logger": {
            "type": "string"
          },
          "message": {
            "type": "string"
          }
        },
        "required": [
          "seq",
          "time",
          "level",
          "logger",
          "message"
        ],
        "additionalProperties": false
      }
    },
    "nextSeq": {
      "type": "integer",
      "description": "Pass as `since` next time."
    },
    "latestSeq": {
      "type": "integer",
      "description": "The newest entry's sequence number (0: none yet)."
    },
    "counts": {
      "type": "object",
      "properties": {
        "warn": {
          "type": "integer"
        },
        "error": {
          "type": "integer"
        }
      },
      "required": [
        "warn",
        "error"
      ],
      "additionalProperties": false,
      "description": "Warnings and errors among the returned entries."
    },
    "dropped": {
      "type": "boolean"
    }
  },
  "required": [
    "entries",
    "nextSeq",
    "latestSeq",
    "counts",
    "dropped"
  ],
  "additionalProperties": false
}
```

Example — New errors since sequence 120:

```json
{"since":120,"levels":["error","critical"]}
```

## lua

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `lua.api` | Returns the Lua scripting API as LuaLS annotations (all, or one class/namespace such as Input or Rigidbody). | readOnly, idempotent | any |
| `lua.attach` | Adds a Lua behaviour to entities (adding the Script component when missing), with property values. | undoable | any |
| `lua.check` | Checks a script asset or a code string: syntax, its use of the engine's API, and for scripts whether the file loads, what it is (a behaviour or a module) and which properties it declares. | readOnly, idempotent | any |
| `lua.detach` | Removes a Lua behaviour from entities. | undoable, destructive | any |
| `lua.exec` | Runs Lua code with the scripting API and returns its results (and what it printed). | undoable | any |
| `lua.setProperty` | Sets one property value of a behaviour on entities (stored in the scene; while playing, also on the live instance). | undoable, idempotent | any |

### lua.api

**Scripting API reference.** Returns the Lua scripting API as LuaLS annotations (all, or one class/namespace such as Input or Rigidbody).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `namespace` | string [1..] |  |  | A class or namespace: Input, Scene, Entity, Transform, Vec3, Rigidbody, ... |

Result:

```json
{
  "type": "object",
  "properties": {
    "text": {
      "type": "string"
    },
    "namespaces": {
      "type": "array",
      "items": {
        "type": "string"
      }
    }
  },
  "required": [
    "text",
    "namespaces"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `IoError` (and `InvalidParams`).

### lua.attach

**Attach a script.** Adds a Lua behaviour to entities (adding the Script component when missing), with property values.

`properties` override the values the script declares in its Properties table (names as in the script, usually camelCase). The script must load; lua.check shows why it does not.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `script` | AssetRef | yes |  | e.g. "Assets/Scripts/Player.lua". |
| `properties` | object |  |  |  |
| `enabled` | boolean |  | `true` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "updated": {
      "type": "integer"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "updated"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AssetNotFound`, `TypeMismatch`, `FieldNotFound`, `InvalidValue`, `LuaError` (and `InvalidParams`).

Example — A player controller:

```json
{"entities":["Player"],"script":"Assets/Scripts/Player.lua","properties":{"speed":7.5}}
```

### lua.check

**Check Lua.** Checks a script asset or a code string: syntax, its use of the engine's API, and for scripts whether the file loads, what it is (a behaviour or a module) and which properties it declares.

A script is a behaviour when it returns a table with Properties or lifecycle methods (OnStart, OnUpdate, ...), and a module for `require` otherwise: a table of functions, or any other value (a function, a number, nothing). Modules are fine (`ok`); only behaviours make sense on entities, and lua.attach refuses scripts that return no table (`attachable: false`). `warnings` are uses of the engine's API that will fail when they run: misspelled members of namespaces and of objects whose type is plain from the script (`Mathf.Flor`, `self.entity:GetComponent("Rigidbody"):AddForse(...)`), unknown component names, a dot where a colon belongs, writes to read-only members. They do not change `ok`, and a script without any can still fail.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `script` | AssetRef |  |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `code` | string [..1048576] |  |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "ok": {
      "type": "boolean"
    },
    "errors": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "line": {
            "type": "integer"
          },
          "message": {
            "type": "string"
          }
        },
        "required": [
          "line",
          "message"
        ],
        "additionalProperties": false
      }
    },
    "warnings": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "line": {
            "type": "integer"
          },
          "message": {
            "type": "string"
          }
        },
        "required": [
          "line",
          "message"
        ],
        "additionalProperties": false
      },
      "description": "Uses of the engine's API that will fail; sources with a syntax error have none."
    },
    "className": {
      "type": "string"
    },
    "kind": {
      "type": "string",
      "enum": [
        "behaviour",
        "module"
      ],
      "description": "Scripts that load: what they are."
    },
    "returns": {
      "type": "string",
      "description": "The Lua type the script's top level returns (\"table\", \"function\", \"nil\", ...)."
    },
    "attachable": {
      "type": "boolean",
      "description": "lua.attach accepts it (it returns a table)."
    },
    "hint": {
      "type": "string",
      "description": "For scripts that cannot be attached: what to do."
    },
    "properties": {
      "type": "array",
      "items": {
        "type": "object"
      }
    },
    "methods": {
      "type": "array",
      "items": {
        "type": "string"
      },
      "description": "Lifecycle methods the behaviour implements."
    }
  },
  "required": [
    "ok",
    "errors"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound` (and `InvalidParams`).

### lua.detach

**Detach a script.** Removes a Lua behaviour from entities.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `script` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `index` | integer [0..] |  |  | The entry's position in the Script component's Scripts list (as component.get shows it), for a script attached more than once: only that entry changes. Default: every entry running the script. |

Result:

```json
{
  "type": "object",
  "properties": {
    "updated": {
      "type": "integer"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "updated"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AssetNotFound`, `NotFound` (and `InvalidParams`).

### lua.exec

**Run Lua.** Runs Lua code with the scripting API and returns its results (and what it printed).

`context`: "play" runs in the playing scene's own Lua state (its entities, scripts' globals are not visible: each chunk has its own environment), "edit" in a state bound to the edit scene (changes are one undo step), "auto" picks play while playing. `return` values come back as JSON (entities as id strings). Example: `return Scene.FindEntityByName("Player").transform.position`. The instruction budget stops endless loops (`timeoutMs`).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `code` | string [1..1048576] | yes |  |  |
| `context` | "auto" \| "edit" \| "play" |  | `"auto"` |  |
| `chunkName` | string [1..128] |  | `"rpc"` |  |
| `timeoutMs` | integer [1..60000] |  | `5000` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "returns": {
      "type": "array",
      "items": {}
    },
    "output": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "returns",
    "output"
  ],
  "additionalProperties": false
}
```

Errors: `LuaError`, `LuaTimeout`, `WrongPlayMode`, `Unsupported` (and `InvalidParams`).

Example — Count the entities:

```json
{"code":"local count = 0\nfor _, id in ipairs(Scene.GetRootEntities()) do count = count + 1 end\nreturn count"}
```

### lua.setProperty

**Set a script property.** Sets one property value of a behaviour on entities (stored in the scene; while playing, also on the live instance).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `script` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `property` | string [1..] | yes |  |  |
| `value` | any | yes |  |  |
| `index` | integer [0..] |  |  | The entry's position in the Script component's Scripts list (as component.get shows it), for a script attached more than once: only that entry changes. Default: every entry running the script. |

Result:

```json
{
  "type": "object",
  "properties": {
    "updated": {
      "type": "integer"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "updated"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AssetNotFound`, `NotFound`, `FieldNotFound`, `InvalidValue` (and `InvalidParams`).

## material

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `material.assign` | Assigns a material to the renderers of entities (MeshRenderer and SkinnedMeshRenderer): one slot, or every slot. | undoable, idempotent | any |
| `material.create` | Creates a .mat material asset with optional property values. | undoable, requiresProject | editOnly |
| `material.get` | Returns a material's properties (also of built-in and model materials, which are read-only). | readOnly, idempotent | any |
| `material.set` | Changes properties of a .mat material and saves it; every entity using it updates. | undoable, idempotent, requiresProject | editOnly |

### material.assign

**Assign a material.** Assigns a material to the renderers of entities (MeshRenderer and SkinnedMeshRenderer): one slot, or every slot.

A renderer has one material slot per submesh of its mesh. Without `slot` the material goes to every slot: one per submesh of the mesh, and every slot the renderer lists beyond them (at least the first). An entity with both renderers gets it in both. view.pick reports the slot drawn at a pixel.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] | yes |  |  |
| `material` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `slot` | integer [0..255] |  |  | Material slot (submesh) index (default: every slot). |

Result:

```json
{
  "type": "object",
  "properties": {
    "updated": {
      "type": "integer"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "updated"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AssetNotFound`, `TypeMismatch`, `ComponentMissing` (and `InvalidParams`).

Example — Paint the floor:

```json
{"entities":["Floor"],"material":"Assets/Materials/Floor.mat"}
```

Example — The second submesh of an imported character:

```json
{"entities":["Body"],"material":"Assets/Materials/Cloth.mat","slot":1}
```

### material.create

**Create a material.** Creates a .mat material asset with optional property values.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `path` | ProjectPath | yes |  | Project-relative path with '/' separators, e.g. "Assets/Scenes/Main.scene". |
| `values` | object |  |  | Material properties (.mat keys): ShadingModel (Lit\|Unlit), VertexColor, Shader (a SurfaceShader .hlsl or null), BaseColor, BaseColorMap, Metallic, Roughness, NormalMap, NormalScale, Emissive, EmissiveIntensity, AlphaMode (Opaque\|Mask\|Blend), AlphaCutoff, DoubleSided, Tiling, Offset, UVRotation, ... Textures take an AssetRef or null. Parameters: an object of the surface shader's property values ({"Progress": 0.5, "EdgeColor": "#FF8000", "NoiseMap": "Assets/Textures/Noise.png"}); null resets one to its default. |
| `overwrite` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "handle": {
      "type": [
        "string",
        "null"
      ]
    },
    "path": {
      "type": "string"
    },
    "type": {
      "$ref": "#/$defs/AssetType"
    },
    "shader": {
      "type": [
        "object",
        "null"
      ]
    }
  },
  "required": [
    "handle",
    "path",
    "type"
  ],
  "additionalProperties": false
}
```

Errors: `AlreadyExists`, `FieldNotFound`, `InvalidValue`, `PathOutsideProject`, `PathOutsideAssets`, `ProtectedPath` (and `InvalidParams`).

Example — A shiny gold material:

```json
{"path":"Assets/Materials/Gold.mat","values":{"BaseColor":[1,0.78,0.34,1],"Metallic":1,"Roughness":0.25}}
```

### material.get

**Get material properties.** Returns a material's properties (also of built-in and model materials, which are read-only).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `material` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |

Result:

```json
{
  "type": "object",
  "properties": {
    "material": {
      "$ref": "#/$defs/AssetInfo"
    },
    "values": {
      "type": "object"
    },
    "readOnly": {
      "type": "boolean"
    },
    "shader": {
      "type": [
        "object",
        "null"
      ],
      "description": "The surface shader: compiled, properties (name, type, default, min, max, line) and errors (file:line: message); null without one."
    }
  },
  "required": [
    "material",
    "values",
    "readOnly",
    "shader"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `InvalidFile` (and `InvalidParams`).

### material.set

**Set material properties.** Changes properties of a .mat material and saves it; every entity using it updates.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `material` | AssetRef | yes |  | Asset handle as a decimal string, a project-relative path ("Assets/Materials/Wood.mat", sub-asset "Assets/Models/Crate.glb#Mesh0") or a built-in ("Builtin/Cube"). |
| `values` | object | yes |  | Material properties (.mat keys): ShadingModel (Lit\|Unlit), VertexColor, Shader (a SurfaceShader .hlsl or null), BaseColor, BaseColorMap, Metallic, Roughness, NormalMap, NormalScale, Emissive, EmissiveIntensity, AlphaMode (Opaque\|Mask\|Blend), AlphaCutoff, DoubleSided, Tiling, Offset, UVRotation, ... Textures take an AssetRef or null. Parameters: an object of the surface shader's property values ({"Progress": 0.5, "EdgeColor": "#FF8000", "NoiseMap": "Assets/Textures/Noise.png"}); null resets one to its default. |

Result:

```json
{
  "type": "object",
  "properties": {
    "values": {
      "type": "object"
    }
  },
  "required": [
    "values"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `ReadOnly`, `FieldNotFound`, `InvalidValue` (and `InvalidParams`).

Example — Rougher and blue:

```json
{"material":"Assets/Materials/Floor.mat","values":{"BaseColor":"#3050FF","Roughness":0.9}}
```

Example — A surface shader and its parameters:

```json
{"material":"Assets/Materials/Dissolve.mat","values":{"Shader":"Assets/Shaders/Dissolve.hlsl","AlphaMode":"Mask","Parameters":{"Progress":0.3}}}
```

## navigation

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `navigation.bake` | Bakes a NavMeshSurface (default: the scene's first) from the scene's static geometry, writes it as a .navmesh asset next to the scene and assigns it to the surface. | undoable, requiresProject | editOnly |
| `navigation.findPath` | Play mode: the path an agent would walk between two world points on the scene's navmesh (corners), and whether it reaches the end. | readOnly, idempotent | playOnly |
| `navigation.info` | Returns the scene's NavMeshSurfaces with their baked navmeshes (polygons, bounds) and, in play mode, every NavMeshAgent's position, destination, path state and velocity. | readOnly, idempotent | any |

### navigation.bake

**Bake a navmesh.** Bakes a NavMeshSurface (default: the scene's first) from the scene's static geometry, writes it as a .navmesh asset next to the scene and assigns it to the surface.

The surface's fields choose the geometry (UseGeometry: static colliders or static MeshRenderers; CollectChildrenOnly; IncludeLayers) and the agent (AgentRadius, AgentHeight, MaxSlope, StepHeight, VoxelSize). Entities with a Rigidbody, CharacterController or NavMeshAgent (or under one) never bake. The file is <scene folder>/<scene>.navmesh (<scene>-<entity id>.navmesh with several surfaces); re-baking overwrites it, never another scene's file (a scene saved under a new name gets its own). Save the scene afterwards (scene.save).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef |  |  | The entity with the NavMeshSurface. |

Result:

```json
{
  "type": "object",
  "properties": {
    "entity": {
      "$ref": "#/$defs/EntityInfo"
    },
    "path": {
      "type": "string"
    },
    "handle": {
      "type": "string"
    },
    "polygons": {
      "type": "integer"
    },
    "vertices": {
      "type": "integer"
    },
    "sources": {
      "type": "integer",
      "description": "Colliders or meshes baked."
    },
    "warnings": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "boundsMin": {
      "type": "array",
      "items": {
        "type": "number"
      }
    },
    "boundsMax": {
      "type": "array",
      "items": {
        "type": "number"
      }
    },
    "bytes": {
      "type": "integer"
    }
  },
  "required": [
    "entity",
    "path",
    "handle",
    "polygons",
    "vertices",
    "sources",
    "warnings"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentMissing`, `InvalidValue`, `IoError`, `ImportFailed` (and `InvalidParams`).

Example — Bake the scene's surface:

```json
{}
```

### navigation.findPath

**Find a navmesh path.** Play mode: the path an agent would walk between two world points on the scene's navmesh (corners), and whether it reaches the end.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `from` | number[] [3..3] | yes |  |  |
| `to` | number[] [3..3] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "found": {
      "type": "boolean"
    },
    "points": {
      "type": "array",
      "items": {
        "type": "array",
        "items": {
          "type": "number"
        }
      }
    },
    "complete": {
      "type": "boolean"
    }
  },
  "required": [
    "found",
    "points",
    "complete"
  ],
  "additionalProperties": false
}
```

Errors: `InvalidValue`, `NotFound` (and `InvalidParams`).

### navigation.info

**Navigation state.** Returns the scene's NavMeshSurfaces with their baked navmeshes (polygons, bounds) and, in play mode, every NavMeshAgent's position, destination, path state and velocity.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "surfaces": {
      "type": "array",
      "items": {
        "type": "object"
      }
    },
    "agents": {
      "type": "array",
      "items": {
        "type": "object"
      }
    }
  },
  "required": [
    "surfaces",
    "agents"
  ],
  "additionalProperties": false
}
```

## network

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `network.connect` | Connects the play scene to a server as a client (asynchronous: network.status shows Connecting, then Client). | requiresProject | playOnly |
| `network.disconnect` | Ends the play scene's session at once (a server's clients get ServerShutdown). | idempotent, requiresProject | playOnly |
| `network.launchClient` | Starts a second, headless game process (Melaphyre-Runtime --no-graphics) that joins a server as a client. | requiresProject | any |
| `network.start` | Starts a server (or a host: a server with the play scene as its own client) in the play scene. | requiresProject | playOnly |
| `network.status` | Returns the play scene's network: its role, port, tick, peers with statistics and why its last session ended. | readOnly, idempotent, requiresProject | any |

### network.connect

**Connect to a server.** Connects the play scene to a server as a client (asynchronous: network.status shows Connecting, then Client).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `address` | string [1..253] | yes |  | An IPv4 address or a host name. |
| `port` | integer [1..65535] |  |  | Default: the project's Network.Port. |

Result:

```json
{
  "type": "object",
  "properties": {
    "playing": {
      "type": "boolean",
      "description": "Whether a play scene (with its network) exists."
    },
    "state": {
      "type": "string",
      "enum": [
        "Offline",
        "Connecting",
        "Client",
        "Server",
        "Host"
      ]
    },
    "port": {
      "type": "integer",
      "description": "The port a server listens on or a client connects to; 0 offline."
    },
    "tick": {
      "type": "integer"
    },
    "localPeer": {
      "type": [
        "integer",
        "null"
      ],
      "description": "0 on servers and hosts, the assigned peer ID on a connected client."
    },
    "entities": {
      "type": "integer",
      "description": "Networked entities (spawned and bound)."
    },
    "peers": {
      "type": "array",
      "items": {
        "type": "object"
      },
      "description": "Servers: the connected clients (0 first on a host); clients: the server once connected. Each: peer, rtt (ms), loss (0-1), bytesSent, bytesReceived, messagesSent, messagesReceived, rejected."
    },
    "lastDisconnect": {
      "type": [
        "string",
        "null"
      ],
      "description": "Why the last session of the play scene ended (\"ServerShutdown\", \"Timeout\", ...)."
    }
  },
  "required": [
    "playing",
    "state",
    "port",
    "tick",
    "localPeer",
    "entities",
    "peers",
    "lastDisconnect"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode`, `NetworkError` (and `InvalidParams`).

### network.disconnect

**End the session.** Ends the play scene's session at once (a server's clients get ServerShutdown).

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "playing": {
      "type": "boolean",
      "description": "Whether a play scene (with its network) exists."
    },
    "state": {
      "type": "string",
      "enum": [
        "Offline",
        "Connecting",
        "Client",
        "Server",
        "Host"
      ]
    },
    "port": {
      "type": "integer",
      "description": "The port a server listens on or a client connects to; 0 offline."
    },
    "tick": {
      "type": "integer"
    },
    "localPeer": {
      "type": [
        "integer",
        "null"
      ],
      "description": "0 on servers and hosts, the assigned peer ID on a connected client."
    },
    "entities": {
      "type": "integer",
      "description": "Networked entities (spawned and bound)."
    },
    "peers": {
      "type": "array",
      "items": {
        "type": "object"
      },
      "description": "Servers: the connected clients (0 first on a host); clients: the server once connected. Each: peer, rtt (ms), loss (0-1), bytesSent, bytesReceived, messagesSent, messagesReceived, rejected."
    },
    "lastDisconnect": {
      "type": [
        "string",
        "null"
      ],
      "description": "Why the last session of the play scene ended (\"ServerShutdown\", \"Timeout\", ...)."
    }
  },
  "required": [
    "playing",
    "state",
    "port",
    "tick",
    "localPeer",
    "entities",
    "peers",
    "lastDisconnect"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode` (and `InvalidParams`).

### network.launchClient

**Launch a client process.** Starts a second, headless game process (Melaphyre-Runtime --no-graphics) that joins a server as a client.

The process runs this project from its sources with `--connect <address>:<port> --quit-on-disconnect --no-plugins` (C# plugins are not built a second time), so it ends when the server stops (play.stop) or after `frames` frames. Default address 127.0.0.1; default port: the play scene's server, else the project's Network.Port; default scene: the open scene when it is saved, else the start scene. Its log is `logFile` (Library/Logs/NetworkClient-<editor process>-<n>.log); `network.status` lists it among the peers once it joined.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `address` | string [1..253] |  |  |  |
| `port` | integer [1..65535] |  |  |  |
| `scene` | string [1..1024] |  |  | A scene path inside the project. |
| `frames` | integer [1..100000000] |  |  | End after this many frames (60 per second). |

Result:

```json
{
  "type": "object",
  "properties": {
    "pid": {
      "type": "integer"
    },
    "logFile": {
      "type": "string"
    },
    "arguments": {
      "type": "array",
      "items": {
        "type": "string"
      }
    }
  },
  "required": [
    "pid",
    "logFile",
    "arguments"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `IoError` (and `InvalidParams`).

Example — A client for the server of the play scene:

```json
{}
```

### network.start

**Start a server.** Starts a server (or a host: a server with the play scene as its own client) in the play scene.

Defaults come from the project's Network settings (`project.getSettings {"section": "Network"}`); port 0 picks a free port, returned in `port`. The default address, 127.0.0.1, keeps the session to this machine; 0.0.0.0 accepts other machines (the firewall may ask). The session ends with play mode; scripts get OnPeerConnected for each client (a host also for itself, peer 0).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `mode` | "server" \| "host" |  | `"host"` |  |
| `port` | integer [0..65535] |  |  |  |
| `maxClients` | integer [1..1024] |  |  |  |
| `address` | string [7..15] |  |  | The IPv4 address to listen on. |

Result:

```json
{
  "type": "object",
  "properties": {
    "playing": {
      "type": "boolean",
      "description": "Whether a play scene (with its network) exists."
    },
    "state": {
      "type": "string",
      "enum": [
        "Offline",
        "Connecting",
        "Client",
        "Server",
        "Host"
      ]
    },
    "port": {
      "type": "integer",
      "description": "The port a server listens on or a client connects to; 0 offline."
    },
    "tick": {
      "type": "integer"
    },
    "localPeer": {
      "type": [
        "integer",
        "null"
      ],
      "description": "0 on servers and hosts, the assigned peer ID on a connected client."
    },
    "entities": {
      "type": "integer",
      "description": "Networked entities (spawned and bound)."
    },
    "peers": {
      "type": "array",
      "items": {
        "type": "object"
      },
      "description": "Servers: the connected clients (0 first on a host); clients: the server once connected. Each: peer, rtt (ms), loss (0-1), bytesSent, bytesReceived, messagesSent, messagesReceived, rejected."
    },
    "lastDisconnect": {
      "type": [
        "string",
        "null"
      ],
      "description": "Why the last session of the play scene ended (\"ServerShutdown\", \"Timeout\", ...)."
    }
  },
  "required": [
    "playing",
    "state",
    "port",
    "tick",
    "localPeer",
    "entities",
    "peers",
    "lastDisconnect"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode`, `NetworkError` (and `InvalidParams`).

Example — A host on this machine on a free port:

```json
{"mode":"host","port":0,"address":"127.0.0.1"}
```

### network.status

**Network status.** Returns the play scene's network: its role, port, tick, peers with statistics and why its last session ended.

Works in every mode: outside Play mode the state is Offline. Statistics: rtt in milliseconds, loss of reliable packets (0-1), bytes and packets each way, and the messages a server dropped because the peer did not own their entity.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "playing": {
      "type": "boolean",
      "description": "Whether a play scene (with its network) exists."
    },
    "state": {
      "type": "string",
      "enum": [
        "Offline",
        "Connecting",
        "Client",
        "Server",
        "Host"
      ]
    },
    "port": {
      "type": "integer",
      "description": "The port a server listens on or a client connects to; 0 offline."
    },
    "tick": {
      "type": "integer"
    },
    "localPeer": {
      "type": [
        "integer",
        "null"
      ],
      "description": "0 on servers and hosts, the assigned peer ID on a connected client."
    },
    "entities": {
      "type": "integer",
      "description": "Networked entities (spawned and bound)."
    },
    "peers": {
      "type": "array",
      "items": {
        "type": "object"
      },
      "description": "Servers: the connected clients (0 first on a host); clients: the server once connected. Each: peer, rtt (ms), loss (0-1), bytesSent, bytesReceived, messagesSent, messagesReceived, rejected."
    },
    "lastDisconnect": {
      "type": [
        "string",
        "null"
      ],
      "description": "Why the last session of the play scene ended (\"ServerShutdown\", \"Timeout\", ...)."
    }
  },
  "required": [
    "playing",
    "state",
    "port",
    "tick",
    "localPeer",
    "entities",
    "peers",
    "lastDisconnect"
  ],
  "additionalProperties": false
}
```

## particles

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `particles.pause` | Pauses particle systems (the edit-mode preview or the running systems); particles.play resumes them. |  | any |
| `particles.play` | Plays particle systems: in edit mode the editor's preview (without changing the scene), in play mode the running systems. |  | any |
| `particles.restart` | Stops, clears and plays particle systems from their seed, then fast-forwards time seconds: the same call always gives the same particles. |  | any |
| `particles.state` | Returns each particle system's playback state, time, particle count, capacity, seed and world bounds (edit-mode preview or play mode). | readOnly | any |
| `particles.stop` | Stops emitting; live particles finish their lives unless clear is true (which also ends an edit-mode preview of an unselected system). |  | any |

### particles.pause

**Pause particle systems.** Pauses particle systems (the edit-mode preview or the running systems); particles.play resumes them.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..1024] |  |  | Entities with a ParticleSystem (default: the selection). |

Result:

```json
{
  "type": "object",
  "properties": {
    "mode": {
      "type": "string",
      "enum": [
        "edit",
        "play"
      ]
    },
    "systems": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "previewing": {
            "type": "boolean",
            "description": "Edit mode: the editor's preview simulates it."
          },
          "playing": {
            "type": "boolean"
          },
          "paused": {
            "type": "boolean"
          },
          "emitting": {
            "type": "boolean"
          },
          "alive": {
            "type": "boolean",
            "description": "Playing or particles left."
          },
          "time": {
            "type": "number",
            "description": "Seconds into the current cycle."
          },
          "particleCount": {
            "type": "integer"
          },
          "capacity": {
            "type": "integer",
            "description": "Particles the arrays hold without growing."
          },
          "seed": {
            "type": "integer",
            "description": "The seed the random stream starts from."
          },
          "bounds": {
            "type": "object",
            "description": "{min, max}: the particles' world bounds (when there are particles)."
          }
        },
        "required": [
          "entity",
          "previewing",
          "playing",
          "paused",
          "emitting",
          "alive",
          "time",
          "particleCount",
          "capacity",
          "seed"
        ],
        "additionalProperties": false
      }
    }
  },
  "required": [
    "mode",
    "systems"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AmbiguousReference`, `ComponentMissing`, `InvalidValue` (and `InvalidParams`).

### particles.play

**Play particle systems.** Plays particle systems: in edit mode the editor's preview (without changing the scene), in play mode the running systems.

Edit mode: a system that is not previewed yet starts from the beginning with its seed; a paused or stopped one continues. The preview runs with the editor's frames and keeps running while the entity is unselected, until particles.stop with clear. Play mode: ParticleSystem.Play().

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..1024] |  |  | Entities with a ParticleSystem (default: the selection). |

Result:

```json
{
  "type": "object",
  "properties": {
    "mode": {
      "type": "string",
      "enum": [
        "edit",
        "play"
      ]
    },
    "systems": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "previewing": {
            "type": "boolean",
            "description": "Edit mode: the editor's preview simulates it."
          },
          "playing": {
            "type": "boolean"
          },
          "paused": {
            "type": "boolean"
          },
          "emitting": {
            "type": "boolean"
          },
          "alive": {
            "type": "boolean",
            "description": "Playing or particles left."
          },
          "time": {
            "type": "number",
            "description": "Seconds into the current cycle."
          },
          "particleCount": {
            "type": "integer"
          },
          "capacity": {
            "type": "integer",
            "description": "Particles the arrays hold without growing."
          },
          "seed": {
            "type": "integer",
            "description": "The seed the random stream starts from."
          },
          "bounds": {
            "type": "object",
            "description": "{min, max}: the particles' world bounds (when there are particles)."
          }
        },
        "required": [
          "entity",
          "previewing",
          "playing",
          "paused",
          "emitting",
          "alive",
          "time",
          "particleCount",
          "capacity",
          "seed"
        ],
        "additionalProperties": false
      }
    }
  },
  "required": [
    "mode",
    "systems"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AmbiguousReference`, `ComponentMissing`, `InvalidValue` (and `InvalidParams`).

Example — Preview the fire:

```json
{"entities":["Fire"]}
```

### particles.restart

**Restart particle systems.** Stops, clears and plays particle systems from their seed, then fast-forwards time seconds: the same call always gives the same particles.

Use it before view.screenshot to show an effect at a moment deterministically: {"time": 1.5, "paused": true} freezes it 1.5 s in. Edit mode drives the preview; play mode the running systems (ParticleSystem.Restart, Simulate and Pause).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..1024] |  |  | Entities with a ParticleSystem (default: the selection). |
| `time` | number [0..100000] |  | `0.0` | Seconds to fast-forward after restarting (ParticleSystem.Simulate: a prewarm first, then the last two lifetimes in 1/30 s steps, coarser for very large MaxParticles). |
| `paused` | boolean |  | `false` | Pause there. |

Result:

```json
{
  "type": "object",
  "properties": {
    "mode": {
      "type": "string",
      "enum": [
        "edit",
        "play"
      ]
    },
    "systems": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "previewing": {
            "type": "boolean",
            "description": "Edit mode: the editor's preview simulates it."
          },
          "playing": {
            "type": "boolean"
          },
          "paused": {
            "type": "boolean"
          },
          "emitting": {
            "type": "boolean"
          },
          "alive": {
            "type": "boolean",
            "description": "Playing or particles left."
          },
          "time": {
            "type": "number",
            "description": "Seconds into the current cycle."
          },
          "particleCount": {
            "type": "integer"
          },
          "capacity": {
            "type": "integer",
            "description": "Particles the arrays hold without growing."
          },
          "seed": {
            "type": "integer",
            "description": "The seed the random stream starts from."
          },
          "bounds": {
            "type": "object",
            "description": "{min, max}: the particles' world bounds (when there are particles)."
          }
        },
        "required": [
          "entity",
          "previewing",
          "playing",
          "paused",
          "emitting",
          "alive",
          "time",
          "particleCount",
          "capacity",
          "seed"
        ],
        "additionalProperties": false
      }
    }
  },
  "required": [
    "mode",
    "systems"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AmbiguousReference`, `ComponentMissing`, `InvalidValue` (and `InvalidParams`).

Example — Freeze an explosion half a second in:

```json
{"entities":["Explosion"],"time":0.5,"paused":true}
```

### particles.state

**Get particle system states.** Returns each particle system's playback state, time, particle count, capacity, seed and world bounds (edit-mode preview or play mode).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..1024] |  |  | Entities with a ParticleSystem (default: the selection). |

Result:

```json
{
  "type": "object",
  "properties": {
    "mode": {
      "type": "string",
      "enum": [
        "edit",
        "play"
      ]
    },
    "systems": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "previewing": {
            "type": "boolean",
            "description": "Edit mode: the editor's preview simulates it."
          },
          "playing": {
            "type": "boolean"
          },
          "paused": {
            "type": "boolean"
          },
          "emitting": {
            "type": "boolean"
          },
          "alive": {
            "type": "boolean",
            "description": "Playing or particles left."
          },
          "time": {
            "type": "number",
            "description": "Seconds into the current cycle."
          },
          "particleCount": {
            "type": "integer"
          },
          "capacity": {
            "type": "integer",
            "description": "Particles the arrays hold without growing."
          },
          "seed": {
            "type": "integer",
            "description": "The seed the random stream starts from."
          },
          "bounds": {
            "type": "object",
            "description": "{min, max}: the particles' world bounds (when there are particles)."
          }
        },
        "required": [
          "entity",
          "previewing",
          "playing",
          "paused",
          "emitting",
          "alive",
          "time",
          "particleCount",
          "capacity",
          "seed"
        ],
        "additionalProperties": false
      }
    }
  },
  "required": [
    "mode",
    "systems"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AmbiguousReference`, `ComponentMissing`, `InvalidValue` (and `InvalidParams`).

### particles.stop

**Stop particle systems.** Stops emitting; live particles finish their lives unless clear is true (which also ends an edit-mode preview of an unselected system).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..1024] |  |  | Entities with a ParticleSystem (default: the selection). |
| `clear` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "mode": {
      "type": "string",
      "enum": [
        "edit",
        "play"
      ]
    },
    "systems": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "previewing": {
            "type": "boolean",
            "description": "Edit mode: the editor's preview simulates it."
          },
          "playing": {
            "type": "boolean"
          },
          "paused": {
            "type": "boolean"
          },
          "emitting": {
            "type": "boolean"
          },
          "alive": {
            "type": "boolean",
            "description": "Playing or particles left."
          },
          "time": {
            "type": "number",
            "description": "Seconds into the current cycle."
          },
          "particleCount": {
            "type": "integer"
          },
          "capacity": {
            "type": "integer",
            "description": "Particles the arrays hold without growing."
          },
          "seed": {
            "type": "integer",
            "description": "The seed the random stream starts from."
          },
          "bounds": {
            "type": "object",
            "description": "{min, max}: the particles' world bounds (when there are particles)."
          }
        },
        "required": [
          "entity",
          "previewing",
          "playing",
          "paused",
          "emitting",
          "alive",
          "time",
          "particleCount",
          "capacity",
          "seed"
        ],
        "additionalProperties": false
      }
    }
  },
  "required": [
    "mode",
    "systems"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AmbiguousReference`, `ComponentMissing`, `InvalidValue` (and `InvalidParams`).

## play

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `play.pause` | Pauses (paused: true, default) or resumes play mode. | idempotent, nonTransactional, debuggerSafe | playOnly |
| `play.start` | Starts playing a copy of the scene (scripts and physics), or simulating (physics only); optionally paused. | nonTransactional | editOnly |
| `play.state` | Returns the play state, frame count, game time, fixed timestep and the number of scheduled input events. | readOnly, idempotent | any |
| `play.step` | Pauses, then runs exactly N frames of one fixed step each (deterministic), and returns the new state. | nonTransactional | playOnly |
| `play.stop` | Stops playing and returns to the edit scene, exactly as it was before play.start. | nonTransactional, debuggerSafe | playOnly |
| `play.wait` | Runs frames back to back (fixed step) until N frames, N seconds of game time, or a Lua condition is true. | nonTransactional | playOnly |

### play.pause

**Pause or resume.** Pauses (paused: true, default) or resumes play mode.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `paused` | boolean |  | `true` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "state": {
      "type": "string",
      "enum": [
        "edit",
        "playing",
        "paused",
        "simulating",
        "simulatingPaused"
      ]
    },
    "frame": {
      "type": "integer",
      "description": "Frames run since play.start."
    },
    "time": {
      "type": "number",
      "description": "Scaled game time in seconds."
    },
    "deltaTime": {
      "type": "number",
      "description": "Length of the last frame in seconds."
    },
    "fixedTimestep": {
      "type": "number"
    },
    "transient": {
      "type": "boolean"
    },
    "ended": {
      "$ref": "#/$defs/PlayEnd"
    },
    "stopping": {
      "type": "boolean",
      "description": "play.stop while the game was stopped in the Lua debugger: play ends as soon as the stopped scripts have ended (before the next command runs)."
    }
  },
  "required": [
    "state",
    "frame",
    "time",
    "deltaTime"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode` (and `InvalidParams`).

### play.start

**Enter play mode.** Starts playing a copy of the scene (scripts and physics), or simulating (physics only); optionally paused.

Edits made while playing change only the copy (results say `transient`); play.stop restores the edit scene exactly. For deterministic tests start paused and advance with play.step / play.wait / input.sequence. The headless editor runs fixed 1/60 s frames.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `mode` | "play" \| "simulate" |  | `"play"` |  |
| `paused` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "state": {
      "type": "string",
      "enum": [
        "edit",
        "playing",
        "paused",
        "simulating",
        "simulatingPaused"
      ]
    },
    "frame": {
      "type": "integer",
      "description": "Frames run since play.start."
    },
    "time": {
      "type": "number",
      "description": "Scaled game time in seconds."
    },
    "deltaTime": {
      "type": "number",
      "description": "Length of the last frame in seconds."
    },
    "fixedTimestep": {
      "type": "number"
    },
    "transient": {
      "type": "boolean"
    },
    "ended": {
      "$ref": "#/$defs/PlayEnd"
    },
    "stopping": {
      "type": "boolean",
      "description": "play.stop while the game was stopped in the Lua debugger: play ends as soon as the stopped scripts have ended (before the next command runs)."
    }
  },
  "required": [
    "state",
    "frame",
    "time",
    "deltaTime"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode` (and `InvalidParams`).

Example — Start paused for a scripted test:

```json
{"paused":true}
```

### play.state

**Play state.** Returns the play state, frame count, game time, fixed timestep and the number of scheduled input events.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "state": {
      "type": "string",
      "enum": [
        "edit",
        "playing",
        "paused",
        "simulating",
        "simulatingPaused"
      ]
    },
    "frame": {
      "type": "integer"
    },
    "time": {
      "type": "number"
    },
    "deltaTime": {
      "type": "number"
    },
    "fixedTimestep": {
      "type": "number"
    },
    "timeScale": {
      "type": "number"
    },
    "pendingInput": {
      "type": "integer"
    }
  },
  "required": [
    "state",
    "frame",
    "time",
    "deltaTime",
    "fixedTimestep",
    "timeScale",
    "pendingInput"
  ],
  "additionalProperties": false
}
```

### play.step

**Step frames.** Pauses, then runs exactly N frames of one fixed step each (deterministic), and returns the new state.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `frames` | integer [1..100000] |  | `1` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "state": {
      "type": "string",
      "enum": [
        "edit",
        "playing",
        "paused",
        "simulating",
        "simulatingPaused"
      ]
    },
    "frame": {
      "type": "integer",
      "description": "Frames run since play.start."
    },
    "time": {
      "type": "number",
      "description": "Scaled game time in seconds."
    },
    "deltaTime": {
      "type": "number",
      "description": "Length of the last frame in seconds."
    },
    "fixedTimestep": {
      "type": "number"
    },
    "transient": {
      "type": "boolean"
    },
    "ended": {
      "$ref": "#/$defs/PlayEnd"
    },
    "stopping": {
      "type": "boolean",
      "description": "play.stop while the game was stopped in the Lua debugger: play ends as soon as the stopped scripts have ended (before the next command runs)."
    }
  },
  "required": [
    "state",
    "frame",
    "time",
    "deltaTime"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode` (and `InvalidParams`).

Example — One second of game time:

```json
{"frames":60}
```

### play.stop

**Exit play mode.** Stops playing and returns to the edit scene, exactly as it was before play.start.

While the game is stopped in the Lua debugger the stopped scripts end first without running another line (no OnDisable or OnDestroy), and play stops as soon as they have unwound: the result says `stopping`.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "state": {
      "type": "string",
      "enum": [
        "edit",
        "playing",
        "paused",
        "simulating",
        "simulatingPaused"
      ]
    },
    "frame": {
      "type": "integer",
      "description": "Frames run since play.start."
    },
    "time": {
      "type": "number",
      "description": "Scaled game time in seconds."
    },
    "deltaTime": {
      "type": "number",
      "description": "Length of the last frame in seconds."
    },
    "fixedTimestep": {
      "type": "number"
    },
    "transient": {
      "type": "boolean"
    },
    "ended": {
      "$ref": "#/$defs/PlayEnd"
    },
    "stopping": {
      "type": "boolean",
      "description": "play.stop while the game was stopped in the Lua debugger: play ends as soon as the stopped scripts have ended (before the next command runs)."
    }
  },
  "required": [
    "state",
    "frame",
    "time",
    "deltaTime"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode` (and `InvalidParams`).

### play.wait

**Run until.** Runs frames back to back (fixed step) until N frames, N seconds of game time, or a Lua condition is true.

`until` is a Lua expression evaluated in the playing scene after each frame, e.g. `Scene.FindEntityByName("Ball").transform.position.y < 0`; its last value is returned. The editor stays paused afterwards when it was paused before. Stops early when play mode ends (`ended` says how: Application.Quit and its exit code). `timeoutSeconds` bounds the game time.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `frames` | integer [1..1000000] |  |  |  |
| `seconds` | number [0..3600] |  |  | Game time. |
| `until` | string [1..4096] |  |  |  |
| `timeoutSeconds` | number [0..3600] |  | `60` | Bounds `seconds` and `until` (game time); `frames` alone is not bounded by it. |

Result:

```json
{
  "type": "object",
  "properties": {
    "satisfied": {
      "type": "boolean"
    },
    "frames": {
      "type": "integer",
      "description": "Frames run by this call."
    },
    "time": {
      "type": "number",
      "description": "Game time at the end."
    },
    "value": {
      "description": "The last value of `until`."
    },
    "ended": {
      "$ref": "#/$defs/PlayEnd"
    }
  },
  "required": [
    "satisfied",
    "frames",
    "time"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode`, `LuaError`, `LuaTimeout`, `Unsupported` (and `InvalidParams`).

Example — Wait for the ball to fall below 0:

```json
{"until":"Scene.FindEntityByName(\"Ball\").transform.position.y < 0","timeoutSeconds":10}
```

## prefab

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `prefab.apply` | Writes a prefab instance (the whole subtree) back to its .prefab file and updates the prefab's other instances. | undoable, requiresProject | editOnly |
| `prefab.create` | Saves an entity and its descendants as a .prefab asset; by default the entity becomes an instance of it. | undoable, requiresProject | editOnly |
| `prefab.info` | Returns the prefab an entity belongs to, the instance root and what the instance has of its own. | readOnly, idempotent | any |
| `prefab.instantiate` | Creates entities from a prefab (linked instance) or a model (glTF: one entity per node with meshes and materials). | undoable | any |
| `prefab.revert` | Makes a prefab instance equal to its prefab again, keeping its parent, place, name, position and rotation. | undoable | any |
| `prefab.unpack` | Turns a prefab instance into plain entities (removes the prefab link). | undoable | any |

### prefab.apply

**Apply instance to prefab.** Writes a prefab instance (the whole subtree) back to its .prefab file and updates the prefab's other instances.

The prefab becomes a copy of the instance, except for the instance's own name, position and rotation. The other instances in the open scene follow at once, those in other scenes when they are opened or loaded; each keeps the values it has of its own (prefab.info lists them).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `instance` | EntityRef | yes |  | Any entity of the instance. |

Result:

```json
{
  "type": "object",
  "properties": {
    "prefab": {
      "$ref": "#/$defs/AssetInfo"
    },
    "updatedInstances": {
      "type": "integer",
      "description": "Other instances in the open scene that changed."
    }
  },
  "required": [
    "prefab",
    "updatedInstances"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `NotAllowed`, `IoError` (and `InvalidParams`).

### prefab.create

**Create a prefab.** Saves an entity and its descendants as a .prefab asset; by default the entity becomes an instance of it.

Instances of other prefabs among the descendants stay instances of those prefabs, inside the new one.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `path` | ProjectPath | yes |  | e.g. "Assets/Prefabs/Enemy.prefab" (the extension is added when missing). |
| `replaceWithInstance` | boolean |  | `true` | Link the scene entities to the new prefab. |
| `overwrite` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "prefab": {
      "$ref": "#/$defs/AssetInfo"
    },
    "instance": {
      "anyOf": [
        {
          "$ref": "#/$defs/EntityInfo"
        },
        {
          "type": "null"
        }
      ]
    }
  },
  "required": [
    "prefab",
    "instance"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AlreadyExists`, `PathOutsideProject`, `PathOutsideAssets`, `ProtectedPath`, `IoError` (and `InvalidParams`).

Example — Turn the enemy into a prefab:

```json
{"entity":"Enemy","path":"Assets/Prefabs/Enemy.prefab"}
```

### prefab.info

**Prefab instance information.** Returns the prefab an entity belongs to, the instance root and what the instance has of its own.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entity` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |

Result:

```json
{
  "type": "object",
  "properties": {
    "prefab": {
      "anyOf": [
        {
          "$ref": "#/$defs/AssetInfo"
        },
        {
          "type": "null"
        }
      ]
    },
    "root": {
      "$ref": "#/$defs/EntityInfo"
    },
    "sourceEntity": {
      "type": "string"
    },
    "modified": {
      "type": "boolean",
      "description": "The instance (except its root's name, position and rotation) differs from the prefab."
    },
    "overrides": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "path": {
            "type": "string"
          }
        },
        "required": [
          "entity",
          "path"
        ],
        "additionalProperties": false
      },
      "description": "Values that stay when the prefab changes: \"SphereCollider/Radius\", \"Script/Scripts/0/Properties/speed\"; \"+Light\" is a component the instance added, \"-Light\" one it removed, \"Relationship/Parent\" another parent."
    },
    "added": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      },
      "description": "Entities in the instance that are not the prefab's (of other prefabs' instances, the roots)."
    },
    "removed": {
      "type": "array",
      "items": {
        "type": "string"
      },
      "description": "Names of the prefab's entities the instance deleted."
    }
  },
  "required": [
    "prefab",
    "root",
    "sourceEntity",
    "modified",
    "overrides",
    "added",
    "removed"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `NotAllowed` (and `InvalidParams`).

### prefab.instantiate

**Instantiate a prefab or model.** Creates entities from a prefab (linked instance) or a model (glTF: one entity per node with meshes and materials).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `prefab` | AssetRef | yes |  | A .prefab asset or a model (.glb/.gltf). |
| `parent` | EntityRef |  |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `siblingIndex` | integer [0..] |  |  | The instance's place among its parent's children (or the roots); past the end: last. Default: last. |
| `name` | string [1..256] |  |  |  |
| `position` | Vec3 |  |  | [x, y, z] |
| `rotation` | Vec3 |  |  | Euler degrees. |
| `scale` | Vec3 |  |  | [x, y, z] |
| `select` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "string"
    },
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string"
    },
    "prefab": {
      "$ref": "#/$defs/AssetInfo"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "id",
    "name",
    "path",
    "prefab"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `EntityNotFound`, `ImportFailed` (and `InvalidParams`).

Example — Spawn an enemy:

```json
{"prefab":"Assets/Prefabs/Enemy.prefab","position":[4,0,0]}
```

### prefab.revert

**Revert instance.** Makes a prefab instance equal to its prefab again, keeping its parent, place, name, position and rotation.

The instance's entities keep their ids. Entities added to it are deleted; instances of other prefabs inside it are made again.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `instance` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |

Result:

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "string"
    },
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "id",
    "name",
    "path"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `NotAllowed`, `AssetNotFound` (and `InvalidParams`).

### prefab.unpack

**Unpack instance.** Turns a prefab instance into plain entities (removes the prefab link).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `instance` | EntityRef | yes |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |

Result:

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "string"
    },
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string"
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "id",
    "name",
    "path"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `NotAllowed` (and `InvalidParams`).

## profiler

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `profiler.capture` | Records a capture of N frames: steps N Play frames now (rendering the Game view, timing its GPU passes), or with live: true records the next N frames the editor runs. | nonTransactional | any |
| `profiler.clear` | Drops the recorded history and the capture (a capture in progress is cancelled); recording continues if it was on. | readOnly, idempotent | any |
| `profiler.getFrame` | Returns one recorded frame as trees: each thread's scopes (merged per scope under the same parent, with calls, total and self milliseconds), the GPU passes and the counters. | readOnly, idempotent | any |
| `profiler.getScripts` | Ranks the behaviour scripts by the time their callbacks, coroutines and messages took per frame: per script asset and per script on each entity, with each callback's share. | readOnly, idempotent | any |
| `profiler.getState` | Reports whether the profiler records, the history, the capture's progress, the GPU timing support and the last frame's CPU and GPU times. | readOnly, idempotent | any |
| `profiler.getSummary` | Summarizes recorded frames: the slowest scopes by self and total time (average, max, percentiles), the GPU passes, the counters, time per category and whether the CPU or the GPU bounds the frame. | readOnly, idempotent | any |
| `profiler.load` | Reads a capture file (profiler.save, Melaphyre-Runtime --profile) and makes it the profiler's capture: the Profiler panel, profiler.getSummary, getScripts and getFrame then analyse it. | readOnly | any |
| `profiler.save` | Writes the capture or the history to a file: the capture format (profiler.load reads it) or the Chrome trace event format (chrome://tracing, ui.perfetto.dev). | readOnly | any |
| `profiler.select` | What the Profiler panel shows: the history or the capture, the frame shown in detail and the tab. Selecting a frame stops recording, like clicking the graph. | readOnly, idempotent | any |
| `profiler.setOptions` | Changes what the profiler records without starting or stopping it: the editor's detail and the history's size. | readOnly, idempotent | any |
| `profiler.start` | Starts recording frames into the profiler's history (the most recent frames: CPU scopes per thread, GPU passes, counters), optionally with the editor's own scopes in detail. | readOnly, idempotent | any |
| `profiler.stop` | Stops recording; the history and any capture are kept for analysis. | readOnly, idempotent | any |

### profiler.capture

**Capture frames.** Records a capture of N frames: steps N Play frames now (rendering the Game view, timing its GPU passes), or with live: true records the next N frames the editor runs.

A stepped capture returns when its frames are recorded; a live one returns at once. Stepped captures need Play mode and pause it, like play.step: each frame runs one fixed step of 1/60 s and renders the Game view at its size, and the GPU finishes each frame before the next (no overlap between CPU and GPU), so the CPU and GPU times are each the frame's own. Live captures record what the editor really does (the GUI, both views, presenting), in edit mode too; in a headless editor they render nothing (use a stepped capture for GPU timings). Poll profiler.getState until capture.state is "complete", then read profiler.getSummary, profiler.getScripts or profiler.getFrame, or save it with profiler.save. A new capture replaces the previous one.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `frames` | integer [1..100000] |  | `120` | Frames to record (stepped captures: at most 10000). |
| `live` | boolean |  | `false` | Record the next frames as the editor runs them instead of stepping Play frames now. |
| `render` | boolean |  | `true` | Stepped captures: render the Game view every frame. |

Result:

```json
{
  "type": "object",
  "properties": {
    "recording": {
      "type": "boolean",
      "description": "Frames are being recorded into the history."
    },
    "editorDetail": {
      "type": "boolean",
      "description": "The editor's own scopes are recorded in detail (else collapsed around the game's)."
    },
    "historySize": {
      "type": "integer"
    },
    "historyFrames": {
      "type": "integer"
    },
    "capture": {
      "type": "object",
      "properties": {
        "state": {
          "type": "string",
          "enum": [
            "none",
            "capturing",
            "finishing",
            "complete"
          ],
          "description": "finishing: every frame is recorded, their GPU timings are still on their way."
        },
        "framesRequested": {
          "type": "integer"
        },
        "framesRecorded": {
          "type": "integer"
        },
        "frames": {
          "type": "integer",
          "description": "Frames of the complete (or loaded) capture."
        },
        "file": {
          "type": [
            "string",
            "null"
          ],
          "description": "The file it was loaded from or saved to."
        }
      },
      "required": [
        "state",
        "framesRequested",
        "framesRecorded",
        "frames",
        "file"
      ],
      "additionalProperties": false
    },
    "view": {
      "type": "object",
      "properties": {
        "source": {
          "type": "string",
          "enum": [
            "history",
            "capture"
          ]
        },
        "selectedFrame": {
          "type": [
            "integer",
            "null"
          ]
        },
        "tab": {
          "type": "string",
          "enum": [
            "hierarchy",
            "timeline",
            "gpu",
            "counters",
            "scripts"
          ],
          "description": "The Profiler panel's tab."
        }
      },
      "required": [
        "source",
        "selectedFrame",
        "tab"
      ],
      "additionalProperties": false
    },
    "gpu": {
      "type": "object",
      "properties": {
        "supported": {
          "type": "boolean"
        },
        "device": {
          "type": "string"
        },
        "reason": {
          "type": "string",
          "description": "Why GPU pass timings are not available."
        }
      },
      "required": [
        "supported",
        "device",
        "reason"
      ],
      "additionalProperties": false
    },
    "lastFrame": {
      "type": "object",
      "properties": {
        "cpuMs": {
          "type": [
            "number",
            "null"
          ]
        },
        "gpuMs": {
          "type": [
            "number",
            "null"
          ]
        }
      },
      "required": [
        "cpuMs",
        "gpuMs"
      ],
      "additionalProperties": false
    },
    "droppedScopes": {
      "type": "integer",
      "description": "Scopes not recorded since the profiler was reset (full buffers, deep nesting)."
    },
    "stepped": {
      "type": "object",
      "properties": {
        "frames": {
          "type": "integer"
        },
        "rendered": {
          "type": "boolean"
        },
        "renderError": {
          "type": [
            "string",
            "null"
          ]
        }
      },
      "required": [
        "frames",
        "rendered",
        "renderError"
      ],
      "additionalProperties": false
    },
    "summary": {
      "type": "object",
      "properties": {
        "cpuMs": {
          "type": "number"
        },
        "gpuMs": {
          "type": [
            "number",
            "null"
          ]
        },
        "bound": {
          "type": "string",
          "enum": [
            "cpu",
            "gpu",
            "balanced",
            "unknown"
          ]
        },
        "explanation": {
          "type": "string"
        }
      },
      "required": [
        "cpuMs",
        "gpuMs",
        "bound",
        "explanation"
      ],
      "additionalProperties": false,
      "description": "Stepped captures: the averages and the verdict (profiler.getSummary has the rest)."
    }
  },
  "required": [
    "recording",
    "editorDetail",
    "historySize",
    "historyFrames",
    "capture",
    "view",
    "gpu",
    "lastFrame",
    "droppedScopes"
  ],
  "additionalProperties": false
}
```

Errors: `WrongPlayMode`, `InvalidValue` (and `InvalidParams`).

Example — Capture two seconds of Play:

```json
{"frames":120}
```

Example — Capture the editor itself:

```json
{"frames":300,"live":true}
```

### profiler.clear

**Clear the profiler.** Drops the recorded history and the capture (a capture in progress is cancelled); recording continues if it was on.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "recording": {
      "type": "boolean",
      "description": "Frames are being recorded into the history."
    },
    "editorDetail": {
      "type": "boolean",
      "description": "The editor's own scopes are recorded in detail (else collapsed around the game's)."
    },
    "historySize": {
      "type": "integer"
    },
    "historyFrames": {
      "type": "integer"
    },
    "capture": {
      "type": "object",
      "properties": {
        "state": {
          "type": "string",
          "enum": [
            "none",
            "capturing",
            "finishing",
            "complete"
          ],
          "description": "finishing: every frame is recorded, their GPU timings are still on their way."
        },
        "framesRequested": {
          "type": "integer"
        },
        "framesRecorded": {
          "type": "integer"
        },
        "frames": {
          "type": "integer",
          "description": "Frames of the complete (or loaded) capture."
        },
        "file": {
          "type": [
            "string",
            "null"
          ],
          "description": "The file it was loaded from or saved to."
        }
      },
      "required": [
        "state",
        "framesRequested",
        "framesRecorded",
        "frames",
        "file"
      ],
      "additionalProperties": false
    },
    "view": {
      "type": "object",
      "properties": {
        "source": {
          "type": "string",
          "enum": [
            "history",
            "capture"
          ]
        },
        "selectedFrame": {
          "type": [
            "integer",
            "null"
          ]
        },
        "tab": {
          "type": "string",
          "enum": [
            "hierarchy",
            "timeline",
            "gpu",
            "counters",
            "scripts"
          ],
          "description": "The Profiler panel's tab."
        }
      },
      "required": [
        "source",
        "selectedFrame",
        "tab"
      ],
      "additionalProperties": false
    },
    "gpu": {
      "type": "object",
      "properties": {
        "supported": {
          "type": "boolean"
        },
        "device": {
          "type": "string"
        },
        "reason": {
          "type": "string",
          "description": "Why GPU pass timings are not available."
        }
      },
      "required": [
        "supported",
        "device",
        "reason"
      ],
      "additionalProperties": false
    },
    "lastFrame": {
      "type": "object",
      "properties": {
        "cpuMs": {
          "type": [
            "number",
            "null"
          ]
        },
        "gpuMs": {
          "type": [
            "number",
            "null"
          ]
        }
      },
      "required": [
        "cpuMs",
        "gpuMs"
      ],
      "additionalProperties": false
    },
    "droppedScopes": {
      "type": "integer",
      "description": "Scopes not recorded since the profiler was reset (full buffers, deep nesting)."
    }
  },
  "required": [
    "recording",
    "editorDetail",
    "historySize",
    "historyFrames",
    "capture",
    "view",
    "gpu",
    "lastFrame",
    "droppedScopes"
  ],
  "additionalProperties": false
}
```

### profiler.getFrame

**Profiler frame.** Returns one recorded frame as trees: each thread's scopes (merged per scope under the same parent, with calls, total and self milliseconds), the GPU passes and the counters.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `source` | "history" \| "capture" |  |  | Default: the capture when one is complete or loaded, else the history. |
| `frame` | integer [1..] |  |  | A frame index (as summaries report them). Default: the newest frame of the source. |
| `maxDepth` | integer [1..255] |  | `12` | Deeper scopes are left out (counted in hiddenChildren). |
| `minMs` | number [0..1000000] |  | `0.0` | Scopes shorter than this are left out. |

Result:

```json
{
  "type": "object",
  "properties": {
    "frame": {
      "type": "integer"
    },
    "cpuMs": {
      "type": "number"
    },
    "gpuMs": {
      "type": [
        "number",
        "null"
      ]
    },
    "gpuState": {
      "type": "string",
      "enum": [
        "None",
        "Pending",
        "Complete",
        "Unavailable"
      ]
    },
    "flags": {
      "type": "array",
      "items": {
        "type": "string",
        "enum": [
          "game",
          "nested",
          "truncated"
        ]
      }
    },
    "droppedScopes": {
      "type": "integer"
    },
    "threads": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "thread": {
            "type": "string"
          },
          "roots": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "name": {
                  "type": "string"
                },
                "category": {
                  "type": "string"
                },
                "script": {
                  "type": "string"
                },
                "marker": {
                  "type": "boolean"
                },
                "calls": {
                  "type": "integer"
                },
                "totalMs": {
                  "type": "number"
                },
                "selfMs": {
                  "type": "number"
                },
                "children": {
                  "type": "array",
                  "items": {
                    "type": "object"
                  },
                  "description": "The same shape, recursively."
                },
                "hiddenChildren": {
                  "type": "integer",
                  "description": "Children left out by maxDepth or minMs."
                }
              },
              "required": [
                "name",
                "category",
                "calls",
                "totalMs",
                "selfMs",
                "children"
              ],
              "additionalProperties": false
            }
          }
        },
        "required": [
          "thread",
          "roots"
        ],
        "additionalProperties": false
      }
    },
    "gpu": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "category": {
            "type": "string"
          },
          "script": {
            "type": "string"
          },
          "marker": {
            "type": "boolean"
          },
          "calls": {
            "type": "integer"
          },
          "totalMs": {
            "type": "number"
          },
          "selfMs": {
            "type": "number"
          },
          "children": {
            "type": "array",
            "items": {
              "type": "object"
            },
            "description": "The same shape, recursively."
          },
          "hiddenChildren": {
            "type": "integer",
            "description": "Children left out by maxDepth or minMs."
          }
        },
        "required": [
          "name",
          "category",
          "calls",
          "totalMs",
          "selfMs",
          "children"
        ],
        "additionalProperties": false
      }
    },
    "counters": {
      "type": "object",
      "additionalProperties": {
        "type": "number"
      }
    }
  },
  "required": [
    "frame",
    "cpuMs",
    "gpuMs",
    "gpuState",
    "flags",
    "droppedScopes",
    "threads",
    "gpu",
    "counters"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound` (and `InvalidParams`).

Example — The newest frame, two levels deep:

```json
{"maxDepth":2}
```

### profiler.getScripts

**Slowest scripts.** Ranks the behaviour scripts by the time their callbacks, coroutines and messages took per frame: per script asset and per script on each entity, with each callback's share.

A script's total counts the engine calls it made and scripts it called (SendMessage) but not itself twice. Entity names are the ones the entities had when the frames were recorded.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `source` | "history" \| "capture" |  |  | Default: the capture when one is complete or loaded, else the history. |
| `frames` | integer [1..100000] |  |  | Analyse only the source's last N frames. |
| `top` | integer [1..1000] |  | `20` | Entries kept in each list. |

Result:

```json
{
  "type": "object",
  "properties": {
    "source": {
      "type": "string",
      "enum": [
        "history",
        "capture"
      ]
    },
    "frames": {
      "type": "integer"
    },
    "scripts": {
      "type": "array",
      "items": {
        "type": "object"
      },
      "description": "{script, ms {avg, max, p95, ...}, selfAvgMs, calls, entities, callbacks [{callback, avgMs, calls}]}, slowest first."
    },
    "instances": {
      "type": "array",
      "items": {
        "type": "object"
      },
      "description": "The same per script and entity ({entity: {id, name}} instead of entities)."
    }
  },
  "required": [
    "source",
    "frames",
    "scripts",
    "instances"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound` (and `InvalidParams`).

### profiler.getState

**Profiler state.** Reports whether the profiler records, the history, the capture's progress, the GPU timing support and the last frame's CPU and GPU times.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "recording": {
      "type": "boolean",
      "description": "Frames are being recorded into the history."
    },
    "editorDetail": {
      "type": "boolean",
      "description": "The editor's own scopes are recorded in detail (else collapsed around the game's)."
    },
    "historySize": {
      "type": "integer"
    },
    "historyFrames": {
      "type": "integer"
    },
    "capture": {
      "type": "object",
      "properties": {
        "state": {
          "type": "string",
          "enum": [
            "none",
            "capturing",
            "finishing",
            "complete"
          ],
          "description": "finishing: every frame is recorded, their GPU timings are still on their way."
        },
        "framesRequested": {
          "type": "integer"
        },
        "framesRecorded": {
          "type": "integer"
        },
        "frames": {
          "type": "integer",
          "description": "Frames of the complete (or loaded) capture."
        },
        "file": {
          "type": [
            "string",
            "null"
          ],
          "description": "The file it was loaded from or saved to."
        }
      },
      "required": [
        "state",
        "framesRequested",
        "framesRecorded",
        "frames",
        "file"
      ],
      "additionalProperties": false
    },
    "view": {
      "type": "object",
      "properties": {
        "source": {
          "type": "string",
          "enum": [
            "history",
            "capture"
          ]
        },
        "selectedFrame": {
          "type": [
            "integer",
            "null"
          ]
        },
        "tab": {
          "type": "string",
          "enum": [
            "hierarchy",
            "timeline",
            "gpu",
            "counters",
            "scripts"
          ],
          "description": "The Profiler panel's tab."
        }
      },
      "required": [
        "source",
        "selectedFrame",
        "tab"
      ],
      "additionalProperties": false
    },
    "gpu": {
      "type": "object",
      "properties": {
        "supported": {
          "type": "boolean"
        },
        "device": {
          "type": "string"
        },
        "reason": {
          "type": "string",
          "description": "Why GPU pass timings are not available."
        }
      },
      "required": [
        "supported",
        "device",
        "reason"
      ],
      "additionalProperties": false
    },
    "lastFrame": {
      "type": "object",
      "properties": {
        "cpuMs": {
          "type": [
            "number",
            "null"
          ]
        },
        "gpuMs": {
          "type": [
            "number",
            "null"
          ]
        }
      },
      "required": [
        "cpuMs",
        "gpuMs"
      ],
      "additionalProperties": false
    },
    "droppedScopes": {
      "type": "integer",
      "description": "Scopes not recorded since the profiler was reset (full buffers, deep nesting)."
    }
  },
  "required": [
    "recording",
    "editorDetail",
    "historySize",
    "historyFrames",
    "capture",
    "view",
    "gpu",
    "lastFrame",
    "droppedScopes"
  ],
  "additionalProperties": false
}
```

### profiler.getSummary

**Profiler summary.** Summarizes recorded frames: the slowest scopes by self and total time (average, max, percentiles), the GPU passes, the counters, time per category and whether the CPU or the GPU bounds the frame.

Self time excludes a scope's children, total time includes them; both are milliseconds per frame over the analysed frames (0 in frames that did not run the scope). cpuBusyMs is the main thread's frame minus its Wait scopes (waiting for the GPU, presenting, the frame limiter); the verdict compares it with the GPU's time. GPU passes are paths from their view ("Editor Game View > Shadows > Cascade 0").

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `source` | "history" \| "capture" |  |  | Default: the capture when one is complete or loaded, else the history. |
| `frames` | integer [1..100000] |  |  | Analyse only the source's last N frames. |
| `top` | integer [1..1000] |  | `20` | Scopes listed in each ranking. |
| `thread` | "all" \| "main" |  | `"all"` | Rank the scopes of every thread, or of the main thread only. |

Result:

```json
{
  "type": "object",
  "properties": {
    "source": {
      "type": "string",
      "enum": [
        "history",
        "capture"
      ]
    },
    "frames": {
      "type": "integer"
    },
    "firstFrame": {
      "type": "integer"
    },
    "lastFrame": {
      "type": "integer"
    },
    "verdict": {
      "type": "object",
      "properties": {
        "bound": {
          "type": "string",
          "enum": [
            "cpu",
            "gpu",
            "balanced",
            "unknown"
          ]
        },
        "limited": {
          "type": "boolean",
          "description": "Frames are longer than both the CPU's and the GPU's work: VSync or a frame-rate cap."
        },
        "explanation": {
          "type": "string"
        }
      },
      "required": [
        "bound",
        "limited",
        "explanation"
      ],
      "additionalProperties": false
    },
    "cpuMs": {
      "type": "object",
      "properties": {
        "avg": {
          "type": "number"
        },
        "min": {
          "type": "number"
        },
        "max": {
          "type": "number"
        },
        "p50": {
          "type": "number"
        },
        "p95": {
          "type": "number"
        },
        "p99": {
          "type": "number"
        }
      },
      "required": [
        "avg",
        "min",
        "max",
        "p50",
        "p95",
        "p99"
      ],
      "additionalProperties": false,
      "description": "The main thread's frame."
    },
    "cpuBusyMs": {
      "type": "object",
      "properties": {
        "avg": {
          "type": "number"
        },
        "min": {
          "type": "number"
        },
        "max": {
          "type": "number"
        },
        "p50": {
          "type": "number"
        },
        "p95": {
          "type": "number"
        },
        "p99": {
          "type": "number"
        }
      },
      "required": [
        "avg",
        "min",
        "max",
        "p50",
        "p95",
        "p99"
      ],
      "additionalProperties": false,
      "description": "The main thread's frame minus its waits (GPU, present, frame limiter)."
    },
    "waitMs": {
      "type": "object",
      "properties": {
        "avg": {
          "type": "number"
        },
        "min": {
          "type": "number"
        },
        "max": {
          "type": "number"
        },
        "p50": {
          "type": "number"
        },
        "p95": {
          "type": "number"
        },
        "p99": {
          "type": "number"
        }
      },
      "required": [
        "avg",
        "min",
        "max",
        "p50",
        "p95",
        "p99"
      ],
      "additionalProperties": false,
      "description": "Per frame over the analysed frames (milliseconds or the counter's unit); nearest-rank percentiles."
    },
    "gpuMs": {
      "type": [
        "object",
        "null"
      ],
      "properties": {
        "avg": {
          "type": "number"
        },
        "min": {
          "type": "number"
        },
        "max": {
          "type": "number"
        },
        "p50": {
          "type": "number"
        },
        "p95": {
          "type": "number"
        },
        "p99": {
          "type": "number"
        }
      },
      "required": [
        "avg",
        "min",
        "max",
        "p50",
        "p95",
        "p99"
      ],
      "additionalProperties": false,
      "description": "The GPU's passes per frame; null without GPU timings (see gpu.reason)."
    },
    "gpuFrames": {
      "type": "integer"
    },
    "gpuPendingFrames": {
      "type": "integer"
    },
    "gpu": {
      "type": "object",
      "properties": {
        "supported": {
          "type": "boolean"
        },
        "device": {
          "type": "string"
        },
        "reason": {
          "type": "string"
        }
      },
      "required": [
        "supported",
        "device",
        "reason"
      ],
      "additionalProperties": false
    },
    "categoriesMs": {
      "type": "object",
      "additionalProperties": {
        "type": "number"
      },
      "description": "The main thread's self time per category, milliseconds per frame."
    },
    "slowestBySelf": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "category": {
            "type": "string"
          },
          "script": {
            "type": "string",
            "description": "Script callbacks: the script asset."
          },
          "marker": {
            "type": "boolean",
            "description": "A Profiler.BeginSample marker."
          },
          "selfMs": {
            "type": "object",
            "properties": {
              "avg": {
                "type": "number"
              },
              "min": {
                "type": "number"
              },
              "max": {
                "type": "number"
              },
              "p50": {
                "type": "number"
              },
              "p95": {
                "type": "number"
              },
              "p99": {
                "type": "number"
              }
            },
            "required": [
              "avg",
              "min",
              "max",
              "p50",
              "p95",
              "p99"
            ],
            "additionalProperties": false,
            "description": "Per frame over the analysed frames (milliseconds or the counter's unit); nearest-rank percentiles."
          },
          "totalMs": {
            "type": "object",
            "properties": {
              "avg": {
                "type": "number"
              },
              "min": {
                "type": "number"
              },
              "max": {
                "type": "number"
              },
              "p50": {
                "type": "number"
              },
              "p95": {
                "type": "number"
              },
              "p99": {
                "type": "number"
              }
            },
            "required": [
              "avg",
              "min",
              "max",
              "p50",
              "p95",
              "p99"
            ],
            "additionalProperties": false,
            "description": "Per frame over the analysed frames (milliseconds or the counter's unit); nearest-rank percentiles."
          },
          "calls": {
            "type": "integer"
          },
          "framesRun": {
            "type": "integer"
          }
        },
        "required": [
          "name",
          "category",
          "selfMs",
          "totalMs",
          "calls",
          "framesRun"
        ],
        "additionalProperties": false
      }
    },
    "slowestByTotal": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "category": {
            "type": "string"
          },
          "script": {
            "type": "string",
            "description": "Script callbacks: the script asset."
          },
          "marker": {
            "type": "boolean",
            "description": "A Profiler.BeginSample marker."
          },
          "selfMs": {
            "type": "object",
            "properties": {
              "avg": {
                "type": "number"
              },
              "min": {
                "type": "number"
              },
              "max": {
                "type": "number"
              },
              "p50": {
                "type": "number"
              },
              "p95": {
                "type": "number"
              },
              "p99": {
                "type": "number"
              }
            },
            "required": [
              "avg",
              "min",
              "max",
              "p50",
              "p95",
              "p99"
            ],
            "additionalProperties": false,
            "description": "Per frame over the analysed frames (milliseconds or the counter's unit); nearest-rank percentiles."
          },
          "totalMs": {
            "type": "object",
            "properties": {
              "avg": {
                "type": "number"
              },
              "min": {
                "type": "number"
              },
              "max": {
                "type": "number"
              },
              "p50": {
                "type": "number"
              },
              "p95": {
                "type": "number"
              },
              "p99": {
                "type": "number"
              }
            },
            "required": [
              "avg",
              "min",
              "max",
              "p50",
              "p95",
              "p99"
            ],
            "additionalProperties": false,
            "description": "Per frame over the analysed frames (milliseconds or the counter's unit); nearest-rank percentiles."
          },
          "calls": {
            "type": "integer"
          },
          "framesRun": {
            "type": "integer"
          }
        },
        "required": [
          "name",
          "category",
          "selfMs",
          "totalMs",
          "calls",
          "framesRun"
        ],
        "additionalProperties": false
      }
    },
    "gpuPasses": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "pass": {
            "type": "string",
            "description": "\"Editor Game View > Shadows > Cascade 0\""
          },
          "depth": {
            "type": "integer"
          },
          "category": {
            "type": "string"
          },
          "ms": {
            "type": "object",
            "properties": {
              "avg": {
                "type": "number"
              },
              "min": {
                "type": "number"
              },
              "max": {
                "type": "number"
              },
              "p50": {
                "type": "number"
              },
              "p95": {
                "type": "number"
              },
              "p99": {
                "type": "number"
              }
            },
            "required": [
              "avg",
              "min",
              "max",
              "p50",
              "p95",
              "p99"
            ],
            "additionalProperties": false,
            "description": "Per frame over the analysed frames (milliseconds or the counter's unit); nearest-rank percentiles."
          },
          "calls": {
            "type": "integer"
          }
        },
        "required": [
          "pass",
          "depth",
          "category",
          "ms",
          "calls"
        ],
        "additionalProperties": false
      }
    },
    "counters": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "name": {
            "type": "string"
          },
          "unit": {
            "type": "string",
            "enum": [
              "Count",
              "Bytes",
              "Milliseconds"
            ]
          },
          "value": {
            "type": "object",
            "properties": {
              "avg": {
                "type": "number"
              },
              "min": {
                "type": "number"
              },
              "max": {
                "type": "number"
              },
              "p50": {
                "type": "number"
              },
              "p95": {
                "type": "number"
              },
              "p99": {
                "type": "number"
              }
            },
            "required": [
              "avg",
              "min",
              "max",
              "p50",
              "p95",
              "p99"
            ],
            "additionalProperties": false,
            "description": "Per frame over the analysed frames (milliseconds or the counter's unit); nearest-rank percentiles."
          },
          "last": {
            "type": "number"
          }
        },
        "required": [
          "name",
          "unit",
          "value",
          "last"
        ],
        "additionalProperties": false
      }
    },
    "truncatedFrames": {
      "type": "integer"
    }
  },
  "required": [
    "source",
    "frames",
    "firstFrame",
    "lastFrame",
    "verdict",
    "cpuMs",
    "cpuBusyMs",
    "waitMs",
    "gpuMs",
    "gpuFrames",
    "gpuPendingFrames",
    "gpu",
    "categoriesMs",
    "slowestBySelf",
    "slowestByTotal",
    "gpuPasses",
    "counters",
    "truncatedFrames"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound` (and `InvalidParams`).

Example — The last capture:

```json
{}
```

Example — The last 60 frames of the history:

```json
{"source":"history","frames":60}
```

### profiler.load

**Load a capture.** Reads a capture file (profiler.save, Melaphyre-Runtime --profile) and makes it the profiler's capture: the Profiler panel, profiler.getSummary, getScripts and getFrame then analyse it.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `path` | string [1..] | yes |  | Absolute, or relative to the project. |

Result:

```json
{
  "type": "object",
  "properties": {
    "recording": {
      "type": "boolean",
      "description": "Frames are being recorded into the history."
    },
    "editorDetail": {
      "type": "boolean",
      "description": "The editor's own scopes are recorded in detail (else collapsed around the game's)."
    },
    "historySize": {
      "type": "integer"
    },
    "historyFrames": {
      "type": "integer"
    },
    "capture": {
      "type": "object",
      "properties": {
        "state": {
          "type": "string",
          "enum": [
            "none",
            "capturing",
            "finishing",
            "complete"
          ],
          "description": "finishing: every frame is recorded, their GPU timings are still on their way."
        },
        "framesRequested": {
          "type": "integer"
        },
        "framesRecorded": {
          "type": "integer"
        },
        "frames": {
          "type": "integer",
          "description": "Frames of the complete (or loaded) capture."
        },
        "file": {
          "type": [
            "string",
            "null"
          ],
          "description": "The file it was loaded from or saved to."
        }
      },
      "required": [
        "state",
        "framesRequested",
        "framesRecorded",
        "frames",
        "file"
      ],
      "additionalProperties": false
    },
    "view": {
      "type": "object",
      "properties": {
        "source": {
          "type": "string",
          "enum": [
            "history",
            "capture"
          ]
        },
        "selectedFrame": {
          "type": [
            "integer",
            "null"
          ]
        },
        "tab": {
          "type": "string",
          "enum": [
            "hierarchy",
            "timeline",
            "gpu",
            "counters",
            "scripts"
          ],
          "description": "The Profiler panel's tab."
        }
      },
      "required": [
        "source",
        "selectedFrame",
        "tab"
      ],
      "additionalProperties": false
    },
    "gpu": {
      "type": "object",
      "properties": {
        "supported": {
          "type": "boolean"
        },
        "device": {
          "type": "string"
        },
        "reason": {
          "type": "string",
          "description": "Why GPU pass timings are not available."
        }
      },
      "required": [
        "supported",
        "device",
        "reason"
      ],
      "additionalProperties": false
    },
    "lastFrame": {
      "type": "object",
      "properties": {
        "cpuMs": {
          "type": [
            "number",
            "null"
          ]
        },
        "gpuMs": {
          "type": [
            "number",
            "null"
          ]
        }
      },
      "required": [
        "cpuMs",
        "gpuMs"
      ],
      "additionalProperties": false
    },
    "droppedScopes": {
      "type": "integer",
      "description": "Scopes not recorded since the profiler was reset (full buffers, deep nesting)."
    },
    "application": {
      "type": "string"
    },
    "buildIdentity": {
      "type": "string"
    }
  },
  "required": [
    "recording",
    "editorDetail",
    "historySize",
    "historyFrames",
    "capture",
    "view",
    "gpu",
    "lastFrame",
    "droppedScopes"
  ],
  "additionalProperties": false
}
```

Errors: `InvalidFile`, `InvalidValue`, `PathOutsideProject`, `ProtectedPath` (and `InvalidParams`).

Example — Load a capture:

```json
{"path":"Captures/Run.mprof"}
```

### profiler.save

**Save a capture.** Writes the capture or the history to a file: the capture format (profiler.load reads it) or the Chrome trace event format (chrome://tracing, ui.perfetto.dev).

The capture format is JSON with PascalCase keys and a FileVersion (Docs/Design/Profiler.md §7), compressed with zstd when it is larger than 1 MiB; the reader tells by the content. Chrome traces lay the GPU passes end to end on a track of their own (the GPU reports durations, not start times).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `path` | string [1..] | yes |  | Absolute, or relative to the project ("Captures/Level1.mprof"). |
| `source` | "history" \| "capture" |  |  | Default: the capture when one is complete or loaded, else the history. |
| `format` | "capture" \| "chrome" |  | `"capture"` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "path": {
      "type": "string"
    },
    "bytes": {
      "type": "integer"
    },
    "frames": {
      "type": "integer"
    },
    "format": {
      "type": "string"
    },
    "compressed": {
      "type": "boolean"
    }
  },
  "required": [
    "path",
    "bytes",
    "frames",
    "format",
    "compressed"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `IoError`, `InvalidValue`, `PathOutsideProject`, `ProtectedPath` (and `InvalidParams`).

Example — Save the capture:

```json
{"path":"Captures/Run.mprof"}
```

Example — For chrome://tracing:

```json
{"path":"Captures/Run.json","format":"chrome"}
```

### profiler.select

**Select a profiler frame.** What the Profiler panel shows: the history or the capture, the frame shown in detail and the tab. Selecting a frame stops recording, like clicking the graph.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `source` | "history" \| "capture" |  |  |  |
| `frame` | integer [1..] \| null |  |  | A frame index of the source; null clears the selection. |
| `tab` | "hierarchy" \| "timeline" \| "gpu" \| "counters" \| "scripts" |  |  | The Profiler panel's tab. |

Result:

```json
{
  "type": "object",
  "properties": {
    "recording": {
      "type": "boolean",
      "description": "Frames are being recorded into the history."
    },
    "editorDetail": {
      "type": "boolean",
      "description": "The editor's own scopes are recorded in detail (else collapsed around the game's)."
    },
    "historySize": {
      "type": "integer"
    },
    "historyFrames": {
      "type": "integer"
    },
    "capture": {
      "type": "object",
      "properties": {
        "state": {
          "type": "string",
          "enum": [
            "none",
            "capturing",
            "finishing",
            "complete"
          ],
          "description": "finishing: every frame is recorded, their GPU timings are still on their way."
        },
        "framesRequested": {
          "type": "integer"
        },
        "framesRecorded": {
          "type": "integer"
        },
        "frames": {
          "type": "integer",
          "description": "Frames of the complete (or loaded) capture."
        },
        "file": {
          "type": [
            "string",
            "null"
          ],
          "description": "The file it was loaded from or saved to."
        }
      },
      "required": [
        "state",
        "framesRequested",
        "framesRecorded",
        "frames",
        "file"
      ],
      "additionalProperties": false
    },
    "view": {
      "type": "object",
      "properties": {
        "source": {
          "type": "string",
          "enum": [
            "history",
            "capture"
          ]
        },
        "selectedFrame": {
          "type": [
            "integer",
            "null"
          ]
        },
        "tab": {
          "type": "string",
          "enum": [
            "hierarchy",
            "timeline",
            "gpu",
            "counters",
            "scripts"
          ],
          "description": "The Profiler panel's tab."
        }
      },
      "required": [
        "source",
        "selectedFrame",
        "tab"
      ],
      "additionalProperties": false
    },
    "gpu": {
      "type": "object",
      "properties": {
        "supported": {
          "type": "boolean"
        },
        "device": {
          "type": "string"
        },
        "reason": {
          "type": "string",
          "description": "Why GPU pass timings are not available."
        }
      },
      "required": [
        "supported",
        "device",
        "reason"
      ],
      "additionalProperties": false
    },
    "lastFrame": {
      "type": "object",
      "properties": {
        "cpuMs": {
          "type": [
            "number",
            "null"
          ]
        },
        "gpuMs": {
          "type": [
            "number",
            "null"
          ]
        }
      },
      "required": [
        "cpuMs",
        "gpuMs"
      ],
      "additionalProperties": false
    },
    "droppedScopes": {
      "type": "integer",
      "description": "Scopes not recorded since the profiler was reset (full buffers, deep nesting)."
    }
  },
  "required": [
    "recording",
    "editorDetail",
    "historySize",
    "historyFrames",
    "capture",
    "view",
    "gpu",
    "lastFrame",
    "droppedScopes"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound` (and `InvalidParams`).

Example — Show the GPU passes of frame 1200:

```json
{"frame":1200,"tab":"gpu"}
```

### profiler.setOptions

**Set profiler options.** Changes what the profiler records without starting or stopping it: the editor's detail and the history's size.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `editor` | boolean |  |  | Record the editor's own scopes in detail. |
| `history` | integer [2..10000] |  |  | Frames kept in the history (the most recent are kept). |

Result:

```json
{
  "type": "object",
  "properties": {
    "recording": {
      "type": "boolean",
      "description": "Frames are being recorded into the history."
    },
    "editorDetail": {
      "type": "boolean",
      "description": "The editor's own scopes are recorded in detail (else collapsed around the game's)."
    },
    "historySize": {
      "type": "integer"
    },
    "historyFrames": {
      "type": "integer"
    },
    "capture": {
      "type": "object",
      "properties": {
        "state": {
          "type": "string",
          "enum": [
            "none",
            "capturing",
            "finishing",
            "complete"
          ],
          "description": "finishing: every frame is recorded, their GPU timings are still on their way."
        },
        "framesRequested": {
          "type": "integer"
        },
        "framesRecorded": {
          "type": "integer"
        },
        "frames": {
          "type": "integer",
          "description": "Frames of the complete (or loaded) capture."
        },
        "file": {
          "type": [
            "string",
            "null"
          ],
          "description": "The file it was loaded from or saved to."
        }
      },
      "required": [
        "state",
        "framesRequested",
        "framesRecorded",
        "frames",
        "file"
      ],
      "additionalProperties": false
    },
    "view": {
      "type": "object",
      "properties": {
        "source": {
          "type": "string",
          "enum": [
            "history",
            "capture"
          ]
        },
        "selectedFrame": {
          "type": [
            "integer",
            "null"
          ]
        },
        "tab": {
          "type": "string",
          "enum": [
            "hierarchy",
            "timeline",
            "gpu",
            "counters",
            "scripts"
          ],
          "description": "The Profiler panel's tab."
        }
      },
      "required": [
        "source",
        "selectedFrame",
        "tab"
      ],
      "additionalProperties": false
    },
    "gpu": {
      "type": "object",
      "properties": {
        "supported": {
          "type": "boolean"
        },
        "device": {
          "type": "string"
        },
        "reason": {
          "type": "string",
          "description": "Why GPU pass timings are not available."
        }
      },
      "required": [
        "supported",
        "device",
        "reason"
      ],
      "additionalProperties": false
    },
    "lastFrame": {
      "type": "object",
      "properties": {
        "cpuMs": {
          "type": [
            "number",
            "null"
          ]
        },
        "gpuMs": {
          "type": [
            "number",
            "null"
          ]
        }
      },
      "required": [
        "cpuMs",
        "gpuMs"
      ],
      "additionalProperties": false
    },
    "droppedScopes": {
      "type": "integer",
      "description": "Scopes not recorded since the profiler was reset (full buffers, deep nesting)."
    }
  },
  "required": [
    "recording",
    "editorDetail",
    "historySize",
    "historyFrames",
    "capture",
    "view",
    "gpu",
    "lastFrame",
    "droppedScopes"
  ],
  "additionalProperties": false
}
```

### profiler.start

**Start profiling.** Starts recording frames into the profiler's history (the most recent frames: CPU scopes per thread, GPU passes, counters), optionally with the editor's own scopes in detail.

Recording costs a little time per scope; the profiler.getState `recording` flag tells whether it is on. The history keeps the last `history` frames (default 300). Frames are recorded as the editor runs them: in a headless editor, only while Play mode runs (or requests arrive); use profiler.capture for a deterministic capture of Play frames.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `editor` | boolean |  |  | Record the editor's own scopes (panels, inspector, the command layer) in detail; otherwise they collapse into a few scopes around the game's. |
| `history` | integer [2..10000] |  |  | Frames kept in the history. |

Result:

```json
{
  "type": "object",
  "properties": {
    "recording": {
      "type": "boolean",
      "description": "Frames are being recorded into the history."
    },
    "editorDetail": {
      "type": "boolean",
      "description": "The editor's own scopes are recorded in detail (else collapsed around the game's)."
    },
    "historySize": {
      "type": "integer"
    },
    "historyFrames": {
      "type": "integer"
    },
    "capture": {
      "type": "object",
      "properties": {
        "state": {
          "type": "string",
          "enum": [
            "none",
            "capturing",
            "finishing",
            "complete"
          ],
          "description": "finishing: every frame is recorded, their GPU timings are still on their way."
        },
        "framesRequested": {
          "type": "integer"
        },
        "framesRecorded": {
          "type": "integer"
        },
        "frames": {
          "type": "integer",
          "description": "Frames of the complete (or loaded) capture."
        },
        "file": {
          "type": [
            "string",
            "null"
          ],
          "description": "The file it was loaded from or saved to."
        }
      },
      "required": [
        "state",
        "framesRequested",
        "framesRecorded",
        "frames",
        "file"
      ],
      "additionalProperties": false
    },
    "view": {
      "type": "object",
      "properties": {
        "source": {
          "type": "string",
          "enum": [
            "history",
            "capture"
          ]
        },
        "selectedFrame": {
          "type": [
            "integer",
            "null"
          ]
        },
        "tab": {
          "type": "string",
          "enum": [
            "hierarchy",
            "timeline",
            "gpu",
            "counters",
            "scripts"
          ],
          "description": "The Profiler panel's tab."
        }
      },
      "required": [
        "source",
        "selectedFrame",
        "tab"
      ],
      "additionalProperties": false
    },
    "gpu": {
      "type": "object",
      "properties": {
        "supported": {
          "type": "boolean"
        },
        "device": {
          "type": "string"
        },
        "reason": {
          "type": "string",
          "description": "Why GPU pass timings are not available."
        }
      },
      "required": [
        "supported",
        "device",
        "reason"
      ],
      "additionalProperties": false
    },
    "lastFrame": {
      "type": "object",
      "properties": {
        "cpuMs": {
          "type": [
            "number",
            "null"
          ]
        },
        "gpuMs": {
          "type": [
            "number",
            "null"
          ]
        }
      },
      "required": [
        "cpuMs",
        "gpuMs"
      ],
      "additionalProperties": false
    },
    "droppedScopes": {
      "type": "integer",
      "description": "Scopes not recorded since the profiler was reset (full buffers, deep nesting)."
    }
  },
  "required": [
    "recording",
    "editorDetail",
    "historySize",
    "historyFrames",
    "capture",
    "view",
    "gpu",
    "lastFrame",
    "droppedScopes"
  ],
  "additionalProperties": false
}
```

Example — Record the game:

```json
{}
```

Example — Profile the editor itself:

```json
{"editor":true}
```

### profiler.stop

**Stop profiling.** Stops recording; the history and any capture are kept for analysis.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "recording": {
      "type": "boolean",
      "description": "Frames are being recorded into the history."
    },
    "editorDetail": {
      "type": "boolean",
      "description": "The editor's own scopes are recorded in detail (else collapsed around the game's)."
    },
    "historySize": {
      "type": "integer"
    },
    "historyFrames": {
      "type": "integer"
    },
    "capture": {
      "type": "object",
      "properties": {
        "state": {
          "type": "string",
          "enum": [
            "none",
            "capturing",
            "finishing",
            "complete"
          ],
          "description": "finishing: every frame is recorded, their GPU timings are still on their way."
        },
        "framesRequested": {
          "type": "integer"
        },
        "framesRecorded": {
          "type": "integer"
        },
        "frames": {
          "type": "integer",
          "description": "Frames of the complete (or loaded) capture."
        },
        "file": {
          "type": [
            "string",
            "null"
          ],
          "description": "The file it was loaded from or saved to."
        }
      },
      "required": [
        "state",
        "framesRequested",
        "framesRecorded",
        "frames",
        "file"
      ],
      "additionalProperties": false
    },
    "view": {
      "type": "object",
      "properties": {
        "source": {
          "type": "string",
          "enum": [
            "history",
            "capture"
          ]
        },
        "selectedFrame": {
          "type": [
            "integer",
            "null"
          ]
        },
        "tab": {
          "type": "string",
          "enum": [
            "hierarchy",
            "timeline",
            "gpu",
            "counters",
            "scripts"
          ],
          "description": "The Profiler panel's tab."
        }
      },
      "required": [
        "source",
        "selectedFrame",
        "tab"
      ],
      "additionalProperties": false
    },
    "gpu": {
      "type": "object",
      "properties": {
        "supported": {
          "type": "boolean"
        },
        "device": {
          "type": "string"
        },
        "reason": {
          "type": "string",
          "description": "Why GPU pass timings are not available."
        }
      },
      "required": [
        "supported",
        "device",
        "reason"
      ],
      "additionalProperties": false
    },
    "lastFrame": {
      "type": "object",
      "properties": {
        "cpuMs": {
          "type": [
            "number",
            "null"
          ]
        },
        "gpuMs": {
          "type": [
            "number",
            "null"
          ]
        }
      },
      "required": [
        "cpuMs",
        "gpuMs"
      ],
      "additionalProperties": false
    },
    "droppedScopes": {
      "type": "integer",
      "description": "Scopes not recorded since the profiler was reset (full buffers, deep nesting)."
    }
  },
  "required": [
    "recording",
    "editorDetail",
    "historySize",
    "historyFrames",
    "capture",
    "view",
    "gpu",
    "lastFrame",
    "droppedScopes"
  ],
  "additionalProperties": false
}
```

## project

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `project.create` | Creates a project folder from a template and opens it. | nonTransactional | editOnly |
| `project.getSettings` | Returns the project settings (Project, Player, Physics, Scripting, Network, Input, Audio, Rendering, Assets, Tags) as stored in the .mproj file. | readOnly, idempotent, requiresProject | any |
| `project.info` | Returns the open project's name, folder, start scene, open scene, asset count and recovery files. | readOnly, idempotent, requiresProject | any |
| `project.open` | Opens a project (its folder or .mproj file) and its start scene. | nonTransactional | editOnly |
| `project.recover` | Lists, restores or discards the recovery files a forced quit left in Library/Recovery. | requiresProject, nonTransactional | editOnly |
| `project.refresh` | Rescans the Assets folder for files changed outside the editor and imports them. | idempotent, requiresProject | any |
| `project.save` | Saves the open scene (when it has a path) and the project settings file. | requiresProject, nonTransactional | editOnly |
| `project.setSettings` | Changes project settings with a JSON merge patch and saves the .mproj file. | undoable, idempotent, requiresProject | editOnly |

### project.create

**Create a project.** Creates a project folder from a template and opens it.

The folder must be new or empty. Templates: `3DStarter` (default) has `Assets/Scenes/Main.scene` with a camera, a directional light, a sky light and post-processing; `3DPlatformer` a small level to play, with scripts to build on (`PlatformerCharacter.lua` moves any character with a CharacterController); `Empty` has an empty main scene. Either way the main scene is the start scene and is opened. A `.gitignore` excludes `Library/`.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `path` | string [1..] | yes |  | Project folder: absolute, or relative to the editor's working directory. |
| `name` | string [1..128] |  |  | Project name. Default: the folder name. |
| `template` | "Empty" \| "3DStarter" \| "3DPlatformer" |  | `"3DStarter"` |  |
| `unsavedChanges` | "error" \| "save" \| "discard" |  | `"error"` | What to do when the open scene has unsaved changes: fail with UnsavedChanges (default), save them first, or discard them. |

Result:

```json
{
  "type": "object",
  "properties": {
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string",
      "description": "Absolute project folder, '/' separators."
    },
    "projectFile": {
      "type": "string"
    },
    "startScene": {
      "anyOf": [
        {
          "$ref": "#/$defs/AssetInfo"
        },
        {
          "type": "null"
        }
      ]
    },
    "openScene": {
      "$ref": "#/$defs/SceneInfo"
    },
    "assetCount": {
      "type": "integer",
      "description": "Registered source files."
    },
    "recovery": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "scene": {
            "type": "string"
          },
          "file": {
            "type": "string"
          },
          "savedAt": {
            "type": "string"
          }
        },
        "required": [
          "scene",
          "file",
          "savedAt"
        ],
        "additionalProperties": false
      },
      "description": "Unsaved scenes kept by a forced quit; see project.recover."
    }
  },
  "required": [
    "name",
    "path",
    "projectFile",
    "startScene",
    "openScene",
    "assetCount",
    "recovery"
  ],
  "additionalProperties": false
}
```

Errors: `AlreadyExists`, `IoError`, `UnsavedChanges` (and `InvalidParams`).

Example — A new 3D project:

```json
{"path":"C:/Games/Tetris","name":"Tetris"}
```

### project.getSettings

**Get project settings.** Returns the project settings (Project, Player, Physics, Scripting, Network, Input, Audio, Rendering, Assets, Tags) as stored in the .mproj file.

Keys are PascalCase like the file. `Player.HeadlessFrameRate` paces headless runs when no script sets `Application.targetFrameRate` (0 = unpaced). `Physics.Layers`: the 32 layer names ("" = unused); `Physics.IgnoredCollisions`: the layer pairs that do not collide. `Scripting` holds the limits of the game's Lua states: `MemoryLimitMB` per state, `InstructionBudget` per engine-to-Lua call, `DefinitionBudget` for a script file's top level (0 = unlimited; 0 for `DefinitionBudget` = the instruction budget). `Network` holds the defaults and limits of multiplayer sessions (Docs/Design/Networking.md §8.4); `BindAddress` is the IPv4 address servers listen on, times are in seconds and sizes in bytes. `Input` holds the input action maps (Docs/Design/InputActions.md): `{"Maps": [{"Name", "Enabled", "Actions": [{"Name", "Type": "Button"|"Value"|"Vector2", "Bindings": [{"Path": "Keyboard/Space"} or {"Composite": "Axis", "Negative", "Positive"} or {"Composite": "Vector2", "Up", "Down", "Left", "Right"}, optional "Modifier", "DeadZone", "Scale"]}]}]}`; the inputActions.* commands edit one action at a time. `Audio` holds the mixer's buses (Docs/Design/AudioMixer.md); the audio.* commands edit one bus at a time. `Rendering`: `Instancing`, `LODBias` (0.01 to 100), `MaximumLODLevel` (0 to 7). `Assets` holds what every imported texture follows: `TextureCompression` (None, Fast, Normal, High: textures whose own Compression is Project) and `MaxTextureSize` (a power of two, 32 to 16384).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `section` | "Project" \| "Player" \| "Physics" \| "Scripting" \| "Network" \| "Input" \| "Audio" \| "Rendering" \| "Assets" \| "Tags" |  |  | Only this section. |

Result:

```json
{
  "type": "object",
  "properties": {
    "settings": {
      "type": "object"
    }
  },
  "required": [
    "settings"
  ],
  "additionalProperties": false
}
```

### project.info

**Project information.** Returns the open project's name, folder, start scene, open scene, asset count and recovery files.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string",
      "description": "Absolute project folder, '/' separators."
    },
    "projectFile": {
      "type": "string"
    },
    "startScene": {
      "anyOf": [
        {
          "$ref": "#/$defs/AssetInfo"
        },
        {
          "type": "null"
        }
      ]
    },
    "openScene": {
      "$ref": "#/$defs/SceneInfo"
    },
    "assetCount": {
      "type": "integer",
      "description": "Registered source files."
    },
    "recovery": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "scene": {
            "type": "string"
          },
          "file": {
            "type": "string"
          },
          "savedAt": {
            "type": "string"
          }
        },
        "required": [
          "scene",
          "file",
          "savedAt"
        ],
        "additionalProperties": false
      },
      "description": "Unsaved scenes kept by a forced quit; see project.recover."
    }
  },
  "required": [
    "name",
    "path",
    "projectFile",
    "startScene",
    "openScene",
    "assetCount",
    "recovery"
  ],
  "additionalProperties": false
}
```

Errors: `NoProject` (and `InvalidParams`).

### project.open

**Open a project.** Opens a project (its folder or .mproj file) and its start scene.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `path` | string [1..] | yes |  | Project folder or .mproj file: absolute, or relative to the editor's working directory. |
| `unsavedChanges` | "error" \| "save" \| "discard" |  | `"error"` | What to do when the open scene has unsaved changes: fail with UnsavedChanges (default), save them first, or discard them. |

Result:

```json
{
  "type": "object",
  "properties": {
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string",
      "description": "Absolute project folder, '/' separators."
    },
    "projectFile": {
      "type": "string"
    },
    "startScene": {
      "anyOf": [
        {
          "$ref": "#/$defs/AssetInfo"
        },
        {
          "type": "null"
        }
      ]
    },
    "openScene": {
      "$ref": "#/$defs/SceneInfo"
    },
    "assetCount": {
      "type": "integer",
      "description": "Registered source files."
    },
    "recovery": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "scene": {
            "type": "string"
          },
          "file": {
            "type": "string"
          },
          "savedAt": {
            "type": "string"
          }
        },
        "required": [
          "scene",
          "file",
          "savedAt"
        ],
        "additionalProperties": false
      },
      "description": "Unsaved scenes kept by a forced quit; see project.recover."
    }
  },
  "required": [
    "name",
    "path",
    "projectFile",
    "startScene",
    "openScene",
    "assetCount",
    "recovery"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `InvalidFile`, `UnsavedChanges` (and `InvalidParams`).

### project.recover

**Recover unsaved scenes.** Lists, restores or discards the recovery files a forced quit left in Library/Recovery.

`restore` opens the recovered scene as the edit scene (unsaved; save it with scene.save). `scene` selects one file by its scene path ("" for an untitled scene); default: the newest.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `action` | "list" \| "restore" \| "discard" | yes |  |  |
| `scene` | string |  |  | Scene path of the recovery file to restore or discard. |
| `unsavedChanges` | "error" \| "save" \| "discard" |  | `"error"` | What to do when the open scene has unsaved changes: fail with UnsavedChanges (default), save them first, or discard them. |

Result:

```json
{
  "type": "object",
  "properties": {
    "recovery": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "scene": {
            "type": "string"
          },
          "file": {
            "type": "string"
          },
          "savedAt": {
            "type": "string"
          }
        },
        "required": [
          "scene",
          "file",
          "savedAt"
        ],
        "additionalProperties": false
      }
    },
    "restored": {
      "type": [
        "string",
        "null"
      ]
    }
  },
  "required": [
    "recovery",
    "restored"
  ],
  "additionalProperties": false
}
```

Errors: `NotFound`, `InvalidFile` (and `InvalidParams`).

### project.refresh

**Refresh assets.** Rescans the Assets folder for files changed outside the editor and imports them.

The editor also watches the folder; call this after copying many files in so the next commands see them at once.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "registered": {
      "type": "integer"
    },
    "createdMetas": {
      "type": "integer"
    },
    "skipped": {
      "type": "integer",
      "description": "Files no importer handles."
    },
    "failed": {
      "type": "integer"
    }
  },
  "required": [
    "registered",
    "createdMetas",
    "skipped",
    "failed"
  ],
  "additionalProperties": false
}
```

Errors: `Unsupported` (and `InvalidParams`).

### project.save

**Save the project.** Saves the open scene (when it has a path) and the project settings file.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "scenes": {
      "type": "array",
      "items": {
        "type": "string"
      }
    },
    "projectFile": {
      "type": "string"
    }
  },
  "required": [
    "scenes",
    "projectFile"
  ],
  "additionalProperties": false
}
```

Errors: `IoError`, `InvalidValue` (and `InvalidParams`).

### project.setSettings

**Change project settings.** Changes project settings with a JSON merge patch and saves the .mproj file.

RFC 7386 merge patch: objects merge, arrays replace, null removes (and so restores the default where one exists). Example: `{"Project": {"Version": "1.2.0"}, "Player": {"Width": 800, "Height": 600}, "Physics": {"Gravity": [0, -20, 0]}, "Tags": ["Untagged", "Player", "Enemy"]}`. `Project.AssetDirectory` is read-only. `Scripting` limits apply to Lua states created afterwards (the next Play); `Rendering` applies at once; `Assets` imports the textures it affects again.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `settings` | object | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "settings": {
      "type": "object"
    }
  },
  "required": [
    "settings"
  ],
  "additionalProperties": false
}
```

Errors: `FieldNotFound`, `InvalidValue`, `ReadOnly`, `IoError` (and `InvalidParams`).

Example — A 800x600 window and stronger gravity:

```json
{"settings":{"Player":{"Width":800,"Height":600},"Physics":{"Gravity":[0,-20,0]}}}
```

## scene

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `scene.get` | Returns the entity hierarchy (or a subtree) with component names or full component values. | readOnly, idempotent | any |
| `scene.info` | Returns the open scene's name, path, dirty state and entity counts. | readOnly, idempotent | any |
| `scene.list` | Lists the project's scene assets. | readOnly, idempotent, requiresProject | any |
| `scene.new` | Replaces the open scene with a new, unsaved one (Basic: camera, light, sky, post-processing). | nonTransactional | editOnly |
| `scene.open` | Opens a scene asset as the edit scene. | requiresProject, nonTransactional | editOnly |
| `scene.save` | Saves the open scene to its file, or to `path` (Save As, required for a new scene). | requiresProject | editOnly |

### scene.get

**Scene hierarchy.** Returns the entity hierarchy (or a subtree) with component names or full component values.

`components`: "names" (default), "values" (every field, as component.get) or "none". `depth` limits the levels below the roots (-1: all); deeper children are counted in `childCount`. Large scenes: lower `limit` or use entity.find.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `root` | EntityRef |  |  | Only this entity and its descendants. |
| `depth` | integer [-1..64] |  | `-1` | Levels below the roots (-1: all, up to 64; deeper children are counted in childCount). |
| `components` | "none" \| "names" \| "values" |  | `"names"` |  |
| `limit` | integer [1..100000] |  | `2000` | Maximum entities returned. |

Result:

```json
{
  "type": "object",
  "properties": {
    "scene": {
      "$ref": "#/$defs/SceneInfo"
    },
    "entities": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "id": {
            "type": "string"
          },
          "name": {
            "type": "string"
          },
          "path": {
            "type": "string"
          },
          "active": {
            "type": "boolean"
          },
          "components": {
            "anyOf": [
              {
                "type": "array",
                "items": {
                  "type": "string"
                }
              },
              {
                "type": "object"
              }
            ],
            "description": "Names, or { Component: { Field: value } } with components: \"values\"."
          },
          "childCount": {
            "type": "integer",
            "description": "Children not listed because of depth."
          },
          "children": {
            "type": "array",
            "items": {
              "type": "object"
            },
            "description": "EntityNode[]"
          }
        },
        "required": [
          "id",
          "name",
          "path",
          "active",
          "children"
        ],
        "additionalProperties": false
      }
    },
    "count": {
      "type": "integer"
    },
    "truncated": {
      "type": "boolean"
    }
  },
  "required": [
    "scene",
    "entities",
    "count",
    "truncated"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound` (and `InvalidParams`).

### scene.info

**Scene information.** Returns the open scene's name, path, dirty state and entity counts.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string",
      "description": "Project-relative path of the scene file; \"\" while it was never saved."
    },
    "asset": {
      "anyOf": [
        {
          "$ref": "#/$defs/AssetInfo"
        },
        {
          "type": "null"
        }
      ]
    },
    "dirty": {
      "type": "boolean",
      "description": "Unsaved changes."
    },
    "runtime": {
      "type": "boolean",
      "description": "True while playing: commands act on the play-mode copy."
    },
    "entityCount": {
      "type": "integer"
    },
    "rootCount": {
      "type": "integer"
    }
  },
  "required": [
    "name",
    "path",
    "asset",
    "dirty",
    "runtime",
    "entityCount",
    "rootCount"
  ],
  "additionalProperties": false
}
```

### scene.list

**List scenes.** Lists the project's scene assets.

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "scenes": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/AssetInfo"
      }
    },
    "open": {
      "type": "string"
    },
    "start": {
      "type": "string"
    }
  },
  "required": [
    "scenes",
    "open",
    "start"
  ],
  "additionalProperties": false
}
```

### scene.new

**New scene.** Replaces the open scene with a new, unsaved one (Basic: camera, light, sky, post-processing).

Clears the undo history. Save it with scene.save {"path": ...}.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `template` | "Basic" \| "Empty" |  | `"Basic"` |  |
| `unsavedChanges` | "error" \| "save" \| "discard" |  | `"error"` | What to do when the open scene has unsaved changes: fail with UnsavedChanges (default), save them first, or discard them. |

Result:

```json
{
  "type": "object",
  "properties": {
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string",
      "description": "Project-relative path of the scene file; \"\" while it was never saved."
    },
    "asset": {
      "anyOf": [
        {
          "$ref": "#/$defs/AssetInfo"
        },
        {
          "type": "null"
        }
      ]
    },
    "dirty": {
      "type": "boolean",
      "description": "Unsaved changes."
    },
    "runtime": {
      "type": "boolean",
      "description": "True while playing: commands act on the play-mode copy."
    },
    "entityCount": {
      "type": "integer"
    },
    "rootCount": {
      "type": "integer"
    }
  },
  "required": [
    "name",
    "path",
    "asset",
    "dirty",
    "runtime",
    "entityCount",
    "rootCount"
  ],
  "additionalProperties": false
}
```

Errors: `UnsavedChanges` (and `InvalidParams`).

### scene.open

**Open a scene.** Opens a scene asset as the edit scene.

Clears the undo history.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `scene` | AssetRef | yes |  | The scene, e.g. "Assets/Scenes/Level1.scene". |
| `unsavedChanges` | "error" \| "save" \| "discard" |  | `"error"` | What to do when the open scene has unsaved changes: fail with UnsavedChanges (default), save them first, or discard them. |

Result:

```json
{
  "type": "object",
  "properties": {
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string",
      "description": "Project-relative path of the scene file; \"\" while it was never saved."
    },
    "asset": {
      "anyOf": [
        {
          "$ref": "#/$defs/AssetInfo"
        },
        {
          "type": "null"
        }
      ]
    },
    "dirty": {
      "type": "boolean",
      "description": "Unsaved changes."
    },
    "runtime": {
      "type": "boolean",
      "description": "True while playing: commands act on the play-mode copy."
    },
    "entityCount": {
      "type": "integer"
    },
    "rootCount": {
      "type": "integer"
    }
  },
  "required": [
    "name",
    "path",
    "asset",
    "dirty",
    "runtime",
    "entityCount",
    "rootCount"
  ],
  "additionalProperties": false
}
```

Errors: `AssetNotFound`, `TypeMismatch`, `InvalidFile`, `UnsavedChanges` (and `InvalidParams`).

### scene.save

**Save the scene.** Saves the open scene to its file, or to `path` (Save As, required for a new scene).

The path is project-relative inside Assets (".scene" is appended when missing). With `overwrite: false` an existing different file is not replaced. Nothing is saved automatically: call this after changes you want to keep.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `path` | ProjectPath |  |  | Save As target, e.g. "Assets/Scenes/Main.scene". |
| `overwrite` | boolean |  | `true` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "asset": {
      "$ref": "#/$defs/AssetInfo"
    }
  },
  "required": [
    "asset"
  ],
  "additionalProperties": false
}
```

Errors: `AlreadyExists`, `PathOutsideProject`, `PathOutsideAssets`, `ProtectedPath`, `IoError`, `InvalidValue` (and `InvalidParams`).

Example — Save a new scene:

```json
{"path":"Assets/Scenes/Main.scene"}
```

## ui

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `ui.create` | Creates a standard UI element (Canvas, Panel, Image, Text, Button, Toggle, Slider, ScrollView) with its children, styled with the built-in sprites. | undoable | any |
| `ui.layout` | Lays out the scene's canvases at the Game view's resolution (or a given size) and returns each canvas's scale and each element's screen rectangle. | readOnly, idempotent | any |
| `ui.setAnchors` | Changes the anchors and/or pivot of UI elements, keeping their rects where they are, or applies one of Unity's anchor presets. | undoable, idempotent | any |
| `ui.setRect` | Moves and sizes UI elements with the Inspector's values: position, width and height, or the distances of the edges from the anchors. | undoable, idempotent | any |

### ui.create

**Create a UI element.** Creates a standard UI element (Canvas, Panel, Image, Text, Button, Toggle, Slider, ScrollView) with its children, styled with the built-in sprites.

A Canvas fills the screen (1920 x 1080 reference resolution, scaled with the screen). Other elements go under `parent`, a canvas or a UI element (an entity with a RectTransform); without one, under the scene's first canvas, which is created when there is none (returned as `canvas`). Change the result with component.set and ui.setAnchors / ui.setRect.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `kind` | "Canvas" \| "Panel" \| "Image" \| "Text" \| "Button" \| "Toggle" \| "Slider" \| "ScrollView" | yes |  |  |
| `parent` | EntityRef |  |  | Entity id as a decimal string (e.g. "1795385630925148461"), an absolute hierarchy path ("/Level/Player") or a unique entity name. |
| `name` | string [1..256] |  |  | Default: the kind's name. |
| `text` | string [..65536] |  |  | Text, Button, Toggle: the label; "" for a Button or Toggle without one. |
| `sprite` | AssetRef |  |  | Image, Button, Panel: a Sprite asset (its borders are kept on Buttons and Panels). |
| `texture` | AssetRef |  |  | Image, Button, Panel: a whole Texture2D, instead of a sprite. |
| `minValue` | number |  | `0` | Slider. |
| `maxValue` | number |  | `1` | Slider. |
| `value` | number |  |  | Slider: default minValue (clamped to the range). |
| `isOn` | boolean |  | `true` | Toggle. |
| `sortOrder` | integer [-2147483648..2147483647] |  | `0` | Canvas: higher draws on top. |
| `select` | boolean |  | `false` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "string"
    },
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string"
    },
    "canvas": {
      "$ref": "#/$defs/EntityInfo",
      "description": "The canvas made for the element, when the scene had none."
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "id",
    "name",
    "path"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `AssetNotFound`, `TypeMismatch`, `InvalidValue` (and `InvalidParams`).

Example — A Play button in the scene's canvas:

```json
{"kind":"Button","text":"Play","select":true}
```

Example — An icon button without a label:

```json
{"kind":"Button","text":"","texture":"Assets/UI/Pause.png"}
```

Example — A volume slider in a panel:

```json
{"kind":"Slider","parent":"/Canvas/Menu","name":"Volume","minValue":0,"maxValue":1,"value":0.8}
```

### ui.layout

**Get the UI layout.** Lays out the scene's canvases at the Game view's resolution (or a given size) and returns each canvas's scale and each element's screen rectangle.

Rectangles are [x, y, width, height] in screen pixels from the top-left (the bounding box of rotated elements). `visible` is false for elements clipped away by their masks. Inactive canvases and entities are not laid out.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] |  |  | Default: every element. |
| `width` | integer [1..16384] |  |  | Default: the Game view's width. |
| `height` | integer [1..16384] |  |  | Default: the Game view's height. |

Result:

```json
{
  "type": "object",
  "properties": {
    "screen": {
      "$ref": "#/$defs/Vec2"
    },
    "canvases": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "sortOrder": {
            "type": "integer"
          },
          "scaleFactor": {
            "type": "number"
          },
          "size": {
            "$ref": "#/$defs/Vec2"
          }
        },
        "required": [
          "entity",
          "sortOrder",
          "scaleFactor",
          "size"
        ],
        "additionalProperties": false
      }
    },
    "elements": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "rect": {
            "type": "array",
            "items": {
              "type": "number"
            },
            "minItems": 4,
            "maxItems": 4
          },
          "visible": {
            "type": "boolean"
          },
          "drivenByLayoutGroup": {
            "type": "boolean"
          }
        },
        "required": [
          "entity",
          "rect",
          "visible",
          "drivenByLayoutGroup"
        ],
        "additionalProperties": false
      }
    },
    "missing": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      },
      "description": "Requested entities that are not part of an active canvas."
    }
  },
  "required": [
    "screen",
    "canvases",
    "elements"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound` (and `InvalidParams`).

Example — Check a menu at 4K:

```json
{"width":3840,"height":2160}
```

### ui.setAnchors

**Set UI anchors and pivots.** Changes the anchors and/or pivot of UI elements, keeping their rects where they are, or applies one of Unity's anchor presets.

Presets: TopLeft ... BottomRight, the Stretch rows and columns and StretchAll (the Inspector's anchor grid). With a preset, `setPivot` also moves the pivot to the preset's point (Shift in the Inspector) and `setPosition` moves the element onto the anchors, stretched axes filling the parent (Alt). Otherwise `anchorMin`, `anchorMax` and `pivot` (fractions of the parent's rect, y down: [0, 0] is the top-left) are set; `axis` limits them to x (0) or y (1). `keepRect: false` sets them as they are. Rects are kept at the Game view's resolution.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..1000] | yes |  |  |
| `preset` | string (16 names) |  |  |  |
| `setPivot` | boolean |  | `false` |  |
| `setPosition` | boolean |  | `false` |  |
| `anchorMin` | Vec2 |  |  | [x, y] |
| `anchorMax` | Vec2 |  |  | [x, y] |
| `pivot` | Vec2 |  |  | [x, y] |
| `axis` | integer [0..1] |  |  | Only this axis of anchorMin, anchorMax and pivot. |
| `keepRect` | boolean |  | `true` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "rects": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "anchorMin": {
            "$ref": "#/$defs/Vec2"
          },
          "anchorMax": {
            "$ref": "#/$defs/Vec2"
          },
          "pivot": {
            "$ref": "#/$defs/Vec2"
          },
          "anchoredPosition": {
            "$ref": "#/$defs/Vec2"
          },
          "sizeDelta": {
            "$ref": "#/$defs/Vec2"
          }
        },
        "required": [
          "entity",
          "anchorMin",
          "anchorMax",
          "pivot",
          "anchoredPosition",
          "sizeDelta"
        ],
        "additionalProperties": false
      }
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "rects"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentMissing`, `InvalidValue` (and `InvalidParams`).

Example — Pin a health bar to the top-left corner:

```json
{"entities":["Health Bar"],"preset":"TopLeft","setPivot":true,"setPosition":true}
```

Example — Stretch a panel across the bottom:

```json
{"entities":["/Canvas/Bar"],"anchorMin":[0,1],"anchorMax":[1,1]}
```

### ui.setRect

**Set UI positions, sizes and edges.** Moves and sizes UI elements with the Inspector's values: position, width and height, or the distances of the edges from the anchors.

`x`/`y` set AnchoredPosition (the pivot's offset from the anchors, y down). `width`/`height` set the rect's size, growing about the pivot (on a stretched axis the size at the Game view's resolution). `left`, `top`, `right` and `bottom` move one edge to that distance from its anchor (positive inwards), as the Inspector shows for stretched axes. Applied in this order.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..1000] | yes |  |  |
| `x` | number |  |  |  |
| `y` | number |  |  |  |
| `width` | number |  |  |  |
| `height` | number |  |  |  |
| `left` | number |  |  |  |
| `top` | number |  |  |  |
| `right` | number |  |  |  |
| `bottom` | number |  |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "rects": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "entity": {
            "$ref": "#/$defs/EntityInfo"
          },
          "anchorMin": {
            "$ref": "#/$defs/Vec2"
          },
          "anchorMax": {
            "$ref": "#/$defs/Vec2"
          },
          "pivot": {
            "$ref": "#/$defs/Vec2"
          },
          "anchoredPosition": {
            "$ref": "#/$defs/Vec2"
          },
          "sizeDelta": {
            "$ref": "#/$defs/Vec2"
          }
        },
        "required": [
          "entity",
          "anchorMin",
          "anchorMax",
          "pivot",
          "anchoredPosition",
          "sizeDelta"
        ],
        "additionalProperties": false
      }
    },
    "transient": {
      "type": "boolean"
    }
  },
  "required": [
    "rects"
  ],
  "additionalProperties": false
}
```

Errors: `EntityNotFound`, `ComponentMissing`, `InvalidValue` (and `InvalidParams`).

Example — A 400 x 80 button 120 units below its anchor:

```json
{"entities":["Play Button"],"y":120,"width":400,"height":80}
```

Example — Inset a stretched panel by 24 units:

```json
{"entities":["/Canvas/Panel"],"left":24,"top":24,"right":24,"bottom":24}
```

## view

| Command | Summary | Flags | Mode |
|---|---|---|---|
| `view.frame` | Moves the Scene view's camera so the entities (default: the selection) and their children fill the view, like F in the Scene view. | idempotent, requiresViewport, debuggerSafe | any |
| `view.getCamera` | Returns the Scene view's editor camera (position, rotation, pivot, distance, projection). | readOnly, idempotent, requiresViewport | any |
| `view.getStats` | Renders the Scene or Game view at its current size and returns that frame's statistics: draw calls, instanced batches and their instances, triangles and visible objects. | readOnly, requiresViewport | any |
| `view.pick` | Returns the entity drawn at a pixel of the Scene or Game view (at the view's current size, from the top left) and its material slot there; null for none. | readOnly, requiresViewport | any |
| `view.screenshot` | Renders the Game view (the primary camera) or the Scene view (the editor camera) to a PNG; returns it and/or writes it to a file. | readOnly, requiresViewport | any |
| `view.setCamera` | Moves the Scene view's editor camera; `lookAt` turns it towards a point. | idempotent, requiresViewport, debuggerSafe | any |
| `view.setGameResolution` | Sets the Game view's aspect (free, 16:9, 16:10, 21:9, 4:3, 5:4, 9:16) or a fixed resolution; returns the size the game renders at and Screen.width/height report. | idempotent, requiresViewport | any |
| `view.setOptions` | Changes the Scene view's shading and overlays (grid, icons, colliders, navmeshes, camera frustums, light gizmos, transform gizmos, camera preview, UI canvases) and the 2D mode; returns them all. | idempotent, requiresViewport, debuggerSafe | any |

### view.frame

**Frame entities.** Moves the Scene view's camera so the entities (default: the selection) and their children fill the view, like F in the Scene view.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `entities` | EntityRef[] [1..10000] |  |  | Default: the selected entities. |
| `animate` | boolean |  | `false` | Ease the camera over 0.25 s (GUI) instead of jumping. |

Result:

```json
{
  "type": "object",
  "properties": {
    "position": {
      "$ref": "#/$defs/Vec3"
    },
    "rotation": {
      "$ref": "#/$defs/Vec3",
      "description": "Euler degrees."
    },
    "pivot": {
      "$ref": "#/$defs/Vec3"
    },
    "distance": {
      "type": "number"
    },
    "fieldOfView": {
      "type": "number"
    },
    "orthographic": {
      "type": "boolean"
    },
    "orthographicSize": {
      "type": "number"
    }
  },
  "required": [
    "position",
    "rotation",
    "pivot",
    "distance",
    "fieldOfView",
    "orthographic",
    "orthographicSize"
  ],
  "additionalProperties": false
}
```

Errors: `ViewUnavailable`, `EntityNotFound`, `InvalidValue` (and `InvalidParams`).

### view.getCamera

**Get the scene camera.** Returns the Scene view's editor camera (position, rotation, pivot, distance, projection).

Parameters: none.

Result:

```json
{
  "type": "object",
  "properties": {
    "position": {
      "$ref": "#/$defs/Vec3"
    },
    "rotation": {
      "$ref": "#/$defs/Vec3",
      "description": "Euler degrees."
    },
    "pivot": {
      "$ref": "#/$defs/Vec3"
    },
    "distance": {
      "type": "number"
    },
    "fieldOfView": {
      "type": "number"
    },
    "orthographic": {
      "type": "boolean"
    },
    "orthographicSize": {
      "type": "number"
    }
  },
  "required": [
    "position",
    "rotation",
    "pivot",
    "distance",
    "fieldOfView",
    "orthographic",
    "orthographicSize"
  ],
  "additionalProperties": false
}
```

Errors: `ViewUnavailable` (and `InvalidParams`).

### view.getStats

**Get rendering statistics.** Renders the Scene or Game view at its current size and returns that frame's statistics: draw calls, instanced batches and their instances, triangles and visible objects.

`instances` is the number of mesh draws the frame would take without instancing; `batches` the instanced draws that drew them (shadow maps included). Graphics.instancing in Lua switches instancing off for comparisons.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `view` | "scene" \| "game" |  | `"game"` |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "view": {
      "type": "string",
      "enum": [
        "scene",
        "game"
      ]
    },
    "drawCalls": {
      "type": "integer",
      "description": "Draw calls outside the shadow maps (meshes, sprites, canvases, particles, overlays)."
    },
    "shadowDrawCalls": {
      "type": "integer"
    },
    "batches": {
      "type": "integer",
      "description": "Mesh draw calls of every pass."
    },
    "instances": {
      "type": "integer",
      "description": "Mesh instances those draws drew."
    },
    "triangles": {
      "type": "integer"
    },
    "renderables": {
      "type": "integer",
      "description": "Submeshes of active mesh renderers that LOD groups did not hide."
    },
    "visible": {
      "type": "integer",
      "description": "Renderables inside the camera's view."
    },
    "lodGroups": {
      "type": "integer",
      "description": "Active LOD groups."
    },
    "lodHidden": {
      "type": "integer",
      "description": "Renderers the LOD groups hid (other levels, culled groups)."
    },
    "lights": {
      "type": "integer"
    },
    "instancing": {
      "type": "boolean"
    }
  },
  "required": [
    "view",
    "drawCalls",
    "shadowDrawCalls",
    "batches",
    "instances",
    "triangles",
    "renderables",
    "visible",
    "lodGroups",
    "lodHidden",
    "lights",
    "instancing"
  ],
  "additionalProperties": false
}
```

Errors: `ViewUnavailable`, `GpuUnavailable` (and `InvalidParams`).

### view.pick

**Pick an entity.** Returns the entity drawn at a pixel of the Scene or Game view (at the view's current size, from the top left) and its material slot there; null for none.

Lights, cameras and audio sources are pickable by their icons in the Scene view. Use view.screenshot to see the view first.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `view` | "scene" \| "game" |  | `"scene"` |  |
| `x` | number [0..] | yes |  |  |
| `y` | number [0..] | yes |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "entity": {
      "type": [
        "object",
        "null"
      ],
      "properties": {
        "id": {
          "type": "string",
          "description": "UUID as a decimal string; use it in later calls."
        },
        "name": {
          "type": "string"
        },
        "path": {
          "type": "string",
          "description": "Absolute hierarchy path, \"/Parent/Child\"."
        }
      },
      "required": [
        "id",
        "name",
        "path"
      ],
      "additionalProperties": false
    },
    "slot": {
      "type": [
        "integer",
        "null"
      ],
      "description": "The material slot (submesh) of the entity's renderer drawn there, as material.assign's `slot`; null for icons and nothing."
    }
  },
  "required": [
    "entity",
    "slot"
  ],
  "additionalProperties": false
}
```

Errors: `ViewUnavailable`, `GpuUnavailable`, `InvalidValue` (and `InvalidParams`).

### view.screenshot

**Screenshot.** Renders the Game view (the primary camera) or the Scene view (the editor camera) to a PNG; returns it and/or writes it to a file.

Use it to check what the game looks like after changes. `path` is absolute or project-relative (folders are created). Needs the scene renderer (editor.info viewport.available).

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `view` | "game" \| "scene" |  | `"game"` |  |
| `width` | integer [16..8192] |  |  |  |
| `height` | integer [16..8192] |  |  |  |
| `path` | string [1..] |  |  | Also write the PNG here. |
| `returnData` | boolean |  | `true` | Include the image bytes (base64) in the result. |
| `overlays` | boolean |  | `true` | Scene view: grid, gizmos and icons. |

Result:

```json
{
  "type": "object",
  "properties": {
    "mimeType": {
      "type": "string",
      "enum": [
        "image/png",
        "image/jpeg"
      ]
    },
    "width": {
      "type": "integer"
    },
    "height": {
      "type": "integer"
    },
    "data": {
      "type": "string",
      "contentEncoding": "base64",
      "description": "The image bytes, when returnData is true."
    },
    "path": {
      "type": "string",
      "description": "The written file, when a path was given."
    }
  },
  "required": [
    "mimeType",
    "width",
    "height"
  ],
  "additionalProperties": false
}
```

Errors: `ViewUnavailable`, `GpuUnavailable`, `IoError`, `ProtectedPath` (and `InvalidParams`).

Example — The game at 960x540:

```json
{"width":960,"height":540}
```

### view.setCamera

**Set the scene camera.** Moves the Scene view's editor camera; `lookAt` turns it towards a point.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `position` | Vec3 |  |  | [x, y, z] |
| `rotation` | Vec3 |  |  | Euler degrees. |
| `pivot` | Vec3 |  |  | [x, y, z] |
| `distance` | number [0..] |  |  |  |
| `lookAt` | Vec3 |  |  | [x, y, z] |
| `fieldOfView` | number [1..179] |  |  |  |
| `orthographic` | boolean |  |  |  |
| `orthographicSize` | number [0..] |  |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "position": {
      "$ref": "#/$defs/Vec3"
    },
    "rotation": {
      "$ref": "#/$defs/Vec3",
      "description": "Euler degrees."
    },
    "pivot": {
      "$ref": "#/$defs/Vec3"
    },
    "distance": {
      "type": "number"
    },
    "fieldOfView": {
      "type": "number"
    },
    "orthographic": {
      "type": "boolean"
    },
    "orthographicSize": {
      "type": "number"
    }
  },
  "required": [
    "position",
    "rotation",
    "pivot",
    "distance",
    "fieldOfView",
    "orthographic",
    "orthographicSize"
  ],
  "additionalProperties": false
}
```

Errors: `ViewUnavailable`, `InvalidValue` (and `InvalidParams`).

### view.setGameResolution

**Set the Game view resolution.** Sets the Game view's aspect (free, 16:9, 16:10, 21:9, 4:3, 5:4, 9:16) or a fixed resolution; returns the size the game renders at and Screen.width/height report.

`width` and `height` together select a fixed resolution. Without a window (headless) aspects fit into the project's player resolution. Call it without parameters to read the setting.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `aspect` | "free" \| "16:9" \| "16:10" \| "21:9" \| "4:3" \| "5:4" \| "9:16" \| "fixed" |  |  |  |
| `width` | integer [16..8192] |  |  |  |
| `height` | integer [16..8192] |  |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "aspect": {
      "type": "string",
      "enum": [
        "free",
        "16:9",
        "16:10",
        "21:9",
        "4:3",
        "5:4",
        "9:16",
        "fixed"
      ]
    },
    "width": {
      "type": "integer"
    },
    "height": {
      "type": "integer"
    }
  },
  "required": [
    "aspect",
    "width",
    "height"
  ],
  "additionalProperties": false
}
```

Errors: `ViewUnavailable` (and `InvalidParams`).

Example — Full HD:

```json
{"width":1920,"height":1080}
```

### view.setOptions

**Set Scene view options.** Changes the Scene view's shading and overlays (grid, icons, colliders, navmeshes, camera frustums, light gizmos, transform gizmos, camera preview, UI canvases) and the 2D mode; returns them all.

Call it without parameters to read the options. They also apply to Scene view screenshots with `overlays: true`. Camera frustums and light gizmos are drawn for the selected entities, like in Unity. `ui` shows the canvases in the scene (centred on the origin at 0.01 units per pixel, laid out at the Game view's resolution) with their bounds and the selected elements' rects. `mode2D` turns the camera to look down -Z orthographically (2D games and UI); dragging then pans, and turning it off restores the 3D view's angle and projection.

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `shading` | "lit" \| "unlit" \| "litWireframe" \| "normals" \| "ambientOcclusion" \| "roughness" \| "metallic" \| "cascades" \| "lodLevels" |  |  |  |
| `grid` | boolean |  |  |  |
| `icons` | boolean |  |  |  |
| `colliders` | boolean |  |  |  |
| `navigation` | boolean |  |  | Baked navmeshes and agent paths. |
| `cameraFrustums` | boolean |  |  |  |
| `lightGizmos` | boolean |  |  |  |
| `gizmos` | boolean |  |  |  |
| `cameraPreview` | boolean |  |  |  |
| `ui` | boolean |  |  |  |
| `mode2D` | boolean |  |  |  |

Result:

```json
{
  "type": "object",
  "properties": {
    "options": {
      "type": "object",
      "properties": {
        "shading": {
          "type": "string",
          "enum": [
            "lit",
            "unlit",
            "litWireframe",
            "normals",
            "ambientOcclusion",
            "roughness",
            "metallic",
            "cascades",
            "lodLevels"
          ]
        },
        "grid": {
          "type": "boolean"
        },
        "icons": {
          "type": "boolean"
        },
        "colliders": {
          "type": "boolean"
        },
        "navigation": {
          "type": "boolean"
        },
        "cameraFrustums": {
          "type": "boolean"
        },
        "lightGizmos": {
          "type": "boolean"
        },
        "gizmos": {
          "type": "boolean"
        },
        "cameraPreview": {
          "type": "boolean"
        },
        "ui": {
          "type": "boolean"
        },
        "mode2D": {
          "type": "boolean"
        }
      },
      "required": [
        "shading",
        "grid",
        "icons",
        "colliders",
        "navigation",
        "cameraFrustums",
        "lightGizmos",
        "gizmos",
        "cameraPreview",
        "ui",
        "mode2D"
      ],
      "additionalProperties": false
    }
  },
  "required": [
    "options"
  ],
  "additionalProperties": false
}
```

Errors: `ViewUnavailable` (and `InvalidParams`).

## Shared definitions

Parameters and results refer to these with `$ref` (`#/$defs/<Name>`); MCP tool schemas have them inlined.

### AssetInfo

```json
{
  "type": "object",
  "properties": {
    "handle": {
      "type": [
        "string",
        "null"
      ],
      "description": "Asset handle as a decimal string; null for folders and files that are not assets."
    },
    "path": {
      "type": "string",
      "description": "Project-relative path, or \"Builtin/<Name>\"."
    },
    "type": {
      "$ref": "#/$defs/AssetType"
    }
  },
  "required": [
    "handle",
    "path",
    "type"
  ],
  "additionalProperties": false
}
```

### AssetRef

```json
{
  "type": "string",
  "minLength": 1,
  "maxLength": 1024,
  "description": "Asset handle as a decimal string, a project-relative path (\"Assets/Materials/Wood.mat\", sub-asset \"Assets/Models/Crate.glb#Mesh0\") or a built-in (\"Builtin/Cube\")."
}
```

### AssetType

```json
{
  "type": "string",
  "enum": [
    "Scene",
    "Prefab",
    "Model",
    "StaticMesh",
    "Material",
    "Texture2D",
    "Sprite",
    "EnvironmentMap",
    "AudioClip",
    "LuaScript",
    "Font",
    "PluginAssembly",
    "Skeleton",
    "AnimationClip",
    "AnimatorController",
    "SurfaceShader",
    "Folder",
    "File"
  ],
  "description": "Folder and File (a file no importer handles) appear in listings only."
}
```

### Color

```json
{
  "anyOf": [
    {
      "type": "array",
      "items": {
        "type": "number"
      },
      "minItems": 3,
      "maxItems": 4
    },
    {
      "type": "string",
      "minLength": 7,
      "maxLength": 9,
      "description": "\"#RRGGBB\" or \"#RRGGBBAA\""
    }
  ],
  "description": "[r, g, b] or [r, g, b, a] (0..1, sRGB-encoded like the inspector), or \"#RRGGBB\" / \"#RRGGBBAA\"."
}
```

### EntityInfo

```json
{
  "type": "object",
  "properties": {
    "id": {
      "type": "string",
      "description": "UUID as a decimal string; use it in later calls."
    },
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string",
      "description": "Absolute hierarchy path, \"/Parent/Child\"."
    }
  },
  "required": [
    "id",
    "name",
    "path"
  ],
  "additionalProperties": false
}
```

### EntityRef

```json
{
  "type": "string",
  "minLength": 1,
  "maxLength": 1024,
  "description": "Entity id as a decimal string (e.g. \"1795385630925148461\"), an absolute hierarchy path (\"/Level/Player\") or a unique entity name."
}
```

### Euler

```json
{
  "type": "array",
  "items": {
    "type": "number"
  },
  "minItems": 3,
  "maxItems": 4,
  "description": "Rotation as Euler degrees [x, y, z] (applied X, then Y, then Z about fixed axes) or a quaternion [x, y, z, w]."
}
```

### GamepadAxisName

```json
{
  "type": "string",
  "enum": [
    "LeftX",
    "LeftY",
    "RightX",
    "RightY",
    "LeftTrigger",
    "RightTrigger"
  ]
}
```

### GamepadButtonName

```json
{
  "type": "string",
  "enum": [
    "A",
    "B",
    "X",
    "Y",
    "LeftBumper",
    "RightBumper",
    "Back",
    "Start",
    "Guide",
    "LeftThumb",
    "RightThumb",
    "DpadUp",
    "DpadRight",
    "DpadDown",
    "DpadLeft"
  ]
}
```

### Image

```json
{
  "type": "object",
  "properties": {
    "mimeType": {
      "type": "string",
      "enum": [
        "image/png",
        "image/jpeg"
      ]
    },
    "width": {
      "type": "integer"
    },
    "height": {
      "type": "integer"
    },
    "data": {
      "type": "string",
      "contentEncoding": "base64",
      "description": "The image bytes, when returnData is true."
    },
    "path": {
      "type": "string",
      "description": "The written file, when a path was given."
    }
  },
  "required": [
    "mimeType",
    "width",
    "height"
  ],
  "additionalProperties": false
}
```

### KeyName

```json
{
  "type": "string",
  "enum": [
    "Space",
    "Apostrophe",
    "Comma",
    "Minus",
    "Period",
    "Slash",
    "D0",
    "D1",
    "D2",
    "D3",
    "D4",
    "D5",
    "D6",
    "D7",
    "D8",
    "D9",
    "Semicolon",
    "Equal",
    "A",
    "B",
    "C",
    "D",
    "E",
    "F",
    "G",
    "H",
    "I",
    "J",
    "K",
    "L",
    "M",
    "N",
    "O",
    "P",
    "Q",
    "R",
    "S",
    "T",
    "U",
    "V",
    "W",
    "X",
    "Y",
    "Z",
    "LeftBracket",
    "Backslash",
    "RightBracket",
    "GraveAccent",
    "World1",
    "World2",
    "Escape",
    "Enter",
    "Tab",
    "Backspace",
    "Insert",
    "Delete",
    "Right",
    "Left",
    "Down",
    "Up",
    "PageUp",
    "PageDown",
    "Home",
    "End",
    "CapsLock",
    "ScrollLock",
    "NumLock",
    "PrintScreen",
    "Pause",
    "F1",
    "F2",
    "F3",
    "F4",
    "F5",
    "F6",
    "F7",
    "F8",
    "F9",
    "F10",
    "F11",
    "F12",
    "F13",
    "F14",
    "F15",
    "F16",
    "F17",
    "F18",
    "F19",
    "F20",
    "F21",
    "F22",
    "F23",
    "F24",
    "F25",
    "KP0",
    "KP1",
    "KP2",
    "KP3",
    "KP4",
    "KP5",
    "KP6",
    "KP7",
    "KP8",
    "KP9",
    "KPDecimal",
    "KPDivide",
    "KPMultiply",
    "KPSubtract",
    "KPAdd",
    "KPEnter",
    "KPEqual",
    "LeftShift",
    "LeftControl",
    "LeftAlt",
    "LeftSuper",
    "RightShift",
    "RightControl",
    "RightAlt",
    "RightSuper",
    "Menu"
  ],
  "description": "Key name as in the Lua Key enum: \"A\"..\"Z\", \"D0\"..\"D9\", \"Space\", \"Enter\", \"Escape\", \"Left\", \"Right\", \"Up\", \"Down\", \"LeftShift\", \"F1\"..."
}
```

### MouseButtonName

```json
{
  "type": "string",
  "enum": [
    "Left",
    "Right",
    "Middle",
    "Button3",
    "Button4",
    "Button5",
    "Button6",
    "Button7"
  ]
}
```

### PlayEnd

```json
{
  "type": "object",
  "properties": {
    "reason": {
      "type": "string",
      "enum": [
        "quit",
        "stopped"
      ],
      "description": "quit: the game called Application.Quit."
    },
    "exitCode": {
      "type": "integer",
      "description": "Application.Quit's argument (0: success)."
    },
    "time": {
      "type": "number",
      "description": "Game time at the end."
    }
  },
  "required": [
    "reason",
    "exitCode",
    "time"
  ],
  "additionalProperties": false,
  "description": "How play mode ended, when it did."
}
```

### PlayState

```json
{
  "type": "object",
  "properties": {
    "state": {
      "type": "string",
      "enum": [
        "edit",
        "playing",
        "paused",
        "simulating",
        "simulatingPaused"
      ]
    },
    "frame": {
      "type": "integer",
      "description": "Frames run since play.start."
    },
    "time": {
      "type": "number",
      "description": "Scaled game time in seconds."
    },
    "deltaTime": {
      "type": "number",
      "description": "Length of the last frame in seconds."
    },
    "fixedTimestep": {
      "type": "number"
    },
    "transient": {
      "type": "boolean"
    },
    "ended": {
      "$ref": "#/$defs/PlayEnd"
    },
    "stopping": {
      "type": "boolean",
      "description": "play.stop while the game was stopped in the Lua debugger: play ends as soon as the stopped scripts have ended (before the next command runs)."
    }
  },
  "required": [
    "state",
    "frame",
    "time",
    "deltaTime"
  ],
  "additionalProperties": false
}
```

### ProjectPath

```json
{
  "type": "string",
  "minLength": 1,
  "maxLength": 1024,
  "description": "Project-relative path with '/' separators, e.g. \"Assets/Scenes/Main.scene\"."
}
```

### SceneInfo

```json
{
  "type": "object",
  "properties": {
    "name": {
      "type": "string"
    },
    "path": {
      "type": "string",
      "description": "Project-relative path of the scene file; \"\" while it was never saved."
    },
    "asset": {
      "anyOf": [
        {
          "$ref": "#/$defs/AssetInfo"
        },
        {
          "type": "null"
        }
      ]
    },
    "dirty": {
      "type": "boolean",
      "description": "Unsaved changes."
    },
    "runtime": {
      "type": "boolean",
      "description": "True while playing: commands act on the play-mode copy."
    },
    "entityCount": {
      "type": "integer"
    },
    "rootCount": {
      "type": "integer"
    }
  },
  "required": [
    "name",
    "path",
    "asset",
    "dirty",
    "runtime",
    "entityCount",
    "rootCount"
  ],
  "additionalProperties": false
}
```

### Selection

```json
{
  "type": "object",
  "properties": {
    "kind": {
      "type": "string",
      "enum": [
        "none",
        "entities",
        "assets"
      ]
    },
    "entities": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/EntityInfo"
      }
    },
    "assets": {
      "type": "array",
      "items": {
        "$ref": "#/$defs/AssetInfo"
      }
    },
    "active": {
      "type": [
        "string",
        "null"
      ],
      "description": "Id or handle of the active (last selected) item."
    }
  },
  "required": [
    "kind",
    "entities",
    "assets",
    "active"
  ],
  "additionalProperties": false
}
```

### Transform

```json
{
  "type": "object",
  "properties": {
    "position": {
      "$ref": "#/$defs/Vec3"
    },
    "rotation": {
      "$ref": "#/$defs/Vec3",
      "description": "Euler degrees."
    },
    "scale": {
      "$ref": "#/$defs/Vec3"
    }
  },
  "required": [
    "position",
    "rotation",
    "scale"
  ],
  "additionalProperties": false
}
```

### Vec2

```json
{
  "type": "array",
  "items": {
    "type": "number"
  },
  "minItems": 2,
  "maxItems": 2,
  "description": "[x, y]"
}
```

### Vec3

```json
{
  "type": "array",
  "items": {
    "type": "number"
  },
  "minItems": 3,
  "maxItems": 3,
  "description": "[x, y, z]"
}
```

## Error codes

| Code | Name | Meaning |
|---|---|---|
| -32700 | `ParseError` | The message is not valid JSON. |
| -32600 | `InvalidRequest` | Not a valid JSON-RPC request (bad `jsonrpc`/`id`, too large, too deep, empty batch). |
| -32601 | `MethodNotFound` | Unknown command; `data.suggestions` lists close names. |
| -32602 | `InvalidParams` | The parameters do not match the command's schema; `data.errors` lists `{pointer, message}`. |
| -32603 | `InternalError` | An editor bug; logged with context. |
| 1001 | `Unauthorized` | The connection has not authenticated with the session token. |
| 1002 | `NoProject` | The command needs an open project. |
| 1003 | `WrongPlayMode` | Not allowed in the current play state (`data.state`, `data.allowed`). |
| 1004 | `Busy` | The editor cannot take the request now (`data.reason`). |
| 1005 | `Cancelled` | The request was cancelled. |
| 1006 | `Timeout` | A documented wait timed out. |
| 1007 | `Unsupported` | Not available in this build, mode or platform. |
| 1101 | `EntityNotFound` | An entity reference resolves to nothing; `data.suggestions` lists close entities. |
| 1102 | `ComponentTypeNotFound` | Unknown component type name. |
| 1103 | `ComponentMissing` | The entity lacks the component. |
| 1104 | `FieldNotFound` | Unknown field, script property, setting or import key. |
| 1105 | `AssetNotFound` | An asset reference resolves to nothing. |
| 1106 | `NotFound` | Another named thing (method, tag, file, HDRI id) was not found. |
| 1201 | `AlreadyExists` | The target path exists. |
| 1202 | `ComponentAlreadyPresent` | The entity already has the component. |
| 1203 | `InvalidHierarchy` | The change would make an entity its own ancestor. |
| 1204 | `AmbiguousReference` | A name or path matches several entities; `data.candidates` lists them. |
| 1205 | `TypeMismatch` | A value or asset of the wrong type. |
| 1206 | `ReadOnly` | Read-only field, built-in asset or model sub-asset. |
| 1207 | `InvalidValue` | Out of range, not finite, bad enum name, malformed color or index. |
| 1208 | `UnsavedChanges` | The command would discard unsaved changes; pass `unsavedChanges`. |
| 1209 | `NotAllowed` | The operation is not permitted on this target. |
| 1210 | `Locked` | The project is open in another editor process. |
| 1301 | `IoError` | A file-system operation failed. |
| 1302 | `ImportFailed` | An importer failed. |
| 1303 | `InvalidFile` | Malformed content (YAML, JSON, not UTF-8). |
| 1304 | `PathOutsideProject` | A path leaves the project (absolute, or with `..`). |
| 1305 | `ProtectedPath` | A file the editor manages: `Library/` (caches, session, lock) or the project file (`data.reason`). |
| 1306 | `PathOutsideAssets` | The command makes assets, which live in the asset folder (`Assets/`). |
| 1401 | `LuaError` | A Lua syntax or runtime error. |
| 1402 | `LuaTimeout` | Lua code exceeded its instruction budget. |
| 1403 | `DebuggerStopped` | The game is stopped in the Lua debugger: the command cannot run now, or it was running when the game stopped and ends once the game continues (`data.stop`). Use the debug.* commands. |
| 1501 | `BuildFailed` | An export step failed, or the runtime is not built from the editor's sources (`data.step`, `data.detail`, `data.log`, `data.hint`). |
| 1502 | `BuildVerificationFailed` | The exported game failed its headless run or did not prove it ran (`data.problems`, `data.report`, `data.log`, `data.exitCode`). |
| 1601 | `NetworkError` | Connection failure, offline, or `curl` missing. |
| 1602 | `HttpError` | The server answered with an HTTP error status. |
| 1603 | `IntegrityError` | A download's size or MD5 does not match. |
| 1701 | `GpuUnavailable` | The command needs a GPU device. |
| 1702 | `ViewUnavailable` | No viewport service (scene renderer) is available, or the command needs the windowed editor. |
| 1801 | `PluginError` | A C# plugin command failed (`data.exception` names the managed exception). |
