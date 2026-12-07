---
name: renderer
description: Work on Melaphyre's renderer (NVRHI on Vulkan) - add an HLSL shader or permutation, write a render or compute pass, embed shaders, create and upload GPU resources, write GPU tests that check pixels, and debug Vulkan/NVRHI validation messages. Use for anything under Melaphyre/src/Melaphyre/Renderer, Melaphyre/src/Platform/Vulkan, Melaphyre/src/Melaphyre/ImGui or Melaphyre/shaders.
---

# Renderer: shaders, passes, GPU tests, validation

Read first: `Docs/Architecture.md` §4.8 (what exists), `Docs/Design/Renderer-RHI.md` (the device, with
the NVRHI facts each rule comes from) and `Docs/Design/SceneRenderer.md` (passes, bindings, formulas).
Build and test as in the `build-and-test` skill.

## Map

| Where | What |
|-------|------|
| `Melaphyre/src/Melaphyre/Renderer/GraphicsDevice.h` | the device: frames, back buffer, `CreateTexture/CreateBuffer`, `UploadTexture/UploadBuffer`, `ReadbackTexture/ReadbackBuffer`, validation stats |
| `Renderer/GraphicsResources.h` | resource descriptions with the engine's conventions (debug name, automatic state tracking) |
| `Renderer/GpuGuard.h` | `RunGpuWork(device, "Operation", [&]() { ... })`: wraps every public call that reaches NVRHI |
| `Renderer/ShaderLibrary.h`, `ShaderTable.h` | embedded SPIR-V lookup by name, stage, permutation |
| `Renderer/MipGenerator.h` | GPU mip chains |
| `Renderer/Renderer.h`, `RendererContext.h` | process-wide init; shared layouts, samplers, defaults, shadow maps, `PipelineCache`, `IBLProcessor`, `RenderResourceCache` |
| `Renderer/SceneRenderer.h` (+ `SceneRendererPasses/Post/Overlays.cpp`) | one per viewport: extraction, passes, picking, screenshots |
| `Renderer/RenderScene.h`, `CascadedShadows.h`, `TextLayout.h`, `RenderCamera.h` | CPU parts (unit-tested without a GPU) |
| `Renderer/InstanceBatching.h`, `RadixSort.h` | instanced draws: per-item `InstanceData`, the batches of every pass, the stable radix sort (`Docs/Design/Instancing.md`) |
| `Renderer/RenderSettings.h` | process-wide quality settings (instancing, LOD bias, maximum LOD level; `Renderer::Get/SetRenderSettings`, the project's `Rendering` section applies them); `Renderer::GetGameStats()` (Renderer.h) has the game view's last statistics |
| `Renderer/LODSelection.h`, `LODGroupRegistration.cpp`, `Asset/LODGroupSetup.h` | level of detail: the selection math, the `LODGroup` component's registration and methods, groups from `_LOD<n>` nodes and bounds from meshes (`Docs/Design/Instancing.md` §5) |
| `Renderer/RenderResourceCache.h` | GPU meshes, textures, materials, environments, fonts by asset handle + version |
| `Renderer/Renderer2D.h`, `ParticleRenderer.h` | sprites and canvases; particle instances, sorting and per-emitter draws (the `particles` skill) |
| `Renderer/DebugDraw.h`, `DemoScene.h` | C++ debug lines; the demo scene of the runtime and editor |
| `shaders/Include/ShaderInterop/*.h` | structs shared by C++ and HLSL (checked in `Renderer/ShaderInterop.cpp`) |
| `Platform/Vulkan/` | loader, instance/device (`VulkanDeviceManager`), swapchain, validation sink, `VulkanGraphicsDevice.cpp` (the `GraphicsDevice` implementation) |
| `ImGui/ImGuiRenderer.h`, `ImGuiLayer.h` | ImGui backend and layer |
| `Melaphyre/shaders/` | HLSL, `Include/*.hlsli`, `ShaderManifest.cmake` |
| `Melaphyre-Tests/src/Renderer/` | CPU tests, GPU tests (`TEST_SUITE("GPU")`), test shaders |

Only `Platform/Vulkan` (and tests) include Vulkan headers; renderer code uses `<nvrhi/nvrhi.h>`.

## Add a shader

1. Write `Melaphyre/shaders/<Area>/<Name>.hlsl`; include `Common.hlsli` / `ColorSpace.hlsli`.
   Rules (Design §13.3): explicit `[[vk::location(N)]]` on vertex inputs and VS→PS varyings
   (same order as the `VertexAttributeDesc` array); `register(tN/sN/bN/uN, spaceK)` where space K
   is descriptor set K; one `[[vk::push_constant]]` block of at most 128 bytes, mirrored by a C++
   struct with a `static_assert` on its size; every `RWTexture*` gets
   `[[vk::image_format("rgba8")]]` (matching the texture); NDC +Y is the top; default front face
   is clockwise; matrices column-major with `mul(M, v)`.
2. Declare it in `Melaphyre/shaders/ShaderManifest.cmake`:

   ```cmake
   mp_shader(Blur SOURCE Post/Blur.hlsl STAGE VS ENTRY MainVS)
   mp_shader(Blur SOURCE Post/Blur.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_BLUR_VERTICAL=1|MP_BLUR_TAPS=9")
   ```

   One call = one stage + entry point; `PERMUTATIONS` lists `DEFAULT` and `|`-joined defines
   (`NAME` means `NAME=1`). Prefer `[[vk::constant_id(N)]]` specialization constants for values
   that change neither bindings nor I/O.
3. Build. dxc runs at build time with `-WX`; errors fail the build with dxc's message. Editing an
   `.hlsli` rebuilds only the shaders that include it.
4. Use it: `device.GetShaderLibrary().GetShader("Blur", nvrhi::ShaderType::Pixel, defines)` with
   `const ShaderDefine defines[] = { { "MP_BLUR_VERTICAL" }, { "MP_BLUR_TAPS", "9" } };` (order does
   not matter). An undeclared permutation returns null and logs an error.
5. Extend the "every manifest entry is embedded" test (`ShaderTableTests.cpp`).

Test-only shaders go to `Melaphyre-Tests/src/Renderer/Shaders/` and its `TestShaderManifest.cmake`
(table `GetTestShaderTable()`); build a `ShaderLibrary(device, { GetEngineShaderTable(),
GetTestShaderTable() })` in the test.

## Write a pass

```cpp
nvrhi::BindingLayoutHandle layout = device.GetDevice()->createBindingLayout(nvrhi::BindingLayoutDesc()
	.setVisibility(nvrhi::ShaderType::Pixel)
	.setRegisterSpaceAndDescriptorSet(0)        // space 0 = set 0, always this form
	.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0))
	.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(BlurConstants))));
// Pipelines per FramebufferInfo (cache them): createGraphicsPipeline(desc, framebuffer->getFramebufferInfo())
// Binding sets at load time or cached: each one owns a descriptor pool.
nvrhi::GraphicsState state;
state.setPipeline(pipeline).setFramebuffer(framebuffer).addBindingSet(bindings);
state.viewport.addViewportAndScissorRect(framebuffer->getFramebufferInfo().getViewport()); // always set both
commandList->setGraphicsState(state);
commandList->setPushConstants(&constants, sizeof(constants)); // after every setGraphicsState
commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
```

- Resources: `device.CreateTexture(GraphicsResources::RenderTarget("Bloom Mip 3", w, h, format))`;
  every resource has a debug name and automatic state tracking (its resting state is restored at
  `close()`). Uploads at load time: `device.UploadTexture/UploadBuffer`; per frame: `writeBuffer`
  in your own command list (volatile constant buffers: `maxVersions` = writes per frame × frames
  in flight).
- Every public function that calls NVRHI runs its body in `RunGpuWork(device, "Class::Function",
  [&]() { ... })` and checks the handles it creates.
- Execute through `device.ExecuteCommandList(list)` (or `ExecuteCommandLists`); a closed list must
  be executed (see the NVRHI gotchas in AGENTS.md).
- Offscreen work needs no back buffer. Windowed output: `device.GetBackBufferFramebuffer()` during
  the frame (null when minimized).
- Release GPU objects before the device: owners are destroyed before `Engine::Shutdown()`.

## Write a GPU test

```cpp
TEST_SUITE("GPU")
{
	TEST_CASE("GPU blur: a single bright texel spreads symmetrically")
	{
		GpuTestScope gpu;                         // first: requires the device, checks validation at the end
		GraphicsDevice& device = gpu.GetDevice();
		ShaderLibrary shaders(device, { GetEngineShaderTable(), GetTestShaderTable() });
		nvrhi::TextureHandle target = CreateTestRenderTarget(device, "Blur Target", 16, 16);
		RunCommands(device, [&](nvrhi::ICommandList* commandList) { /* record */ });  // executes + waits
		const std::optional<TextureReadback> pixels = device.ReadbackTexture(target);
		REQUIRE(pixels);
		CHECK(pixels->GetPixelRGBA8(8, 8) == std::array<uint8_t, 4> { 255, 255, 255, 255 });
	}
}
```

- Exact compares only where the result is exact: clears and flat colors with k/255 values, pixel
  centers well inside primitives, nearest sampling at texel centers. Float targets
  (`RGBA32_FLOAT`, `GetPixelRGBA32F`) for filter math.
- A test that provokes validation messages on purpose calls `gpu.ExpectValidationMessages(n)`.
- The device is shared by every GPU test of the process; a test that needs its own (lost device,
  windows) calls `GpuTestEnvironment::SuspendDevice()` first.
- Without a Vulkan device the suite is excluded and reported as skipped, even when the validation
  layer is missing as well; a GPU without the layer fails (broken setup); `MP_GPU_TESTS=require`
  makes skipping a failure. Window tests: `TEST_SUITE("GPU-Window")` + `doctest::skip(true)`, run with
  `Melaphyre-Tests --test-suite=GPU-Window --no-skip` or `python Scripts/test.py --windowed`.

## Use the SceneRenderer

```cpp
SceneRenderer renderer({ .Width = 1280, .Height = 720, .EditorView = true });
scene.UpdateWorldTransforms();                    // it reads the cached world transforms
SceneRendererOptions options;
options.Grid = true;
options.Icons = true;
options.Selection = selectedIds;                  // std::span<const UUID>
renderer.Render(scene, RenderCamera::Perspective(view, glm::radians(60.0f), aspect, 0.05f, 1000.0f), options);
ImGui::Image(imguiRenderer.RegisterTexture(renderer.GetOutputTexture()), size);
renderer.RequestPick(x, y, [](std::optional<UUID> entity) { /* a later frame; check the entity exists */ });
renderer.SaveScreenshot("Shot.png");              // blocking, works headless
```

`Render(scene)` uses the scene's primary camera. Every `Render()` submits its own command list; several
renderers may render in one frame. Lines: `DebugDraw::Line(...)` (process-wide, with a duration) or
`renderer.GetDebugDrawList()` (one frame).

## Add a scene pass

1. Shader: `Melaphyre/shaders/<Area>/<Name>.hlsl`; scene passes include `SceneBindings.hlsli` after
   defining the groups they read (`MP_BIND_FRAME`, `MP_BIND_VIEW`, `MP_BIND_LIGHTING`, `MP_BIND_MATERIAL`);
   full-screen passes use `Common/Fullscreen.hlsl` (`"Fullscreen"` VS) and declare their own space-0
   resources. Push-constant structs go to `ShaderInterop/PassConstants.h` with a `static_assert` in
   `Renderer/ShaderInterop.cpp`.
2. Layout and bindings: size-independent sets in `SceneRenderer::CreateDeviceObjects`, sets that reference
   render targets in `CreateTargets` (never per frame: each set owns a descriptor pool). A layout with
   `ConstantBuffer(0)` declares push constants in `PushConstantSlotWithCB`.
3. Pipeline: fill a `PipelineKey` (shaders, input layout, binding layouts, cull/winding, `DepthMode`,
   `BlendPreset`, formats) and call `m_Context->GetPipelines().Get(key)`; null means "logged, skip".
4. Record it in the right place of `SceneRenderer::RenderInternal` (buffer writes only in `UploadFrameData`,
   before the first render pass), wrap it in a `RenderPassScope` (`Renderer/RenderPassProfiling.h`: debug
   marker, CPU scope and GPU timing for the profiler; `static const RenderPassId s_Pass("Name",
   ProfileCategory::...)`), count draws in `m_Stats`. The `profiling` skill reads the timings.
   A pass that draws meshes draws **batches** (`Docs/Design/Instancing.md`): its shaders include
   `Include/MeshInstances.hlsli` (instances at `t9`/`t10` of its space-1 layout, which declares
   `InstanceBufferSlot`/`InstanceIndexBufferSlot`), its batches are built in `PrepareInstances`
   (`InstanceBatcher`, a `BatchPass` for what may share a draw), and each batch is one `drawIndexed` with
   `InstanceCount` and the first instance in the push constants (`DrawInstances`, `DrawShadowInstances`,
   `DrawOverlayInstances`, which also count `Batches`, `Instances` and `Triangles`). Vertex stages that
   feed the depth-tested passes transform with `InstanceWorldPosition` (`precise`, bit-identical).
5. Test it in `Melaphyre-Tests/src/Renderer/GpuSceneRendererTests.cpp` with region statistics
   (`SceneRendererTestUtils.h`: `RenderImage`, `Image::MeanLumaAround`, `Pixel()` projection), and add its
   permutations to the coverage test.

## Add a material feature

1. `MaterialProperties` (Assets) → `Interop::MaterialConstants` (`RenderResourceCache::BuildMaterial`;
   colours sRGB → linear on the CPU). Keep the 16-byte packing rules of `ShaderInterop/InteropBase.h`.
2. A new texture slot changes the material layout (`RendererContext::CreateLayouts`), the binding set
   (`BuildMaterial`, with a default texture) and `SceneBindings.hlsli`. Space 2 also holds the surface
   shader parameters (b1) and textures (t5-t8): keep those slots free.
3. Surface values go through `Include/Surface.hlsli` (`DefaultSurface`, then a user `Surface()` with
   `MP_CUSTOM_SURFACE`), shading in `ForwardPBR.hlsl` (`MP_SHADING_MODEL` Lit/Unlit); coverage in the
   masked paths of `Prepass.hlsl`/`ShadowDepth.hlsl`, which evaluate the surface too. A new pipeline variant
   is a permutation in `ShaderManifest.cmake`, the `PipelineKey` choice, and for user shaders a
   `SurfaceProgram` + `ShaderCompiler::GetSurfaceJobs()` entry (the `materials` skill). Editing an include
   recompiles every project's surface shaders once (the embedded sources' hash is their cache key).

## Level of detail

- `LODGroupComponent` lists levels (renderer entities or nested groups + `ScreenRelativeHeight`);
  `RenderScene::Extract` calls `SelectLODs` with the view's camera and skips the renderers of the levels
  not shown, so every pass (shadows included) and picking see the same level. New per-view geometry must
  read the extracted draw items, never walk `MeshRendererComponent`s itself, or it will draw every level
  at once.
- `SelectLODs` works on flat arrays (`BuildLODCache`) rebuilt only when a change touches them
  (`IsLODCacheCurrent`: `Scene::GetLODGroupVersion`, `GetParentVersion`, the change log
  `GetStructureChange`) or a group's `LevelsVersion` changes: code that edits `Levels` in place calls
  `MarkLevelsChanged()`. A cache of your own over scene entities can read the change log the same way;
  look components up by handle rather than keeping pointers (a destroy moves components in storages).
  `RenderScene::GetLODCacheBuilds()` lets tests check a cache is kept.
- Extraction skips a hidden LOD renderer early unless its entity is stamped in `m_ExtractsMore`: a new
  component type the walk reads must be stamped there too (AGENTS.md).
- Selection is a pure function (`LODSelection::SelectLevel` / `ChooseLevel`): test it on the CPU at known
  distances (`Renderer/LODTests.cpp`); `GetCurrentLOD` and `lod.state` use `EffectiveLevel` (enclosing
  groups among the ancestors) with the main camera. `MaximumLODLevel` keeps culled groups culled;
  `ForceLOD` past the last level culls.
- Models: `ModelInstantiator` calls `LODGroupSetup::AddFromChildNames` for every instantiated entity
  (glTF and FBX); a descendant with `_LOD<n>` children of its own is listed as a nested group. Synthetic
  test models: `Melaphyre-Tests/Assets/Synthetic/{glTF,FBX}/lod_levels.*`, `glTF/nested_lod.gltf`
  (`generate.py`).
- Example: `Projects/InstancingDemo` (thousands of prefabs of `_LOD<n>` models, statistics on screen, a
  self-test in the "Sample games" suite and a benchmark scene).
- Look at it: the Scene view's "LOD Levels" shading (`view.setOptions {"shading": "lodLevels"}`,
  `RenderDebugView::LODLevel`; the level travels in `InstanceData::Flags` bits 8-15), the Inspector bar,
  `Graphics.stats.lodGroups` / `lodHidden`.

## Debug the scene renderer

- `SceneRendererOptions::DebugView`: base colour, normals, AO, cascades, roughness, metallic, LOD level.
- Instancing: `Renderer::SetRenderSettings({ .Instancing = false })` (Lua `Graphics.instancing = false`)
  draws one instance per draw with the same shaders and the same image; compare `SceneRendererStats`
  (`Batches`, `Instances`) or `view.getStats`. Opt-in timings: `Melaphyre-Tests --no-skip
  --test-case="Instancing benchmark*"` in Release.
- `MP_RENDER_TEST_OUTPUT=<dir>` makes the scene renderer GPU tests write their images as PNG files.
- Typical validation messages and their causes are in AGENTS.md "Known gotchas" (push-constant slots,
  read-only depth, unconsumed vertex attributes, demote-to-helper).
- `RenderDoc` + `-DMP_SHADER_DEBUG_INFO=ON`: every pass has a marker and every object a debug name.

## Debug validation messages

- Tests print the messages of the failing test case (`validation messages: N (expected 0)` plus
  the text). Apps log them (`Vulkan: VUID-...` / `NVRHI: ...`) and finish with
  `Graphics validation: N message(s)`; `Scripts/test.py` runs the apps with `--vk-validation` and
  fails on a non-zero count.
- Turn validation on anywhere: `--vk-validation` or `MP_VK_VALIDATION=1` (Release too).
- Object names in messages are the debug names: name everything.
- `VUID-vkDestroyDevice-device-05137` (leaked objects at shutdown): an NVRHI object outlived the
  device, or a command list was closed but never executed.
- `SYNC-HAZARD-*` (tests run synchronization validation): two writes to the same resource in one
  command list without a state change in between (clear + clear, writeBuffer + writeBuffer).
- "Unknown prior state of texture X": the texture was created without
  `enableAutomaticStateTracking(...)`; use `GraphicsResources`.
- "maxVersions ... insufficient": a volatile constant buffer is written more often per frame than
  its `maxVersions` allows.
- Use RenderDoc with `-DMP_SHADER_DEBUG_INFO=ON` for HLSL source in the shader debugger. Pick a GPU
  with `MP_VULKAN_DEVICE=<part of the name>`.
