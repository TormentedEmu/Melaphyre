---
name: materials
description: Make and change materials in Melaphyre - Lit and Unlit shading models, user HLSL surface shaders (.hlsl assets with #pragma property parameters), their parameters in .mat files, the Inspector, material.* and asset.* commands, Lua and C# access, compile errors, hot reload and export - and work on the surface shader pipeline (Asset/SurfaceShader, Renderer/ShaderCompiler, SurfaceShaderImporter, shaders/Include/Surface.hlsli) and its tests. Use whenever a game needs an unlit look, a custom effect (dissolve, toon, hologram, scrolling, rim light) or when material or shader code changes.
---

# Materials and surface shaders

Design: `Docs/Design/Materials.md`. Contract: `Docs/Architecture.md` §4.21. Example: `Projects/ShaderShowcase`
(unlit cube, dissolve, toon ramp, hologram, self-test).

## The model

- A material (`.mat`) has a **shading model** (`Lit`: PBR; `Unlit`: base colour × map × vertex colour +
  emission, no lighting), the PBR properties, an optional **surface shader** (`Shader`) and **parameters**
  (`Parameters`: the shader's property values by name).
- A surface shader is a `.hlsl` file under `Assets/` with `void Surface(SurfaceInput input, inout
  SurfaceOutput output)`. The engine fills `output` from the material first; the function changes what it
  wants. It runs in every pass that needs it: colour (both models, every alpha mode), and for `Mask`
  (and `Blend` shadows) the depth prepass, picking and the shadow maps, so cut-outs cast cut-out shadows.
- The editor compiles it with dxc at import (15 programs, about a second, within one 60-second
  deadline) and caches the result in
  `Library/ShaderCache/<handle>.mpshader`; saving the file recompiles it and every material updates. Exported
  games ship the cache inside `Assets.mpak` (read through the VFS) and never compile.

## Write a surface shader

```hlsl
#pragma property float Progress = 0.5 range(0, 1)     // float, float2, float3, float4, color, texture
#pragma property color EdgeColor = (1, 0.5, 0.1)      // sRGB in files and the Inspector, linear in HLSL
#pragma property texture NoiseMap = white             // white, black or normal; NoiseMapSampler comes with it

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	const float noise = NoiseMap.Sample(NoiseMapSampler, input.UV).r;
	output.Alpha = noise - Progress;                   // AlphaMode Mask, AlphaCutoff 0: alpha < 0 is cut
	output.Emission += EdgeColor.rgb * step(noise - Progress, 0.05) * 4.0;
}
```

- Inputs: `WorldPosition`, `Normal` (faces the viewer), `Tangent`, `Bitangent`, `UV0`, `UV1`, `UV` (the
  material's tiling/offset/rotation), `Color`, `ViewDirection`, `ScreenPosition`, `ObjectOrigin`, `Time`,
  `IsFrontFace`. Outputs: `Albedo`, `Alpha`, `Normal` (world space; `TangentToWorld(input,
  UnpackNormalMap(sample))` for normal maps: compressed maps are two-channel BC5, never decode
  `xyz * 2 - 1`), `Metallic`, `Roughness`, `Occlusion`, `Emission`.
- Lighting in an Unlit material: `GetMainLight(out direction, out color)` (the first directional light;
  false and no light in the depth and shadow passes). Pass macros: `MP_SURFACE_PASS` (`_FORWARD`, `_DEPTH`,
  `_SHADOW`), `MP_SHADING_MODEL` (`_LIT`, `_UNLIT`).
- Never `discard`/`clip` for coverage: write `Alpha` and use `Mask`, or the depth prepass keeps the pixel and
  the background shows through as a hole of clear colour.
- `MP_SHADING_MODEL` has the same value in every pass (the masked depth and shadow programs exist per
  shading model), so alpha may depend on it.
- No `#include` in any spelling (`# include`, `%:include`, splices, `include_next`, `import`, `embed`),
  no `__has_include` and no `??=` or `??/` trigraphs; write helpers in the file (engine helpers such as `InterleavedGradientNoise` and
  `SrgbToLinear` are in scope). Property names start with an upper-case letter. Limits: 32 value
  properties, 4 textures, 256 KiB.

## Author through commands (agents)

```jsonc
asset.create {"type": "SurfaceShader", "path": "Assets/Shaders/Dissolve.hlsl", "content": "..."}  // result.shader: compiled, properties, errors
asset.write {"path": "Assets/Shaders/Dissolve.hlsl", "content": "..."}       // recompiles; result.shader.errors = ["Assets/Shaders/Dissolve.hlsl:12:5: ..."]
asset.info {"asset": "Assets/Shaders/Dissolve.hlsl"}                          // the same shader info
material.create {"path": "Assets/Materials/Dissolve.mat", "values": {"Shader": "Assets/Shaders/Dissolve.hlsl", "AlphaMode": "Mask", "AlphaCutoff": 0, "Parameters": {"Progress": 0.3}}}
material.set {"material": "...", "values": {"ShadingModel": "Unlit", "Parameters": {"EdgeColor": "#FF8000", "Progress": null}}}  // null = default
material.get {"material": "..."}                                              // values.Parameters lists every declared property; shader = declarations + errors
```

Unknown names (`FieldNotFound` with suggestions), wrong types (`TypeMismatch`) and values outside a range
(`InvalidValue`) are refused and change nothing.

`material.assign {"entities": [...], "material": ..., "slot"?: n}` sets MeshRenderers' and SkinnedMeshRenderers'
materials (an imported character's meshes are skinned): `slot` is one material slot (submesh), without it every
slot (one per submesh of the mesh, plus slots listed beyond). `view.pick` returns the `slot` drawn at a pixel.
In the editor a material dropped in the Scene view goes to the slot under the cursor (Alt: every slot) and is
previewed while it hovers (a render-only `MaterialOverride` of the Scene view; Docs/Design/Materials.md §6). The Project browser's Create menu has "Material", "Unlit
Material" and "Surface Shader"; the Inspector shows a "Surface Shader" section with the parameters.

## Scripts

```lua
local material = renderer:GetMaterialInstance()        -- project materials are read-only from scripts
material.shadingModel = "Unlit"
material:SetParameter("Progress", 0.8)                  -- number, Vec2/3/4, Color or a texture Asset; nil resets
local names = material:GetParameterNames()
renderer:SetMaterialParameter("Progress", 0.8)          -- reflection: the renderer's own instance, every slot that declares it
local p = renderer:GetMaterialFloat("Progress")         -- also GetMaterialVector (Vec4), GetMaterialColor, GetMaterialTexture
```

C#: `renderer.Invoke("SetMaterialParameter", "Progress", 0.8)` and `renderer.Invoke<float>("GetMaterialFloat",
"Progress")` on the `MeshRenderer` `ComponentProxy`.

## Errors

- A compile error is logged as `Assets/Shaders/X.hlsl: line 12, column 5: ...`, kept in the asset
  (`asset.info`, the Inspector), and materials using the shader draw **magenta** until it compiles. Only an
  unreadable file fails the import.
- Headless test runs draw nothing, so a broken shader shows up only when something loads it: self-tests
  `Assets.Load` their shaders (an import error is an engine error and fails the run).
- `build.export` compiles stale shaders and fails on errors, naming the file and line.

## Change the pipeline

- Templates: `shaders/Scene/ForwardPBR.hlsl`, `Prepass.hlsl`, `ShadowDepth.hlsl` include
  `Include/Surface.hlsli` (inputs, outputs, `DefaultSurface`, the `MP_CUSTOM_SURFACE` hook). Every change to
  an include changes `ShaderCompiler::GetEngineSourceHash()`, so every project's shaders recompile once.
- A new `SurfaceProgram`: the enum (`Asset/SurfaceShader.h`), `ShaderCompiler::GetSurfaceJobs()`, the
  selection in `SceneRendererPasses.cpp`, the cache format version if the layout changes.
- Material bindings (space 2): b0 constants, t0-t4 PBR maps, b1 surface parameters (16 bytes per property),
  t5-t8 surface textures (`RendererContext::CreateLayouts`, `RenderResourceCache::BuildMaterial`).
- Tests: `Melaphyre-Tests/src/Asset/SurfaceShaderTests.cpp` (parser, parameters, cache format, no dxc),
  `Renderer/SurfaceShaderCompileTests.cpp` (dxc, cache, hot reload), `Renderer/GpuMaterialTests.cpp`
  (pixels, shadows, picking, magenta, hot reload, deleted files), `Editor/MaterialCommandTests.cpp`,
  `Lua/Assets/SurfaceShaders.test.lua` (`Test.MakeSurfaceShader(source)` makes a declarations-only shader),
  `Export: surface shaders ship compiled ...`, the FeatureTest `Materials` suite.
