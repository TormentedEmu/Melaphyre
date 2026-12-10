# SceneRenderer: design

Status: design input for Phase 3 (Subsystems II). Implements [Architecture §4.8](../Architecture.md#48-renderer-melaphyrerenderer-platformvulkan)
(SceneRenderer, IBL preprocessing, picking, screenshots). The CPU side of every asset type is in
[Assets.md](Assets.md). Device creation, swapchain, frames in flight, the shader build step and the
ImGui backend belong to the RHI design; §2 lists what this document needs from it.

Versions this design is checked against: NVRHI `648f745142a9` (`c_HeaderVersion = 29`), Vulkan-Headers
1.4.352, DXC 1.9.0.5399 from Vulkan SDK 1.4.357.0, glm 1.0.3, stb_image_write 1.19.

| Tag | Meaning |
|-----|---------|
| **[V]** | Verified by reading the vendored source (file and line given). |
| **[T]** | Verified on 2026-12-04 by compiling throwaway HLSL with the SDK's `dxc` and inspecting the SPIR-V with `spirv-dis`/`spirv-val` (files deleted afterwards). |
| **[S]** | From a Khronos specification. |
| **[U]** | Not verified here (literature, memory of public code); verify while implementing. |

---

## 1. Scope and goals

One `SceneRenderer` per viewport (Scene view, Game view, camera previews, runtime, headless
screenshots). Forward rendering in linear HDR, reversed-Z, physically based shading with IBL, soft
shadows, GTAO, bloom, exposure, tonemapping, FXAA, and editor overlays.

Hard requirements: Vulkan validation-clean (tests fail on any message), no crash on missing or bad
assets, deterministic output for a given scene, camera and frame index, no per-frame heap churn in
the hot path, every GPU object has a debug name.

Out of scope for 1.0: MSAA, TAA, SSR, volumetrics, clustered lighting (upgrade path in §12.3),
order-independent transparency, GPU-driven culling, BCn textures, memory aliasing of transients.

---

## 2. Interfaces assumed from other modules

From the RHI/device layer (`GraphicsDevice`, `Platform/Vulkan`):

- `nvrhi::IDevice*` (wrapped by `nvrhi::validation::createValidationLayer` in Debug and in tests),
  a graphics queue, frames in flight `N` (2 or 3) and a monotonically increasing frame number.
- Vulkan 1.3 (NVRHI uses dynamic rendering: `vk::RenderingInfo`, `vk::PipelineRenderingCreateInfo`,
  vulkan-graphics.cpp:412–416, 508–521 **[V]**). Device features to enable: `samplerAnisotropy`,
  `imageCubeArray` (point shadows), `fillModeNonSolid` (wireframe overlay), `shaderStorageImageWriteWithoutFormat`
  is **not** needed (no compute writes to typed images, §6.4).
- **Do not enable `VK_EXT_depth_clip_enable`** (or, if another feature needs it, every pipeline must
  set `depthClipEnable = true`): NVRHI's `RasterState::depthClipEnable` defaults to `false`
  (nvrhi.h:1149 **[V]**); with the extension enabled NVRHI then disables depth clipping while never
  enabling depth clamp (`// .setDepthClampEnable(??)`, vulkan-graphics.cpp:321, 333–337 **[V]**), which
  leaves out-of-range fragment depths undefined. Melaphyre's pipeline helper always sets
  `depthClipEnable = true` regardless.
- `nvrhi::vulkan::DeviceDesc::maxTimerQueries = 1024` (default 256, vulkan.h **[V]**; §17.3).
- The validation message callback counts errors and warnings; GPU tests assert zero.
- A shader library returning `nvrhi::ShaderHandle` for `(file, entry point, permutation)` from SPIR-V
  compiled at build time (§8).
- Swapchain in a **UNORM** format (`BGRA8_UNORM` or `RGBA8_UNORM`). The SceneRenderer output is
  already sRGB-encoded `RGBA8_UNORM` (§15.5); ImGui samples it directly, the runtime copies it with a
  blit pass.

From Assets: CPU asset classes, `AssetManager::GetAssetVersion`, `OnAssetReloaded`.
From Scene: read-only component access, world transforms, `IsActiveInHierarchy`, the scene's
`DebugDrawList` (lines queued by `Debug.DrawLine`, stored per scene in `Scene/DebugDraw.h`).
From the Editor: overlay options, selection set, pick and screenshot requests.

---

## 3. Conventions

### 3.1 Spaces

World: right-handed, +Y up, metres. View space: right-handed, camera looks down −Z, +X right,
+Y up (Architecture §4.3). glTF content needs no conversion (Assets §11.9).

### 3.2 Matrices: glm ↔ HLSL

glm stores matrices column-major and multiplies column vectors (`M * v`). HLSL's default packing is
`column_major`; DXC compiles it to SPIR-V `RowMajor`-decorated members with `MatrixStride 16`, its
documented flip that preserves D3D memory semantics **[T]**. Therefore: upload `glm::mat4` bytes as
they are and write `mul(Matrix, vector)` in HLSL. Never pass `-Zpr`, never transpose on upload.
The same holds for `StructuredBuffer<float4x4>` (also `RowMajor` **[T]**; do not pass
`-fspv-use-legacy-buffer-matrix-order`).

### 3.3 Clip space and texture coordinates

NVRHI's Vulkan backend sets a negative-height viewport: `vk::Viewport(minX, maxY, width, -height)`
(vulkan-graphics.cpp:535–538 **[V]**). Clip space is therefore D3D-like: NDC +Y is up, framebuffer and
texture row 0 is the top, depth range [0, 1]. Consequences:

- Do not flip Y in projection matrices and do not pass DXC's `-fvk-invert-y`.
- `uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5)`; `ndc = float2(uv.x * 2 - 1, 1 - uv.y * 2)`.
- `SV_Position.xy` in pixel shaders is the pixel centre from the top-left (`OriginUpperLeft` **[T]**).
- Full-screen triangle: `uv = float2((id << 1) & 2, id & 2); position = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1)`.

### 3.4 Winding, mirrored transforms, double-sided

glTF and Melaphyre front faces are counter-clockwise in a right-handed world. Through NVRHI's flipped
viewport a triangle counter-clockwise in NDC is counter-clockwise on screen, so all regular pipelines
use `frontCounterClockwise = true`, `cullMode = Back`.

A draw whose world matrix has a negative determinant (mirroring, [S] glTF §3.7.4) uses a pipeline
variant with `frontCounterClockwise = false` (NVRHI has no dynamic front face). This keeps culling
and `SV_IsFrontFace` correct without shader changes. The vertex shader must also flip the tangent
sign (§11.4). Double-sided materials use `cullMode = None` and flip the normal when `!SV_IsFrontFace`.
Point-light cube faces are rendered with a mirrored view matrix (§12.8) and therefore also use the
`frontCounterClockwise = false` variant.

### 3.5 Reversed-Z projections

Depth clears to **0**, near = 1, far = 0, depth test `GreaterEqual`, `D32` (32-bit float) everywhere.
Formulas (Math module, `Math/Projection.h`; glm's `m[column][row]`):

```cpp
// Gameplay and editor cameras: infinite far plane. z_ndc = zNear / d, d = -z_view.
glm::mat4 PerspectiveReversedZInfinite(float fovY, float aspect, float zNear)
{
	const float f = 1.0f / std::tan(fovY * 0.5f);
	glm::mat4 m(0.0f);
	m[0][0] = f / aspect;
	m[1][1] = f;
	m[2][3] = -1.0f;   // w_clip = -z_view
	m[3][2] = zNear;   // z_clip = zNear
	return m;
}

// Spot and point shadows: finite far. z_ndc = zNear * (zFar - d) / ((zFar - zNear) * d).
glm::mat4 PerspectiveReversedZ(float fovY, float aspect, float zNear, float zFar)
{
	const float f = 1.0f / std::tan(fovY * 0.5f);
	glm::mat4 m(0.0f);
	m[0][0] = f / aspect;
	m[1][1] = f;
	m[2][2] = zNear / (zFar - zNear);
	m[2][3] = -1.0f;
	m[3][2] = zFar * zNear / (zFar - zNear);
	return m;
}

// Orthographic cameras and shadow cascades, bounds in view space: z in [zMinView, zMaxView],
// zMaxView (nearest to the eye/light) maps to 1. Camera: OrthographicReversedZ(-w, w, -h, h, -far, -near).
glm::mat4 OrthographicReversedZ(float left, float right, float bottom, float top, float zMinView, float zMaxView)
{
	glm::mat4 m(1.0f);
	m[0][0] = 2.0f / (right - left);
	m[1][1] = 2.0f / (top - bottom);
	m[2][2] = 1.0f / (zMaxView - zMinView);
	m[3][0] = -(right + left) / (right - left);
	m[3][1] = -(top + bottom) / (top - bottom);
	m[3][2] = -zMinView / (zMaxView - zMinView);
	return m;
}
```

`CameraComponent::FarClip` does not clip with the infinite projection; it bounds CPU culling, the
shadow distance default and cluster depth (Architecture §4.3 asks for infinite far). Linear view
depth from device depth `z`: infinite `d = zNear / z`; finite `d = zNear * zFar / (z * (zFar - zNear) + zNear)`;
orthographic `d = near + (1 - z) * (far - near)`. `ViewConstants::DepthUnpack` (§7.4) encodes the
perspective cases as `d = 1 / (z * A + B)`: infinite `A = 1/zNear, B = 0`; finite
`A = (zFar - zNear)/(zNear * zFar), B = 1/zFar`.

### 3.6 Colour, units, exposure

- Colour fields in components and materials are **sRGB-encoded** (Assets §11.10); the CPU converts
  them with the exact sRGB EOTF when filling GPU constants. Alpha is linear. Vertex colours and
  textures marked `Linear`/`Normal` are linear; `Color` textures are sampled through sRGB formats.
- All lighting happens in linear HDR (`RGBA16_FLOAT`).
- **Light scale**: a light's GPU colour is `π × linear(Color) × Intensity`. With Lambert's `1/π`
  this makes a white surface facing a directional light of intensity 1 reflect radiance 1 (Unity-like
  artist units). Point/spot intensities are candela-like: radiance scale at distance `d` is
  `π × linear(Color) × Intensity × window / d²` (§12.2).
- The environment (sky light) is radiance: `linear(HDRI) × SkyLight.Intensity`; a uniform white sky
  of radiance 1 lights a white Lambertian surface to radiance 1 as well.
- Emissive output radiance = `linear(Emissive) × EmissiveIntensity × texture` (no π).
- Exposure multiplies the HDR scene before tonemapping: `2^Exposure` (manual EV compensation), times
  the auto-exposure factor when enabled (§15.1).

---

## 4. Module and file layout

```text
Melaphyre/src/Melaphyre/Renderer/
  Renderer.h/.cpp                 frame begin/end hooks, owns RendererContext, upload command list
  RendererContext.h/.cpp          shared state: layouts, samplers, default textures, BRDF LUT,
                                  shadow maps, pipeline/binding/framebuffer caches, transient pool
  SceneRenderer.h/.cpp            one per viewport
  SceneRendererSettings.h         quality settings (shadows, AO quality, diffuse model, limits)
  RenderView.h                    camera/view description
  RenderScene.h/.cpp              extraction, culling, sorting, lights, shadow selection, pick table
  RenderGraph.h/.cpp              pass declaration, transient textures, profiling scopes
  RenderPasses/*.h/.cpp           ShadowPass, PrepassPass, AmbientOcclusionPass, ForwardOpaquePass,
                                  SkyboxPass, TransparentPass, ExposurePass, BloomPass,
                                  CompositePass, FXAAPass, OverlayPass, ReadbackPass
  RenderResourceCache.h/.cpp      AssetHandle -> GPU mesh/texture/material/IBL/font; uploads
  GpuMesh.h, GpuMaterial.h, GpuTexture.h
  MipGenerator.h/.cpp             GPU mip chains (§9.2)
  IBLProcessor.h/.cpp             equirect->cube, GGX prefilter, SH9, BRDF LUT (§14)
  CascadedShadows.h/.cpp          pure math, unit-tested (§12.4)
  ShadowAtlas.h/.cpp              spot tiles / point cube slots
  PipelineCache.h/.cpp            PipelineKey -> nvrhi::GraphicsPipelineHandle
  BindingCache.h/.cpp             BindingSetDesc + layout -> nvrhi::BindingSetHandle (LRU)
  GpuProfiler.h/.cpp              timer queries (§17.3)
  TextLayout.h/.cpp               UTF-8 text -> glyph quads (pure CPU, unit-tested)
  ShaderInterop.cpp               static_asserts for every shared struct (§7.4)
  PickingReadback.h/.cpp, ScreenshotCapture.h/.cpp
Melaphyre/shaders/
  Include/ShaderInterop/*.h       structs shared by C++ and HLSL (§7.4)
  Include/*.hlsli                 Bindings, Common, ColorSpace, BRDF, Lighting, Shadows, IBL,
                                  Octahedral, Noise, PoissonDisk (generated), Fullscreen, Material, Tonemapping
  *.hlsl                          passes (§8)
```

`Melaphyre/shaders/Include` is a private include directory of the `Melaphyre` target, so C++ writes
`#include "ShaderInterop/ViewConstants.h"`.

---

## 5. Frame structure

### 5.1 Per-frame flow (main thread)

```text
Renderer::BeginFrame()
    RendererContext: resolve readbacks (picks, screenshots), resolve GPU timers,
    advance transient pool and binding cache (evict entries unused for 8 frames)
upload command list:  RenderResourceCache::ProcessPending()   // new/changed assets: buffers,
                                                                // textures + mips, materials, IBL
main command list:    open(); write FrameConstants (volatile)
    for each active SceneRenderer: Render(commandList, scene, view, options)
    editor: ImGui pass   |   runtime: blit Output -> swapchain
    close()
device->executeCommandLists({ upload, main }); set event queries for this frame's readbacks
Renderer::EndFrame(): present; device->runGarbageCollection()  // "at least once per frame", nvrhi.h:3886-3889 [V]
```

### 5.2 Threading

Extraction, recording and submission run on the main thread (AGENTS.md). Nothing here is
multithreaded in 1.0; `RenderScene` keeps extraction separable from recording so culling can move to
jobs later.

### 5.3 NVRHI behaviours that shape the design

| Behaviour | Consequence |
|-----------|-------------|
| Non-volatile `writeBuffer` ends the current render pass (vkCmdUpdateBuffer ≤ 64 KiB, else upload buffer + copy; vulkan-buffer.cpp:444–505 **[V]**) | all buffer writes of a frame happen before the first render pass of each SceneRenderer |
| Volatile constant buffers: each `writeBuffer` claims a version; versions are recycled when the command list completes; too few versions is an **error message** ("maxVersions … insufficient", vulkan-buffer.cpp:271–381 **[V]**) | `maxVersions = 16` for FrameConstants and each ViewConstants buffer (one write per frame) |
| Binding a set containing a volatile CB not yet written in this command list is an error (vulkan-resource-bindings.cpp:986–991 **[V]**) | write Frame/View constants at the start of the command list |
| Each binding set creates its own `VkDescriptorPool` (vulkan-resource-bindings.cpp:325–345 **[V]**) | never create binding sets per frame: `BindingCache` keyed by `std::hash<nvrhi::BindingSetDesc>` (nvrhi.h:3991–3999 **[V]**) + layout pointer |
| Framebuffer attachments always use `loadOp = eLoad`, `storeOp = eStore` (vulkan-graphics.cpp:76–81 **[V]**) | clear explicitly with `clearTextureFloat`/`clearDepthStencilTexture`/`clearTextureUInt` |
| `setComputeState`, `writeTexture`, `clearDepthStencilTexture`, timer queries end the render pass (vulkan-compute.cpp:114, vulkan-texture.cpp:498, 649, vulkan-queries.cpp:118, 134 **[V]**) | place them between passes |
| Upload memory of a command list is freed only when the command list object is destroyed (nvrhi.h:3323–3331 **[V]**) | asset uploads use a dedicated upload command list; recreate it when `getInternalMemoryUsage().uploadBytes > 256 MiB` (after the GPU finished it) |
| Automatic barriers on by default | keep them; after upload call `setPermanentTextureState(texture, ShaderResource)` for static asset textures to remove them from tracking |
| `createGraphicsPipeline(desc, IFramebuffer*)` is `[[deprecated]]` (nvrhi.h:3852 **[V]**) | use the `FramebufferInfo` overload (the deprecated one fails our `/WX` build) |

### 5.4 Render graph (deliberately simple)

```cpp
class RenderPass
{
public:
	virtual ~RenderPass() = default;
	virtual const char* GetName() const = 0;
	virtual bool IsEnabled(const RenderContext& context) const = 0;
	virtual void Setup(RenderGraphBuilder& builder, const RenderContext& context) = 0;   // declare reads/writes/creates
	virtual void Execute(RenderPassContext& passContext) = 0;                            // record commands
};

struct RenderGraphTextureDesc
{
	uint32_t Width = 0, Height = 0, MipLevels = 1, ArraySize = 1;
	nvrhi::Format Format = nvrhi::Format::UNKNOWN;
	bool RenderTarget = true;
	bool UnorderedAccess = false;
	const char* DebugName = nullptr;
};

class RenderGraph
{
public:
	RenderGraphResource CreateTexture(const RenderGraphTextureDesc& desc);   // transient, pooled
	RenderGraphResource ImportTexture(nvrhi::ITexture* texture);           // persistent (Output, SceneDepth, shadow maps)
	void AddPass(RenderPass& pass);                                         // declaration order = execution order
	void Execute(nvrhi::ICommandList* commandList, GpuProfiler& profiler);
	nvrhi::ITexture* GetTexture(RenderGraphResource resource) const;
};
```

- Pass objects are owned by the SceneRenderer and live as long as it: no per-frame allocations
  (all vectors keep their capacity across `Reset()`).
- Execution order is the declaration order (no reordering). Disabled passes are skipped; a
  transient that is written but never read by an enabled pass raises a debug warning.
- Transients come from `RendererContext::TransientPool` (keyed by desc, first-fit, deterministic
  order): acquired at the first pass that uses them, released after the last one, so a second
  SceneRenderer recorded later in the same frame reuses the same textures (NVRHI barriers handle the
  hazards). Pool entries unused for 4 frames are destroyed. Deterministic acquisition keeps the
  `BindingCache` hitting every frame.
- `Execute` wraps every pass in `beginMarker/endMarker` and a GPU timer (§17.3).
- Debug views: the editor can display any named transient (depth, normals, AO, bloom) by copying it
  into the output with `Blit.hlsl` (`DebugView` in ViewConstants selects shading debug modes).

### 5.5 Resize and multiple viewports

`SetViewportSize(w, h)` records the new size; the next `Render` recreates size-dependent persistent
targets (handles released; NVRHI keeps them alive until in-flight command lists finish, no
`waitForIdle`). Zero width or height: `Render` returns immediately. Each SceneRenderer owns its
persistent targets and volatile buffers; shadow maps, transients, caches and pipelines are shared
through `RendererContext`.

---

## 6. Resources

### 6.1 Per-SceneRenderer targets (W×H = viewport)

| Resource | Format | Size | Lifetime | Clear | Producer → consumers |
|----------|--------|------|----------|-------|----------------------|
| `SceneDepth` | `D32` | W×H | persistent | 0.0 | prepass → GTAO, forward (test), skybox, transparent, overlays (read-only) |
| `PrepassNormal` | `RG16_FLOAT` (octahedral, view space) | W×H | transient | (0,0) | prepass → GTAO |
| `EntityID` | `R32_UINT` | W×H | persistent, editor only | 0 | prepass, icon pick → picking copy |
| `AODepthMips` | `R32_FLOAT`, 5 mips | AO res | transient | — | GTAO |
| `AOTerm`, `AOTermPong` | `R8_UNORM` | AO res | transient | — | GTAO main/denoise |
| `AOEdges` | `R8_UNORM` | AO res | transient | — | GTAO main → denoise |
| `AmbientOcclusion` | `R8_UNORM` | W×H | transient | — | GTAO → forward (white 1×1 when disabled) |
| `HDRColor` | `RGBA16_FLOAT` | W×H | transient | skybox: 0; solid colour: linear(`BackgroundColor`) | forward → … → composite |
| `BloomChain` | `RGBA16_FLOAT`, ≤ 6 mips | ⌈W/2⌉×⌈H/2⌉ | transient | — | bloom → composite |
| `SelectionMask` | `R8_UNORM` | W×H | transient, editor | 0 | selection mask → outline |
| `LDRColor` | `RGBA8_UNORM` (sRGB-encoded, luma in A) | W×H | transient | — | composite → FXAA |
| `Output` | `RGBA8_UNORM` (sRGB-encoded) | W×H | persistent | — | FXAA/composite → overlays → editor/runtime/screenshot |
| `ExposureBuffer` | structured, 4 floats | — | persistent | EV 0 | exposure → bloom, composite |
| `LuminanceHistogram` | raw buffer, 256 × uint | — | transient | 0 (`clearBufferUInt`) | histogram → exposure |

AO resolution: High = W×H, Medium/Low = ⌈W/2⌉×⌈H/2⌉. Approximate memory at 1920×1080: 70 MiB per
viewport (transients shared between viewports).

`RGBA16_FLOAT` is used for bloom instead of `R11G11B10_FLOAT` because colour-attachment and blend
support for `B10G11R11_UFLOAT_PACK32` is optional in Vulkan **[U]** (verified at start-up anyway, §6.4).

### 6.2 Shared resources (`RendererContext`)

| Resource | Format / size | Notes |
|----------|---------------|-------|
| Cascade shadow map | `D32` Texture2DArray 2048² × 4 | one per context, reused by every SceneRenderer sequentially |
| Spot shadow atlas | `D32` 2048² (16 tiles of 512²) | |
| Point shadow cubes | `D32` TextureCubeArray 512² × 6 × 4 | needs `imageCubeArray` |
| BRDF LUT | `RG16_FLOAT` 128² | computed at start-up (§14.2) |
| Default textures | white/black/flat-normal 2D `RGBA8`, black cube `RGBA16_FLOAT` 1², white `R8` 1² | missing inputs |
| Zero SH buffer | 9 × `float4` | no sky light |
| Samplers | §7.5 | |
| Binding layouts | §7.2 | |
| Caches | pipelines, binding sets, framebuffers, transient pool | |

Per environment map (`RenderResourceCache`, §14.1): radiance cube `RGBA16_FLOAT` S² with full mips,
prefiltered cube `RGBA16_FLOAT` 256² × 6 mips, SH buffer 9 × `float4`.

### 6.3 Vertex and index formats

Two vertex streams (position-only passes bind only stream 0):

| Stream | Attribute | Format | Offset | Stride |
|--------|-----------|--------|--------|--------|
| 0 | Position | `RGB32_FLOAT` | 0 | 12 |
| 1 | Normal | `RGB32_FLOAT` | 0 | 52 |
| 1 | Tangent (xyz, w = ±1) | `RGBA32_FLOAT` | 12 | 52 |
| 1 | UV0 | `RG32_FLOAT` | 28 | 52 |
| 1 | UV1 | `RG32_FLOAT` | 36 | 52 |
| 1 | Colour (linear) | `RGBA16_FLOAT` | 44 | 52 |

NVRHI's Vulkan backend assigns vertex locations **sequentially in `VertexAttributeDesc` order** and
ignores HLSL semantic names (vulkan-shader.cpp:174–196 **[V]**); DXC assigns input locations in
declaration order unless annotated. Every vertex shader input therefore carries an explicit
`[[vk::location(N)]]` (compiles as expected **[T]**) equal to the attribute's index in the input
layout it is used with. Three input layouts:

| Layout | Attributes (location) | Used by |
|--------|----------------------|---------|
| `Full` | Position 0, Normal 1, Tangent 2, UV0 3, UV1 4, Colour 5 | prepass, forward, transparent, selection mask |
| `PositionOnly` | Position 0 | opaque shadows |
| `PositionUV` | Position 0, UV0 1, UV1 2 | alpha-masked shadows |

```cpp
const nvrhi::VertexAttributeDesc fullLayout[] = {
	nvrhi::VertexAttributeDesc().setName("POSITION").setFormat(nvrhi::Format::RGB32_FLOAT).setBufferIndex(0).setOffset(0).setElementStride(12),
	nvrhi::VertexAttributeDesc().setName("NORMAL").setFormat(nvrhi::Format::RGB32_FLOAT).setBufferIndex(1).setOffset(0).setElementStride(52),
	nvrhi::VertexAttributeDesc().setName("TANGENT").setFormat(nvrhi::Format::RGBA32_FLOAT).setBufferIndex(1).setOffset(12).setElementStride(52),
	nvrhi::VertexAttributeDesc().setName("TEXCOORD0").setFormat(nvrhi::Format::RG32_FLOAT).setBufferIndex(1).setOffset(28).setElementStride(52),
	nvrhi::VertexAttributeDesc().setName("TEXCOORD1").setFormat(nvrhi::Format::RG32_FLOAT).setBufferIndex(1).setOffset(36).setElementStride(52),
	nvrhi::VertexAttributeDesc().setName("COLOR0").setFormat(nvrhi::Format::RGBA16_FLOAT).setBufferIndex(1).setOffset(44).setElementStride(52),
};
```

Indices: `R16_UINT` when every submesh has ≤ 65536 vertices, else `R32_UINT`; per-submesh indices are
relative and drawn with `DrawArguments::startVertexLocation = BaseVertex` (passed as `vertexOffset`
to `vkCmdDrawIndexed`, vulkan-graphics.cpp:696–706 **[V]**). Primitive restart is never enabled
(NVRHI only sets the topology). `SV_InstanceID` maps to `InstanceIndex`, which includes
`firstInstance` on Vulkan (no `-fvk-support-nonzero-base-instance`) **[T]**: shaders never combine
`SV_InstanceID` with a non-zero `startInstanceLocation`.

### 6.4 Start-up format check

`RendererContext` verifies with `device->queryFormatSupport(format)` that every format above has the
needed `FormatSupport` bits (`RenderTarget`, `Blendable` for HDR/bloom/LDR, `DepthStencil`,
`ShaderSample`, `VertexBuffer` for the vertex formats). A missing capability is a fatal start-up error
with a message naming the format (no silent fallback). No pass writes typed storage images: compute is
used only for buffers (histogram, exposure, SH), every image is written as a render target. This
avoids optional storage formats (`R8`, `R16F`, `R11G11B10F`) and `*WithoutFormat` features.

---

## 7. Binding model

### 7.1 Spaces

| Space (= descriptor set) | Frequency | Contents |
|--------------------------|-----------|----------|
| 0 Frame | once per frame | `FrameConstants` (volatile CB), BRDF LUT, 4 static samplers |
| 1 View (or pass) | per view, per pass | `ViewConstants` (volatile), lights, shadows, IBL, AO; post passes put their own inputs here |
| 2 Material | per material | `MaterialConstants`, 5 textures, 5 samplers |
| push constants | per draw / dispatch | `DrawConstants` (16 B: the draw's first instance) or pass parameters (≤ 128 B, nvrhi.h:81 **[V]**) |

Mesh draws are instanced ([Instancing.md](Instancing.md)): every layout of a pass that draws meshes (view,
view-lite, shadow, overlay mesh) also holds the frame's instance buffers in space 1 at `t9`
(`InstanceData`: world matrix rows, pick ID, flags) and `t10` (the instance index list).

All layouts use `setRegisterSpaceAndDescriptorSet(space)`: NVRHI then places each layout at the
descriptor set equal to its register space and fills holes with an empty set layout, independent of
the order in `GraphicsPipelineDesc::bindingLayouts` (vulkan-resource-bindings.cpp:1030–1129 **[V]**).
The flag must be identical for all layouts of one pipeline (NVRHI validation). Shadow pipelines omit
space 0 and 2 where unused.

Register → binding mapping uses NVRHI's default `VulkanBindingOffsets` (t 0, s 128, b 256, u 384;
nvrhi.h:2072–2083, vulkan-resource-bindings.cpp:47–75 **[V]**) and the matching DXC flags (§8.1);
`register(b0, space1)` becomes `DescriptorSet 1, Binding 256` **[T]**.

Push constants: NVRHI supports one `PushConstants` item across all layouts of a pipeline and uses the
visibility of the layout that holds it (vulkan-resource-bindings.cpp:1110–1121 **[V]**). It lives in
the space-1 layout of every pipeline. `setPushConstants` must be called after `setGraphicsState`
(it uses the current pipeline layout, vulkan-commandlist.cpp:123–128 **[V]**) and before each draw
whose data changes.

### 7.2 Layout creation

```cpp
nvrhi::BindingLayoutHandle CreateFrameLayout(nvrhi::IDevice* device)
{
	nvrhi::BindingLayoutDesc desc;
	desc.setVisibility(nvrhi::ShaderType::All)
		.setRegisterSpaceAndDescriptorSet(0)
		.addItem(nvrhi::BindingLayoutItem::VolatileConstantBuffer(0))   // FrameConstants
		.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0))              // BRDF LUT
		.addItem(nvrhi::BindingLayoutItem::Sampler(0))                  // LinearClamp
		.addItem(nvrhi::BindingLayoutItem::Sampler(1))                  // LinearWrap
		.addItem(nvrhi::BindingLayoutItem::Sampler(2))                  // PointClamp
		.addItem(nvrhi::BindingLayoutItem::Sampler(3));                 // ShadowCompare
	return device->createBindingLayout(desc);
}

nvrhi::BindingLayoutHandle CreateViewLayout(nvrhi::IDevice* device)
{
	nvrhi::BindingLayoutDesc desc;
	desc.setVisibility(nvrhi::ShaderType::AllGraphics)
		.setRegisterSpaceAndDescriptorSet(1)
		.addItem(nvrhi::BindingLayoutItem::VolatileConstantBuffer(0))   // ViewConstants
		.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(0))     // Lights
		.addItem(nvrhi::BindingLayoutItem::Texture_SRV(1))              // CascadeShadowMap (Texture2DArray)
		.addItem(nvrhi::BindingLayoutItem::Texture_SRV(2))              // SpotShadowAtlas
		.addItem(nvrhi::BindingLayoutItem::Texture_SRV(3))              // PointShadowCubes (TextureCubeArray)
		.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(4))     // ShadowData
		.addItem(nvrhi::BindingLayoutItem::Texture_SRV(5))              // PrefilteredEnvironment (TextureCube)
		.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(6))     // EnvironmentSH (9 x float4)
		.addItem(nvrhi::BindingLayoutItem::Texture_SRV(7))              // AmbientOcclusion
		.addItem(nvrhi::BindingLayoutItem::Texture_SRV(8))              // RadianceEnvironment (skybox)
		.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(9))     // g_Instances (InstanceData)
		.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(10))    // g_InstanceIndices (per pass)
		.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(Interop::DrawConstants)));
	return device->createBindingLayout(desc);
}

nvrhi::BindingLayoutHandle CreateMaterialLayout(nvrhi::IDevice* device)
{
	nvrhi::BindingLayoutDesc desc;
	desc.setVisibility(nvrhi::ShaderType::AllGraphics)
		.setRegisterSpaceAndDescriptorSet(2)
		.addItem(nvrhi::BindingLayoutItem::ConstantBuffer(0));          // MaterialConstants (static)
	for (uint32_t slot = 0; slot < 5; ++slot)                           // BaseColor, MetallicRoughness, Normal, Occlusion, Emissive
	{
		desc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(slot));
		desc.addItem(nvrhi::BindingLayoutItem::Sampler(slot));
	}
	return device->createBindingLayout(desc);
}
```

Shadow pipelines use a space-1 layout that holds the instance buffers (`StructuredBuffer_SRV(9)` and `(10)`,
Docs/Design/Instancing.md §3) and `PushConstants(0, sizeof(Interop::ShadowDrawConstants))`.
Post-processing, GTAO, IBL and overlay passes define their own space-1 layouts (inputs as `Texture_SRV`,
outputs as render targets, parameters as push constants). Binding sets: Frame (one), View (per
SceneRenderer; recreated through the cache when the AO texture, IBL textures or sizes change),
Material (per material, rebuilt on version change), pass sets through `BindingCache`.

### 7.3 HLSL declarations (`Include/Bindings.hlsli`)

```hlsl
#include "ShaderInterop/FrameConstants.h"
#include "ShaderInterop/ViewConstants.h"
#include "ShaderInterop/MaterialConstants.h"
#include "ShaderInterop/DrawConstants.h"
#include "ShaderInterop/LightData.h"

ConstantBuffer<FrameConstants> g_Frame : register(b0, space0);
Texture2D<float2> g_BRDFLut : register(t0, space0);
SamplerState g_LinearClamp : register(s0, space0);
SamplerState g_LinearWrap : register(s1, space0);
SamplerState g_PointClamp : register(s2, space0);
SamplerComparisonState g_ShadowCompare : register(s3, space0);

ConstantBuffer<ViewConstants> g_View : register(b0, space1);
StructuredBuffer<LightData> g_Lights : register(t0, space1);
Texture2DArray<float> g_CascadeShadowMap : register(t1, space1);
Texture2D<float> g_SpotShadowAtlas : register(t2, space1);
TextureCubeArray<float> g_PointShadowCubes : register(t3, space1);
StructuredBuffer<ShadowData> g_ShadowData : register(t4, space1);
TextureCube<float4> g_PrefilteredEnvironment : register(t5, space1);
StructuredBuffer<float4> g_EnvironmentSH : register(t6, space1);
Texture2D<float> g_AmbientOcclusion : register(t7, space1);
TextureCube<float4> g_RadianceEnvironment : register(t8, space1);
StructuredBuffer<InstanceData> g_Instances : register(t9, space1);      // Include/MeshInstances.hlsli
StructuredBuffer<uint> g_InstanceIndices : register(t10, space1);
[[vk::push_constant]] ConstantBuffer<DrawConstants> g_Draw;

ConstantBuffer<MaterialConstants> g_Material : register(b0, space2);
Texture2D<float4> g_BaseColorMap : register(t0, space2);
Texture2D<float4> g_MetallicRoughnessMap : register(t1, space2);
Texture2D<float4> g_NormalMap : register(t2, space2);
Texture2D<float4> g_OcclusionMap : register(t3, space2);
Texture2D<float4> g_EmissiveMap : register(t4, space2);
SamplerState g_BaseColorSampler : register(s0, space2);
SamplerState g_MetallicRoughnessSampler : register(s1, space2);
SamplerState g_NormalSampler : register(s2, space2);
SamplerState g_OcclusionSampler : register(s3, space2);
SamplerState g_EmissiveSampler : register(s4, space2);
```

`[[vk::push_constant]] ConstantBuffer<T>` compiles without a binding decoration **[T]**.

### 7.4 Shared structures (`Include/ShaderInterop/*.h`)

One header per structure, included by C++ and HLSL, so field order cannot diverge:

```cpp
// ShaderInterop/InteropBase.h
#pragma once

#ifdef __cplusplus
	#include <glm/glm.hpp>

	#include <cstdint>

	#define MP_INTEROP_BEGIN namespace Melaphyre::Interop {
	#define MP_INTEROP_END }
	#define MP_INTEROP_CONSTANT(type, name, value) inline constexpr type name = value;

namespace Melaphyre::Interop {

	using float2 = glm::vec2;
	using float3 = glm::vec3;
	using float4 = glm::vec4;
	using float4x4 = glm::mat4;
	using uint = uint32_t;

}
#else
	#define MP_INTEROP_BEGIN
	#define MP_INTEROP_END
	#define MP_INTEROP_CONSTANT(type, name, value) static const type name = value;
#endif
```

Authoring rules (make DXC's default Vulkan layout identical to D3D packing and to C++):

1. Members are `float4x4`, `float4`, `uint4`, or groups that fill 16 bytes exactly: `float3 + float`,
   `float3 + uint`, `float2 + float2`, four scalars.
2. Arrays only of 16-byte types. A scalar after a `float[3]` array lands at offset 480 with DXC's
   default layout and at 468 with `-fvk-use-dx-layout` **[T]**: scalar arrays are forbidden.
3. Every struct size is a multiple of 16 (push-constant structs: multiple of 4).
4. No `bool` (4 bytes in HLSL, 1 in C++); use `uint` flags.
5. Explicit padding members are named `Padding0`, `Padding1`, …
6. Never define `GLM_FORCE_DEFAULT_ALIGNED_GENTYPES`/`GLM_FORCE_INTRINSICS` (would change
   `glm::vec3` alignment); the static_asserts below catch it.

Do **not** compile with `-fvk-use-dx-layout`: it permits layouts that are only legal with the optional
`scalarBlockLayout` feature (the offset-468 case), which the validation layer reports.

```cpp
// ShaderInterop/FrameConstants.h
MP_INTEROP_BEGIN
struct FrameConstants
{
	float Time;           // 0, seconds since start (scene time when playing)
	float DeltaTime;      // 4
	uint FrameIndex;      // 8
	uint Padding0;        // 12
};                        // 16
MP_INTEROP_END

// ShaderInterop/ViewConstants.h
MP_INTEROP_CONSTANT(uint, ViewFlagOrthographic, 1u << 0)
MP_INTEROP_CONSTANT(uint, ViewFlagShadows, 1u << 1)
MP_INTEROP_CONSTANT(uint, ViewFlagEnvironment, 1u << 2)
MP_INTEROP_CONSTANT(uint, ViewFlagAmbientOcclusion, 1u << 3)
MP_INTEROP_CONSTANT(uint, ViewFlagEditor, 1u << 4)
MP_INTEROP_CONSTANT(uint, NoShadowedLight, 0xFFFFFFFFu)

MP_INTEROP_BEGIN
struct ViewConstants
{
	float4x4 View;                       // 0
	float4x4 Projection;                 // 64
	float4x4 ViewProjection;             // 128
	float4x4 InverseView;                // 192
	float4x4 InverseProjection;          // 256
	float4x4 InverseViewProjection;      // 320
	float3 CameraPosition;               // 384
	float NearClip;                      // 396
	float2 ViewportSize;                 // 400
	float2 InvViewportSize;              // 408
	float4 DepthUnpack;                  // 416: x = A, y = B (d = 1 / (z*A + B)); z = ortho near; w = ortho far
	uint LightCount;                     // 432
	uint ShadowedDirectionalLight;       // 436: index into g_Lights or NoShadowedLight
	uint ViewFlags;                      // 440
	uint DebugView;                      // 444: 0 = none, 1 base colour, 2 normal, 3 AO, 4 cascades, 5 roughness, 6 metallic
	float EnvironmentIntensity;          // 448
	float EnvironmentRotation;           // 452: radians about +Y
	float PrefilteredMipCount;           // 456
	float SkyboxBlur;                    // 460
	float AOIntensity;                   // 464
	float ShadowDistance;                // 468
	float CascadeBlendFraction;          // 472
	float MaxShadowFilterTexels;         // 476
	float4x4 CascadeViewProjection[4];   // 480
	float4 CascadeSplits;                // 736: view-space distance where cascade i ends
	float4 CascadeTexelWorldSize;        // 752
	float4 CascadeDepthRange;            // 768: zMaxView - zMinView of cascade i (world units)
	float4 ShadowMapParams;              // 784: cascade res, 1/cascade res, spot tile res, point res
};                                       // 800
MP_INTEROP_END

// ShaderInterop/MaterialConstants.h
MP_INTEROP_BEGIN
struct MaterialConstants
{
	float4 BaseColorFactor;      // 0: linear rgb, linear a
	float3 EmissiveFactor;       // 16: linear(Emissive) * EmissiveIntensity
	float AlphaCutoff;           // 28
	float Metallic;              // 32
	float Roughness;             // 36: perceptual
	float NormalScale;           // 40
	float OcclusionStrength;     // 44
	float3 UVTransformRow0;      // 48: (cos*sx, sin*sy, ox)  (Assets §11.10)
	uint UVSetMask;              // 60: bit i set = slot i samples UV1 (0 base, 1 mr, 2 normal, 3 occlusion, 4 emissive)
	float3 UVTransformRow1;      // 64: (-sin*sx, cos*sy, oy)
	uint Padding0;               // 76
};                               // 80
MP_INTEROP_END

// ShaderInterop/DrawConstants.h  (per-instance data and push constants; Instancing.md §3)
MP_INTEROP_CONSTANT(uint, InstanceFlagMirrored, 1u << 0)
MP_INTEROP_CONSTANT(uint, InstanceFlagReceiveShadows, 1u << 1)

MP_INTEROP_BEGIN
struct InstanceData              // structured buffer t9, space 1
{
	float4 WorldRow0;            // 0: affine world matrix rows (translation in w)
	float4 WorldRow1;            // 16
	float4 WorldRow2;            // 32
	uint PickID;                 // 48: 0 = not pickable
	uint Flags;                  // 52: InstanceFlag*, bits 8-15 LOD level + 1
	uint Padding0;               // 56
	uint Padding1;               // 60
};                               // 64
struct DrawConstants
{
	uint FirstInstance;          // 0: into the instance index list (t10)
	uint Padding0;               // 4
	uint Padding1;               // 8
	uint Padding2;               // 12
};                               // 16
struct ShadowDrawConstants
{
	float4x4 ShadowViewProjection; // 0
	uint FirstInstance;            // 64
	uint Padding0, Padding1, Padding2;
};                                 // 80
MP_INTEROP_END

// ShaderInterop/LightData.h
MP_INTEROP_CONSTANT(uint, LightTypeDirectional, 0)
MP_INTEROP_CONSTANT(uint, LightTypePoint, 1)
MP_INTEROP_CONSTANT(uint, LightTypeSpot, 2)

MP_INTEROP_BEGIN
struct LightData
{
	float3 Position;             // 0 (world)
	float Range;                 // 12
	float3 Color;                // 16: pi * linear(Color) * Intensity
	uint TypeAndShadow;          // 28: bits 0-7 type, bits 8-31 = shadow index + 1 (0 = none)
	float3 Direction;            // 32: direction the light travels (forward, -Z of the entity)
	float SpotScale;             // 44: 1 / max(1e-3, cos(inner) - cos(outer))
	float SpotOffset;            // 48: -cos(outer) * SpotScale
	float ShadowSoftness;        // 52
	float ShadowBias;            // 56
	float ShadowNormalBias;      // 60
};                               // 64
struct ShadowData
{
	float4x4 ViewProjection;     // 0: spot (world -> shadow clip)
	float4 AtlasScaleOffset;     // 64: spot: atlasUV = tileUV * xy + zw
	float NearPlane;             // 80
	float FarPlane;              // 84
	float TexelSizeAtUnitDepth;  // 88: 2 * tan(fov/2) / resolution
	uint Layer;                  // 92: point: cube index; spot: tile index
};                               // 96
MP_INTEROP_END
```

```cpp
// Renderer/ShaderInterop.cpp
static_assert(sizeof(Interop::FrameConstants) == 16);
static_assert(sizeof(Interop::ViewConstants) == 800);
static_assert(offsetof(Interop::ViewConstants, CameraPosition) == 384);
static_assert(offsetof(Interop::ViewConstants, DepthUnpack) == 416);
static_assert(offsetof(Interop::ViewConstants, EnvironmentIntensity) == 448);
static_assert(offsetof(Interop::ViewConstants, CascadeViewProjection) == 480);
static_assert(offsetof(Interop::ViewConstants, ShadowMapParams) == 784);
static_assert(sizeof(Interop::MaterialConstants) == 80);
static_assert(offsetof(Interop::MaterialConstants, UVSetMask) == 60);
static_assert(sizeof(Interop::InstanceData) == 64);
static_assert(sizeof(Interop::DrawConstants) == 16 && sizeof(Interop::DrawConstants) <= nvrhi::c_MaxPushConstantSize);
static_assert(sizeof(Interop::ShadowDrawConstants) == 80);
static_assert(sizeof(Interop::LightData) == 64);
static_assert(offsetof(Interop::LightData, TypeAndShadow) == 28);
static_assert(sizeof(Interop::ShadowData) == 96);
static_assert(std::is_standard_layout_v<Interop::ViewConstants> && std::is_trivially_copyable_v<Interop::ViewConstants>);
// …one offsetof per member for every struct; generated list kept next to the header.
```

The layouts in this section match DXC's output for the equivalent declarations (offsets 128, 140,
144, 152, 160, 176 for `float3`, `float`, `float2`, `float2`, `float4`, `float4x4[4]` sequences;
`LightData` offsets 0/12/16/28/32/44/48/52/56/60, `ArrayStride 64`) **[T]**. The GPU round-trip test
(§20.2) proves every member.

Pass push constants (C++ mirrors with `static_assert(sizeof)` in the same file):

| Struct | Fields | Size |
|--------|--------|------|
| `BloomConstants` | `float2 SourceTexelSize; float Threshold; float Knee; float FilterRadius; uint Flags;` (bit 0 = first pass, bit 1 = auto exposure) `float ExposureMultiplier;` `uint Padding0;` | 32 |
| `HistogramConstants` | `uint2 InputSize; float MinLogLuminance; float InvLogLuminanceRange;` | 16 |
| `ExposureConstants` | `float MinLogLuminance, LogLuminanceRange, DeltaTime, SpeedBrighten, SpeedDarken, LowPercentile, HighPercentile, KeyValue, MinEV, MaxEV; uint Reset, Padding0;` | 48 |
| `CompositeConstants` | `float ExposureMultiplier; float BloomIntensity; float Gamma; uint Flags;` (bit 0 auto exposure, bit 1 bloom, bit 2 luma in alpha) | 16 |
| `FXAAConstants` | `float2 InvTextureSize; float Subpixel; float EdgeThreshold; float EdgeThresholdMin; uint Padding0;` | 24 |
| `GTAOConstants` | `float2 ViewportPixelSize; float2 NDCToViewMul; float2 NDCToViewAdd; float EffectRadius; float EffectFalloffRange; float RadiusMultiplier; float SampleDistributionPower; float FinalValuePower; float DepthMipSamplingOffset; uint SliceCount; uint StepsPerSlice; float DenoiseBlurBeta; uint Padding0;` | 64 |
| `MipConstants` | `uint2 SourceSize; uint SourceMip; uint ArraySlice;` | 16 |
| `IBLConstants` | `uint Face; uint SampleCount; float PerceptualRoughness; float SourceTexelSolidAngle; float SourceMipCount; float FaceSize; uint Padding0, Padding1;` | 32 |
| `OverlayConstants` | `float4 Color; float Thickness; uint Mode; float2 Padding;` | 32 |

### 7.5 Samplers

| Sampler | Filter (min/mag/mip) | Address | Other |
|---------|---------------------|---------|-------|
| `LinearClamp` | linear/linear/linear | clamp | |
| `LinearWrap` | linear/linear/linear | wrap | |
| `PointClamp` | point/point/point | clamp | |
| `ShadowCompare` | linear/linear/point | clamp-to-border, border `(0,0,0,0)` | `reductionType = Comparison` |
| material samplers | from texture settings (Point/Bilinear/Trilinear) | Repeat/Clamp/Mirror | `maxAnisotropy` 1–16 (enabled when > 1) |

Material samplers are deduplicated by `SamplerDesc` in `RendererContext`. NVRHI supports only
transparent black, opaque black and opaque white border colours (other values hit
`utils::NotSupported()`, vulkan-texture.cpp:824–849 **[V]**), and every sampler has `minLod 0`,
`maxLod FLT_MAX` (vulkan-texture.cpp:870–871 **[V]**).

**Comparison samplers always compare with `VK_COMPARE_OP_LESS`** (vulkan-texture.cpp:868–869
**[V]**): the hardware result is `reference < stored`. With reversed-Z an occluder is *closer to the
light* and therefore has the *larger* stored depth, so `SampleCmp` returns the shadowed fraction and
`lit = 1 - SampleCmpLevelZero(…)` (bilinear PCF averages commute with `1 - x`). A border depth of 0
(far) counts as "no occluder". The semantics are pinned by a GPU test (§20.2) because Vulkan's
compare direction (`D_ref op D`) is easy to get backwards **[U until that test passes]**.

---

## 8. Shaders

### 8.1 Compilation

HLSL 2021, shader model 6.6 profiles, SPIR-V for Vulkan 1.3. Command template (the build step and
manifest format belong to the RHI design):

```text
dxc -spirv -fspv-target-env=vulkan1.3 -HV 2021 -T <vs|ps|cs>_6_6 -E <Entry> -WX -O3
    -fvk-t-shift 0 all -fvk-s-shift 128 all -fvk-b-shift 256 all -fvk-u-shift 384 all
    -I Melaphyre/shaders/Include -D <NAME>=<VALUE> ...
    -Fo <output>.spv <source>.hlsl
Debug configuration adds: -Zi -Od -fspv-debug=vulkan-with-source
```

Not used, on purpose: `-fvk-use-dx-layout` (§7.4), `-Zpr` (§3.2), `-fvk-invert-y` (§3.3),
`-fvk-support-nonzero-base-instance` (§6.3). `spirv-val --target-env vulkan1.3` runs on every output
in the build (the SDK ships it; the probe shaders validated cleanly **[T]**). Vertex positions that
must match between passes (prepass → forward with `GreaterEqual` and no depth write; selection mask)
are declared `precise` (compiles to `NoContraction` **[T]**) and computed by the same function.

### 8.2 Files and permutations

| File | Entry points | Permutations | Pass |
|------|--------------|--------------|------|
| `ShadowDepth.hlsl` | `VSMain`, `PSMain` (masked only) | `ALPHA_MASK` 0/1 | shadows |
| `Prepass.hlsl` | `VSMain`, `PSMain` | `ALPHA_MASK` 0/1 × `WRITE_PICK_ID` 0/1 | prepass |
| `ForwardPBR.hlsl` | `VSMain`, `PSMain` | `ALPHA_MODE` 0 opaque/1 mask/2 blend × `DIFFUSE_BURLEY` 0/1 | forward, transparent |
| `Skybox.hlsl` | `VSMain`, `PSMain` | — | skybox |
| `Fullscreen.hlsl` | `VSMain` | — | all full-screen passes |
| `GTAOPrefilterDepth.hlsl` | `PSMain` | `FIRST_MIP` 0/1 | GTAO |
| `GTAOMain.hlsl` | `PSMain` | `QUALITY` 0/1/2 | GTAO |
| `GTAODenoise.hlsl` | `PSMain` | — | GTAO |
| `GTAOUpsample.hlsl` | `PSMain` | — | GTAO (half res) |
| `LuminanceHistogram.hlsl` | `CSMain` | — | exposure |
| `ExposureAdapt.hlsl` | `CSMain` | — | exposure |
| `BloomDownsample.hlsl` | `PSMain` | `FIRST_PASS` 0/1 | bloom |
| `BloomUpsample.hlsl` | `PSMain` | — | bloom |
| `Composite.hlsl` | `PSMain` | `TONEMAPPER` 0 None/1 ACES/2 AgX/3 PBRNeutral/4 Reinhard | composite |
| `FXAA.hlsl` | `PSMain` | — | FXAA |
| `SelectionMask.hlsl` | `VSMain`, `PSMain` | — | overlays |
| `Outline.hlsl` | `PSMain` | — | overlays |
| `Grid.hlsl` | `VSMain`, `PSMain` | — | overlays |
| `Lines.hlsl` | `VSMain`, `PSMain` | — | debug lines, wireframes |
| `Wireframe.hlsl` | `VSMain`, `PSMain` | — | wireframe overlay |
| `Text.hlsl` | `VSMain`, `PSMain` | `WORLD_SPACE` 0/1 × `WRITE_PICK_ID` 0/1 | text, icons, icon picking |
| `Blit.hlsl` | `PSMain` | `MODE` 0 copy/1 debug view | runtime present, debug views |
| `GenerateMips.hlsl` | `PSMain` | `ARRAY_SOURCE` 0/1 | uploads, IBL |
| `EquirectToCube.hlsl` | `PSMain` | — | IBL |
| `PrefilterEnvironment.hlsl` | `PSMain` | — | IBL |
| `SHProject.hlsl` | `CSProject`, `CSReduce` | — | IBL |
| `BRDFLut.hlsl` | `PSMain` | — | start-up |
| `InteropProbe.hlsl` | `CSMain` | `STRUCT` 0…n | GPU tests only (§20.2) |

Pipeline variants (not shader permutations): cull mode (Back, None, Front), `frontCounterClockwise`
(true, false), blend state, depth state, framebuffer formats. `PipelineKey` hashes all of them plus
the shader handles; pipelines are created on first use and pre-warmed for the common material
variants at start-up.

---

## 9. GPU asset resources (`RenderResourceCache`)

### 9.1 Meshes, materials, textures

- **Meshes**: two vertex buffers (`isVertexBuffer`) and one index buffer per `StaticMesh`, uploaded
  with `writeBuffer` on the upload command list, `enableAutomaticStateTracking(VertexBuffer|IndexBuffer)`.
  CPU mesh data stays resident (colliders and picking need it).
- **Textures**: `TextureDesc{ format from Assets §12.1, mipLevels = full chain or 1, isRenderTarget =
  mips > 1 }`; mip 0 uploaded with `writeTexture(texture, 0, 0, pixels, rowPitch)`; mips generated
  (§9.2); then `setPermanentTextureState(ShaderResource)`; `Texture2D::ReleaseCpuData()` when
  `ReadWrite` is off. Size above `maxImageDimension2D` → CPU downsample with a warning.
- **Materials**: one static `MaterialConstants` buffer (`isConstantBuffer`, written on change) and a
  binding set with the resolved textures (missing → `Builtin/White`, `Builtin/FlatNormal`, …).
  `GpuMaterial` also stores `AlphaMode` and `DoubleSided` for pipeline selection.
- Versioning: every entry stores the asset version; a mismatch on access rebuilds the entry
  (`AssetManager::GetAssetVersion`, Assets §9.3). `OnAssetReloaded` frees entries early.

### 9.2 Mip generation

Graphics passes, one per mip level (and per array slice for cubes), no storage images:

- Source SRV = mip `i - 1` only (`TextureSubresourceSet(i - 1, 1, slice, 1)`, dimension `Texture2D`
  even for cube faces, which NVRHI allows because cube images are created cube-compatible,
  vulkan-texture.cpp:236–238 **[V]**); target = framebuffer on mip `i`, slice `slice`
  (`FramebufferAttachment::setMipLevel(i).setArraySlice(slice)`; NVRHI demotes cube faces to 2D
  views, vulkan-graphics.cpp:27–54 **[V]**).
- Exact box filter including odd sizes (no bilinear shortcut). For a source of width `W` and
  destination width `w = max(1, W / 2)`, destination texel `x` covers source texels `2x` and `2x+1`
  (weights ½, ½) when `W` is even; when `W` is odd (`W = 2w + 1`) it covers `2x`, `2x+1`, `2x+2`
  with weights `(w - x)/(2w + 1)`, `w/(2w + 1)`, `(x + 1)/(2w + 1)`; `W = 1` copies. The same in Y;
  2D weights are products (≤ 9 `Load`s).
- sRGB textures (`SRGBA8_UNORM`) are correct automatically: `Load` decodes to linear, the render target
  encodes on write. `RGBA16_FLOAT`/`UNORM` are linear.
- Normal maps are box-filtered like other data (shaders renormalise).

---

## 10. Scene extraction (`RenderScene`)

Per SceneRenderer per frame:

1. **View**: from the camera (`RenderView { View, Projection, Position, Forward, NearClip, FarClip,
   Orthographic, Frustum }`).
2. **Renderables**: entities with `MeshRendererComponent` + `WorldTransformComponent`, active in
   hierarchy. Skip (warn once per entity) if the world matrix contains NaN/Inf. Resolve the GPU mesh
   (missing → skip). For each submesh: material = component slot `i` if set and loaded, else
   `Builtin/DefaultMaterial`. World AABB = transformed local AABB (Arvo's method), frustum-culled.
   `Mirrored = determinant(mat3(World)) < 0`.
3. **Lists**: `Opaque` (Opaque + Mask) and `Transparent` (Blend).
   - Opaque items front to back by view depth of the bounds centre (a stable radix sort); the passes
     batch them into instanced draws ([Instancing.md](Instancing.md) §4): the prepass by state and mesh
     with batches front to back by their nearest instance, the forward pass by `(pipeline state,
     material, mesh)` (no overdraw after the prepass).
   - Transparent order: back to front by view depth of the world-AABB centre, ties by entity order
     (stable, deterministic); only neighbours in that order share a draw. Known limitation:
     intersecting transparent objects (no OIT).
4. **Lights** (§12.2): directional lights always; point/spot culled by their range sphere. More than
   `MaxLights = 256` → keep the 256 highest scores (`luminance(Color × Intensity) / max(distance², 1)`),
   warn once.
5. **Shadow assignment**: directional with CSM = the brightest active directional light with
   `CastShadows` (ties: entity order). Spot: top 16 by score get atlas tiles. Point: top 4 get cubes.
6. **Shadow casters**: per cascade (light-space box), per spot frustum, per point sphere + face
   frustum; only `CastShadows` renderers.
7. **Pick table** (editor): `PickID = index + 1` into a per-frame-slot `std::vector<UUID>`, with a
   parallel list of submeshes: every draw item (one per submesh) has an entry of its own, so a pick names
   the material slot under the pixel too (`PickResult`, `RequestPickResult`, `PickAt`); icons have
   entries without a submesh. Asynchronous picks wait for the next frame with
   `SceneRendererOptions::ServePicks` (the default): the editor's renders of a view for a command
   (`view.pick`, `view.getStats`) leave them to the view's own frames, which draw what they asked about.
8. **Material overrides** (`SceneRendererOptions::MaterialOverrides`, the editor's material drag preview):
   a renderer whose entity is listed draws the given material in one slot or in every submesh's, for this
   frame only; the depth, shadow, colour and outline passes see the substituted material, the scene is not
   changed. Picking keeps the renderer's geometry: after the prepass, `OverridePickPass` draws the overridden
   items' pick IDs (`OverlayPick` shaders, depth-tested against the prepass, no depth write; a face is culled
   only when neither the override nor the renderer's own material (`DrawItem::OwnMaterial`) is two-sided), so a
   blended or cut-out override (which leaves the prepass or cuts holes into it) or a one-sided override on a
   two-sided renderer seen from behind never takes the pick away. Holes of the renderer's own masked material
   are picked there too.

Containers are members reused every frame (`clear()` keeps capacity).

---

## 11. Pass reference

| # | Pass | Writes | Reads | Key state |
|---|------|--------|-------|-----------|
| 0 | Uploads | View/Frame CBs, light/shadow buffers, overlay buffers | — | outside render passes |
| 1 | Shadows | cascade array, spot atlas, point cubes | meshes, masked materials | depth `GreaterEqual`, write on, no colour |
| 2 | Prepass | `SceneDepth`, `PrepassNormal`, `EntityID` | materials (mask) | depth `GreaterEqual`, write on |
| 2a | Override pick (editor) | `EntityID` | `SceneDepth` | depth `GreaterEqual`, write off, back faces culled unless the override or the own material is two-sided; `OverlayPick` |
| 2b | Icon pick (editor) | `EntityID` | icon atlas | no depth, discard α < 0.5 |
| 3 | Picking copy (editor) | staging 1×1 | `EntityID` | copy |
| 4 | GTAO | `AmbientOcclusion` | `SceneDepth`, `PrepassNormal` | full-screen |
| 5 | Opaque forward | `HDRColor` | everything in space 1/2 | depth `GreaterEqual`, write off |
| 6 | Skybox | `HDRColor` | radiance/prefiltered cube | depth `GreaterEqual` at z = 0, write off |
| 7 | Transparent | `HDRColor` | as forward | depth test on, write off, alpha blend |
| 8 | Histogram + exposure | `ExposureBuffer` | `HDRColor` | compute |
| 9 | Bloom | `BloomChain` | `HDRColor`, exposure | full-screen, additive up-sampling |
| 10 | Composite | `LDRColor` or `Output` | HDR, bloom, exposure | full-screen |
| 11 | FXAA | `Output` | `LDRColor` | full-screen |
| 12 | Overlays | `Output` (+ `SelectionMask`) | `SceneDepth` read-only | gamma-space blending |
| 13 | Screenshot copy | staging | `Output` | copy |

Details:

- **1 Shadows** (§12.4–12.8). Clear each used slice/face/the atlas to 0 with
  `clearDepthStencilTexture`. Opaque casters: `PositionOnly` layout, no pixel shader. Masked: `PositionUV`
  + material set + discard. Cull Back (None for double-sided; mirrored variants as in §3.4; point
  faces mirrored). Instanced per shadow view; push constants: the view's `ShadowViewProjection` and the
  batch's first instance.
- **2 Prepass**. Framebuffer `{PrepassNormal, EntityID (editor)} + SceneDepth`. Clears: depth 0,
  normal 0, ID 0. Outputs octahedral **view-space interpolated vertex normal** (not normal-mapped: less
  noise for GTAO; flipped for back faces of double-sided materials) and `PickID`.
- **5 Opaque forward**. `GreaterEqual` + no depth write gives zero overdraw; Mask materials still
  `discard` (otherwise a fragment of a masked surface in front of a farther surface would pass the
  depth test where the prepass discarded it).
- **6 Skybox**. Full-screen triangle at depth 0; `GreaterEqual` passes only where nothing was drawn.
  Skipped when `ClearMode == SolidColor` or `ShowSkybox == false`.
- **7 Transparent**. Blend `SrcAlpha, InvSrcAlpha` (colour) and `One, InvSrcAlpha` (alpha); straight
  alpha as glTF's `BLEND` mode. Double-sided transparent meshes draw twice (cull Front, then cull
  Back) so their own back faces composite behind the front faces. No AO (the AO buffer describes the
  opaque surface behind), shadows received, no depth write.
- **12 Overlays** (editor and debug): selection mask → outline → grid → wireframe → debug lines →
  icons → screen-space text (§16). Framebuffer `Output + SceneDepth (setReadOnly(true))`.

---

## 12. Lighting and shadows

### 12.1 BRDF (`BRDF.hlsli`)

Cook-Torrance with GGX distribution, height-correlated Smith visibility, Schlick Fresnel; Lambert
diffuse (Burley as the `DIFFUSE_BURLEY` permutation). `α = perceptualRoughness²`, perceptual roughness
clamped to ≥ 0.045.

```hlsl
static const float PI = 3.14159265358979;

float D_GGX(float NoH, float alpha)
{
	float a2 = alpha * alpha;
	float f = (NoH * a2 - NoH) * NoH + 1.0;
	return a2 / (PI * f * f);
}

float V_SmithGGXCorrelated(float NoV, float NoL, float alpha)   // Heitz 2014; = G / (4 NoL NoV)
{
	float a2 = alpha * alpha;
	float ggxV = NoL * sqrt(NoV * NoV * (1.0 - a2) + a2);
	float ggxL = NoV * sqrt(NoL * NoL * (1.0 - a2) + a2);
	return 0.5 / max(ggxV + ggxL, 1e-7);
}

float3 F_Schlick(float VoH, float3 f0)
{
	float f = pow(1.0 - VoH, 5.0);
	return f0 + (1.0 - f0) * f;                                 // f90 = 1
}

float Fd_Burley(float NoV, float NoL, float LoH, float alpha)   // permutation DIFFUSE_BURLEY
{
	float f90 = 0.5 + 2.0 * alpha * LoH * LoH;
	float lightScatter = 1.0 + (f90 - 1.0) * pow(1.0 - NoL, 5.0);
	float viewScatter = 1.0 + (f90 - 1.0) * pow(1.0 - NoV, 5.0);
	return lightScatter * viewScatter / PI;
}

struct Surface
{
	float3 N, V;            // world, normalised
	float3 DiffuseColor;    // baseColor * (1 - metallic)
	float3 F0;              // lerp(0.04, baseColor, metallic)
	float PerceptualRoughness, Alpha, NoV;
	float2 DFG;             // BRDF LUT (A, B)
	float3 EnergyCompensation;
	float Occlusion;        // min(material AO, GTAO)
};

float3 EvaluateDirectLight(Surface s, float3 L, float3 radiance)
{
	float3 H = normalize(s.V + L);
	float NoL = saturate(dot(s.N, L));
	float NoH = saturate(dot(s.N, H));
	float LoH = saturate(dot(L, H));
	float3 specular = D_GGX(NoH, s.Alpha) * V_SmithGGXCorrelated(s.NoV, NoL, s.Alpha) * F_Schlick(LoH, s.F0);
	float3 diffuse = s.DiffuseColor / PI;
	return (diffuse + specular * s.EnergyCompensation) * radiance * NoL;
}
```

**Multiple-scattering energy compensation** (Kulla & Conty 2017; Fdez-Agüera 2019; the Filament
formulation): the BRDF LUT stores `A = E[(1 − Fc)·Gv]` and `B = E[Fc·Gv]` (Karis split-sum) with
`Fc = (1 − VoH)^5` and `Gv = 4·V·NoL·VoH/NoH`, so the single-scattering directional albedo is
`f0·A + B` and its value for `f0 = 1` is `A + B`. Then
`EnergyCompensation = 1 + F0 · (1 / (A + B) − 1)`, applied to direct and image-based specular.

Surface setup (forward PS): `NoV = max(dot(N, V), 1e-4)`, `DFG = g_BRDFLut.SampleLevel(g_LinearClamp,
float2(NoV, perceptualRoughness), 0)`. Normal mapping: `ts.xy = normalMap.xy * 2 - 1`,
`ts.z = sqrt(saturate(1 - dot(ts.xy, ts.xy)))` (BC5 maps have no B), `ts.xy *= NormalScale`, `T = normalize(input.Tangent.xyz)`, `B = cross(N_vertex, T) * input.Tangent.w`,
`N = normalize(T * ts.x + B * ts.y + N_vertex * ts.z)` (glTF +Y-up normal maps, no green flip).

### 12.2 Lights

| Type | L (towards light) | Radiance |
|------|-------------------|----------|
| Directional | `-Direction` | `Color × shadow` |
| Point | `normalize(Position - P)` | `Color × window(d) / max(d², 1e-4) × shadow` |
| Spot | same | point × `angular²`, `angular = saturate(dot(Direction, -L) * SpotScale + SpotOffset)` |

`window(d) = saturate(1 - (d / Range)^4)^2` (KHR_lights_punctual recommended falloff **[S]**, also UE4).
Spot angles: `InnerConeAngle`/`OuterConeAngle` are **half-angles from the axis in degrees** (as in
glTF; Architecture defaults 25°/35°); the CPU clamps inner ≤ outer − 0.1° and outer ≤ 89°.
`SpotScale = 1 / max(1e-3, cos(inner) - cos(outer))`, `SpotOffset = -cos(outer) * SpotScale`.

Vertex shader: world position `mul(World, float4(p, 1))`; normal through the cofactor matrix
(handles non-uniform and negative scale without an inverse):

```hlsl
float3x3 m = InstanceWorldLinear(instance);                       // rows r0, r1, r2
float3x3 cofactor = float3x3(cross(m[1], m[2]), cross(m[2], m[0]), cross(m[0], m[1]));
float mirror = InstanceMirror(instance);                           // sign(det), decided on the CPU
float3 normalWorld = normalize(mul(cofactor, input.Normal) * mirror);   // = inverse-transpose direction
float3 tangentWorld = normalize(mul(m, input.Tangent.xyz));
float tangentSign = input.Tangent.w * mirror;                     // mirrored basis flips the bitangent
```

### 12.3 Light buffer and clustered upgrade path

1.0: `StructuredBuffer<LightData>` of up to 256 culled lights per view; the forward shader loops over
`LightCount`. Upgrade path (no data format change): add a compute pass that bins lights into a
16 × 9 × 24 froxel grid (logarithmic depth slices `slice = floor(log(d / near) × 24 / log(far / near))`,
`far` = 500 m for infinite projections), writing `ClusterGrid` (`uint2 offset, count` per cluster) and
`LightIndexList` (`uint`), bound as `t9`/`t10` in space 1. The forward loop then iterates the
cluster's list instead of all lights; `MaxLights` rises to 4096. Shadows and `LightData` stay as they
are.

### 12.4 Cascaded shadow maps (stable)

Settings (`SceneRendererSettings`): 4 cascades, 2048², `ShadowDistance = 100 m`, split
`λ = 0.75`, blend band 10 %.

```cpp
// CascadedShadows.cpp (pure math, unit-tested)
// Splits (practical split scheme, Zhang 2006): distance where cascade i ends, i = 1..4.
float CascadeSplit(int i, int count, float nearClip, float farShadow, float lambda)
{
	float p = float(i) / float(count);
	float logSplit = nearClip * std::pow(farShadow / nearClip, p);
	float uniformSplit = nearClip + (farShadow - nearClip) * p;
	return lambda * logSplit + (1.0f - lambda) * uniformSplit;
}

// Rotation-invariant bounding sphere of the slice [zNear, zFar] of a symmetric perspective frustum.
// t^2 = tanHalfFovX^2 + tanHalfFovY^2 (corner offset per unit depth).
Sphere FrustumSliceSphere(const RenderView& view, float zNear, float zFar)
{
	const float t2 = view.TanHalfFovX * view.TanHalfFovX + view.TanHalfFovY * view.TanHalfFovY;
	float centerDistance = 0.5f * (zNear + zFar) * (1.0f + t2);
	float radius;
	if (centerDistance > zFar)                       // wide FOV: sphere centred on the far plane
	{
		centerDistance = zFar;
		radius = zFar * std::sqrt(t2);
	}
	else
		radius = std::sqrt((centerDistance - zNear) * (centerDistance - zNear) + zNear * zNear * t2);
	radius = std::ceil(radius * 16.0f) / 16.0f;      // quantise: identical radius every frame
	return { view.Position + view.Forward * centerDistance, radius };
}

CascadeMatrices FitCascade(const Sphere& sphere, const glm::vec3& lightDirection, const AABB& castersWorld, uint32_t resolution)
{
	const glm::vec3 up = std::abs(lightDirection.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
	const glm::mat4 lightView = glm::lookAtRH(glm::vec3(0.0f), lightDirection, up); // depends on direction only
	glm::vec3 center = glm::vec3(lightView * glm::vec4(sphere.Center, 1.0f));
	const float texel = 2.0f * sphere.Radius / float(resolution);
	center.x = std::floor(center.x / texel) * texel;  // texel snapping: shadow texels stay fixed in world space
	center.y = std::floor(center.y / texel) * texel;
	const float zMax = std::max(center.z + sphere.Radius, MaxLightSpaceZ(castersWorld, lightView)) + 1.0f; // casters towards the light
	const float zMin = center.z - sphere.Radius;
	const glm::mat4 projection = OrthographicReversedZ(center.x - sphere.Radius, center.x + sphere.Radius,
		center.y - sphere.Radius, center.y + sphere.Radius, zMin, zMax);
	return { projection * lightView, texel, zMax - zMin };
}
```

- No depth clamp/"pancaking" is used (NVRHI cannot enable depth clamp, §2); instead `zMax` extends to
  the casters' light-space bounds, computed from the world AABB of all `CastShadows` renderers
  (D32 float keeps precision).
- Cascade selection in the shader: view distance `d` against `CascadeSplits`; within the last
  `CascadeBlendFraction` of a cascade's range, also sample the next cascade and blend linearly; beyond
  `ShadowDistance` fade to lit over the last 10 %.
- Orthographic cameras: splits uniform over `[near, min(far, ShadowDistance)]`.

### 12.5 Shadow sampling and PCSS

Light size: directional angular diameter `0.5° × ShadowSoftness` (sun-like at 1); spot/point light
radius `0.05 m × ShadowSoftness`. `ShadowSoftness = 0` → fixed 1.5-texel PCF (hard shadows).

Poisson disks: 16 points (blocker search) and 32 points (filter) in the unit disk, generated offline
by `Scripts/generate_poisson_disk.py` (Bridson's algorithm, fixed seed, minimum distance 0.2 for 32
points) into `Include/PoissonDisk.hlsli` (committed). Per-pixel rotation by
`θ = 2π · IGN(pixel)`, interleaved gradient noise `IGN(p) = frac(52.9829189 · frac(dot(p, float2(0.06711056, 0.00583715))))`
(Jimenez 2014); no temporal component (no TAA), so images are deterministic.

```hlsl
// Directional (orthographic) PCSS in one cascade. coord.xy = shadow UV, coord.z = receiver depth (+ bias).
float PCSSDirectional(float3 coord, uint cascade, float2x2 rotation, float tanHalfAngle)
{
	const float texelUV = g_View.ShadowMapParams.y;
	const float depthRange = g_View.CascadeDepthRange[cascade];
	const float worldPerUV = 2.0 * g_View.CascadeTexelWorldSize[cascade] * g_View.ShadowMapParams.x * 0.5;

	// 1. Blocker search: occluders are closer to the light = larger reversed-Z depth.
	float searchUV = clamp(tanHalfAngle * depthRange / worldPerUV, texelUV, 16.0 * texelUV);
	float blockerSum = 0.0, blockerCount = 0.0;
	[unroll] for (uint i = 0; i < 16; ++i)
	{
		float2 uv = coord.xy + mul(rotation, PoissonDisk16[i]) * searchUV;
		float4 depths = g_CascadeShadowMap.GatherRed(g_PointClamp, float3(uv, cascade));
		[unroll] for (uint c = 0; c < 4; ++c)
			if (depths[c] > coord.z) { blockerSum += depths[c]; blockerCount += 1.0; }
	}
	if (blockerCount == 0.0)
		return 1.0;

	// 2. Penumbra: world distance receiver->blocker times tan(angular radius).
	float blockerDistance = (blockerSum / blockerCount - coord.z) * depthRange;
	float filterUV = clamp(blockerDistance * tanHalfAngle / worldPerUV, texelUV, g_View.MaxShadowFilterTexels * texelUV);

	// 3. Filter: 32 bilinear PCF taps; NVRHI's comparison is "ref < stored" = shadowed (§7.5).
	float shadowed = 0.0;
	[unroll] for (uint j = 0; j < 32; ++j)
	{
		float2 uv = coord.xy + mul(rotation, PoissonDisk32[j]) * filterUV;
		shadowed += g_CascadeShadowMap.SampleCmpLevelZero(g_ShadowCompare, float3(uv, cascade), coord.z);
	}
	return 1.0 - shadowed / 32.0;
}
```

Spot (perspective) PCSS uses linear depths recovered with the shadow's near/far (§3.5) and the
classic similar-triangle estimates (Fernando 2005): search width `lightSizeUV × (z − near)/z`, penumbra
`(z − zBlocker)/zBlocker × lightSizeUV × near / z`, where `lightSizeUV = lightRadius / (2 × near ×
tan(fov/2))`. Point lights use the same estimates per cube face (z = major-axis distance) with Poisson
offsets applied in the plane perpendicular to the lookup direction. Clamps for all types: search and
filter radius in `[1, MaxShadowFilterTexels = 16]` texels of the map being sampled; spot taps are
clamped into the tile's UV rectangle inset by the filter radius (no bleeding into neighbouring
tiles).

### 12.6 Bias strategy

`LightComponent::ShadowBias` (0.002) and `ShadowNormalBias` (0.02) are metres at a reference shadow
texel size of 1 cm and scale linearly with the actual texel world size, so one value works for every
cascade, tile and distance:

```text
texelWorld   = CascadeTexelWorldSize[c]           (directional)
             = TexelSizeAtUnitDepth × d           (spot/point at linear depth d)
scale        = texelWorld / 0.01
normalOffset = ShadowNormalBias × scale × sinθ     applied to the world position along the geometric normal
depthBias    = ShadowBias × scale + filterRadiusWorld × min(tanθ, 10)   (receiver-plane term for wide PCF kernels)
θ            = angle between geometric normal and L
```

The depth bias is added to the receiver's reference depth in the direction towards the light (larger
reversed-Z value): directional `+depthBias / CascadeDepthRange[c]`; spot/point converted through the
projection. No rasteriser depth bias is used: with `D32_FLOAT` its constant term scales with the
exponent of each primitive's depth, and with reversed-Z its sign must be negative, both easy to get
wrong.

### 12.7 Spot shadow atlas

2048² atlas, 16 tiles of 512² (4 × 4), assigned in score order every frame (deterministic). Per tile:
`PerspectiveReversedZ(2·outer + 2°, 1, near = max(0.05, Range × 0.001), far = Range)` with a
`lookAtRH(position, position + direction, up)` view (`up = +Z` when the direction is nearly ±Y).
Viewport and scissor = tile rectangle. `AtlasScaleOffset = (0.25, 0.25, column/4, row/4)`.

### 12.8 Point light cube shadows

`TextureCubeArray` of 4 cubes (`512²`), slice `cube × 6 + face`. Cube faces follow the
D3D/Vulkan face-selection convention (Vulkan spec "Cube Map Face Selection" **[S]**), which is
left-handed: for each face the world direction of texel `(s, t)` (both in [−1, 1], `t` downwards) is

| Face | Direction(s, t) | View basis rows (right, up, back) |
|------|-----------------|-----------------------------------|
| +X | (1, −t, −s) | (0,0,−1), (0,1,0), (−1,0,0) |
| −X | (−1, −t, s) | (0,0,1), (0,1,0), (1,0,0) |
| +Y | (s, 1, t) | (1,0,0), (0,0,−1), (0,−1,0) |
| −Y | (s, −1, −t) | (1,0,0), (0,0,1), (0,1,0) |
| +Z | (s, −t, 1) | (1,0,0), (0,1,0), (0,0,−1) |
| −Z | (−s, −t, −1) | (−1,0,0), (0,1,0), (0,0,1) |

Rendering face `f`: `view = [right; up; back] × translate(−position)`, projection
`PerspectiveReversedZ(90°, 1, near = 0.05, far = Range)`. Each basis has determinant −1 (a mirror),
which is exactly what makes the rendered image match the cube lookup; it also flips winding, so point
shadow pipelines use the mirrored variant (`frontCounterClockwise = false`). The same direction table
drives the IBL shaders (§14). Lookup: `L = P − lightPosition`, `z = max(|L.x|, |L.y|, |L.z|)`,
`ref = near × (far − z) / ((far − near) × z) + bias`,
`lit = 1 − g_PointShadowCubes.SampleCmpLevelZero(g_ShadowCompare, float4(L, cube), ref)` (PCF taps
rotate `L` in its tangent plane).

---

## 13. GTAO (XeGTAO-style)

Horizon-based AO after Jimenez et al. 2016, with parameters and structure following Intel's XeGTAO
(MIT) **[U: constants from XeGTAO's public header; verify against upstream when implementing]**.
Our view frame for GTAO is XeGTAO's: x right, y up, **z forward** (`z = −z_view`); prepass normals
are converted by negating z.

| Parameter | Value | Source |
|-----------|-------|--------|
| Effect radius | `PostProcess.SSAORadius` (default 0.5 m) | component |
| Radius multiplier | 1.457 | XeGTAO default |
| Falloff range | 0.615 (fraction of radius) | XeGTAO default |
| Sample distribution power | 2.0 | XeGTAO default |
| Thin occluder compensation | 0 | XeGTAO default |
| Final value power | 2.2 | XeGTAO default |
| Depth MIP sampling offset | 3.30 | XeGTAO default |
| Depth MIP levels | 5 | XeGTAO |
| Denoise blur beta | 1.2 | XeGTAO (`DenoisePasses > 0`) |
| Quality High | 3 slices × 3 steps, full resolution, 1 denoise pass | |
| Quality Medium | 2 × 2, half resolution, 2 denoise passes | |
| Quality Low | 1 × 2, half resolution, 2 denoise passes | |

Passes:

1. **Prefilter depth** (5 render-target passes into `AODepthMips`): mip 0 = linear view depth
   (`DepthUnpack`; at half resolution the nearest of the 2×2 source depths). Mips 1–4: XeGTAO's
   weighted 2×2 filter (weights `saturate((maxDepth − d_i) × falloffMul + falloffAdd)` with the falloff
   of 0.75 × radius).
2. **Main** (one full-screen pass): per pixel reconstruct `viewPos = (uv × NDCToViewMul +
   NDCToViewAdd) × depth`, read the normal, then per slice `φ = π (slice + ξ0) / SliceCount`:
   project the normal onto the slice plane (`n` = signed angle, `projectedNormalLength`), march
   `StepsPerSlice` samples on both sides with offsets `s = ((step + ξ1)/Steps)^2 + minS` (screen-space
   radius from the effect radius and the pixel size at that depth; depth mip
   `clamp(log2(offsetPixels) − 3.3, 0, 4)`), keep the maximum horizon cosines with distance falloff
   toward the "low horizon" `cos(n ± π/2)`, then integrate
   `â = ¼(−cos(2h − n) + cos n + 2h·sin n)` for both horizons (clamped to `n ± π/2`), weight by
   `projectedNormalLength`, average over slices, `visibility = max(0.03, visibility^2.2)`. Noise
   `ξ0 = IGN(pixel)`, `ξ1 = IGN(pixel + (5.588238, 5.588238))` (static, deterministic). The same pass
   writes 4 edge weights (left/right/top/bottom, 2 bits each) from depth differences:
   `edges = saturate(1.25 − |Δz_slopeAdjusted| / (0.011 × z))`.
3. **Denoise** (1–2 passes, ping-pong): 3×3 edge-aware blur weighted by the packed edges with
   `DenoiseBlurBeta`.
4. **Upsample** (half resolution only): 4-tap bilateral (bilinear weights × `exp(−|Δz| / (0.05 z))`)
   into full-resolution `AmbientOcclusion`.

Application (forward shader): `ao = pow(AmbientOcclusion, SSAOIntensity)`;
`occlusion = min(ao, lerp(1, occlusionMap.r, OcclusionStrength))`; diffuse IBL ×
`MultiBounce(occlusion, DiffuseColor)` (Jimenez 2016:
`a = 2.0404·c − 0.3324; b = −4.7951·c + 0.6417; c' = 2.7552·c + 0.6903; max(x, ((x·a + b)·x + c')·x)`);
specular IBL × `saturate(pow(NoV + occlusion, exp2(−16·α − 1)) − 1 + occlusion)` (Lagarde & de Rousiers
2014 **[U]** whether their `roughness` is α or perceptual; we use α). Direct lighting is never
occluded by AO (glTF: occlusion applies to indirect light only **[S]**).

---

## 14. Image-based lighting and sky

### 14.1 Precomputation (on first use of an EnvironmentMap version)

All graphics passes except SH, recorded on the upload command list:

1. Upload the equirectangular `RGBA16_FLOAT` image (Assets §12.3).
2. **Equirect → cube**: radiance cube `S²` (`CubeSize`, default 512 for a 2k HDRI), 6 face passes.
   For texel centre `(x, y)`: `s = 2(x + 0.5)/S − 1`, `t = 2(y + 0.5)/S − 1`,
   `d = CubeFaceDirection(face, s, t)` (§12.8 table), `uv = (0.5 + atan2(d.x, −d.z)/(2π), acos(d.y)/π)`
   — the image centre maps to −Z (what a default camera sees) and +X lies to the right. Sampler:
   linear, wrap U, clamp V (pass-local).
3. **Radiance mips**: §9.2 per face.
4. **GGX prefilter**: 256² × 6 mips (256…8), perceptual roughness `r_m = m / 5`. Mip 0 copies the
   radiance (r = 0). Others, per texel with `N = V = d`, 256 samples:

```hlsl
float3 PrefilterRadiance(float3 N, float alpha)
{
	float3 sum = 0.0; float weight = 0.0;
	for (uint i = 0; i < SampleCount; ++i)
	{
		float2 xi = float2((i + 0.5) / SampleCount, reversebits(i) * 2.3283064365386963e-10); // Hammersley
		float3 H = TangentToWorld(ImportanceSampleGGX(xi, alpha), N);
		float3 L = 2.0 * dot(N, H) * H - N;
		float NoL = dot(N, L);
		if (NoL > 0.0)
		{
			float pdf = D_GGX(saturate(dot(N, H)), alpha) * 0.25;                    // N = V: pdf_L = D / 4
			float lod = 0.5 * log2(1.0 / (SampleCount * pdf * SourceTexelSolidAngle)) + 1.0; // Colbert & Krivanek 2007
			sum += g_Radiance.SampleLevel(g_LinearClamp, L, clamp(lod, 0.0, SourceMipCount - 1.0)).rgb * NoL;
			weight += NoL;
		}
	}
	return sum / max(weight, 1e-6);
}
// ImportanceSampleGGX: phi = 2 pi xi.x; cosTheta = sqrt((1 - xi.y) / (1 + (alpha^2 - 1) xi.y)) (tangent space, z = N)
// SourceTexelSolidAngle = 4 pi / (6 S^2)
```

5. **SH9 irradiance**: compute over the radiance mip whose face size is 32: `CSProject` (8×8 groups,
   one group per 8×8 tile per face → 4·4·6 = 96 groups) accumulates `L(ω)·Y_lm(ω)·dω` with
   `dω = (2/32)² / (1 + s² + t²)^{3/2}` and the weight sum in groupshared memory, writing partial sums;
   `CSReduce` (one group) adds partials in fixed order, rescales by `4π / Σdω`, writes 9 `float4`.
   Fixed reduction order → deterministic. Basis (real SH):
   `Y00 = 0.282095`, `Y1,−1 = 0.488603 y`, `Y10 = 0.488603 z`, `Y11 = 0.488603 x`,
   `Y2,−2 = 1.092548 xy`, `Y2,−1 = 1.092548 yz`, `Y20 = 0.315392 (3z² − 1)`, `Y21 = 1.092548 xz`,
   `Y22 = 0.546274 (x² − y²)`.
6. Release the equirect texture.

Irradiance at run time (Ramamoorthi & Hanrahan 2001, cosine-lobe factors π, 2π/3, π/4 folded in):

```hlsl
float3 EnvironmentIrradiance(float3 n)       // n already rotated by -EnvironmentRotation about +Y
{
	float3 e = g_EnvironmentSH[0].rgb * 0.886227
	         + g_EnvironmentSH[1].rgb * (1.023328 * n.y)
	         + g_EnvironmentSH[2].rgb * (1.023328 * n.z)
	         + g_EnvironmentSH[3].rgb * (1.023328 * n.x)
	         + g_EnvironmentSH[4].rgb * (0.858086 * n.x * n.y)
	         + g_EnvironmentSH[5].rgb * (0.858086 * n.y * n.z)
	         + g_EnvironmentSH[6].rgb * (0.247708 * (3.0 * n.z * n.z - 1.0))
	         + g_EnvironmentSH[7].rgb * (0.858086 * n.x * n.z)
	         + g_EnvironmentSH[8].rgb * (0.429043 * (n.x * n.x - n.y * n.y));
	return max(e, 0.0);
}
```

Image-based contribution: `diffuse = DiffuseColor / π × EnvironmentIrradiance(n) × MultiBounce(...)`;
`specular = PrefilteredEnvironment(R, lod = perceptualRoughness × (PrefilteredMipCount − 1)) ×
(F0·A + B) × EnergyCompensation × specularOcclusion`; both × `EnvironmentIntensity`. No sky light → the
View set binds the black cube and the zero SH buffer (black ambient), `ViewFlagEnvironment` cleared.

### 14.2 BRDF LUT

`RG16_FLOAT` 128², computed once by `BRDFLut.hlsl` with 1024 Hammersley samples per texel:
`NoV = (x + 0.5)/128`, perceptual roughness `(y + 0.5)/128`, `α = r²`, `V = (sqrt(1 − NoV²), 0, NoV)`;
accumulate `A += (1 − Fc)·Gv`, `B += Fc·Gv` over samples with `NoL > 0`, divide by the sample count.
A C++ reference implementation in the tests uses the identical sequence (§20.2).

### 14.3 Skybox

Full-screen triangle, `depth = 0`, `GreaterEqual`. Direction
`normalize(mul(InverseViewProjection, float4(ndc, 1, 1)).xyz / w − CameraPosition)` (unproject at
the near plane, valid with the infinite projection), rotated by `−EnvironmentRotation`.
`SkyboxBlur = 0` samples `g_RadianceEnvironment` mip 0; `> 0` samples `g_PrefilteredEnvironment` at
`lod = SkyboxBlur × (PrefilteredMipCount − 1)`. Output × `EnvironmentIntensity`.

### 14.4 Fog

`FogComponent`: one fog for the scene, uniform along the ground and thinning out upwards, as exponential
height fog does elsewhere. Its density is `Density` (per metre) at and below `Height` and
`Density × e^(−HeightFalloff × (y − Height))` above, so the optical depth of a ray is a closed form: the vertical
integral between its ends divided by its rise, times its length (`Include/Fog.hlsli`). The opacity
`1 − e^(−depth)`, at most `MaxOpacity`, blends what is drawn towards `linear(Color) × Intensity` in the HDR target.

- Every world-space pass applies it at the end of its own shading, so blended surfaces fog where they are and no
  pass needs the depth buffer: surfaces (lit, unlit and user surface shaders), the skybox, sprites, world text
  and particles (per vertex; additive ones lose light instead of gaining the fog's colour). Overlays, screen
  text and canvases have none, nor the debug views.
- `StartDistance` metres in front of the camera are clear. Orthographic cameras measure from their own plane.
- The sky is a ray of 100 km: with `HeightFalloff` above 0 the fog hides the horizon and leaves the zenith; with 0 it
  hides the whole sky. `SkyOpacity` says how much of that happens; a solid background colour is left alone.
- The values travel in `ViewConstants`; they are clamped and NaN becomes the smallest value there, so no scene
  file can produce one in the image.

---

## 15. Post-processing

### 15.1 Histogram auto-exposure

- `LuminanceHistogram.hlsl` (16×16 threads, 256 bins in groupshared memory, one `InterlockedAdd`
  per bin per group into a `RWByteAddressBuffer`; the buffer is cleared with `clearBufferUInt` each
  frame). Luminance `dot(rgb, (0.2126, 0.7152, 0.0722))`; bin 0 for `L < 1e-5`, else
  `1 + saturate((log2 L − MinLog) / LogRange) × 254`, `MinLog = −10`, `LogRange = 20`.
- `ExposureAdapt.hlsl` (one thread, fixed loop over 255 bins → deterministic): ignore bin 0; average
  `log2 L` of the pixels between the 50th and 95th percentile; target EV
  `= log2(KeyValue = 0.18) − avgLog2`, clamped to [−8, +8]; adapt in EV space
  `current += (target − current) × (1 − exp(−dt × speed))` with `speed = 3` when the scene got
  brighter (target < current) and 1 when darker; `Reset` (first frame, camera cut, tests) jumps to
  the target. Store `{EV, 2^EV}`. Empty histogram → keep the previous value.
- Final exposure multiplier `= 2^PostProcess.Exposure × (AutoExposure ? 2^EV : 1)`.

### 15.2 Bloom

Chain on `BloomChain` mips 0…5 (½ … 1/64 resolution; stop when a side < 4 px). Downsample is the 13-tap
filter (Jimenez 2014) sampled bilinearly at source texel offsets:

```text
a(-2,+2) b(0,+2) c(+2,+2)
    j(-1,+1) k(+1,+1)
d(-2, 0) e(0, 0) f(+2, 0)
    l(-1,-1) m(+1,-1)
g(-2,-2) h(0,-2) i(+2,-2)

result = 0.125·e + 0.03125·(a + c + g + i) + 0.0625·(b + d + f + h) + 0.125·(j + k + l + m)   (sum 1)
```

First downsample (HDR → mip 0): multiply by the exposure multiplier (threshold acts on exposed
values), apply the soft-knee threshold per tap, and use the **Karis average**: the five 2×2 boxes
`(a,b,d,e)`, `(b,c,e,f)`, `(d,e,g,h)`, `(e,f,h,i)` (weight 0.125 each) and `(j,k,l,m)` (0.5) are
weighted by `1 / (1 + luma(box))` and renormalised, which removes fireflies. NaN/Inf inputs are
replaced by 0.

```hlsl
float3 SoftThreshold(float3 color, float threshold, float knee)    // knee = 0.5 * threshold
{
	float brightness = max(color.r, max(color.g, color.b));
	float soft = clamp(brightness - threshold + knee, 0.0, 2.0 * knee);
	soft = soft * soft / (4.0 * knee + 1e-5);
	float contribution = max(soft, brightness - threshold) / max(brightness, 1e-5);
	return color * contribution;
}
```

Upsample: from the smallest mip upwards, render into mip `i` with additive blending (`One, One`) a
3×3 tent (weights `1 2 1 / 2 4 2 / 1 2 1`, /16) of mip `i + 1` at a radius of one source texel. Mip 0
then holds the sum of all levels. Composite adds `bloom × BloomIntensity` (default 0.04; with ~6
summed levels the effective gain on thresholded energy is ≈ 0.24).

### 15.3 Tonemappers (`Tonemapping.hlsli`)

Input: exposed linear scene colour plus bloom; output: display-linear [0, 1].

```hlsl
// ACES fitted (Stephen Hill, BakingLab, MIT). HLSL initialisers are row-major, used with mul(M, v).
static const float3x3 ACESInputMatrix = { 0.59719, 0.35458, 0.04823,
                                          0.07600, 0.90834, 0.01566,
                                          0.02840, 0.13383, 0.83777 };
static const float3x3 ACESOutputMatrix = { 1.60475, -0.53108, -0.07367,
                                          -0.10208,  1.10813, -0.00605,
                                          -0.00327, -0.07276,  1.07602 };
float3 TonemapACESFitted(float3 c)
{
	c = mul(ACESInputMatrix, c);
	float3 a = c * (c + 0.0245786) - 0.000090537;
	float3 b = c * (0.983729 * c + 0.4329510) + 0.238081;
	return saturate(mul(ACESOutputMatrix, a / b));
}

// AgX (Troy Sobotka) with the common 6th-order sigmoid fit [U]. The widely copied GLSL uses
// column-major mat3 constructors; the rows below are those matrices transposed for mul(M, v).
static const float3x3 AgXInset = { 0.842479062253094, 0.0784335999999992, 0.0792237451477643,
                                   0.0423282422610123, 0.878468636469772, 0.0791661274605434,
                                   0.0423756549057051, 0.0784336, 0.879142973793104 };
static const float3x3 AgXOutset = { 1.19687900512017, -0.0980208811401368, -0.0990297440797205,
                                   -0.0528968517574562, 1.15190312990417, -0.0989611768448433,
                                   -0.0529716355144438, -0.0980434501171241, 1.15107367264116 };
float3 TonemapAgX(float3 c)
{
	const float minEV = -12.47393, maxEV = 4.026069;
	c = mul(AgXInset, max(c, 1e-10));
	c = saturate((clamp(log2(c), minEV, maxEV) - minEV) / (maxEV - minEV));
	float3 x2 = c * c, x4 = x2 * x2;
	c = 15.5 * x4 * x2 - 40.14 * x4 * c + 31.96 * x4 - 6.868 * x2 * c + 0.4298 * x2 + 0.1191 * c - 0.00232;
	c = mul(AgXOutset, c);
	return saturate(pow(max(c, 0.0), 2.2));     // AgX output is display-encoded; linearise for §15.5
}

// Khronos PBR Neutral (KhronosGroup/ToneMapping).
float3 TonemapPBRNeutral(float3 c)
{
	const float startCompression = 0.8 - 0.04, desaturation = 0.15;
	float x = min(c.r, min(c.g, c.b));
	float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
	c -= offset;
	float peak = max(c.r, max(c.g, c.b));
	if (peak < startCompression)
		return c;
	float d = 1.0 - startCompression;
	float newPeak = 1.0 - d * d / (peak + d - startCompression);
	c *= newPeak / peak;
	float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
	return lerp(c, newPeak.xxx, g);
}

float3 TonemapReinhard(float3 c) { return c / (1.0 + c); }   // per channel
float3 TonemapNone(float3 c) { return saturate(c); }
```

### 15.4 FXAA

Melaphyre's own implementation of the FXAA 3.11 algorithm (Lottes 2011) on the sRGB-encoded LDR image
with luma (`dot(rgb, (0.299, 0.587, 0.114))` of encoded values) in alpha, sampled bilinearly:
local contrast test against `max(EdgeThresholdMin = 0.0833, EdgeThreshold = 0.166 × maxLuma)`;
horizontal/vertical edge decision from the 3×3 luma gradient; choose the side with the larger gradient;
search both directions along the edge with step offsets `{1, 1.5, 2, 2, 2, 2, 4, 8}` pixels until the
luma delta exceeds a quarter of the gradient; blend by the distance to the nearer end; sub-pixel
aliasing term with `Subpixel = 0.75`; take the larger of the two blends. Disabled
(`FXAAEnabled = false`) → Composite writes straight to `Output` with alpha 1.

### 15.5 Output encoding

`encoded = LinearToSRGB(pow(saturate(tonemapped), 2.2 / Gamma))` with the exact piecewise sRGB OETF
(`lerp(1.055 c^(1/2.4) − 0.055, 12.92 c, step(c, 0.0031308))`). `Gamma = 2.2` (default) is exactly
sRGB; other values tilt the curve relative to sRGB. Output stays in a UNORM texture so ImGui and PNG
writers see encoded values; overlays blend in this encoded space like UI does.

---

## 16. Overlays

### 16.1 SDF text

CPU `TextLayout` (unit-tested): UTF-8 decode (invalid sequences → U+FFFD), `\n`/`\r\n` line breaks,
tab = 4 spaces, kerning from the font (Assets §14), missing glyphs → U+FFFD then `?`, line height
`(ascent − descent + lineGap) × size`, per-line alignment (Left/Center/Right), block anchored by one
of 9 anchors. Screen space: `size = FontSize × contentScale` framebuffer pixels, anchor relative to
the viewport, `Offset` in pixels with +y down, pen positions rounded to whole pixels; drawn in the
overlay pass (Game view and runtime only), colour used as sRGB (gamma-space blending). World space:
`size = FontSize / 100` metres, anchored at the entity origin in its local XY plane, rendered in the
**transparent** pass (HDR, depth-tested, sorted with transparents, colour converted to linear).

Rendering: quads in a per-SceneRenderer vertex buffer (`float2/3 position, float2 uv, uint colour`),
written once per frame before render passes; atlas `R8_UNORM` with `LinearClamp`.

```hlsl
float4 TextPS(TextVertexOutput input) : SV_Target0
{
	const float edge = 128.0 / 255.0;                       // Assets §14: onedge_value 128
	float distance = g_FontAtlas.SampleLevel(g_LinearClamp, input.UV, 0).r;
	float width = max(fwidth(distance), 1e-5) * 0.7;
	float alpha = smoothstep(edge - width, edge + width, distance);
	return float4(input.Color.rgb, input.Color.a * alpha);
}
```

### 16.2 Debug lines

Sources: the scene's `DebugDrawList` (`Debug.DrawLine/DrawRay/DrawWireBox/DrawWireSphere`, durations
ticked by scene time) and editor lines (collider wireframes, camera frustums, light ranges). Lines
are a `StructuredBuffer<LineSegment> { float3 Start; uint Color; float3 End; float Width; }` drawn as
6-vertex quads per instance (`draw(6, lineCount)`, start instance 0). The vertex shader clips the
segment against `w ≥ NearClip`, projects both ends, offsets the quad by `±(halfWidth + 1 px)`
perpendicular to the screen direction, and the pixel shader fades the outer pixel (analytic
anti-aliasing). Rasterised lines are not used: vendors rasterise them differently and Vulkan wide
lines are optional; NVRHI always sets `lineWidth 1` (vulkan-graphics.cpp:331 **[V]**). Depth test per
line (`DepthTest` flag): `GreaterEqual` against `SceneDepth`, or always.

### 16.3 Editor grid

A camera-centred quad on y = 0 (size = max(50, 20 × |camera height|) × 2), depth-tested, alpha-blended.
Pixel shader with derivative anti-aliasing on 1 m and 10 m lines:
`coord = worldPos.xz / cell; g = abs(frac(coord − 0.5) − 0.5) / fwidth(coord); line = 1 − min(min(g.x, g.y), 1)`,
X axis red at z = 0, Z axis blue at x = 0, fade with distance; the minor grid fades out when
`fwidth(coord) > 0.25`. Output depth nudged towards the camera (`SV_Depth = z × (1 + 1e-5)`) to avoid
z-fighting with geometry at y = 0.

### 16.4 Selection outline

`SelectionMask` (R8): draw selected entities' submeshes (same `precise` vertex function) twice with
blend `Max`: depth test `GreaterEqual` writing 1.0 (visible), then without depth test writing 0.4
(occluded). `Outline.hlsl`: if the centre mask is 0, take the maximum mask in a 2-pixel radius
(8 taps); 1.0 → orange `(1.0, 0.55, 0.1)` opaque, 0.4 → same colour at 40 % alpha. Children of a selected
entity use a lighter tint (second mask value 0.7).

### 16.5 Icons

Billboards of 32 × `contentScale` px for lights, cameras and audio sources in the Scene view, drawn
with the SDF text path from the editor's icon font (Font Awesome solid, TrueType outlines, Assets
§10/§14) without depth test, tinted with the light colour. A second draw with `WRITE_PICK_ID` writes
the entity's `PickID` into `EntityID` (discard α < 0.5) right after the prepass, so entities without
meshes are clickable.

### 16.6 Wireframe overlay

Editor toggle: all visible meshes redrawn with `RasterFillMode::Wireframe` (requires
`fillModeNonSolid`), depth `GreaterEqual` against `SceneDepth`, constant colour, into `Output`.

---

## 17. Readbacks and GPU timing

### 17.1 Picking (no stalls)

```cpp
// During Render, after the prepass and the icon pick pass (editor views only):
if (m_PendingPick)
{
	PickSlot& slot = m_PickSlots[frameIndex % FramesInFlight];
	commandList->copyTexture(slot.Staging, nvrhi::TextureSlice().setWidth(1).setHeight(1),
		m_EntityID, nvrhi::TextureSlice().setOrigin(x, y).setWidth(1).setHeight(1));
	slot.Request = *m_PendingPick;   // callback + pick table snapshot index
	slot.InFlight = true;
}
// After executeCommandLists: device->setEventQuery(slot.Query, nvrhi::CommandQueue::Graphics);
// Next frames, in BeginFrame:
if (slot.InFlight && device->pollEventQuery(slot.Query))
{
	size_t rowPitch = 0;
	const void* data = device->mapStagingTexture(slot.Staging, nvrhi::TextureSlice(), nvrhi::CpuAccessMode::Read, &rowPitch);
	uint32_t pickID = 0;
	std::memcpy(&pickID, data, sizeof(pickID));
	device->unmapStagingTexture(slot.Staging);
	device->resetEventQuery(slot.Query);
	slot.InFlight = false;
	slot.Request.Callback(ResolvePick(slot, pickID));   // 0 -> none; else UUID from that frame's pick table
}
```

- Staging textures: `createStagingTexture(TextureDesc{1, 1, R32_UINT}, CpuAccessMode::Read)`, one per
  frame slot. `mapBuffer` would block on the last command list using the buffer
  (vulkan-buffer.cpp:584–589 **[V]**); polling the event query first makes it non-blocking.
- NVRHI's staging footprint is tightly packed (`rowPitch = width × bytesPerPixel`,
  vulkan-staging-texture.cpp **[V]**); always honour the returned `rowPitch` anyway.
- NVRHI maps readback memory without `vkInvalidateMappedMemoryRanges` and requests
  `HOST_VISIBLE | HOST_CACHED` (vulkan-allocator.cpp:38, vulkan-buffer.cpp:578–617 **[V]**). On
  devices whose cached readback memory is not host-coherent this could read stale data **[U]**
  (NVIDIA desktop memory types are coherent). The picking GPU test detects it.
- The resolved UUID is validated against the scene (entity may be gone).

### 17.2 Screenshots

`RequestScreenshot()` → after recording the frame, copy `Output` to a W×H `RGBA8_UNORM` staging
texture, submit, `waitEventQuery` (an explicit, documented stall: screenshots are on demand), map,
copy rows using `rowPitch`, force alpha to 255 (FXAA stores luma in alpha), unmap, encode with
`stbi_write_png_to_func(callback, context, w, h, 4, pixels, w * 4)` (stb_image_write.h:216 **[V]**,
stride is `ptrdiff_t` in v1.19) into memory, then write with the atomic `FileSystem` writer. Works in
headless mode (no swapchain involved). The global `stbi_write_png_compression_level` stays at its
default.

### 17.3 GPU timing

`GpuProfiler` keeps a ring of 4 frame slots × passes × timer queries. `RenderGraph::Execute` calls
`beginTimerQuery/endTimerQuery` around each pass; at `BeginFrame` the profiler polls the slot from 3
frames ago with `pollTimerQuery` and reads `getTimerQueryTime` only after a successful poll (the getter
busy-waits otherwise, vulkan-queries.cpp:184–200 **[V]**). A query not yet resolved is not reused
that frame (NVRHI forbids reusing a query before it is resolved, nvrhi.h:3659–3665 **[V]**). Results are
exponentially smoothed per pass and exposed through `SceneRenderer::GetStats()` (and the editor's
`view.stats` RPC).

Caveats: NVRHI reads 32-bit results without `VK_QUERY_RESULT_64_BIT` and scales by
`timestampPeriod` (vulkan-queries.cpp:162–179 **[V]**); a driver that saturates instead of wrapping
32-bit values would break the difference **[U]**. Timer queries end the current render pass (§5.3).
If the graphics queue reports `timestampValidBits == 0`, the RHI must disable profiling. GPU timings
are diagnostics only and never used in test assertions.

---

## 18. Error handling

| Situation | Behaviour |
|-----------|-----------|
| Missing/failed mesh asset | renderer skipped, warning once per entity |
| Missing material or texture | `Builtin/DefaultMaterial`, default textures |
| NaN/Inf world matrix | draw skipped, warning once per entity |
| Environment map failed | black environment, warning |
| Pipeline creation failed (`nullptr`) | error with the `PipelineKey` description; pass skipped |
| More lights/shadows than limits | prioritised selection, warning once |
| Zero-size viewport | `Render` returns |
| Pick on a destroyed entity | callback receives "none" |
| Screenshot write failed | `Result` error to the caller (RPC reports it) |
| Required format unsupported | fatal start-up error naming the format |
| Device lost | RHI responsibility (log, shut down cleanly) |

Shader compile errors cannot happen at run time (build-time compilation); the GPU test that creates
every pipeline permutation guards pipeline creation.

---

## 19. Platform and driver notes

- **macOS/MoltenVK**: dynamic rendering, cube arrays and `fillModeNonSolid` are supported by current
  MoltenVK **[U]**; tile-based GPUs pay for NVRHI's `loadOp = eLoad` (acceptable). Timestamp queries
  may be coarse.
- **AMD**: no `D24` depth (we use `D32` everywhere).
- **Line rasterisation** and **anisotropic filtering** differ between vendors; render tests avoid
  both in compared images (lines are quads; test materials use `Anisotropy = 1`).
- **Edge tie-breaking** in triangle rasterisation is implementation-dependent within the Vulkan rules;
  golden comparisons use tolerances (§20.3).
- **Half floats**: all `RGBA16_FLOAT` writes of potentially large values are clamped to 65504 (IBL,
  bloom, HDR target) to avoid `inf`.
- **Push constants**: 128 bytes guaranteed (`c_MaxPushConstantSize`); never exceed it.
- **Descriptor sets**: at most 3 bound sets + holes; within Vulkan's guaranteed 4.

---

## 20. Test plan

### 20.1 CPU unit tests (`Melaphyre-Tests/Renderer/`, no GPU)

- Projection helpers: reversed-Z values at near/far/infinity; `DepthUnpack` round-trips; orthographic.
- CSM: split values for λ = 0, 0.75, 1; `FrustumSliceSphere` radius identical under camera rotation
  (100 random rotations, seeded); snapped centre changes by whole texels only when the camera
  translates; caster extension includes a box between light and slice.
- Light conversion: π scaling, sRGB→linear, spot scale/offset, packing of `TypeAndShadow`.
- Extraction: frustum culling, mirrored detection, NaN skip, sort orders (transparent stable ties),
  light prioritisation and shadow slot assignment determinism.
- `TextLayout`: UTF-8 (valid, invalid, 4-byte), kerning applied, alignment, anchors, pixel snapping.
- Poisson disks: all points in the unit disk, minimum distance ≥ 0.2 (32) / 0.3 (16).
- Mip box filter weights (odd/even sizes sum to 1) against the reference used by the GPU test.
- CPU reference implementations living in the test project: BRDF LUT integral, SH projection,
  tonemappers, sRGB, octahedral encoding (round-trip error < 1e-3 rad), Karis average.
- Interop: the static_asserts compile (compile-time); `offsetof` lists generated for every struct.

### 20.2 GPU tests (`[gpu]`, headless device, validation errors and warnings fail the test, skipped without Vulkan)

1. **Pipeline coverage**: create every shader permutation × pipeline variant used by the engine; no
   validation messages.
2. **Interop round-trip**: for each shared struct, fill the C++ struct with distinct values, bind it
   (CB, push constants, structured buffer), `InteropProbe.hlsl` copies every member to a
   `RWByteAddressBuffer` in declaration order, read back, compare bit-exactly.
3. **Shadow compare semantics**: 2×2 `D32` texture with depths {0.2, 0.4, 0.6, 0.8}; `SampleCmpLevelZero`
   at each texel centre with references slightly above and below → asserts `result = ref < stored`
   (pins §7.5 and §12.5).
4. **BRDF LUT** vs CPU reference: max abs error < 2e-3 (16 × 16 sample of the LUT).
5. **Equirect → cube**: an equirect that encodes its direction in colour; face centres decode to the
   expected axes within 1°.
6. **Prefilter**: constant environment → every mip constant within 1 %; mip 0 equals radiance.
7. **SH9**: constant environment `c` → `L00 = c·2√π`, others < 1e-3, irradiance π·c; GPU SH of a test
   cube equals the CPU projection of the same data within 1e-3 relative.
8. **Mip generation**: 3×5, 4×4, 1×7 textures (linear and sRGB) → all mips equal the CPU reference
   within 1 LSB.
9. **Composite**: a 1-row HDR image with known values through each tonemapper and the encoder vs the
   CPU implementation, ±1 LSB.
10. **Exposure**: uniform luminance image → converges to `0.18 / L` within 1 % after N fixed-dt frames;
    `Reset` jumps immediately; empty image keeps the previous value.
11. **Bloom**: one bright pixel in black → symmetric response (left/right, up/down within 1e-3
    relative), no NaN, pixels below threshold contribute nothing.
12. **FXAA**: a hard diagonal edge → edge pixels become intermediate values, flat regions unchanged
    (no exact values).
13. **GTAO**: camera facing a plane → AO > 0.98 everywhere; box on a plane → AO < 0.8 in the crease and
    > 0.95 far from it; symmetric scene → symmetric AO within tolerance.
14. **Shadows**: directional light straight down, cube over a plane → under-centre lit < 0.05, far away
    > 0.95; penumbra width (10 %–90 % transition distance) grows monotonically with blocker height at
    three heights; spot and point equivalents; mirrored cube-face orientation (a point light shadow of a
    marker object lands on the expected wall).
15. **Picking**: three objects at known pixels → correct UUIDs after polling; background → none; icon
    of a light is pickable.
16. **Screenshot**: dimensions, alpha 255, PNG decodes (stb_image) to the same pixels.
17. **Resize**: render, resize ×3, render; no validation messages, no leaks (NVRHI object counts back
    to baseline after `runGarbageCollection`).

### 20.3 Image comparison tests (robust across drivers)

Scenes built in code (no editor): Cornell-like box, PBR sphere grid (`Builtin/Sphere`, metallic ×
roughness), alpha modes, normal-mapped plane, glTF samples (Assets §18.2). Rendered at 256×256,
`Time = 0`, `FrameIndex = 0`, exposure `Reset`, FXAA on, anisotropy 1, no debug lines. Comparison
against PNG goldens in `Melaphyre-Tests/Renderer/Golden/`:
99.5 % of pixels within 4/255 per channel **and** mean absolute error < 0.75/255; failures write the
actual image and a difference image next to the golden. Goldens are produced on the reference
machine and reviewed by a human before committing. On a GPU vendor different from the golden's
(recorded in a sidecar `.yaml`), image tests report "skipped (vendor mismatch)" unless
`MP_RENDER_GOLDEN_STRICT=1`; the metric tests in §20.2 still run everywhere. (A software Vulkan
implementation such as lavapipe would make goldens portable in CI; noted for the CI owner.)

All GPU and image tests run with the Khronos validation layer and the NVRHI validation layer;
synchronisation validation runs in one dedicated test (slow) over a full frame of the FeatureTest
scene.

---

## 21. References

- B. Karis, "Real Shading in Unreal Engine 4", SIGGRAPH 2013 course notes (split sum, LUT, light falloff).
- E. Heitz, "Understanding the Masking-Shadowing Function in Microfacet-Based BRDFs", JCGT 2014.
- S. Lagarde, C. de Rousiers, "Moving Frostbite to PBR", SIGGRAPH 2014 (specular occlusion).
- C. Kulla, A. Conty, "Revisiting Physically Based Shading at Imageworks", SIGGRAPH 2017; C. Fdez-Agüera,
  "A Multiple-Scattering Microfacet Model for Real-Time Image-Based Lighting", JCGT 2019;
  Filament documentation (google.github.io/filament/Filament.html).
- R. Ramamoorthi, P. Hanrahan, "An Efficient Representation for Irradiance Environment Maps", SIGGRAPH 2001.
- M. Colbert, J. Křivánek, "GPU-Based Importance Sampling", GPU Gems 3, ch. 20 (2007).
- J. Jimenez, X. Wu, A. Pesce, A. Jarabo, "Practical Realtime Strategies for Accurate Indirect
  Occlusion", SIGGRAPH 2016; Intel XeGTAO, github.com/GameTechDev/XeGTAO (MIT).
- R. Fernando, "Percentage-Closer Soft Shadows", NVIDIA 2005.
- F. Zhang et al., "Parallel-Split Shadow Maps", 2006; M. Valient, "Stable Rendering of Cascaded
  Shadow Maps", ShaderX6, 2008.
- J. Jimenez, "Next Generation Post Processing in Call of Duty: Advanced Warfare", SIGGRAPH 2014
  (13-tap downsample, Karis average, interleaved gradient noise).
- S. Hill, BakingLab ACES fit (github.com/TheRealMJP/BakingLab, MIT); T. Sobotka, AgX; Khronos PBR
  Neutral (github.com/KhronosGroup/ToneMapping).
- T. Lottes, "FXAA 3.11", NVIDIA 2011.
- Z. Cigolle et al., "A Survey of Efficient Representations for Independent Unit Vectors", JCGT 2014.
- Khronos: glTF 2.0 specification, KHR_lights_punctual, Vulkan specification (cube map face selection).

---

## 22. Open issues for review

1. Spot cone angles as half-angles (§12.2) must be stated in Architecture §4.6 (`LightComponent`).
2. `ShadowBias`/`ShadowNormalBias` semantics (§12.6) and `ShadowSoftness` mapping (§12.5) must be
   documented in the component reference and the Lua docs.
3. Renderer quality settings (`SceneRendererSettings`: shadow distance, resolutions, AO quality,
   diffuse model) need a home in project settings (Architecture §4.13).
4. Colour convention (sRGB-authored fields) shared with Assets.md §11.10.
5. `Scene/DebugDraw.h` (per-scene line list consumed here) is a small addition to the Scene module.
6. Known gaps to register when code references them: clustered lighting, OIT, MSAA/TAA, memory
   aliasing, BCn, CFF fonts for text.
