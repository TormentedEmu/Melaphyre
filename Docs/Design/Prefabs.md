# Prefab instances

How the instances of a prefab follow it. The prefab asset itself (a private scene with one root,
`Scene/Prefab.h`) and the file format are in `Architecture.md` §4.5 and §5. Implementation:
`Scene/PrefabInstance.*` (engine), `Commands/Builtin/PrefabCommands.cpp` and
`EditorContext::UpdateChangedPrefabs` (editor).

## 1. What a person expects

- Change a coin and apply it: every coin follows, in every scene.
- A coin somebody made bigger by hand stays bigger, and still follows in everything else.
- Coins stay where they are placed and keep their names.
- A chest prefab with a coin in it: change the coin, and the coins in the chests follow too.
- Undo takes an apply back as one step.

## 2. Links and overrides

Every entity of an instance carries a `PrefabInstanceComponent`:

| Field | Meaning |
|-------|---------|
| `Prefab` | the prefab asset |
| `SourceEntity` | the prefab's entity this one stands for |
| `Overrides` | what this entity has of its own, as the scene file recorded it |

A scene file holds every value of every instance, so a scene loads without its prefabs and reads the same
in a diff. `Overrides` says which of those values are the instance's **own**; all the others are copies of
the prefab's, and are refreshed from it.

Overrides are **not tracked while editing**. An instance in the open scene always matches its prefab except
where it differs on purpose, so a comparison with the prefab finds them (`PrefabInstance::CollectOverrides`).
They are recorded when the scene is saved (`PrefabInstance::RecordAll`), which is why no edit path (the
Inspector, undo, scripts, commands) has to know about prefabs.

| Override | Meaning |
|----------|---------|
| `SphereCollider/Radius` | a field |
| `Script/Scripts/0/Properties/speed` | a value inside one (JSON Pointer tokens, as in `component.setField`): inside maps, and inside the records of a list that is as long in both. Other lists are own as a whole |
| `+Light`, `-Light` | a component the instance added or removed |
| `Relationship/Parent` | another parent inside the instance |
| `-Entity/<id>` (on the root) | an entity of the prefab the instance deleted |
| `*` | not recorded: the entity keeps everything |

The root's name, position and rotation (and `RectTransform`) are always the instance's own and never
listed. Read-only and run-time fields are not compared. References between a prefab's entities are compared
and written as references between the instance's.

**Files from before overrides were recorded** have no `Overrides`, which reads as `*`: nothing changes when
they load. The next save records what differs from the prefab *then*, so a value an old instance missed an
update of becomes its own (`prefab.revert` takes it back).

## 3. When instances are updated

| Event | What happens |
|-------|--------------|
| `prefab.apply` | The prefab file is written; the open scene's other instances are updated in the same undo step. Their overrides are collected against the prefab as it was *before* |
| A prefab is re-imported (edited in a text editor, `asset.write`, version control) | The same, as an undo step of its own ("Update prefab instances"), after the command or frame that caused it. `AssetManagerBase::GetReplacedAsset` gives the prefab as it was. While the game plays, the edit scene waits until it stops |
| A scene is opened, or loaded by the player or `Scene.Load` | `PrefabInstance::UpdateAll`, with the recorded overrides. It does not make the scene dirty |
| Undo or redo of the first two | The entry holds file and instances: nothing is recomputed (`ForgetChangedPrefabs`) |

`PrefabInstance::Update` then, in this order: entities the prefab lost go (one that has something of the
instance's own below it stays, as a plain entity); entities it gained come; components and values are set
where they are not overridden; moved entities move.

## 4. Entity IDs

`SourceEntity` only works while the prefab's entities keep their IDs, so `prefab.apply` writes them back
under the IDs they had (`Scene::CopyEntityFrom` with chosen IDs); entities new to the prefab get new ones.
The prefab's root also keeps its name and place: the applied instance's are its own.

When an instance's root names another entity than the prefab's root, the file was replaced by another
prefab (`prefab.create` with `overwrite`, a regenerated file). Such instances are left alone, except by
`prefab.apply` and `prefab.revert` on them, which pair the entities by name.

## 5. Prefabs inside prefabs

An entity has one link. Inside a prefab, an instance of another prefab keeps the link to that one, and so
do its copies: the coin in a placed chest is a coin. It follows the coin prefab, with the values the chest
gave it as its overrides.

- The instances inside a prefab are brought up to date when the prefab is used
  (`Prefab::UpdateNestedInstances`), not when the inner prefab changes.
- A change the *outer* prefab makes to its inner instance (its place, its overrides) reaches new instances
  and reverted ones, not the placed ones.
- A prefab cannot contain itself: applied, an inner instance of the same prefab becomes part of it.

## 6. Limits

- Whole instances are applied and reverted; there is no apply or revert of one value (edit the prefab's
  other instances, or set the value back by hand).
- The Inspector does not mark overridden fields; `prefab.info` lists them.
- No prefab variants, and no editing of a prefab in a scene of its own.
- The order of siblings is the instance's; only `prefab.revert` restores the prefab's.
- A list that grew or shrank in the prefab or the instance (materials, scripts) is overridden as a whole
  once the instance's differs.
