---
name: renderer
description: Work on Melaphyre's renderer (NVRHI on Vulkan) - add an HLSL shader or permutation, write a render or compute pass, embed shaders, create and upload GPU resources, write GPU tests that check pixels, and debug Vulkan/NVRHI validation messages. Use for anything under Melaphyre/src/Melaphyre/Renderer, Melaphyre/src/Platform/Vulkan, Melaphyre/src/Melaphyre/ImGui or Melaphyre/shaders.
---

# Renderer: shaders, passes, GPU tests, validation

Read first: `Docs/Architecture.md` §4.8 (what exists) and `Docs/Design/Renderer-RHI.md` (why, with
the NVRHI facts each rule comes from). Build and test as in the `build-and-test` skill.

## Map

| Where | What |
|-------|------|
| `Melaphyre/src/Melaphyre/Renderer/GraphicsDevice.h` | the device: frames, back buffer, `CreateTexture/CreateBuffer`, `UploadTexture/UploadBuffer`, `ReadbackTexture/ReadbackBuffer`, validation stats |
| `Renderer/GraphicsResources.h` | resource descriptions with the engine's conventions (debug name, automatic state tracking) |
| `Renderer/GpuGuard.h` | `RunGpuWork(device, "Operation", [&]() { ... })`: wraps every public call that reaches NVRHI |
| `Renderer/ShaderLibrary.h`, `ShaderTable.h` | embedded SPIR-V lookup by name, stage, permutation |
| `Renderer/MipGenerator.h` | GPU mip chains |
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
- Without a Vulkan device the suite is excluded and reported as skipped; `MP_GPU_TESTS=require`
  makes that a failure. Window tests: `TEST_SUITE("GPU-Window")` + `doctest::skip(true)`, run with
  `Melaphyre-Tests --test-suite=GPU-Window --no-skip` or `python Scripts/test.py --windowed`.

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
