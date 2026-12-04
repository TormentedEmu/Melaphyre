---
name: add-component
description: Add a new component type to Melaphyre end to end — the data struct, reflection registration (which gives serialization, JSON and copy for free), tests, and the FeatureTest scene. Use whenever a new kind of entity data or behaviour is introduced.
---

# Add a component

Everything generic (YAML scene files, prefabs, Scene::Copy for Play mode, duplicate with entity
reference remapping, JSON for remote control) comes from the reflection registration. Write
special code only for behaviour.

## 1. The struct

Add a plain struct with defaults to `Melaphyre/src/Melaphyre/Scene/Components.h` (or the module's
own `*Components.h` when only that module uses it). Field names are PascalCase; they become the
serialized keys, so choose them carefully — renaming later needs a file-version upgrade.

```cpp
enum class WindMode
{
	Directional = 0,
	Spherical
};

struct WindZoneComponent
{
	WindMode Mode = WindMode::Directional;
	float Strength = 1.0f;
	glm::vec3 Direction = glm::vec3(0.0f, 0.0f, -1.0f);
	AssetHandle NoiseTexture = 0;
	UUID Target = 0; // an entity
};
```

Supported field types: `bool`, integers, `float`/`double`, `std::string`, `glm::vec2/3/4`,
`glm::quat`, `glm::bvec3`, enums, `UUID` (declare `.Entity()` or `.Asset(type)`). Anything else
(vectors of handles, nested structs) uses `builder.Property(...)` with named getter/setter
functions — see `MeshRendererComponent.Materials` and `ScriptComponent.Scripts`.

## 2. Register it

In the matching `Melaphyre/src/Melaphyre/Scene/Registration/*.cpp` (or a new file called from
`RegisterAllComponents()` in `CoreComponents.cpp`):

```cpp
{
	ComponentBuilder<WindZoneComponent> builder("WindZone", "Physics", "Pushes rigidbodies inside it.");
	builder.DisplayName("Wind Zone");
	builder.Field("Mode", &WindZoneComponent::Mode).Enum({ "Directional", "Spherical" });
	builder.Field("Strength", &WindZoneComponent::Strength).Range(0.0, 1000.0).Tooltip("Newtons");
	builder.Field("Direction", &WindZoneComponent::Direction);
	builder.Field("NoiseTexture", &WindZoneComponent::NoiseTexture).Asset(AssetType::Texture2D);
	builder.Field("Target", &WindZoneComponent::Target).Entity();
	builder.Register();
}
```

- `Name` ("WindZone") is the serialized key and the scripting/RPC type name; the C++ type is
  `<Name>Component`.
- Categories: General, Rendering, Lighting, Physics, Audio, Scripting, UI.
- Flags: `Hidden` (not offered in Add Component), `Required` (cannot be removed), `RuntimeOnly`
  (never serialized or copied). Field flags: `Hidden()`, `ReadOnly()`, `RuntimeOnly()`.
- Never keep a `FieldBuilder` across `builder.Field()` calls (the field vector reallocates).
- Accessor lambdas passed inline get mangled by clang-format: use named functions in an
  anonymous namespace.

## 3. Behaviour

If the component does something at runtime, implement it in its module's `ISceneSystem`
(`OnComponentAdded`/`OnComponentRemoved`/`OnEntityDestroyed` keep it in sync), registered with
`SceneSystemRegistry`. Component methods for scripting and RPC (for example
`Rigidbody.AddForce`) are `MethodInfo` entries added by that module.

## 4. Tests

- `Melaphyre-Tests/src/Reflection/ReflectionTests.cpp`: add the name to the list in
  "ComponentRegistry: every component is registered once" (the field round-trip test then covers
  every field automatically) and add the documented defaults to the defaults test.
- `Melaphyre-Tests/src/Scene/SerializerTests.cpp`: give it non-default values in
  `BuildFullScene()` (the test fails if a registered component is missing there).
- Behaviour tests in the module's test folder.

## 5. Docs and the FeatureTest project

- Add a row to the component table in `Docs/Architecture.md` §4.6.
- Once the editor, scripting and FeatureTest phases land: inspector drawer only if the generic
  one is not enough, Lua exposure (generic access is automatic; add methods), and an entity using
  it in `Projects/FeatureTest/Assets/Scenes/FeatureTest.scene` (a test enforces it).
