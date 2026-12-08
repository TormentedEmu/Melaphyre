# Materials design

Design of Melaphyre's open materials: shading models (Lit, Unlit), user HLSL surface shaders compiled
into the renderer's permutation system, material parameters declared by those shaders, the editor,
scripting and export support, and the tests. Contract: Architecture §4.7 (assets), §4.8 (renderer),
§4.21 (materials); the renderer's passes and bindings are in [SceneRenderer.md](SceneRenderer.md).

Contents: 1 Scope · 2 Data model · 3 Shader pipeline · 4 Compilation · 5 Rendering · 6 Editor ·
7 Scripting · 8 Export · 9 Errors, security and limits · 10 Test plan · 11 Rejected alternatives

---

## 1. Scope

Goals (an independent review asked to "open up materials: start with an unlit shader and a user HLSL
surface function compiled into the existing permutation system; a shader graph can wait"):

- **Shading models.** Every material has a shading model: **Lit** (the existing metallic-roughness PBR)
  or **Unlit** (base colour × texture × optional vertex colour, plus emission, no lighting, no shadows
  received). Both work with every alpha mode, double-sided materials, shadow casting and every pass
  (shadows, depth prepass, picking, colour, transparency, outlines). An unlit caster still casts.
- **Surface shaders.** A project asset (`.hlsl` under `Assets/`, type `SurfaceShader`) holds one HLSL
  function, `Surface`, that edits the engine's surface values (albedo, normal, metallic, roughness,
  occlusion, emission, alpha) from material parameters, textures, UVs, vertex colour, world position,
  view direction and time. `#pragma property` lines declare its parameters (floats, vectors, colours,
  textures) with defaults and ranges.
- **Parameters.** A material picks a surface shader and stores values for its parameters by name; the
  Inspector, the `material.*` commands, Lua and C# read and write them.
- **Compilation.** The editor compiles each shader with dxc into SPIR-V for every pass and permutation the
  renderer can ask for, caches the result in `Library/ShaderCache/`, and exports it with games, which
  never need a compiler. Errors name the file and line (Console, import messages, the Inspector, command
  results), never crash, and the materials using a broken shader draw magenta.
- **Hot reload.** Saving the file recompiles it and every material using it updates in place.
- **Security.** User code runs only on the GPU; parameter counts, texture counts, source size and
  compile time are bounded; values from files and scripts are validated.

Non-goals for 1.0 (Roadmap "Known gaps"): a shader graph, vertex functions (displacement, wind), custom
lighting functions and further shading models (subsurface, cloth, clear coat), `#include` of project
files, per-renderer parameter overrides (Unity's MaterialPropertyBlock), integer, matrix and array
parameters, cube and 3D texture parameters, keywords (user permutations), tessellation, compute shaders,
and compiling on worker threads.

## 2. Data model

### 2.1 Material properties

`MaterialProperties` (`Asset/Material.h`) gains four fields; `.mat` files move to `FileVersion: 2`
(version-1 files load with the new fields at their defaults):

| Key | Default | Meaning |
|-----|---------|---------|
| `ShadingModel` | `Lit` | `Lit` or `Unlit` |
| `VertexColor` | `true` | multiply the base colour by the mesh's vertex colour (meshes without colours carry white) |
| `Shader` | `0` | a `SurfaceShader` asset; 0 = the built-in surface (the PBR properties as they are) |
| `Parameters` | `{}` | values of the shader's properties by name; a property without a value uses its default |

Every other property stays and keeps its meaning with a surface shader: the engine fills the surface
from them first and the shader's function edits the result (§3.2), so a dissolve shader still has a
base colour map, normal map and alpha mode. Unlit materials ignore metallic, roughness, the normal,
metallic-roughness and occlusion maps (the Inspector hides them).

`Parameters` in YAML is a map, written in name order with the value's natural shape:

```yaml
FileVersion: 2
Material:
  ShadingModel: Unlit
  VertexColor: true
  Shader: 1234567890123            # or a text reference, Assets/Shaders/Dissolve.hlsl
  ...
  Parameters:
    EdgeColor: [1, 0.4, 0.1, 1]
    NoiseMap: !asset 9876543210987
    Progress: 0.25
```

Values are stored untyped (`MaterialParameter { std::string Name; Value Data; }`): a number is a
`Float`, a sequence of two to four numbers a `Vec2`/`Vec3`/`Vec4`, a tagged handle or a text reference an
`Asset`. The shader's declaration gives the meaning when the material is used: a `color` property reads
a `Vec4`/`Color4` as sRGB (alpha linear) like every engine colour, a `float3` takes the first three
components, a texture takes an asset. A value whose shape does not fit the declaration, an unknown
name, or a value outside the declared range is reported (once per material build) and replaced by the
default or clamped. Reading never fails on parameters; malformed entries are warnings.

Why untyped storage: a material is loaded without its shader (the shader may be missing, broken or not
imported yet), so its file must round-trip values the engine cannot interpret yet, and a shader edit that
changes a type must not destroy the stored value.

### 2.2 Surface shader assets

`SurfaceShader` (`Asset/SurfaceShader.h`, AssetType `SurfaceShader`, importer `SurfaceShader`, extension
`.hlsl`) holds the CPU side only:

- the source path and the declared properties (`SurfaceProperty`: name, type, default, range, line);
- the compiled programs: one SPIR-V blob per `SurfaceProgram` (§4.1);
- the diagnostics: errors with file, line and column (`SurfaceShaderDiagnostic`), empty when it compiled.

A shader with errors still imports (its properties are known as far as they parsed), so materials keep
their parameters and the Inspector shows the errors; only an unreadable file fails the import.

### 2.3 The source file

```hlsl
// Assets/Shaders/Dissolve.hlsl
#pragma property float Progress = 0.5 range(0, 1)
#pragma property color EdgeColor = (1, 0.5, 0.1, 1)
#pragma property float EdgeWidth = 0.05 range(0, 0.5)
#pragma property texture NoiseMap = white

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	const float noise = NoiseMap.Sample(NoiseMapSampler, input.UV).r;
	output.Alpha = noise - Progress;                 // with AlphaMode Mask and a cutoff of 0
	output.Emission += EdgeColor.rgb * step(noise - Progress, EdgeWidth) * 4.0;
}
```

- `#pragma property <type> <Name> [= <default>] [range(<min>, <max>)]` on a line of its own. Types:
  `float`, `float2`, `float3`, `float4`, `color` (an sRGB colour with alpha, `float4` in HLSL) and
  `texture` (`Texture2D<float4>` plus `<Name>Sampler`, the texture's own import sampler; defaults
  `white`, `black` or `normal`). Defaults are a number or a parenthesised list; `range` applies to floats.
  Names start with an upper-case letter (no clash with HLSL keywords); a name that clashes with an engine
  function is reported by the compiler at the declaration's line.
- The file defines `void Surface(SurfaceInput input, inout SurfaceOutput output)`; the properties are
  globals inside it (`Progress`, `NoiseMap`).
- Directives that read other files are refused: the parser looks at the source as the preprocessor
  does (backslash-newline splices joined, also with blanks between the backslash and the newline as
  Clang accepts them; comments replaced by spaces; string and character literals respected) and
  refuses a logical line whose first token is `#` or the digraph `%:` followed by `include`,
  `include_next`, `import` or `embed`, and `__has_include` or `__has_include_next` anywhere (they probe
  whether files exist). The trigraphs for `#` and `\` (`??=`, `??/`) are refused anywhere. The file is
  the whole shader: an included file would be neither in the cache key nor watched for hot reload.
  Directives inside comments are not directives. This keeps shaders one file; it is not a sandbox
  (macro tricks inside `#if` are not chased): a surface shader is project code, trusted like the
  project's scripts and plugins (§9).
- Coverage comes from `output.Alpha` with AlphaMode `Mask` (or `Blend`), never from `discard` or
  `clip()`: the depth prepass runs the surface only for masked materials, so an opaque material that
  discards leaves holes of background colour where the prepass kept its depth.
- The engine's own include files are available: `ColorSpace.hlsli`, `Noise.hlsli`, `Common.hlsli`.

`SurfaceInput` (read-only): `WorldPosition`, `Normal` (the world vertex normal, flipped towards the
viewer on back faces), `Tangent`, `Bitangent`, `UV0`, `UV1`, `UV` (UV0 or UV1 through the material's
tiling, offset and rotation, as the base colour map samples it), `Color` (vertex colour), `ViewDirection`
(surface → camera, normalized; the normal in the shadow pass), `ScreenPosition` (`SV_Position`: pixel
centre and depth), `Time` (seconds, the renderer's shader time), `IsFrontFace`, and `ObjectOrigin` (the
entity's world position).

`SurfaceOutput` (filled by the engine from the material, then edited): `Albedo` (linear base colour),
`Alpha`, `Normal` (world-space shading normal; the engine normalizes it), `Metallic`, `Roughness`
(perceptual), `Occlusion`, `Emission` (linear HDR). Helpers: `UnpackNormalMap(sample)` (X and Y from
the map, Z rebuilt: compressed normal maps are two-channel BC5), `TangentToWorld(input, n)` for tangent-space
normals and `bool GetMainLight(out float3 direction, out float3 color)` (the first directional light:
the direction towards it and its linear colour times its intensity, for toon ramps in Unlit materials;
false and no light when there is none, and in the depth and shadow passes).

Macros tell the code where it runs: `MP_SHADING_MODEL` (`MP_SHADING_MODEL_LIT` or `_UNLIT`, the same in
every pass: the masked depth and shadow programs are compiled per shading model, so a surface that
branches on it cuts the same coverage everywhere) and `MP_SURFACE_PASS` (`MP_SURFACE_PASS_FORWARD`,
`_DEPTH`, `_SHADOW`).

## 3. Shader pipeline

### 3.1 Permutations

The engine's scene shaders are the templates; surface shaders are permutations of them:

| Shader | Defines | Used for |
|--------|---------|----------|
| `ForwardPBR` PS | `MP_SHADING_MODEL` 0/1 × `MP_ALPHA_MODE` 0/1/2 × `MP_DIFFUSE_BURLEY` (Lit only) | opaque, masked and transparent colour (9 variants) |
| `Prepass` VS/PS | `MP_ALPHA_MASK`, `MP_WRITE_PICK_ID` | depth, normals and pick IDs |
| `ShadowDepth` VS/PS | `MP_ALPHA_MASK` | shadow maps |

Masked (and, for shadows, blended) draws in the prepass and the shadow passes evaluate the surface to
get their alpha; their vertex shaders output the full mesh varyings (`MeshVaryings`, the forward pass's
interface) so a surface function sees the same inputs in every pass. Opaque draws need no pixel work in
those passes and keep the position-only paths, so an opaque surface shader costs nothing there.

A surface shader is compiled with `MP_CUSTOM_SURFACE=1` added to each pixel permutation; the vertex
shaders are always the engine's. `Include/Surface.hlsli` defines the structures, fills the default surface
from the material (`DefaultSurface`, the exact code the forward pass ran before), includes the user's
code under `MP_CUSTOM_SURFACE`, and `EvaluateSurface` calls `Surface` after the defaults.

### 3.2 Bindings

The material layout (space 2) grows by a parameter buffer and four texture slots, used by every material
(one layout, one pipeline family):

| Binding | Contents |
|---------|----------|
| `b0` | `MaterialConstants` (+ `MaterialFlags`: vertex colour) |
| `t0-t4`, `s0-s4` | the five PBR maps |
| `b1` | the surface parameters (`cbuffer SurfaceParameters`, 16 bytes per property) |
| `t5-t8`, `s5-s8` | the surface textures |

Materials without a surface shader bind a shared 16-byte zero buffer and white textures. Each property
takes its own 16-byte slot (a `float` followed by scalar padding), which gives the same offsets under
HLSL packing and SPIR-V's relaxed std140 rules, so the CPU writes `slot × 16` without reflection.

Time: the forward pass has the frame constants (space 0); the masked prepass and shadow pipelines bind
them too (space 0 is free there). The shadow push constants carry the world matrix next to the
world-shadow-view-projection matrix (128 bytes), so shadow-pass surfaces have world positions.

## 4. Compilation

### 4.1 Programs

One shader compiles to fifteen pixel programs (`SurfaceProgram`): forward Lit × {opaque, mask, blend} ×
{Lambert, Burley} (6), forward Unlit × {opaque, mask, blend} (3), and per shading model the masked
prepass with and without pick IDs and the masked shadow (6). All are compiled because the material, not the shader, chooses the shading
model and alpha mode, and a renderer setting chooses the diffuse model; compiling on first use would put
dxc on the rendering path.

### 4.2 Where and when

- **Import time, in the editor process** (`SurfaceShaderImporter`): parse (§2.3), generate the wrapper,
  run dxc once per program, several at a time (`ShaderCompiler`, `Renderer/ShaderCompiler.h`, through
  `Process::Run`), check each output's size before reading it and validate the SPIR-V
  (`ShaderCompiler::ValidatePixelProgram`: the header with a version up to 1.6 and an id bound, whole
  instructions, exactly one `Fragment` entry point named `main`, descriptor sets 0 to 2 only), store
  the cache.
- **Bounds**: one 60-second deadline covers the whole shader (every run gets what is left of it), and
  after a run times out the remaining ones are not started (they compile the same code), so a shader that
  hangs dxc costs one minute, not twelve; dxc's messages are kept up to 1 MiB per run; on Windows each run
  is limited to 4 GiB of committed memory (a job object limit, which does not count reserved address
  space). Other systems have no memory limit: rlimits cannot be set for a `posix_spawn` child, and
  `RLIMIT_AS` counts the address space LLVM reserves, so a limit tight enough to matter breaks dxc.
- **The wrapper** is written to `Library/ShaderCache/Build/<handle>.<process id>/UserSurface.hlsl` (a
  folder per process, removed after compiling, so an editor and a game player can compile at once): the generated
  parameter declarations (each preceded by `#line <declaration line> "<asset path>"`), then
  `#line 1 "<asset path>"` and the user's code with the directive lines blanked, so every dxc
  message names the user's file and line. The asset path appears only inside `#line`, quoted, with
  control characters dropped (a file name with a newline cannot start a directive). dxc compiles the engine template
  (`Scene/ForwardPBR.hlsl`, ...) with `-I` the build folder and the engine sources.
- **The engine sources** are embedded in the binary (`GetEngineShaderSources()`, generated by
  `mp_add_shader_sources`) and written once per engine version to
  `Library/ShaderCache/Engine/<hash>/`, so the editor needs nothing next to its executable and the
  sources always match the engine that renders the result. The folder is compared with the embedded bytes
  before every compile. It appears only complete (written under a process's own name, then renamed); a
  finished folder is never replaced or deleted in place: one that does not match is renamed aside
  (`<hash>.trash.<process>.<n>`) and deleted only then, and when that is not possible (a process is using
  it) this process compiles from its own folder.
- **Arguments** are the build's (`-spirv -fspv-target-env=vulkan1.3 -HV 2021 -WX -O3`, NVRHI's register
  shifts, entry point `main`): user code compiles under the same warnings-as-errors rules as the engine.
- **dxc** is found in this order: `MP_DXC` (environment; `none` disables compiling), `$VULKAN_SDK/bin`
  (`Bin` on Windows), the dxc the engine was built with, `dxc` on `PATH`.
- **The cache** `Library/ShaderCache/<handle>.mpshader` holds a key and the programs. The key is FNV-1a
  64 over the cache format version, the engine sources' hash, dxc's fixed arguments, the program list
  and the wrapper text, so an edit of the shader, an engine update or a change of compiler flags
  recompiles, and nothing else does. A cache file above 64 MiB is not read; every program it holds goes
  through the same validation as a fresh one. The dxc version is not part
  of the key: games read the cache without a compiler, so the key must be computable without one.
- **Without a compiler** (exported games set `ImportContext::AllowCompilation = false`; machines without
  dxc): a cache with the current key is used; otherwise the shader imports with an error ("no compiled
  shader for this engine version and no shader compiler").

### 4.3 Hot reload

The asset watcher re-imports a changed `.hlsl`; the new `SurfaceShader` replaces the old one with a new
version. The render cache drops the shader's GPU programs (evicting the pipelines built from them) and
each material using it compares the shader's version with the one it was built with and rebuilds its
parameter buffer and binding set. Materials therefore update in place: no reassignment, no scene reload.

## 5. Rendering

- `GpuMaterial` records the shading model, the surface shader's GPU programs (`GpuSurfaceShader`, by
  handle and version in `RenderResourceCache`) and the shader version it was built with. A material is
  rebuilt when that version changes or its programs were retired (the file was removed), so it never draws
  with freed programs.
- Pipeline selection takes the forward pixel shader from the material's programs (or the engine's), the
  prepass and shadow pixel shaders likewise for masked/blended draws; everything else (vertex shaders,
  layouts, states) is shared. The pipeline cache keys on shader objects, so custom pipelines are cached
  like engine ones and evicted when their shader is rebuilt.
- **Magenta**: a material whose shader is missing, not a surface shader, or has errors draws as an unlit,
  opaque, single-sided magenta surface (reported when the problem changes, not per rebuild: scripts may rebuild a material
  every frame). It still casts shadows and is pickable, so it can be found and fixed.
- Unlit: the colour is `Albedo + Emission`; no lights, environment, shadows or ambient occlusion are
  read. Debug views show the albedo for every mode.
- Previews and thumbnails use the scene renderer, so every model and shader works there.

## 6. Editor

- **Inspector** (material assets): Shading Model, Vertex Color and Shader first; the PBR fields the model
  uses (Unlit hides the lighting inputs); a "Surface Shader" section with one row per declared property
  (floats with their range, vectors, colour pickers, texture fields; edits send `Parameters.<name>`) and
  the shader's errors in red. Shader assets show their properties and diagnostics and a "Create Material"
  button. Resetting a value to its default is `material.set` with null (no Inspector button yet).
- **Create menu** (Project browser): "Material", "Unlit Material" and "Surface Shader" (a commented
  template that compiles).
- **Commands**: `material.get` returns `ShadingModel`, `VertexColor`, `Shader` and `Parameters` (every
  declared property with its effective value) plus `shaderProperties` (declarations) and `shaderErrors`;
  `material.set`/`material.create` accept them (`"Parameters": {"Progress": 0.3, "EdgeColor": null}`; null
  resets to the default; values are validated against the declarations when the shader is known).
  `asset.create` makes `SurfaceShader` assets (`content`, or `template` `Surface`/`Empty`), `asset.write`
  rewrites them and returns the compile result, and `asset.info` reports a shader's properties and
  errors. Agents author shaders with `asset.create` → `asset.info` (errors) → `asset.write` → materials.
  `material.assign` sets the material of MeshRenderers and SkinnedMeshRenderers (an imported character's
  meshes): `slot` sets one material slot (submesh), growing the list to it; without it every slot, which
  is one per submesh of the mesh plus every slot the renderer lists beyond them. `view.pick` reports the
  slot drawn at a pixel.
- **Drops** (Editor.md §14.1, §15.6): a material dropped on an entity's Hierarchy row goes to every slot of
  its renderer; dropped in the Scene view it goes to the slot under the cursor (picks name the submesh), every
  slot with Alt. While it hovers an object the Scene view draws the object with it in those slots: a
  per-frame `MaterialOverride` (entity, material, slot or every slot) that only the Scene view's own render
  passes (`SceneRendererOptions::MaterialOverrides`); `RenderScene::Extract` uses it in place of the
  renderer's material, so the depth, shadow, colour and outline passes agree. Picking keeps the renderer's own
  geometry (`SceneRenderer::OverridePickPass` writes the overridden items' pick IDs, depth-tested, after the
  prepass), so a blended or cut-out preview never takes the object from under the cursor. Nothing is written:
  no command, undo entry, dirty flag or saved file holds it, and the Game view, captures and play mode
  never see it.

## 7. Scripting

- **Lua** `Material`: `shadingModel` ("Lit"/"Unlit"), `vertexColor`, `shader` (an Asset or nil), and
  `GetParameter(name)`, `SetParameter(name, value)`, `HasParameter(name)`, `GetParameterNames()`. Values
  are numbers, `Vector2`/`Vector3`/`Vector4`, `Color` or texture Assets by the declaration; project
  materials stay read-only (scripts change instances, as for every other property).
- **Reflection** (Lua and C#): `MeshRenderer` methods `GetMaterialParameter(Name)` and
  `SetMaterialParameter(Name, Value)`, with typed getters `GetMaterialFloat`, `GetMaterialVector` (Vec4),
  `GetMaterialColor` and `GetMaterialTexture` (reflected methods have one return type). The setter works on
  the renderer's own material instance (made on first use, like `GetMaterialInstance`) for every slot
  whose shader declares the parameter, after checking the value against all of them (an error changes
  nothing); C# calls them with `ComponentProxy.Invoke`. The Scripting module adds them, so they exist
  wherever scripts run.

## 8. Export

`build.export` imports every surface shader of the project (compiling stale ones), fails when one has
errors, and packs `Library/ShaderCache/<handle>.mpshader` of each into the game's `Assets.mpak` under the
same path, where the game's `VirtualFileSystem` serves `<game>/Library/ShaderCache/` from the archive
(`Docs/Design/AssetPipeline.md` §5). The importer reads the source and the cache through the VFS, and
the runtime imports with `AllowCompilation = false`: an exported game never starts dxc, also when one is
installed, so what was tested in the editor is what ships. Surface shaders stay out of the import cache
and off the import workers (they neither opt into `UsesImportCache` nor `SupportsBackgroundImport`):
their own cache already keys on the engine sources, dxc's arguments and the code.

## 9. Errors, security and limits

- User HLSL runs on the GPU only; the CPU only parses the directives (a bounded parser) and passes the
  file to dxc, a separate process within one 60-second deadline per shader whose output is size-checked
  and validated before NVRHI sees it.
- Trust: a project's `Library/ShaderCache` (compiled programs and the extracted engine sources) is
  trusted like the project's own code: opening a project already builds and runs its C# plugins and Lua
  scripts. The checks on cached programs and on the extracted sources guard against corruption (an
  interrupted write, a stale engine version) and against driver crashes from malformed SPIR-V, not
  against a hostile project author.
- Limits: source files up to 256 KiB, 32 value properties (512 bytes of constants), 4 texture
  properties, names up to 64 characters, at most 64 diagnostics kept. Material files keep at most 64
  parameter values; Lua, C# and commands refuse unknown names, wrong types and values outside the range.
- Every error message starts with `<asset path>:<line>[:<column>]`. Compile errors are import messages
  (logged as errors by the asset manager, shown in the Console and returned by commands); a shader without
  a `Surface` function or with a bad declaration fails before dxc runs, with the line.
- Values from any source are finite-checked; non-finite parameters become defaults.

## 10. Test plan

- Unit (`Melaphyre-Tests/src/Asset/SurfaceShaderTests.cpp`): the parser (types, defaults, ranges, errors
  with lines: bad names, duplicates, limits, `#include`, a missing `Surface`), parameter layout, the
  wrapper's `#line` mapping, the cache key; material serialization (version 1 and 2, parameters of every
  shape, malformed entries); parameter resolution against declarations (coercion, clamping, defaults).
- Compiler (needs dxc, which every build has; without it these tests say so and return): a shader
  imports with fifteen programs; a syntax error
  reports the file and line and the shader still imports with diagnostics; the cache is reused (no dxc
  run the second time) and refreshed after an edit; `AllowCompilation = false` uses the cache and fails
  without one; hot reload through the watcher bumps the version and changes the programs.
- GPU (`TEST_SUITE("GPU")`): Unlit ignores lights and shows colour × texture × vertex colour + emission;
  an Unlit caster casts; a custom surface's pixels (albedo from a parameter, emission, masked alpha in
  the colour pass, the prepass and the shadow map); a broken shader draws magenta; a hot-reloaded shader
  changes the pixels without reassigning the material; picking through a masked custom surface.
- Editor: the material and shader commands through the registry (with undo/redo; `material.assign` on a
  SkinnedMeshRenderer and on every submesh's slot), `asset.create` templates compile, the Inspector's
  parameter rows in the UI harness, thumbnails of each model, Scene view material drops (slot, Alt, skinned
  meshes) and the hover preview (pixels, cleared on leave, Escape, release elsewhere and a hidden view, never
  in a save or in play mode, a blended or cut-out preview keeping its target; `AssetDropUiTests.cpp`).
- Renderer: material overrides replace one slot or every submesh's for one frame, picks name the submesh, and
  an overridden renderer stays pickable under a blended or cut-out override (`SceneRendererCpuTests.cpp`,
  `GpuSceneRendererTests.cpp`).
- Scripting: Lua `Material` members and the `MeshRenderer` methods (Lua tests and the API coverage), a C#
  plugin test calling the methods.
- Export: an exported project contains the compiled shader and its verification run, without a
  compiler, renders it.
- FeatureTest: entities with an Unlit and a surface-shader material and a Lua suite (IDs above 1200).
- Sample: `Projects/ShaderShowcase` with its self-test in the "Sample games" suite.

## 11. Rejected alternatives

- **Linking dxcompiler into the editor**: a 20 MB library per platform and its own update cadence; the
  build already depends on the SDK's dxc, and a process boundary keeps compiler crashes out of the editor.
- **SPIR-V reflection for parameters**: it cannot express colours, ranges or defaults, and a parameter
  optimized away would vanish from the Inspector; the declaration lines say what the author meant.
- **A separate material layout for surface shaders**: fewer descriptors for plain materials, but a second
  pipeline family, binding path and set of tests; nine more descriptors per material is cheap.
- **Compiling on demand per permutation**: smaller compiles, but a frame would wait on dxc and exported
  games would miss permutations nobody happened to draw in the editor.
- **The shading model in the shader file**: one material could not switch a shader between Lit and
  Unlit, and built-in materials would need a different mechanism; the material owns it for both.
- **Tangent-space output normals**: Unity's surface shaders use them, but world space works without a
  tangent frame and is what the lighting needs; `TangentToWorld` covers normal maps.
