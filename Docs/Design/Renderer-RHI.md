# Renderer RHI: Vulkan device on NVRHI, shader pipeline, ImGui backend

Design for Phase 2 ("Vulkan device + swapchain + headless, shader pipeline, ImGui on NVRHI").
It refines [`Architecture.md`](../Architecture.md) §4.8 and follows [`AGENTS.md`](../../AGENTS.md).
Every API named here was checked against the vendored sources (paths below are relative to
`Melaphyre/vendor/`). Statements are tagged where it matters:

- **[run]** verified at runtime on this machine (Windows 11, RTX 3090 Ti, driver API 1.4.341,
  Vulkan SDK 1.4.357.0, MSVC 14.52, CMake 4.4.2) with a throwaway harness that was deleted afterwards
  (results in Appendix A).
- **[src]** verified by reading the vendored source.
- **[unverified]** could not be checked here (other OS, other driver, error paths that cannot be
  provoked); the implementer must confirm it.

## 0. Decisions at a glance

| Topic | Decision |
|-------|----------|
| Vulkan loader | **Load dynamically** (`vk::detail::DynamicLoader`), never link `vulkan-1`; `VK_NO_PROTOTYPES` everywhere. Executables start without Vulkan installed, GPU tests can report "skipped". [run] |
| vulkan.hpp | `VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1` on every TU (NVRHI's and ours), storage defined once in `Platform/Vulkan/VulkanLoader.cpp`. Exceptions stay **enabled** (NVRHI needs them). Our own code calls the C API through the dispatcher's function pointers only, so it never throws. |
| API version | Instance and device `apiVersion = VK_API_VERSION_1_3`; device must report ≥ 1.3. |
| Required device features | `timelineSemaphore` (1.2), `synchronization2` + `dynamicRendering` (1.3). Everything else optional, enabled when reported. |
| Queues | One graphics+compute+present queue family, one queue. No async compute/copy in 1.0 (NVRHI does no queue-family ownership transfers). |
| NVRHI | `nvrhi::vulkan::createDevice`, wrapped with `nvrhi::validation::createValidationLayer` when validation is on. `DeviceDesc::errorCB` is **mandatory**. |
| Validation | Khronos layer + NVRHI validation in Debug and in all GPU tests (plus syncval in tests). One sink counts Vulkan VALIDATION/PERFORMANCE warnings+errors, any Vulkan error, and NVRHI warnings+errors. Messages of the Vulkan loader (`pMessageIdName` "Loader Message": missing drivers, other programs' broken implicit layers) are logged as warnings and tallied apart, never counted. |
| Swapchain | `B8G8R8A8_UNORM`/`R8G8B8A8_UNORM` + `SRGB_NONLINEAR` (UNORM, display-encoded); VSync on = FIFO, off = IMMEDIATE → MAILBOX → FIFO; images wrapped with `createHandleForNativeTexture` (`initialState = Present`, `keepInitialState = true`). Acquire semaphores per frame-in-flight, present semaphores **per swapchain image**. [run] |
| Frames in flight | 2, throttled with NVRHI event queries; `runGarbageCollection()` once per frame. |
| Readback | Staging texture + a raw `vkCmdPipelineBarrier2` transfer→host barrier (NVRHI emits none). [run] |
| Shaders | HLSL → SPIR-V with the SDK's `dxc`, `-fspv-target-env=vulkan1.3`, SM 6.6, `-fspv-entrypoint-name=main`, shifts t=0/s=128/b=256/u=384 for spaces 0–7, register space = descriptor set. Embedded as 4-byte-aligned byte arrays via a CMake script, looked up by name/stage/permutation. Dependency tracking with dxc depfiles (needs a second dxc invocation). [run] |
| Coordinates | NVRHI flips the viewport: **NDC +Y is the top** of the framebuffer (D3D convention); default front face is **clockwise**; glTF meshes use `frontCounterClockwise = true`. [run] |
| ImGui | Own NVRHI backend with `RendererHasTextures` + `RendererHasVtxOffset`; ImTextureID is an opaque key into a map that holds strong references (never dereferenced). Renders in display-encoded (gamma) space into a UNORM target; an sRGB-target permutation exists as fallback. [run] |
| Errors | Creation returns errors; VkResults are mapped; `std::system_error` escaping NVRHI (device lost / OOM) is caught at Renderer entry points and turns the device "lost" → orderly shutdown. |

## 1. Ground truth versions

| Component | Version | Notes |
|-----------|---------|-------|
| NVRHI | `main@648f745142a9`, `nvrhi::c_HeaderVersion = 29` | `include/nvrhi/nvrhi.h:68`. Requires `VK_HEADER_VERSION >= 318` (`src/vulkan/vulkan-backend.h:40`). |
| Vulkan-Headers | v1.4.352 (`VK_HEADER_VERSION 352`) | vulkan.hpp asserts the same version. |
| Dear ImGui | 1.93.1 docking (`IMGUI_VERSION_NUM 19310`) | Renderer backends are not vendored; GLFW platform backend is. |
| GLFW | 3.5.1 | `glfwInitVulkanLoader` exists (3.4+). |
| Vulkan SDK | 1.4.357.0 | `dxc` 1.9.0.5399, `VK_LAYER_KHRONOS_validation` 1.4.357, loader 1.4.357. |

## 2. Module and file layout

Respects the module map (Core ← Renderer ← ImGui) and "OS headers only under `src/Platform/`".
No Vulkan header is included by any file outside `src/Platform/Vulkan/` and `Melaphyre-Tests/Renderer/`.
Renderer code includes only `<nvrhi/nvrhi.h>` (API-agnostic).

```text
Melaphyre/src/
├─ Melaphyre/Core/
│  ├─ GraphicsContext.h          NEW (interface, §17): frame hooks the Application drives
│  └─ UIFrameHost.h              NEW (interface, §17): BeginUIFrame/EndUIFrame for the UI layer
├─ Melaphyre/Renderer/
│  ├─ GraphicsDevice.h/.cpp      public: device, frames, back buffer, readback, validation stats
│  ├─ GraphicsTypes.h            GraphicsDeviceSpecification, GraphicsDeviceInfo, errors, TextureReadback
│  ├─ GpuGuard.h                 RunGpuWork(): catches std::system_error at Renderer entry points (§11)
│  ├─ ShaderTable.h              ShaderTableEntry + GetEngineShaderTable() (implemented by generated code)
│  ├─ ShaderLibrary.h/.cpp       lookup by name/stage/permutation, nvrhi::ShaderHandle cache
│  └─ MipGenerator.h/.cpp        GPU mip chain generation utility (§14.7)
├─ Platform/Vulkan/
│  ├─ VulkanLoader.h/.cpp        dynamic loader, dispatcher storage + init (§4)
│  ├─ VulkanDeviceManager.h/.cpp instance, debug messenger, physical device selection, VkDevice, queue
│  ├─ VulkanSwapchain.h/.cpp     surface, swapchain, semaphores, acquire/present (§9)
│  ├─ VulkanValidation.h/.cpp    ValidationMessageSink (debug-utils + nvrhi::IMessageCallback) (§7.3)
│  └─ VulkanUtils.h/.cpp         VkResult→string, VkFormat↔nvrhi::Format (swapchain formats), selection helpers
└─ Melaphyre/ImGui/
   ├─ ImGuiConfig.h              IMGUI_USER_CONFIG (§15.1)
   ├─ ImGuiRenderer.h/.cpp       NVRHI renderer backend (§15)
   └─ ImGuiLayer.h/.cpp          Layer + UIFrameHost: context, GLFW backend, fonts, style, DPI (§16)
Melaphyre/shaders/
├─ ShaderManifest.cmake          list of shaders, stages, entry points, permutations (§13.6)
├─ Include/                      shared .hlsli (Common.hlsli, ColorSpace.hlsli, ...)
└─ ImGui/ImGui.hlsl
cmake/
├─ MelaphyreShaders.cmake        mp_shader() / mp_add_shader_library() (§13.5)
└─ EmbedSpirv.cmake              script mode: .spv → .inc byte list (§13.5)
Melaphyre-Tests/Renderer/
├─ GpuTestEnvironment.h/.cpp     shared headless device, skip logic, validation checks (§19)
├─ Shaders/ + TestShaderManifest.cmake   test-only shaders (triangle, sampling, compute)
└─ *Tests.cpp
```

`VulkanDeviceManager` is internal to `GraphicsDevice` (Architecture §4.8): `GraphicsDevice.h`
forward-declares it and holds a `Scope<VulkanDeviceManager>` and `Scope<VulkanSwapchain>`.

## 3. Build integration

### 3.1 Vulkan-Headers with a global vulkan.hpp configuration

```cmake
set(VULKAN_HEADERS_ENABLE_MODULE OFF CACHE BOOL "" FORCE)   # no C++23 module target
add_subdirectory(Melaphyre/vendor/Vulkan-Headers SYSTEM)    # creates Vulkan-Headers + alias Vulkan::Headers
# Every TU that includes vulkan.h/vulkan.hpp (NVRHI's and ours) must see the same configuration:
target_compile_definitions(Vulkan-Headers INTERFACE VK_NO_PROTOTYPES VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1)
```

Never define `VULKAN_HPP_NO_EXCEPTIONS`: NVRHI catches `vk::DeviceLostError`
(`src/vulkan/vulkan-device.cpp:339`, `vulkan-queue.cpp:198`), a class that does not exist under
that macro (`vulkan.hpp:8485`), and mixing the two configurations would be an ODR violation of
vulkan.hpp's inline functions. [src]

`src/vulkan/vulkan-backend.h:33` already `#define`s `VULKAN_HPP_DISPATCH_LOADER_DYNAMIC 1`; the
command-line definition has the identical replacement list, which the standard allows without a
diagnostic (MSVC C4005 only fires for differing redefinitions). NVRHI builds with this setup [run];
its own TUs were compiled warnings-off, as AGENTS.md requires for vendored code.

### 3.2 NVRHI

The **pristine** upstream `CMakeLists.txt` (git `HEAD`) does not generate on MSVC with the trimmed
copy: it lists `tools/nvrhi.natvis`, which was not vendored → "Cannot find source file:
tools/nvrhi.natvis", "No SOURCES given to target: nvrhi" [run]. The working tree currently carries an
in-progress local change from the foundation work (natvis listed only `if(EXISTS ...)`, MSVC warning
flags only when NVRHI is the top-level project); with it, `add_subdirectory` configures and builds
[run]. Keep that change and record it under *Local changes* in `Melaphyre/vendor/README.md` (it still
says "None yet"), or use the wrapper target described below. Required settings:

```cmake
set(NVRHI_WITH_VULKAN ON CACHE BOOL "" FORCE)
set(NVRHI_WITH_DX12 OFF CACHE BOOL "" FORCE)              # default ON on WIN32 → FetchContent of DirectX-Headers (breaks offline builds)
set(NVRHI_WITH_VALIDATION ON CACHE BOOL "" FORCE)
set(NVRHI_FETCH_VULKAN_HEADERS OFF CACHE BOOL "" FORCE)   # uses our Vulkan::Headers target
set(NVRHI_INSTALL OFF CACHE BOOL "" FORCE)
set(NVRHI_BUILD_TESTS OFF CACHE BOOL "" FORCE)            # tests/ is not vendored
add_subdirectory(Melaphyre/vendor/nvrhi SYSTEM)           # SYSTEM: nvrhi headers never trip /W4 /WX
target_link_libraries(Melaphyre PUBLIC nvrhi nvrhi_vk)
```

Facts the build owner must know [src]:

- `nvrhi_vk` gets `VK_USE_PLATFORM_WIN32_KHR` **PUBLIC** but `NOMINMAX` only PRIVATE
  (`CMakeLists.txt:396-399`). Any consumer TU that includes `<vulkan/vulkan.h>` then includes
  `<windows.h>` with `min`/`max` macros. Define `NOMINMAX` and `WIN32_LEAN_AND_MEAN` for all engine
  targets on Windows, and keep `vulkan.h` inside `Platform/Vulkan` TUs. NVRHI itself needs the Win32
  platform macro because it calls `vkGetMemoryWin32HandleKHR` for shared resources.
- `nvrhi_vk` links `Vulkan::Headers` PRIVATE, so the engine must link `Vulkan::Headers` itself.
- Pristine upstream rewrites `CMAKE_CXX_FLAGS` to `/W4 /MP` in NVRHI's directory scope on MSVC
  (`CMakeLists.txt:76-82`); the local change above restricts that to top-level builds. Either way,
  apply `/WX` per engine target, never through global flags, and compile NVRHI warnings-off.
- NVRHI's `_DEBUG`-gated checks (`checked_cast` = `dynamic_cast` + assert, `ASSERT_VK_OK`) only
  exist where `_DEBUG` is defined, i.e. MSVC Debug. Add `$<$<CONFIG:Debug>:_DEBUG>` to `nvrhi` and
  `nvrhi_vk` on GCC/Clang for parity. RTTI must stay enabled (no `/GR-`, `-fno-rtti`).
- Wrapper alternative (no edit of vendored files): an own static target listing
  `src/common/{format-info,misc,state-tracking,utils,aftermath}.cpp`, `src/validation/*.cpp` and
  `src/vulkan/*.cpp`, with `include/` as a SYSTEM PUBLIC include directory, `NVRHI_WITH_AFTERMATH=0`
  PRIVATE, `NVRHI_D3D12_WITH_DXRCLUSTER=0` PUBLIC, and on Windows `VK_USE_PLATFORM_WIN32_KHR NOMINMAX
  WIN32_LEAN_AND_MEAN` PRIVATE (so `windows.h` does not leak to consumers). This compiled cleanly and
  ran the harness [run].

### 3.3 Other targets and options

- **GLFW**: `GLFW_BUILD_DOCS/TESTS/EXAMPLES OFF`, `GLFW_INSTALL OFF`; do **not** define
  `GLFW_INCLUDE_VULKAN` globally. Platform/Vulkan TUs include `<vulkan/vulkan.h>` (via our header)
  before `<GLFW/glfw3.h>`: `glfwCreateWindowSurface` and `glfwInitVulkanLoader` are only declared
  when `VK_VERSION_1_0` is defined (`glfw3.h:2368`). [src]
- **ImGui**: one static target with `imgui*.cpp`, `backends/imgui_impl_glfw.cpp` (vendored, compiled
  warnings-off) and `misc/cpp/imgui_stdlib.cpp`; `IMGUI_USER_CONFIG="Melaphyre/ImGui/ImGuiConfig.h"`
  as a PUBLIC definition (plus `Melaphyre/src` as an include directory of the imgui target) so imgui,
  ImGuizmo and the engine see one configuration (imconfig.h:9). The GLFW backend includes
  `glfw3native.h` (windows.h on Win32, `X11/Xatom.h` on X11 when found via `__has_include`). [src]
- **Link**: no Vulkan library. On Linux/macOS add `${CMAKE_DL_LIBS}` (vulkan.hpp's `DynamicLoader`
  uses `dlopen`). [run: Windows exe imports no `vulkan-1.dll`]
- **Build speed**: with C++20 and CMake ≥ 3.28, CMake scans every TU for modules (observed "Scanning
  ... for CXX dependencies" steps). Set `CMAKE_CXX_SCAN_FOR_MODULES OFF` globally. Include
  `vulkan.hpp` only in the ~5 `Platform/Vulkan` TUs and never in `mppch.h`. If MSVC reports C1128,
  add `/bigobj` to those TUs (not needed in the harness).

## 4. Vulkan loader and vulkan.hpp dispatcher

### 4.1 Why dynamic loading

- Linking `vulkan-1.lib` makes every executable (editor, runtime, tests) fail to start on a machine
  without a Vulkan runtime; the test rule requires "skipped", not "crashed".
- NVRHI never calls `vk*` C functions directly; every call goes through
  `VULKAN_HPP_DEFAULT_DISPATCHER` (grep of `src/vulkan` finds no direct calls). [src]
- GLFW also loads the loader dynamically; we hand it our `vkGetInstanceProcAddr` so both use the same
  loader instance (important on macOS where several copies can exist).

### 4.2 Storage and initialization

vulkan.hpp with `VULKAN_HPP_DISPATCH_LOADER_DYNAMIC == 1` declares
`vk::detail::defaultDispatchLoaderDynamic` and needs exactly one definition in the program
(`vulkan_hpp_macros.hpp:317-332`). NVRHI only defines it in shared-library builds
(`vulkan-device.cpp:29-32`, `NVRHI_SHARED_LIBRARY_BUILD`), so **we** must. Put it in the TU that
also implements `VulkanLoader::Load()` so the object file is always pulled from the static library
(matters for GNU ld archive ordering).

```cpp
// Platform/Vulkan/VulkanLoader.cpp
#include "mppch.h"
#include "VulkanLoader.h"

#include <vulkan/vulkan.hpp>

VULKAN_HPP_DEFAULT_DISPATCH_LOADER_DYNAMIC_STORAGE

namespace Melaphyre {

	static Scope<vk::detail::DynamicLoader> s_Library;

	bool VulkanLoader::Load()
	{
		if (s_Library)
			return true;

		try
		{
			// Default names: vulkan-1.dll; libvulkan.so, libvulkan.so.1; libvulkan.dylib, libvulkan.1.dylib, ..., libMoltenVK.dylib
			s_Library = CreateScope<vk::detail::DynamicLoader>();
		}
		catch (const std::runtime_error& e) // thrown by the constructor when the library is missing (vulkan.hpp:22671)
		{
			MP_CORE_ERROR("Vulkan loader not found: {}", e.what());
			return false;
		}

		auto getInstanceProcAddr = s_Library->getProcAddress<PFN_vkGetInstanceProcAddr>("vkGetInstanceProcAddr");
		if (!getInstanceProcAddr)
		{
			MP_CORE_ERROR("Vulkan loader does not export vkGetInstanceProcAddr");
			s_Library.reset();
			return false;
		}

		VULKAN_HPP_DEFAULT_DISPATCHER.init(getInstanceProcAddr); // global functions only
		return true;
	}

	PFN_vkGetInstanceProcAddr VulkanLoader::GetInstanceProcAddr()
	{
		return s_Library ? VULKAN_HPP_DEFAULT_DISPATCHER.vkGetInstanceProcAddr : nullptr;
	}

}
```

Initialization order (each `init` overload is `noexcept`, `vulkan.hpp:24151-24200, 25861`):

1. `VulkanLoader::Load()` → `init(PFN_vkGetInstanceProcAddr)`.
2. After `vkCreateInstance`: `VULKAN_HPP_DEFAULT_DISPATCHER.init(vk::Instance(instance))`.
3. After `vkCreateDevice`: `VULKAN_HPP_DEFAULT_DISPATCHER.init(vk::Device(device))` (device-level
   pointers via `vkGetDeviceProcAddr`, no loader trampolines).

**Consequence: one live VkDevice per process.** The dispatcher is global and holds device-level
pointers of the last `init(vk::Device)`. `GraphicsDevice` therefore has a static instance pointer
(`GraphicsDevice::Get()`) and asserts that no second device is created while one is alive. GPU tests
share one device (§19). This is the justification for the global state (AGENTS.md checklist item 5).

The loader library stays loaded for the process lifetime (destroying it while GLFW or the dispatcher
still holds pointers would be unsafe).

**GLFW handoff.** In `Platform/GLFW/GLFWWindow.cpp`, right before its `glfwInit()` call:

```cpp
if (VulkanLoader::Load())
	glfwInitVulkanLoader(VulkanLoader::GetInstanceProcAddr()); // only effective before glfwInit (glfw3.h:2343)
```

If the loader is missing the window still opens (`GLFW_NO_API`) and `GraphicsDevice::Create`
reports `LoaderNotFound` with a clear message.

### 4.3 Exceptions policy

- Our code calls only `VULKAN_HPP_DEFAULT_DISPATCHER.vkXxx(...)` (plain C function pointers, C
  structs zero-initialized with `{}` + explicit `sType`). This never throws and maps 1:1 to the
  Vulkan spec. Do not call vulkan.hpp's enhanced functions (they throw `vk::SystemError`).
- NVRHI internally calls throwing enhanced functions (e.g. `getSemaphoreCounterValue`,
  `waitSemaphores`, `bindBufferMemory`, `mapMemory`, `cmdBuf.end()`, `setDebugUtilsObjectNameEXT`,
  `createSemaphore` in `Queue::Queue`). On device loss or out-of-memory these throw a
  `vk::SystemError`, which derives from `std::system_error` (`vulkan.hpp:8541`). [src] Handling: §11.

## 5. Instance

### 5.1 Layers and extensions

| Item | When | Notes |
|------|------|-------|
| `VK_LAYER_KHRONOS_validation` | `EnableValidation` | Missing layer: warning in apps, **error** when `RequireValidation` (tests). Check with `vkEnumerateInstanceLayerProperties`. |
| `glfwGetRequiredInstanceExtensions()` | windowed | `VK_KHR_surface` + one of `VK_KHR_win32_surface`, `VK_KHR_xcb_surface`/`VK_KHR_xlib_surface`, `VK_KHR_wayland_surface`, `VK_EXT_metal_surface`/`VK_MVK_macos_surface`. Requires `glfwInit()`. Do not duplicate entries. |
| `VK_EXT_debug_utils` | whenever available (also Release) | Pass it to NVRHI's `DeviceDesc::instanceExtensions`: NVRHI names objects and emits markers only if it finds the string there (`vulkan-device.cpp:81, 893`). Cheap. |
| `VK_KHR_portability_enumeration` | whenever available (macOS) | Also set `VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR`; otherwise the loader hides MoltenVK and enumeration returns 0 devices. [unverified on macOS] |
| `VK_EXT_layer_settings` | validation + extra settings (tests) | Provided by the validation layer (enumerate with `pLayerName = "VK_LAYER_KHRONOS_validation"`). Used to turn on syncval (`"validate_sync"`). [run] |

Headless instances request no surface extensions and never touch GLFW.

### 5.2 Instance creation sketch

```cpp
VkApplicationInfo app{};
app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
app.pApplicationName = specification.ApplicationName.c_str();
app.pEngineName = "Melaphyre";
app.apiVersion = VK_API_VERSION_1_3;

VkDebugUtilsMessengerCreateInfoEXT messengerInfo{};
messengerInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
messengerInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
messengerInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
	| VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
messengerInfo.pfnUserCallback = &ValidationMessageSink::DebugUtilsCallback;
messengerInfo.pUserData = m_ValidationSink.get();

const VkBool32 enableSync = VK_TRUE;
VkLayerSettingEXT syncSetting{ "VK_LAYER_KHRONOS_validation", "validate_sync", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &enableSync };
VkLayerSettingsCreateInfoEXT layerSettings{};
layerSettings.sType = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT;
layerSettings.settingCount = 1;
layerSettings.pSettings = &syncSetting;
if (useSyncValidation) // requires VK_EXT_layer_settings in the enabled extension list
	messengerInfo.pNext = &layerSettings;

VkInstanceCreateInfo info{};
info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
info.pNext = debugUtilsEnabled ? &messengerInfo : nullptr; // also catches messages from vkCreate/DestroyInstance
info.flags = portabilityEnumeration ? VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR : 0;
info.pApplicationInfo = &app;
// ... layers, extensions
VkResult result = vkd.vkCreateInstance(&info, nullptr, &m_Instance);
```

After creation: `init(vk::Instance)`, then `vkCreateDebugUtilsMessengerEXT` with the same create
info (destroy it right before `vkDestroyInstance`).

## 6. Physical device selection

### 6.1 Hard requirements (device rejected otherwise; the reason is logged per device)

1. `VkPhysicalDeviceProperties::apiVersion >= VK_API_VERSION_1_3` (NVRHI calls
   `vkCmdPipelineBarrier2` and `vkCmdBeginRendering` unconditionally).
2. Features `timelineSemaphore`, `synchronization2`, `dynamicRendering` (§7.1).
3. A queue family with `GRAPHICS | COMPUTE` and, when windowed,
   `vkGetPhysicalDeviceSurfaceSupportKHR == VK_TRUE` for our surface (same family; §7.2).
4. Windowed: device extension `VK_KHR_swapchain`, and at least one supported surface format (§9.2).
5. Host memory coherence (§10.3): the memory types NVRHI will choose for `CpuAccessMode::Write` and
   `CpuAccessMode::Read` buffers are `HOST_COHERENT`.

### 6.2 Scoring and override

Score: discrete 1000, integrated 100, virtual 10, CPU 1 (lavapipe/SwiftShader stay usable for CI),
then prefer higher `apiVersion`, then enumeration order (deterministic). Override by
`GraphicsDeviceSpecification::PreferredDevice` (case-insensitive substring of `deviceName`) and the
environment variable `MP_VULKAN_DEVICE` (same syntax; documented in the log). Log every device:
name, type, API/driver version, accepted/rejected + reason.

## 7. Logical device, queues, NVRHI device

### 7.1 Features and extensions (what NVRHI needs, verified in its source)

Build the chain `VkPhysicalDeviceFeatures2 → Vulkan11Features → Vulkan12Features →
Vulkan13Features`, query it with `vkGetPhysicalDeviceFeatures2`, then enable required features and
the optional ones that are reported. [run: this set created a validation-clean device]

| Feature / extension | Status | Why (source) |
|---|---|---|
| 1.2 `timelineSemaphore` | **required** | every NVRHI `Queue` creates a timeline semaphore and waits on it (`vulkan-queue.cpp:42-48, 313, 457`) |
| 1.3 `synchronization2` | **required** | all barriers use `vkCmdPipelineBarrier2` (`vulkan-state-tracking.cpp:260, 289`) |
| 1.3 `dynamicRendering` | **required** | `vkCmdBeginRendering` + `VkPipelineRenderingCreateInfo` (`vulkan-graphics.cpp:412-421, 521`) |
| 1.0 `samplerAnisotropy` | optional | needed when `SamplerDesc::maxAnisotropy > 1` (`vulkan-texture.cpp:855`); clamp to `limits.maxSamplerAnisotropy` |
| 1.0 `fillModeNonSolid` | optional | `RasterFillMode::Wireframe` (editor wireframe overlay) |
| 1.0 `independentBlend` | optional | per-target blend states differ (NVRHI always fills per-attachment states) |
| 1.0 `depthBiasClamp` | optional | `RasterState::depthBiasClamp != 0` (shadow maps) |
| 1.0 `imageCubeArray` | optional | `TextureCubeArray` views (point-light shadow arrays) |
| 1.0 `textureCompressionBC` | optional | BC formats |
| 1.0 `shaderStorageImageWriteWithoutFormat` | optional | only if shaders use `-fspv-use-unknown-image-format` (we don't, §13.3) |
| 1.1 `shaderDrawParameters` | optional | only for `-fvk-support-nonzero-base-*` (we don't) |
| 1.2 `samplerFilterMinmax` | optional | `SamplerReductionType::Minimum/Maximum` (`vulkan-texture.cpp:874-882`) |
| 1.2 descriptor indexing set (`descriptorBindingPartiallyBound`, `runtimeDescriptorArray`, `descriptorBinding{SampledImage,StorageImage,StorageBuffer,UniformTexelBuffer,StorageTexelBuffer}UpdateAfterBind`, `descriptorBindingUpdateUnusedWhilePending`, `shaderSampledImageArrayNonUniformIndexing`) | optional | only `createBindlessLayout`/descriptor tables use PARTIALLY_BOUND + UPDATE_AFTER_BIND (`vulkan-resource-bindings.cpp:184-202`). 1.0 does not use bindless; expose as capability. |
| 1.2 `descriptorBindingUniformBufferUpdateAfterBind` | optional | also set `DeviceDesc::descriptorBindingUniformBufferUpdateAfterBind` |
| 1.2 `bufferDeviceAddress` | **not enabled** | if `DeviceDesc::bufferDeviceAddressSupported` is true, NVRHI adds `SHADER_DEVICE_ADDRESS` to *every* buffer and `DEVICE_ADDRESS` to its memory (`vulkan-buffer.cpp:81, 136`); only needed for ray tracing |
| 1.3 `maintenance4` | optional | relaxes "all statically used push constants must be set"; harmless |
| 1.0 `multiDrawIndirect`, 1.2 `drawIndirectCount` | optional | `drawIndirect(offset, drawCount > 1)`, `drawIndexedIndirectCount` (`vulkan-graphics.cpp:709-751`) |
| 1.2 `samplerMirrorClampToEdge` | optional | `SamplerAddressMode::MirrorOnce` maps to `MIRROR_CLAMP_TO_EDGE` (`vulkan-constants.cpp:137-138`) |
| negative viewport height | core since 1.1 (was `VK_KHR_maintenance1`) | NVRHI always flips the viewport (`vulkan-graphics.cpp:535-538`) |
| 1.4 features (`maintenance5/6`, `pushDescriptor`, `dynamicRenderingLocalRead`, `hostImageCopy`, ...) | not enabled | not used by this NVRHI version; requiring only 1.3 keeps 1.3-level drivers (e.g. portability implementations) eligible |
| `VK_KHR_swapchain` | windowed | |
| `VK_KHR_portability_subset` | **required when reported** (MoltenVK) | VUID-VkDeviceCreateInfo-pProperties-04451. Use the string literal: its macro lives in `vulkan_beta.h` (needs `VK_ENABLE_BETA_EXTENSIONS`). [unverified on macOS] |
| `VK_EXT_depth_clip_enable` | **do not enable** | when present, NVRHI's default `RasterState::depthClipEnable = false` (`nvrhi.h:1149`) *disables* depth clipping (`vulkan-graphics.cpp:333-337`). Without the extension Vulkan always clips, which is what we want. |
| ray tracing, mesh shader, VRS, conservative raster, mutable descriptors, coop-vec, Aftermath | not enabled | out of scope for 1.0 |

`depthClamp` is irrelevant: NVRHI never sets `depthClampEnable` (`vulkan-graphics.cpp:321`). For CSM
"pancaking", clamp `z` in the shadow vertex shader (orthographic projection, `w = 1`).

### 7.2 Queues

One queue from the chosen graphics family, priority 1.0. `nvrhi::vulkan::DeviceDesc::computeQueue`
and `transferQueue` stay null. Reason: NVRHI creates every buffer and image with
`VK_SHARING_MODE_EXCLUSIVE` and its barriers use `VK_QUEUE_FAMILY_IGNORED`
(`vulkan-buffer.cpp:118`, `vulkan-texture.cpp:270`, `vulkan-state-tracking.cpp:249-250`); it never
performs queue-family ownership transfers, so sharing resources with queues from other families is
undefined behaviour. [src] Async compute/copy is a Known gap (§21).

Presentation uses the same `VkQueue` (we require a graphics family that can present). `VkQueue` access
is externally synchronized: `vkQueuePresentKHR` and NVRHI's `vkQueueSubmit` run on the main thread
only (§12).

### 7.3 NVRHI device and the validation sink

```cpp
nvrhi::vulkan::DeviceDesc desc{}; // brace-init! VkInstance/VkDevice/VkQueue members have no initializers (include/nvrhi/vulkan.h:54-64)
desc.errorCB = m_ValidationSink.get();      // MANDATORY: VulkanContext::error() dereferences it unconditionally (vulkan-device.cpp:912-925)
desc.instance = m_Instance;
desc.physicalDevice = m_PhysicalDevice;
desc.device = m_Device;
desc.graphicsQueue = m_GraphicsQueue;
desc.graphicsQueueIndex = int(m_GraphicsFamily); // the queue *family* index despite the name
desc.instanceExtensions = m_EnabledInstanceExtensions.data();   // must contain VK_EXT_debug_utils for names/markers
desc.numInstanceExtensions = m_EnabledInstanceExtensions.size();
desc.deviceExtensions = m_EnabledDeviceExtensions.data();
desc.numDeviceExtensions = m_EnabledDeviceExtensions.size();
desc.descriptorBindingUniformBufferUpdateAfterBind = enabled12.descriptorBindingUniformBufferUpdateAfterBind == VK_TRUE;

m_VulkanDevice = nvrhi::vulkan::createDevice(desc);            // may throw vk::SystemError (Queue ctor) → caught by Create()
m_Device = specification.EnableValidation ? nvrhi::validation::createValidationLayer(m_VulkanDevice) : nvrhi::DeviceHandle(m_VulkanDevice);
```

- Rendering code uses `m_Device` (possibly the validation wrapper). Semaphore functions
  (`queueWaitForSemaphore`, `queueSignalSemaphore`) exist only on `nvrhi::vulkan::IDevice`, so the
  swapchain code uses `m_VulkanDevice`; the wrapper forwards `executeCommandLists`, so both views see
  the same queue. [run] Textures/buffers are not wrapped by the validation layer, only devices,
  command lists and acceleration structures (`src/validation/validation-backend.h`). [src]
- Create **and** execute command lists through `m_Device`. The wrapper accepts unwrapped lists
  (`dynamic_cast`, validation-device.cpp:2219-2227), but a wrapped list executed on the raw
  `m_VulkanDevice` is `checked_cast` to the backend type: an assert in MSVC Debug, memory corruption
  in Release.
- Other NVRHI structs with uninitialized members: `VertexBufferBinding::slot/offset`,
  `IndexBufferBinding::format/offset`, `HeapDesc::type`. Always use the setters or brace-init.

**ValidationMessageSink** (`Platform/Vulkan/VulkanValidation.h`) implements both
`nvrhi::IMessageCallback` (`void message(nvrhi::MessageSeverity, const char*) override`) and the
debug-utils callback (a static `VKAPI_ATTR VkBool32 VKAPI_CALL DebugUtilsCallback(...)` receiving the
sink through `pUserData`). Thread-safe (the debug callback can run on any thread that calls Vulkan):
atomic counters + a mutex-protected bounded ring (64 entries) for tests. It must outlive the NVRHI
device and the instance (owned by `GraphicsDevice`, destroyed last).

| Source | Severity / type | Log | Counted |
|--------|-----------------|-----|---------|
| Vulkan | ERROR + VALIDATION or PERFORMANCE | `MP_CORE_ERROR` | yes |
| Vulkan | ERROR + GENERAL (loader, e.g. "Found no drivers!") | `MP_CORE_WARN` | yes: the engine reports the outcome itself (no device, or a headless run without graphics), and engine errors fail runtime test runs |
| Vulkan | WARNING + VALIDATION or PERFORMANCE | `MP_CORE_WARN` | yes |
| Vulkan | WARNING + GENERAL (loader) | `MP_CORE_WARN` | **no**: this machine's loader warns about a duplicate OBS implicit layer on every instance [run] |
| NVRHI | Warning, Error, Fatal | WARN / ERROR / CRITICAL | yes (e.g. "Unknown prior state of texture X", "maxVersions ... insufficient") |
| NVRHI | Info | `MP_CORE_TRACE` | no |

Log text: `"{pMessageIdName}: {pMessage}"` and, for Vulkan, the labelled objects
(`pObjects[i].pObjectName`, set by NVRHI from `debugName`). Return `VK_FALSE`.

VVL facts: per the 1.4.357 layer manifest (`Bin/VkLayer_khronos_validation.json`) the default
`disables` list contains `VK_VALIDATION_FEATURE_DISABLE_THREAD_SAFETY_EXT` and `validate_sync`
defaults to false [src]; an invalid `vkCreateBuffer(size = 0)` is reported **and still passed to the
driver** (returned `VK_SUCCESS` here) [run], so tests must never provoke real errors to test the
plumbing: use `vkSubmitDebugUtilsMessageEXT` instead (§19.3).

## 8. GraphicsDevice API and frame lifecycle

### 8.1 Public API

```cpp
namespace Melaphyre {

	struct GraphicsDeviceSpecification
	{
		std::string ApplicationName = "Melaphyre";
		bool EnableValidation = false;      // Vulkan layer + NVRHI wrapper; apps pass true for MP_DEBUG builds, --vk-validation or MP_VK_VALIDATION=1
		bool RequireValidation = false;     // creation fails when the layer is missing (GPU tests)
		bool EnableSyncValidation = false;  // syncval through VK_EXT_layer_settings (GPU tests)
		bool VSync = true;
		uint32_t FramesInFlight = 2;        // clamped to [1, 3]
		std::string PreferredDevice;        // substring of the device name; MP_VULKAN_DEVICE overrides
	};

	enum class GraphicsDeviceError
	{
		None = 0,
		LoaderNotFound,          // no vulkan-1 / libvulkan
		NoVulkanDriver,          // vkCreateInstance → VK_ERROR_INCOMPATIBLE_DRIVER, or zero physical devices
		InstanceCreationFailed,
		ValidationLayerMissing,
		SurfaceCreationFailed,
		NoSuitableDevice,
		DeviceCreationFailed,
		SwapchainCreationFailed
	};

	class GraphicsDevice final : public GraphicsContext
	{
	public:
		// window == nullptr → headless (no surface, no swapchain, no GLFW use). The Result carries the message;
		// outErrorCode (optional) lets the GPU test environment tell "skip" from "fail" (§19.2).
		static Result<Scope<GraphicsDevice>> Create(const GraphicsDeviceSpecification& specification, Window* window, GraphicsDeviceError* outErrorCode = nullptr);
		~GraphicsDevice() override;

		static GraphicsDevice& Get(); // asserts a device exists (one per process, §4.2)

		// GraphicsContext (driven by Application, all noexcept-by-construction, §11)
		bool BeginFrame() override;   // false only when the device is lost
		void EndFrame() override;
		void OnFramebufferResize(uint32_t width, uint32_t height) override;
		void WaitIdle() override;
		bool IsLost() const override { return m_Lost; }

		nvrhi::IDevice* GetDevice() const { return m_Device; }
		uint64_t ExecuteCommandList(nvrhi::ICommandList* commandList);
		uint64_t ExecuteCommandLists(std::span<nvrhi::ICommandList* const> commandLists);

		bool HasBackBuffer() const;                 // a swapchain image was acquired this frame
		nvrhi::ITexture* GetBackBuffer();           // null when headless/minimized/not acquired; marks it requested (§9.4)
		nvrhi::IFramebuffer* GetBackBufferFramebuffer();
		nvrhi::Format GetBackBufferFormat() const;
		uint32_t GetBackBufferWidth() const;
		uint32_t GetBackBufferHeight() const;
		void SetVSync(bool enabled);                // recreates the swapchain at the next BeginFrame

		uint64_t GetFrameIndex() const { return m_FrameIndex; }
		uint32_t GetFramesInFlight() const { return m_FramesInFlight; }

		std::optional<TextureReadback> ReadbackTexture(nvrhi::ITexture* texture, const nvrhi::TextureSlice& slice = {}); // blocking (§10)

		const GraphicsDeviceInfo& GetInfo() const { return m_Info; }
		ValidationMessageStats GetValidationStats() const;
		std::vector<std::string> TakeValidationMessages();
		void CollectGarbage();                      // device->runGarbageCollection()
	private:
		// ... Scope<VulkanDeviceManager>, Scope<VulkanSwapchain>, sink, frame queries, ...
	};

}
```

`GraphicsDeviceInfo` carries: device name, vendor/device ID, driver and API version, device type,
`MaxTextureDimension2D`, `MaxSamplerAnisotropy` (0 if unsupported), booleans for every optional
feature in §7.1, `HostMemoryCoherent`, and `ValidationEnabled`.

The Phase 1 `Window` (`Melaphyre/Core/Window.h`, as currently drafted in the working tree) already
provides what the device needs: `GetNativeWindow()` (a `GLFWwindow*`), `GetFramebufferSize()` in pixels
(`glm::uvec2`), `GetContentScale()`, `IsMinimized()`, `WaitEvents(timeout)`, and `GLFWWindow` creates
the window with `GLFW_CLIENT_API = GLFW_NO_API` (required, otherwise
`VK_ERROR_NATIVE_WINDOW_IN_USE_KHR`) and `GLFW_SCALE_TO_MONITOR`. Surface creation is
`glfwCreateWindowSurface(instance, static_cast<GLFWwindow*>(window.GetNativeWindow()), nullptr, &surface)`
in `Platform/Vulkan/VulkanSwapchain.cpp`. Errors use the project's `Result<T>`/`Error`
(`Melaphyre/Core/Result.h`).

### 8.2 Frame lifecycle (verified protocol [run])

```cpp
bool GraphicsDevice::BeginFrame()
{
	if (m_Lost)
		return false;

	return RunGpuWork("GraphicsDevice::BeginFrame", [&]() {
		const uint32_t slot = uint32_t(m_FrameIndex % m_FramesInFlight);
		m_Device->waitEventQuery(m_FrameQueries[slot]);   // CPU throttle: frame N - FramesInFlight is done
		m_Device->resetEventQuery(m_FrameQueries[slot]);  // setEventQuery asserts the query was reset
		m_Device->runGarbageCollection();                 // releases resources of finished command lists

		m_BackBufferAcquired = false;
		if (m_Swapchain)
			m_BackBufferAcquired = m_Swapchain->Acquire(slot); // §9.4; false when minimized/out of date/timeout
	});
}

void GraphicsDevice::EndFrame()
{
	if (m_Lost)
		return;

	RunGpuWork("GraphicsDevice::EndFrame", [&]() {
		if (m_BackBufferAcquired)
			m_Swapchain->Present(); // §9.4
		m_Device->setEventQuery(m_FrameQueries[m_FrameIndex % m_FramesInFlight], nvrhi::CommandQueue::Graphics);
		++m_FrameIndex;
	});
}
```

- Event queries record `Queue::getLastSubmittedID()` (`vulkan-queries.cpp:35-43`) and wait on the
  queue's timeline semaphore; waiting on a never-set query returns immediately.
- Offscreen rendering (editor viewports, screenshots, headless) only needs `BeginFrame` for the
  throttle + GC; it never requires a back buffer.
- `runGarbageCollection()` must run at least once per frame (`nvrhi.h:3887`), also in headless loops
  and in GPU tests (after `waitForIdle()`).

### 8.3 Shutdown order (wrong order = crash or VVL leak report [run])

1. `m_Device->waitForIdle()`.
2. Release every NVRHI handle owned by higher layers (ImGui renderer, SceneRenderer, caches,
   ShaderLibrary). Owners are destroyed before the `GraphicsDevice`.
3. Release swapchain image handles and framebuffers, frame queries, internal command lists; then
   `runGarbageCollection()`.
4. Release the validation wrapper, then the NVRHI device (`~Device` uses the VkDevice: queues,
   pipeline cache, empty descriptor-set layout).
5. `vkDestroySemaphore` (ours), `vkDestroySwapchainKHR`, `vkDestroyDevice`,
   `vkDestroySurfaceKHR`, `vkDestroyDebugUtilsMessengerEXT`, `vkDestroyInstance`.

With validation on, any NVRHI object still alive at `vkDestroyDevice` is reported as
`VUID-vkDestroyDevice-device-05137` with its debug name, and releasing it afterwards is a
use-after-free (observed: a renderer destroyed after the device leaked 14 named objects, then
segfaulted). [run] The GPU test environment checks this at teardown (§19.2).

## 9. Swapchain

### 9.1 Ownership

`VulkanSwapchain` owns `VkSurfaceKHR`, `VkSwapchainKHR`, the NVRHI texture handles and framebuffers
per image, `m_AcquireSemaphores[FramesInFlight]` and `m_PresentSemaphores[imageCount]` (binary).

### 9.2 Format, color space, image count, usage

- Surface formats (`vkGetPhysicalDeviceSurfaceFormatsKHR`), color space must be
  `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR`. Preference:
  1. `B8G8R8A8_UNORM` → `nvrhi::Format::BGRA8_UNORM`
  2. `R8G8B8A8_UNORM` → `RGBA8_UNORM`
  3. `B8G8R8A8_SRGB` → `SBGRA8_UNORM` (fallback; ImGui uses its sRGB-target permutation, §15.6)
  4. `R8G8B8A8_SRGB` → `SRGBA8_UNORM`
  A single entry `VK_FORMAT_UNDEFINED` (legacy "anything") → choose 1. None of these → error.
  Mapping table in `VulkanUtils` (NVRHI only maps nvrhi→Vk via `nvrhi::vulkan::convertFormat`).
  Rationale for UNORM: the SceneRenderer's final pass writes display-encoded values (Architecture
  §4.8 "output encoding") and ImGui blends in gamma space like every ImGui backend.
- `imageCount = max(caps.minImageCount + 1, 3)`, clamped to `caps.maxImageCount` when non-zero.
- `imageUsage = COLOR_ATTACHMENT | TRANSFER_DST` (NVRHI clears with `vkCmdClearColorImage`,
  `vulkan-texture.cpp:633`). Check `caps.supportedUsageFlags`; missing `TRANSFER_DST` → error.
- `imageExtent`: `caps.currentExtent`, or when it is `0xFFFFFFFF` (Wayland) the window's framebuffer
  size clamped to `min/maxImageExtent`. A zero extent means minimized: create nothing, skip frames.
- `preTransform = caps.currentTransform`; `compositeAlpha = OPAQUE` if supported, else the first
  supported bit (some Wayland compositors only offer PRE_MULTIPLIED/INHERIT).
- `imageSharingMode = EXCLUSIVE`, `clipped = VK_TRUE`, `oldSwapchain = previous`.

### 9.3 Present mode

| VSync | Order |
|-------|-------|
| on | `FIFO` (always supported) |
| off | `IMMEDIATE` → `MAILBOX` → `FIFO` |

Changing VSync recreates the swapchain. (Switching without recreation needs
`VK_EXT/KHR_swapchain_maintenance1`, a Known gap.) Only FIFO was exercised here [run]; the other
modes are [unverified] on this machine.

### 9.4 Wrapping images, acquire, present

```cpp
// After vkGetSwapchainImagesKHR:
nvrhi::TextureDesc desc;
desc.setWidth(extent.width).setHeight(extent.height).setFormat(m_NvrhiFormat).setIsRenderTarget(true)
	.setDebugName(fmt::format("SwapchainImage{}", i))
	.enableAutomaticStateTracking(nvrhi::ResourceStates::Present); // initialState = Present, keepInitialState = true
desc.isShaderResource = false;                                    // never sampled (no SAMPLED usage)
nvrhi::TextureHandle texture = device->createHandleForNativeTexture(nvrhi::ObjectTypes::VK_Image, nvrhi::Object(images[i]), desc);
nvrhi::FramebufferHandle framebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(texture));
```

`createHandleForNativeTexture` builds `imageInfo` from the desc and marks the texture unmanaged
(`vulkan-texture.cpp:805-822`); views are created on demand. On **first use** a
`keepInitialState` texture starts from `ResourceStates::Common` (layout UNDEFINED, src stage
TOP_OF_PIPE) rather than `initialState` (`state-tracking.cpp:422-425`), and `stateInitialized` flips
when that command list is executed. So never-presented images are transitioned correctly
(validation- and syncval-clean [run]). Corollary: record at most one *unexecuted* command list that
touches the same freshly created back buffer; the second would also start from UNDEFINED.

```cpp
// vkd = VULKAN_HPP_DEFAULT_DISPATCHER (C function pointers, never throws)
bool VulkanSwapchain::Acquire(uint32_t slot)
{
	if (m_SurfaceLost)
		RecreateSurface();                // destroys swapchain + surface, glfwCreateWindowSurface again
	if (m_Dirty || FramebufferSizeChanged())
		Recreate();                       // §9.5
	if (m_Handle == VK_NULL_HANDLE)       // minimized or recreation failed
		return false;

	VkResult result = vkd.vkAcquireNextImageKHR(m_Device, m_Handle, AcquireTimeoutNs /* 1 s */, m_AcquireSemaphores[slot], VK_NULL_HANDLE, &m_ImageIndex);
	switch (result)
	{
		case VK_SUCCESS:
			break;
		case VK_SUBOPTIMAL_KHR:
			m_Dirty = true; // the image IS acquired: render and present it, recreate afterwards
			break;
		case VK_ERROR_OUT_OF_DATE_KHR:
			m_Dirty = true; // semaphore untouched; retry next frame
			return false;
		case VK_TIMEOUT:
		case VK_NOT_READY:
			LogAcquireTimeout(); // rate-limited warning; no image, no present this frame
			return false;
		case VK_ERROR_SURFACE_LOST_KHR:
			m_SurfaceLost = true;
			return false;
		default:
			ReportFatal("vkAcquireNextImageKHR", result); // VK_ERROR_DEVICE_LOST, out of memory → device lost (§11)
			return false;
	}

	// Consumed by the next vkQueueSubmit NVRHI performs on the graphics queue. The value is ignored for binary semaphores.
	m_VulkanDevice->queueWaitForSemaphore(nvrhi::CommandQueue::Graphics, m_AcquireSemaphores[slot], 0);
	return true;
}

void VulkanSwapchain::Present()
{
	nvrhi::ITexture* image = m_Images[m_ImageIndex];
	m_VulkanDevice->queueSignalSemaphore(nvrhi::CommandQueue::Graphics, m_PresentSemaphores[m_ImageIndex], 0);

	// Guarantees PRESENT_SRC even if nothing rendered to the image this frame, and carries the signal.
	m_PresentCommandList->open();
	if (!m_BackBufferRequested) // nobody called GetBackBuffer*() this frame: defined content, and the batch is never empty
		m_PresentCommandList->clearTextureFloat(image, nvrhi::AllSubresources, nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
	m_PresentCommandList->setTextureState(image, nvrhi::AllSubresources, nvrhi::ResourceStates::Present);
	m_PresentCommandList->commitBarriers();
	m_PresentCommandList->close();
	m_Device->executeCommandList(m_PresentCommandList);

	VkPresentInfoKHR info{};
	info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
	info.waitSemaphoreCount = 1;
	info.pWaitSemaphores = &m_PresentSemaphores[m_ImageIndex];
	info.swapchainCount = 1;
	info.pSwapchains = &m_Handle;
	info.pImageIndices = &m_ImageIndex;
	VkResult result = vkd.vkQueuePresentKHR(m_GraphicsQueue, &info);
	if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
		m_Dirty = true;               // semaphore waits still execute (spec), recreate at next Acquire
	else if (result == VK_ERROR_SURFACE_LOST_KHR)
		m_SurfaceLost = true;
	else if (result == VK_ERROR_DEVICE_LOST)
		ReportDeviceLost();
}
```

Why this is correct with NVRHI [src + run]:

- `Queue::submit` waits on queued semaphores with `pWaitDstStageMask = TOP_OF_PIPE`
  (`vulkan-queue.cpp:136`). Under synchronization2 semantics TOP_OF_PIPE in a second scope means
  ALL_COMMANDS, so the whole batch waits. Steady-state barriers on the image come from `Present`
  (stage ALL_COMMANDS, `vulkan-constants.cpp:278-281`), which chains with that wait.
- The wait attaches to whichever command list is executed next. If an upload command list runs
  before the frame's rendering, the dependency still chains through that batch's commands. Never
  execute an *empty* command list between `Acquire` and the first real submission (a batch without
  commands breaks the execution-dependency chain). For the same reason `Present()` clears the image
  when no code requested the back buffer this frame (`GetBackBuffer()`/`GetBackBufferFramebuffer()`
  set `m_BackBufferRequested`), so the batch that may consume the acquire wait is never empty.
  [analysis of the spec's semaphore scopes; the empty-frame case was not executed]
- `queueWaitForSemaphore`/`queueSignalSemaphore` push into unsynchronized vectors
  (`vulkan-queue.cpp:104-120`): main thread only.
- **Present semaphores per swapchain image** (not per frame): a present semaphore may only be reused
  once its presentation completed, which is guaranteed when the same image index is acquired again.
  Acquire semaphores per frame-in-flight are safe because `BeginFrame` waited for the frame that
  consumed them.
- `vkQueuePresentKHR` uses the same `VkQueue` NVRHI submits to, from the same thread.

### 9.5 Resize, out-of-date, minimized, surface lost

- Triggers: framebuffer-size event (`OnFramebufferResize`), `m_Dirty` from acquire/present,
  `SetVSync`, size mismatch detected in `Acquire` (`Window::GetFramebufferSize()` is the source of
  truth, events may lag).
- `Recreate()`: `m_Device->waitForIdle()` → drop framebuffers and image handles →
  `runGarbageCollection()` → create the new swapchain with `oldSwapchain` → destroy the old one →
  destroy and recreate all present semaphores (the image count may change) and the acquire
  semaphores (after `vkDeviceWaitIdle` none is pending). [run: two resizes, zero validation messages]
- Minimized / zero extent: no swapchain operations; `HasBackBuffer()` stays false; offscreen work
  and ImGui texture updates still run. The Application should not spin: when minimized it uses
  `glfwWaitEventsTimeout(0.1)` (Window concern) so RPC and the main-thread queue keep being served.
- Surface lost: destroy swapchain and surface, recreate both (rare; logged).
- Windows: during an interactive resize drag GLFW's modal loop stalls the main loop (content
  stretches until release). Acceptable for 1.0.

## 10. Headless mode, offscreen targets, readback

### 10.1 Headless

`GraphicsDevice::Create(spec, nullptr)`: no GLFW, no surface extensions, no `VK_KHR_swapchain`.
Offscreen targets are ordinary textures:

```cpp
nvrhi::TextureDesc desc;
desc.setWidth(width).setHeight(height).setFormat(nvrhi::Format::RGBA8_UNORM).setIsRenderTarget(true)
	.setDebugName("Screenshot Target")
	.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource); // or RenderTarget for pure targets
```

### 10.2 Readback (blocking) [run: exact bytes, validation + syncval clean]

NVRHI has no host barrier and no `vkInvalidateMappedMemoryRanges` on map (`vulkan-buffer.cpp:578-617`
"TODO: there should be a barrier"). The Vulkan memory model requires a transfer-write → host-read
dependency before the host reads device writes, so we record it through the native command buffer:

```cpp
std::optional<TextureReadback> GraphicsDevice::ReadbackTexture(nvrhi::ITexture* texture, const nvrhi::TextureSlice& slice)
{
	const nvrhi::TextureSlice resolved = slice.resolve(texture->getDesc());
	nvrhi::TextureDesc stagingDesc;
	stagingDesc.setWidth(resolved.width).setHeight(resolved.height).setFormat(texture->getDesc().format).setDebugName("Readback Staging");
	nvrhi::StagingTextureHandle staging = m_Device->createStagingTexture(stagingDesc, nvrhi::CpuAccessMode::Read);
	if (!staging)
		return std::nullopt;

	m_UtilityCommandList->open();
	m_UtilityCommandList->copyTexture(staging, nvrhi::TextureSlice(), texture, slice);
	// Platform/Vulkan: getNativeObject(nvrhi::ObjectTypes::VK_CommandBuffer) + vkCmdPipelineBarrier2 with one
	// VkMemoryBarrier2 { COPY_BIT / TRANSFER_WRITE_BIT → HOST_BIT / HOST_READ_BIT } (keeps Vulkan types out of Renderer/)
	m_DeviceManager->RecordTransferToHostBarrier(m_UtilityCommandList);
	m_UtilityCommandList->close();
	ExecuteCommandList(m_UtilityCommandList);

	size_t rowPitch = 0;
	const void* mapped = m_Device->mapStagingTexture(staging, nvrhi::TextureSlice(), nvrhi::CpuAccessMode::Read, &rowPitch); // waits for the copy
	// copy rows into TextureReadback { Width, Height, Format, RowPitch, Pixels }, then unmapStagingTexture
}
```

Details [src]:

- `mapStagingTexture` asserts `slice.x == 0 && slice.y == 0` and maps one subresource; rows are tightly
  packed (`rowPitch = width * bytesPerBlock`, 32 for 8 px RGBA8 [run]).
- `mapBuffer` waits for the last command list that used the staging buffer (`waitCommandList`,
  infinite timeout). For non-blocking readback (editor picking), keep a ring of `FramesInFlight + 1`
  staging textures + event queries and only map when `pollEventQuery` is true.
- Readback of the back buffer is not supported (no `TRANSFER_SRC` usage); screenshots read
  SceneRenderer outputs.
- Format conversion (BGRA→RGBA, float→8-bit) belongs to the screenshot code.

### 10.3 Host memory coherence (device requirement)

NVRHI picks the **first** memory type whose flags contain `HOST_VISIBLE` (`CpuAccessMode::Write`)
or `HOST_VISIBLE | HOST_CACHED` (`Read`) (`vulkan-allocator.cpp:28-46, 106-114`) and never flushes or
invalidates upload chunks, staging buffers or readbacks (only volatile constant buffers are flushed,
`vulkan-buffer.cpp:383-415`). Desktop drivers expose only coherent host-visible types, but the spec
allows a non-coherent one to come first. At device selection, create a probe `VkBuffer`
(`TRANSFER_SRC | TRANSFER_DST`), replicate NVRHI's choice over its `memoryTypeBits`, and require
`HOST_COHERENT` for both; otherwise reject the device with a clear message
("host-visible memory is not coherent; NVRHI uploads/readbacks would be unreliable"). Recorded as a
Known gap candidate if a real platform hits it. [unverified beyond NVIDIA]

## 11. Error handling and device loss

| Situation | Handling |
|-----------|----------|
| Loader / instance / device / surface creation fails | `GraphicsDevice::Create` returns an `Error` (message with the `VkResult` text from `nvrhi::vulkan::resultToString`) and, if requested, a `GraphicsDeviceError` code. Editor/runtime log it and exit with a non-zero code; GPU tests skip or fail by code (§19.2). |
| No suitable device | log every device with its rejection reason. |
| NVRHI `create*` returns null | always check; log with the debug name; callers degrade (e.g. a missing texture shows the default texture). |
| `VK_ERROR_OUT_OF_DATE_KHR`, `VK_SUBOPTIMAL_KHR`, `VK_TIMEOUT`, surface lost | §9.4/§9.5, never fatal. |
| `VK_ERROR_DEVICE_LOST` (our calls), `std::system_error` from NVRHI, NVRHI "Device Removed!" message | device becomes **lost**: log `MP_CORE_CRITICAL` once, every Renderer entry point becomes a no-op, `Application` sees `IsLost()` and closes cleanly. Recovery is a Known gap. |

`RunGpuWork` is the single conversion point; every Renderer public entry point that calls NVRHI
(GraphicsDevice frame functions, `SceneRenderer::Render`, `ImGuiRenderer` calls, resource-cache
uploads, readbacks) wraps its body. It catches `std::system_error` only (vulkan.hpp's
`vk::SystemError` hierarchy), never `catch (...)`:

```cpp
template<typename Fn>
bool RunGpuWork(std::string_view operation, Fn&& work)
{
	GraphicsDevice& device = GraphicsDevice::Get();
	if (device.IsLost())
		return false;

	try
	{
		work();
		return true;
	}
	catch (const std::system_error& e)
	{
		device.MarkLost(operation, e.what()); // logs once: "GPU failure in {operation}: {what} ({code})"
		return false;
	}
}
```

NVRHI's `assert`s fire only in Debug builds (Release defines `NDEBUG`); its validation wrapper turns
most API misuse into messages instead, which is why it is on in Debug and tests.

## 12. Threading model

- Main thread: all `GraphicsDevice` frame functions, command-list recording, `executeCommandList`,
  `vkQueuePresentKHR`, swapchain recreation, ImGui. (AGENTS.md: rendering submission on the main
  thread.)
- NVRHI internals: `Queue::submit`, `getOrCreateCommandBuffer`, `runGarbageCollection` lock the queue
  mutex; `Texture::getSubresourceView` locks per texture; resource creation is thread-safe. Not
  synchronized: `queueWaitForSemaphore`/`queueSignalSemaphore`, and recording one command list from
  two threads. [src]
- Worker threads may decode assets; GPU objects are created and uploaded on the main thread
  (`RenderResourceCache`, Architecture §4.7).
- The debug-utils callback may run on any thread → the sink is thread-safe.

## 13. Shader pipeline

### 13.1 Toolchain

`dxc` from the Vulkan SDK: `find_program(MP_DXC_EXECUTABLE dxc HINTS "$ENV{VULKAN_SDK}/Bin"
"$ENV{VULKAN_SDK}/bin")`, overridable with `-DMP_DXC_EXECUTABLE=`. Fail configuration with an
actionable message when missing. Print `dxc --version` at configure time; behaviour below is
verified with **1.9.0.5399**.

### 13.2 Exact command line

```text
dxc -spirv -fspv-target-env=vulkan1.3                    # SPIR-V 1.6, Vulkan 1.3 rules
    -T <vs_6_6 | ps_6_6 | cs_6_6> -E <HlslEntry>
    -fspv-entrypoint-name=main                           # NVRHI ShaderDesc::entryName defaults to "main"
    -HV 2021 -WX
    -fvk-t-shift 0 S -fvk-s-shift 128 S -fvk-b-shift 256 S -fvk-u-shift 384 S    # for S = 0..7
    -I <Melaphyre/shaders> -I <Melaphyre/shaders/Include>
    -D <Name>=<Value> ...                                # permutation defines
    -O3                                                  # MP_SHADER_DEBUG_INFO=ON: -Od -Zi (source + line info for RenderDoc)
    -Fo <out>.spv <source>.hlsl
```

- Shifts must cover every register space a shader uses. NVRHI allows spaces 0–7
  (`c_MaxBindingLayouts = 8`, validation `validation-device.cpp:1064-1071`), so pass all eight. Values
  equal NVRHI's defaults `VulkanBindingOffsets{0, 128, 256, 384}` (`nvrhi.h:2072-2083`); the Vulkan
  binding is `offset(type) + slot` (`vulkan-resource-bindings.cpp:48-110`). Verified: `b1, space0` →
  set 0 binding 257; `t0/s0, space1` → set 1 bindings 0/128; `u0, space2` → set 2 binding 384. [run]
- DXC maps register space N to descriptor set N. Every binding layout therefore uses
  `setRegisterSpaceAndDescriptorSet(N)` (all layouts in a pipeline must agree on
  `registerSpaceIsDescriptorSet`, and a space may appear only once — validation-device.cpp:1046-1107).
- Do **not** pass: `-Zpr` (keep default column-major, §13.3), `-fvk-invert-y` (NVRHI flips the
  viewport), `-fspv-reflect` (emits `SPV_GOOGLE_*` that need device extensions), `-Qstrip_reflect`
  (rejected with `-spirv` [run]), `-fvk-use-dx-layout`/`-fvk-use-scalar-layout` (layout features),
  `-fvk-support-nonzero-base-*` (needs `shaderDrawParameters`).
- Errors → non-zero exit code and no output file [run]; the build fails with dxc's message.

### 13.3 HLSL conventions (binding contract with NVRHI)

```hlsl
// Push constants: one block per pipeline, <= 128 bytes (nvrhi::c_MaxPushConstantSize). register() is irrelevant for SPIR-V.
struct ImGuiPushConstants { float2 Scale; float2 Translate; };
[[vk::push_constant]] ConstantBuffer<ImGuiPushConstants> g_Push;

Texture2D<float4> g_Texture : register(t0, space0);  // layout 0: setRegisterSpaceAndDescriptorSet(0)
SamplerState g_Sampler : register(s0, space1);       // layout 1: setRegisterSpaceAndDescriptorSet(1)

[[vk::image_format("rgba16f")]] RWTexture2D<float4> g_Output : register(u0, space2);
```

| Rule | Why |
|------|-----|
| Vertex inputs and VS→PS varyings carry explicit `[[vk::location(N)]]`; VS/PS share the varying struct. | DXC assigns locations in declaration order and SPIR-V matches by location, not semantic [run]. NVRHI assigns `location = i` in `VertexAttributeDesc` array order (`vulkan-shader.cpp:174-195`); the array order must equal the locations. |
| Every `RWTexture*` has `[[vk::image_format("...")]]` matching the texture format. | DXC deduces `Rgba32f` from `float4` [run]; a mismatching view format is a validation error. |
| Matrices: default column-major packing, `mul(M, v)`, upload `glm::mat4` as-is. | glm is column-major in memory; HLSL column_major semantics match. Never `-Zpr`/`row_major`. |
| cbuffer/push-constant structs use DXC's default Vulkan layout; mirror them in C++ with 16-byte-aligned members and `static_assert(sizeof/offsetof)`. | avoids silent std140-style padding mismatches |
| NDC +Y is the **top**; depth range [0, 1]. Main camera uses reversed-Z (clear 0, `GreaterOrEqual`). | NVRHI viewport flip `VKViewportWithDXCoords` (`vulkan-graphics.cpp:535-538`) [run] |
| Front face: clockwise by default; glTF/CCW meshes set `RasterState::frontCounterClockwise = true`. | [run]: a CW-in-NDC triangle survives back-face culling with `frontCounterClockwise = false` |
| `SV_VertexID`/`SV_InstanceID` follow Vulkan semantics (include `vertexOffset`/`firstInstance`). | DXC maps them to `VertexIndex`/`InstanceIndex` [run] |
| Shadow maps use conventional depth (near 0). | NVRHI comparison samplers hard-code `VK_COMPARE_OP_LESS` (`vulkan-texture.cpp:868-869`) |
| Prefer `[[vk::constant_id(N)]]` specialization constants over permutations for values that do not change bindings or I/O. | NVRHI: `createShaderSpecialization` (`vulkan-shader.cpp:63-79`) — no extra blob |

### 13.4 Dependency tracking (important dxc behaviour)

In dxc 1.9, `-M`, `-MD` and `-MF <file>` are **dependency-only modes**: they write the dependency list
and do **not** compile (`-MD` even writes `<input>.d` next to the source; `-M` prints to stdout with
the input as target). `-MF` with `-Fo <out>` writes `<out>: <deps...>` with absolute paths when the
inputs are absolute (include paths keep a backslash before the file name on Windows). [run]
Therefore each shader custom command runs dxc twice: once with `-MF` for the depfile, once to compile.
CMake's `DEPFILE` (CMP0116 NEW) transforms the file for Ninja; touching an included `.hlsli`
recompiles exactly the dependent shaders and a no-op build does nothing. [run]

### 13.5 CMake: `cmake/MelaphyreShaders.cmake`

```cmake
include_guard(GLOBAL)

set(MP_SHADER_SPACES 0 1 2 3 4 5 6 7) # nvrhi::c_MaxBindingLayouts
set(_MP_SHADER_SHIFTS)
foreach(space IN LISTS MP_SHADER_SPACES)
	list(APPEND _MP_SHADER_SHIFTS -fvk-t-shift 0 ${space} -fvk-s-shift 128 ${space} -fvk-b-shift 256 ${space} -fvk-u-shift 384 ${space})
endforeach()

# Called from a manifest: mp_shader(ImGui SOURCE ImGui/ImGui.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_IMGUI_SRGB_TARGET=1")
# A permutation is DEFAULT (no defines) or defines joined with '|' ("A=1|B=0"); it is canonicalized
# (sorted by name, "A" becomes "A=1", ',' separated) for the runtime key. Use the DEFAULT sentinel, not "":
# cmake_parse_arguments() drops empty arguments unless the PARSE_ARGV form is used.
function(mp_shader name) # appends "name;source;stage;entry;permutation" records to the MP_SHADER_RECORDS global property
	...
endfunction()

# mp_add_shader_library(TARGET Melaphyre MANIFEST <file> SOURCE_DIR <dir> TABLE_FUNCTION GetEngineShaderTable)
function(mp_add_shader_library)
	# 1. include(MANIFEST) (CMake re-configures automatically when it changes)
	# 2. per record and permutation:
	add_custom_command(
		OUTPUT "${spv}" "${inc}"
		COMMAND "${MP_DXC_EXECUTABLE}" ${args} -Fo "${spv}" -MF "${spv}.d" "${src}"   # depfile only
		COMMAND "${MP_DXC_EXECUTABLE}" ${args} -Fo "${spv}" "${src}"                  # compile
		COMMAND "${CMAKE_COMMAND}" -DINPUT=${spv} -DOUTPUT=${inc} -P "${PROJECT_SOURCE_DIR}/cmake/EmbedSpirv.cmake"
		DEPENDS "${src}" "${PROJECT_SOURCE_DIR}/cmake/EmbedSpirv.cmake"
		DEPFILE "${spv}.d"
		COMMENT "Compiling shader ${name} ${stage} ${permutation}"
		VERBATIM)
	# 3. file(CONFIGURE) the table .cpp (written only when changed), add it and all .inc files as target sources,
	#    add the output directory as a PRIVATE include directory.
endfunction()
```

`args` = the §13.2 flags with absolute paths. Outputs live in
`${CMAKE_CURRENT_BINARY_DIR}/generated/shaders/<Name>.<Stage>.<PermutationIndex>.spv(.inc)`.

`cmake/EmbedSpirv.cmake` (verified, including validation of the input):

```cmake
# cmake -DINPUT=<file.spv> -DOUTPUT=<file.inc> -P EmbedSpirv.cmake
file(READ "${INPUT}" hex HEX)
string(LENGTH "${hex}" length)
math(EXPR remainder "${length} % 8")
if(length EQUAL 0 OR NOT remainder EQUAL 0)
	message(FATAL_ERROR "EmbedSpirv: '${INPUT}' is empty or not a multiple of 4 bytes")
endif()
string(SUBSTRING "${hex}" 0 8 magic)
if(NOT magic STREQUAL "03022307") # 0x07230203 little-endian
	message(FATAL_ERROR "EmbedSpirv: '${INPUT}' does not start with the SPIR-V magic number")
endif()
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],){32})" "\\1\n" bytes "${bytes}")
file(WRITE "${OUTPUT}.tmp" "${bytes}\n")
file(RENAME "${OUTPUT}.tmp" "${OUTPUT}")
```

Why not `dxc -Fh`: it works with `-spirv` but emits `const unsigned char name[]` without alignment
(plus a disassembly block); `vkCreateShaderModule` reads `pCode` as `uint32_t*` (NVRHI casts,
`vulkan-shader.cpp:38`), so the array must be `alignas(4)`.

### 13.6 Manifest and generated table

```cmake
# Melaphyre/shaders/ShaderManifest.cmake
mp_shader(ImGui SOURCE ImGui/ImGui.hlsl STAGE VS ENTRY MainVS)
mp_shader(ImGui SOURCE ImGui/ImGui.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_IMGUI_SRGB_TARGET=1")
```

One `mp_shader()` call = one (stage, entry point) × its permutations; a stage without
`PERMUTATIONS` gets only `DEFAULT`. Test executables call `mp_add_shader_library()` with their own
manifest and `TABLE_FUNCTION` (e.g. `GetTestShaderTable`).

```cpp
// Generated: build/<preset>/Melaphyre/generated/shaders/ShaderTable.generated.cpp — do not edit.
#include "Melaphyre/Renderer/ShaderTable.h"

namespace Melaphyre {

	namespace {

		alignas(4) constexpr uint8_t s_Spirv0[] = {
#include "ImGui.VS.0.spv.inc"
		};
		alignas(4) constexpr uint8_t s_Spirv1[] = {
#include "ImGui.PS.0.spv.inc"
		};
		alignas(4) constexpr uint8_t s_Spirv2[] = {
#include "ImGui.PS.1.spv.inc"
		};

		constexpr ShaderTableEntry s_Entries[] = {
			{ "ImGui", nvrhi::ShaderType::Vertex, "", "ImGui/ImGui.hlsl", "MainVS", s_Spirv0 },
			{ "ImGui", nvrhi::ShaderType::Pixel, "", "ImGui/ImGui.hlsl", "MainPS", s_Spirv1 },
			{ "ImGui", nvrhi::ShaderType::Pixel, "MP_IMGUI_SRGB_TARGET=1", "ImGui/ImGui.hlsl", "MainPS", s_Spirv2 },
		};

	}

	std::span<const ShaderTableEntry> GetEngineShaderTable()
	{
		return s_Entries;
	}

}
```

```cpp
// Melaphyre/Renderer/ShaderTable.h
namespace Melaphyre {

	struct ShaderTableEntry
	{
		std::string_view Name;           // "ImGui"
		nvrhi::ShaderType Stage;
		std::string_view PermutationKey; // canonical: defines sorted by name, "NAME=VALUE" joined with ','
		std::string_view SourcePath;     // diagnostics
		std::string_view EntryPoint;     // HLSL entry (diagnostics); the SPIR-V entry is always "main"
		std::span<const uint8_t> Spirv;  // 4-byte aligned
	};

	std::span<const ShaderTableEntry> GetEngineShaderTable();

}
```

`ShaderLibrary` (one per `GraphicsDevice`): built from the engine table plus optional extra tables
(tests, editor). Index: `unordered_map<uint64_t, const ShaderTableEntry*>` keyed by FNV-1a 64 (Core
`Hash`) of `Name + '\0' + stage + '\0' + key`, string-compared on hit. API:

```cpp
nvrhi::ShaderHandle ShaderLibrary::GetShader(std::string_view name, nvrhi::ShaderType stage, std::span<const ShaderDefine> defines = {});
```

It canonicalizes `defines` (sort by name; a define without value means `=1`), looks up the entry,
creates `nvrhi::ShaderDesc().setShaderType(stage).setDebugName(name + ":" + key)` once, caches the
handle. Unknown permutation = programmer error: `MP_CORE_ASSERT` in Debug, error log + null in
Release. Startup self-check (Debug and tests): every entry starts with the SPIR-V magic, size % 4 == 0,
pointer alignment 4, no duplicate keys.

## 14. NVRHI usage patterns

### 14.1 Binding layouts and sets

- One layout per descriptor set; `setRegisterSpaceAndDescriptorSet(N)`; `setVisibility(...)` covers
  every stage that reads it (push constants inherit the visibility of their layout,
  `vulkan-resource-bindings.cpp:1110-1120`, and `vkCmdPushConstants` uses the same flags).
- Binding set items must match layout items (type + slot); push constants appear in both:
  `BindingLayoutItem::PushConstants(0, sizeof(T))` and `BindingSetItem::PushConstants(0, uint32_t(sizeof(T)))`.
- **Each binding set owns a `VkDescriptorPool` with `maxSets = 1`** and writes all descriptors at
  creation (`vulkan-resource-bindings.cpp:316-347`). Create sets at load time or cache them (keyed by
  resources); never create per draw per frame.
- Binding sets hold strong references to their resources; command lists keep used sets alive until
  the GPU is done (`trackLiveness = true`, the default). Keep it on.
- `BindingSetItem::Texture_SRV(slot, texture, format, subresources, dimension)` creates the view
  lazily; `format` overrides need `TextureDesc::isTypeless` (MUTABLE_FORMAT).
- Do not use `nvrhi::utils::CreateBindingSetAndLayout` with `registerSpaceIsDescriptorSet = false`
  (its default) for multi-set pipelines.

### 14.2 Push constants and volatile constant buffers

- Push constants: ≤ 128 bytes, one block per pipeline, `setPushConstants` **after** each
  `setGraphicsState/setComputeState` ("Changing the state invalidates push constants", `nvrhi.h:3454-3462`).
- Volatile CBs (`isVolatile`, `isConstantBuffer`, `maxVersions`): every `writeBuffer` takes a new
  version; size `maxVersions = writesPerFrame × FramesInFlight + margin`. Too few →
  NVRHI error "has maxVersions = N, which is insufficient" (counted by the sink). Must be written
  before the draw that uses them in each command list.
- Per-object data: one structured buffer per frame + an index in push constants, not one CB per object.

### 14.3 Pipelines and framebuffers

- Use `createGraphicsPipeline(desc, const FramebufferInfo&)`. The `IFramebuffer*` overload is
  `[[deprecated]]` (`nvrhi.h:3852`) → C4996/-Wdeprecated under `-Werror`. Cache pipelines by
  `FramebufferInfo` (`std::hash<nvrhi::FramebufferInfo>` exists, `nvrhi.h:4002`).
- Framebuffers: `FramebufferDesc().addColorAttachment(...)`; dynamic rendering with
  `loadOp = LOAD`, `storeOp = STORE` always (`vulkan-graphics.cpp:77-81`). Clear with
  `clearTextureFloat`/`clearDepthStencilTexture`/`clearTextureUInt` (`vkCmdClear*Image`, outside the
  render pass). The NVRHI validation layer rejects `clearTextureFloat` on depth or integer formats and on
  textures with neither `isRenderTarget` nor `isUAV` (validation-commandlist.cpp:181-215).
- **Always** set viewport and scissor: NVRHI only records them when the arrays are non-empty
  (`vulkan-graphics.cpp:583-604`); `RasterState::scissorEnable` is ignored on Vulkan. Use
  `ViewportState().addViewportAndScissorRect(fbInfo.getViewport())` when not scissoring.
- `nvrhi::Rect(minX, maxX, minY, maxY)` — note the argument order (`nvrhi.h:136`). Scissor offsets
  must be ≥ 0 (clamp).
- Depth formats: `D32` (main), `D32S8` when stencil is needed. Avoid `D24S8`: it is not universally
  supported (notably AMD and Apple GPUs [unverified here]); if in doubt use
  `nvrhi::utils::ChooseFormat` with `FormatSupport::DepthStencil`.
- Sampler border colors: only transparent black, opaque black, opaque white
  (`vulkan-texture.cpp:824-849`; other values hit `NotSupported()`).
- `SinglePassStereo` and `HlslExtensionsUAV` are D3D-only.
- Compute: `createComputePipeline(ComputePipelineDesc().setComputeShader(cs).addBindingLayout(layout))`,
  then per dispatch `setComputeState(ComputeState().setPipeline(p).addBindingSet(set))`,
  `setPushConstants(...)`, `dispatch(groupsX, groupsY, groupsZ)`. `setComputeState` ends any render
  pass and places UAV barriers for bound UAVs; between two `dispatch` calls without a new
  `setComputeState` place them yourself with `nvrhi::utils::TextureUavBarrier/BufferUavBarrier`.

### 14.4 State tracking and barriers

- Default: **automatic barriers** + `enableAutomaticStateTracking(initialState)` on every texture and
  buffer (= `keepInitialState`). Command lists start tracking from `initialState` (from `Common`/
  UNDEFINED on a texture's first use) and restore it at `close()` (`vulkan-commandlist.cpp:82-88`).
  Use `ShaderResource` (not `PixelShaderResource`) as the initial state of sampled textures so
  binding them needs no barrier (layouts bound with Pixel visibility require `ShaderResource`).
- `setPermanentTextureState/BufferState` for immutable assets after upload is an optimization; a
  permanent state can never change again (hot reload must create new resources).
- **Pitfall** [run]: NVRHI emits no barrier between two transfer writes of the same resource in the
  same state. Two consecutive `clearTextureFloat` calls on one texture produced
  `SYNC-HAZARD-WRITE-AFTER-WRITE`. Never issue back-to-back overlapping writes (clear+clear,
  writeBuffer+writeBuffer to the same range, writeTexture+copyTexture to the same region) in one
  command list without a state change in between.
- `setGraphicsState` ends and restarts the render pass when barriers are pending
  (`vulkan-graphics.cpp:563-573`): transition resources before the pass (e.g. call
  `setResourceStatesForBindingSet` + `commitBarriers`) when splitting matters.

### 14.5 Uploads

| Call | Behaviour [src] | Use for |
|------|-----------------|---------|
| `writeBuffer(b, data, size, offset)` | volatile: new version (no copy). Else ≤ 64 KiB and offset % 4 == 0: `vkCmdUpdateBuffer` (ends the render pass); larger: upload chunk + `vkCmdCopyBuffer`. Error for `cpuAccess == Write` buffers. | VB/IB/structured data |
| `writeTexture(t, arraySlice, mipLevel, data, rowPitch, depthPitch = 0)` | whole mip of one array slice through the upload manager; `rowPitch` = source pitch (0 = tightly packed) | full texture/mip uploads |
| staging texture + `copyTexture(dst, region, staging, {})` | partial region updates | ImGui atlas updates (§15.3) |

Upload chunks are suballocated per command list, reused after GPU completion and **never freed**
until the command list is destroyed. Use a transient command list for bulk asset uploads and release
it afterwards. The default chunk size is 64 KiB (`CommandListParameters::uploadChunkSize`).

### 14.6 Debug names and markers

Every `TextureDesc/BufferDesc/ShaderDesc` gets a debug name (AGENTS.md); NVRHI forwards them with
`vkSetDebugUtilsObjectNameEXT` and VVL prints them (e.g. `[ImGui Vertex Buffer]` [run]). Group GPU
work with `nvrhi::utils::ScopedMarker marker(commandList, "ImGui");`.

### 14.7 Mip generation (`MipGenerator`)

NVRHI has no blit/mip API. Generate mips with a graphics pass per level (works for UNORM, sRGB, HDR
and cube faces; sRGB formats usually lack STORAGE support so compute is not general):

- one pipeline per `FramebufferInfo` (fullscreen triangle from `SV_VertexID`). The pixel shader
  `Load`s source texels of mip `i-1` and box-filters them exactly, as Assets.md §12.2 requires: per
  axis 2 taps (weights ½, ½) when the source size `n` is even; when `n` is odd (destination size
  `m = n / 2`, integer division) 3 taps on texels `2x, 2x+1, 2x+2` with weights `(m − x)/n, m/n,
  (x + 1)/n` for destination index `x` (e.g. 5 → 2: 0.4/0.4/0.2, then 0.2/0.4/0.4). sRGB textures
  decode on load and encode on write through their sRGB views, so filtering happens in linear space;
- for mip `i ≥ 1` and each array slice/face: framebuffer
  `FramebufferAttachment().setTexture(t).setMipLevel(i).setArraySlice(slice)`; binding set
  `Texture_SRV(0, t, Format::UNKNOWN, TextureSubresourceSet(i - 1, 1, slice, 1), TextureDimension::Texture2D)`;
  viewport = mip size;
- NVRHI tracks states per subresource, so reading mip `i-1` while writing mip `i` gets correct barriers;
  the texture needs `isRenderTarget = true`.

Assets.md §12.2 relies on this GPU path at upload (the CPU never stores mips; no
`stb_image_resize` is vendored). Binding sets and framebuffers per level are transient (created for the
generation command list and released; NVRHI keeps them alive until the GPU is done).

## 15. ImGui renderer backend (NVRHI)

Implements Dear ImGui's renderer-backend contract for 1.93.1 (`docs/BACKENDS.md`). Verified with a
prototype: texture create/update/destroy, user textures, scissor, exact colors, windowed + headless,
validation- and syncval-clean [run].

### 15.1 Configuration (`Melaphyre/ImGui/ImGuiConfig.h`, via `IMGUI_USER_CONFIG`)

```cpp
#pragma once
#define IMGUI_DISABLE_OBSOLETE_FUNCTIONS // no legacy API (e.g. ImTextureRef(void*), PushFont(font))
```

Keep the header free of engine includes: it is compiled into the vendored imgui target too, so
routing `IM_ASSERT` to `MP_CORE_ASSERT` would make imgui depend on Core/spdlog (keep ImGui's default
`assert`). Keep `ImTextureID` (= `ImU64`, invalid = 0) and 16-bit `ImDrawIdx` (with
`RendererHasVtxOffset`). The same config must reach ImGuizmo; ImGuizmo master compiles with
`IMGUI_DISABLE_OBSOLETE_FUNCTIONS` against 1.93.1 (MSVC) [run], and imgui + the GLFW backend do too [run].

### 15.2 Initialization

```cpp
bool ImGuiRenderer::Init()
{
	ImGuiIO& io = ImGui::GetIO();
	MP_CORE_ASSERT(io.BackendRendererUserData == nullptr, "ImGui renderer backend already initialized");
	io.BackendRendererUserData = this;
	io.BackendRendererName = "melaphyre_nvrhi";
	io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;

	ImGuiPlatformIO& platformIO = ImGui::GetPlatformIO();
	platformIO.Renderer_TextureMaxWidth = int(m_GraphicsDevice.GetInfo().MaxTextureDimension2D);
	platformIO.Renderer_TextureMaxHeight = int(m_GraphicsDevice.GetInfo().MaxTextureDimension2D);
	platformIO.DrawCallback_ResetRenderState = &DrawCallbackResetRenderState;  // standard callbacks (1.92.8+)
	platformIO.DrawCallback_SetSamplerLinear = &DrawCallbackSetSamplerLinear;
	platformIO.DrawCallback_SetSamplerNearest = &DrawCallbackSetSamplerNearest;
	// DrawCallback_SetSamplerFromTex stays null (not supported).

	// Shaders "ImGui" VS + PS (permutation by target format), input layout, two binding layouts, two samplers (§15.5).
}
```

Shutdown (before `ImGui::DestroyContext`, which asserts "Forgot to shutdown Renderer backend?",
`imgui.cpp:4734`):

```cpp
for (ImTextureData* texture : ImGui::GetPlatformIO().Textures)
{
	if (texture->RefCount == 1 && texture->Status != ImTextureStatus_Destroyed)
		DestroyTexture(texture);   // SetTexID(Invalid), BackendUserData = nullptr, SetStatus(Destroyed)
}
m_Textures.clear();
io.BackendRendererUserData = nullptr;
io.BackendRendererName = nullptr;
io.BackendFlags &= ~(ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures);
ImGui::GetPlatformIO().ClearRendererHandlers(); // also clears the DrawCallback_* pointers (imgui.cpp:17038-17046)
```

### 15.3 Texture protocol (`ImGuiBackendFlags_RendererHasTextures`)

`ImTextureData` (imgui.h:3797-3836) is created/updated/destroyed by ImGui; the backend reacts to
`Status` for every entry of `drawData->Textures` (normally `&platformIO.Textures`):

| Status | Backend action |
|--------|----------------|
| `WantCreate` | `IM_ASSERT(Format == ImTextureFormat_RGBA32)`; `createTexture` (`RGBA8_UNORM`, `Width×Height`, debug name `"ImGui Texture #<UniqueID>"`, `enableAutomaticStateTracking(ShaderResource)`); `commandList->writeTexture(texture, 0, 0, GetPixels(), GetPitch())`; create the SRV binding set; insert into `m_Textures`; then `SetTexID(key)`, `BackendUserData = &entry`, `SetStatus(OK)` — TexID and status together (ImGui asserts if TexID is set while still `WantCreate`, imgui_draw.cpp:4018). On failure: leave `WantCreate`, log once; draws referencing it are skipped. |
| `WantUpdates` | Upload `UpdateRect` (bounding box of `Updates[]`): staging texture `UpdateRect.w × h`, `mapStagingTexture(..., Write)`, copy rows from `GetPixelsAt(x, y + row)` (`w * 4` bytes) to `mapped + row * rowPitch`, unmap, `copyTexture(texture, TextureSlice().setOrigin(x, y).setWidth(w).setHeight(h), staging, TextureSlice())`; `SetStatus(OK)`. ImGui only writes regions never used before, so in-flight reads are unaffected; NVRHI still places a texture-wide barrier. |
| `WantDestroy` | when `UnusedFrames > 0`: erase from `m_Textures` (NVRHI defers the actual destruction until in-flight command lists finish), `SetTexID(ImTextureID_Invalid)`, `BackendUserData = nullptr`, `SetStatus(Destroyed)`. Deeper deferral is unnecessary with NVRHI lifetime tracking. |
| `OK`, `Destroyed` | nothing |

Atlas growth (dynamic fonts) creates a new texture and destroys the old one a frame later; the
prototype saw 7 creates, 10 updates, 5 destroys over 12 frames with growing font sizes [run].
`SetStatus(Destroyed)` turns into `WantCreate` automatically when ImGui did not request the destroy
(backend-initiated destroy, e.g. device reset) — imgui.h:3835.

`UpdateTextures(drawData, commandList)` is separate from drawing and runs **every frame, even when
no back buffer was acquired** (minimized), so ImGui's texture state never drifts from the GPU.

### 15.4 ImTextureID and user textures

- An `ImTextureID` is an **opaque key** (`uintptr_t` of the `nvrhi::ITexture*`) into
  `unordered_map<ImTextureID, TextureEntry>` where `TextureEntry` holds `nvrhi::TextureHandle`
  (strong reference), the cached `BindingSetHandle` and `LastUsedFrame`. The renderer never
  dereferences an ImTextureID; an unknown ID is logged once and the draw skipped.
- `ImTextureID ImGuiRenderer::RegisterTexture(nvrhi::ITexture* texture)` (for viewport images, asset
  thumbnails) inserts or refreshes the entry and returns the key; `ImTextureRef` has an implicit
  constructor from `ImTextureID` (imgui.h:386), so the result feeds `ImGui::Image()` directly (this is
  the "`ImTextureRef` for NVRHI textures" Editor.md expects). Because the entry holds a strong
  reference, a texture released by its owner after `ImGui::Image()` in the same frame stays valid
  until rendered, and its address cannot be reused while the entry exists.
- Eviction in `EndFrame()`: user entries unused for more than `FramesInFlight + 1` frames are erased
  (one binding set + one reference each). ImGui-owned entries follow §15.3.
- Requirements on user textures: sampled with `ShaderResource` as tracked/permanent state
  (`enableAutomaticStateTracking(ShaderResource)`), display-encoded values (8-bit UNORM output of the
  SceneRenderer), not an sRGB format (sampling would decode to linear and look dark on a UNORM
  target; use an UNORM view through `isTypeless` if needed).

### 15.5 Pipeline, buffers, draw loop

Resources:

- Input layout: `POSITION RG32_FLOAT @0`, `TEXCOORD RG32_FLOAT @8`, `COLOR RGBA8_UNORM @16`, stride
  `sizeof(ImDrawVert)` = 20 (cast `offsetof`/`sizeof` to `uint32_t`: C4267 under `/W4 /WX` [run]).
- Layout 0 (space0, Pixel): `Texture_SRV(0)` → one binding set per texture entry.
- Layout 1 (space1, Vertex|Pixel): `PushConstants(0, 16)` + `Sampler(0)` → two static sets (linear,
  nearest; `SamplerAddressMode::Wrap` like the official backends).
- Blend: color `SrcAlpha / InvSrcAlpha / Add`, alpha `One / InvSrcAlpha / Add`; cull none; depth
  test/write off.
- One pipeline per `FramebufferInfo` (swapchain BGRA8 vs offscreen RGBA8 vs sRGB fallback).
- One vertex and one index buffer, `enableAutomaticStateTracking(VertexBuffer / IndexBuffer)`,
  recreated with +50% headroom (min 64 KiB) when too small; every frame all draw lists are copied into
  reusable CPU vectors and uploaded with **one** `writeBuffer` each. NVRHI orders the upload after the
  previous frame's reads (VertexBuffer→CopyDest barrier), so no per-frame duplicates are needed [run].

Projection (NVRHI's flipped viewport: NDC +Y is the top) in push constants:

```cpp
push.Scale[0] = 2.0f / drawData->DisplaySize.x;
push.Scale[1] = -2.0f / drawData->DisplaySize.y;
push.Translate[0] = -1.0f - drawData->DisplayPos.x * push.Scale[0];
push.Translate[1] = 1.0f - drawData->DisplayPos.y * push.Scale[1];
```

Draw loop (core):

```cpp
platformIO.Renderer_RenderState = &renderState; // { CommandList, Framebuffer, Sampler }
for (const ImDrawList* list : drawData->CmdLists)
{
	for (const ImDrawCmd& command : list->CmdBuffer)
	{
		if (command.UserCallback != nullptr)
		{
			command.UserCallback(list, &command); // standard callbacks mutate renderState; user callbacks may use it
			if (!IsStandardDrawCallback(command.UserCallback))
				commandList->clearState(); // user code may have recorded native commands: drop NVRHI's state cache
			continue;
		}

		// Clip rect → framebuffer pixels, clamped to the *actual* framebuffer size (DisplaySize may lag a resize)
		const float minX = std::clamp((command.ClipRect.x - clipOffset.x) * clipScale.x, 0.0f, fbWidth);
		const float minY = std::clamp((command.ClipRect.y - clipOffset.y) * clipScale.y, 0.0f, fbHeight);
		const float maxX = std::clamp((command.ClipRect.z - clipOffset.x) * clipScale.x, 0.0f, fbWidth);
		const float maxY = std::clamp((command.ClipRect.w - clipOffset.y) * clipScale.y, 0.0f, fbHeight);
		if (maxX <= minX || maxY <= minY)
			continue;

		auto entry = m_Textures.find(command.GetTexID());
		if (entry == m_Textures.end())
			continue; // logged once

		state.bindings.resize(0);
		state.addBindingSet(entry->second.BindingSet).addBindingSet(renderState.Sampler == SamplerKind::Nearest ? m_NearestSet : m_LinearSet);
		state.viewport = nvrhi::ViewportState().addViewport(nvrhi::Viewport(fbWidth, fbHeight))
			.addScissorRect(nvrhi::Rect(int(minX), int(maxX), int(minY), int(maxY)));
		commandList->setGraphicsState(state);           // NVRHI skips unchanged pipeline/buffers/sets
		commandList->setPushConstants(&push, sizeof(push));

		commandList->drawIndexed(nvrhi::DrawArguments()
			.setVertexCount(command.ElemCount)                                   // index count for drawIndexed
			.setStartIndexLocation(command.IdxOffset + globalIndexOffset)
			.setStartVertexLocation(command.VtxOffset + globalVertexOffset));    // vertexOffset (RendererHasVtxOffset)
	}
	globalIndexOffset += uint32_t(list->IdxBuffer.Size);
	globalVertexOffset += uint32_t(list->VtxBuffer.Size);
}
platformIO.Renderer_RenderState = nullptr;
```

Standard draw callbacks are **invoked** like any callback: each mutates
`(RenderState*)ImGui::GetPlatformIO().Renderer_RenderState` (reset → linear sampler; linear;
nearest), so the next draw simply re-sets the graphics state. Their bodies must differ, otherwise
linker identical-COMDAT folding (`/OPT:ICF` in Release) may merge them into one address and break
`IsStandardDrawCallback`. After any other callback the renderer calls `clearState()` (NVRHI requires
it after native command recording, nvrhi.h:3346-3349). The obsolete `ImDrawCallback_ResetRenderState`
(-8) is redirected by ImGui to our pointer when registered before use (imgui_draw.cpp:543-544).

Early-outs: `DisplaySize <= 0` (minimized), `TotalVtxCount == 0`. The ImGui pass may clear the back
buffer first (editor) because nothing else writes it in the editor.

### 15.6 UNORM vs sRGB targets

ImGui's colors, its atlas coverage and our viewport images are display-encoded; blending is expected
in that space. Render into UNORM targets (`BGRA8_UNORM` swapchain, `RGBA8_UNORM` offscreen) with
the plain shader. If the swapchain must be sRGB (§9.2 fallback), use the `MP_IMGUI_SRGB_TARGET=1`
pixel-shader permutation, which converts the final color to linear before the hardware re-encodes
(blending then happens in linear space: visually slightly different, acceptable for the fallback).

```hlsl
float4 MainPS(PSInput input) : SV_Target0
{
	float4 color = input.Color * g_Texture.Sample(g_Sampler, input.UV);
#if MP_IMGUI_SRGB_TARGET
	color.rgb = SrgbToLinear(color.rgb); // Include/ColorSpace.hlsli
#endif
	return color;
}
```

## 16. ImGuiLayer (platform side, fonts, DPI, docking)

### 16.1 Context and GLFW platform backend

```cpp
void ImGuiLayer::OnAttach()
{
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard; // no ViewportsEnable (non-goal)
	io.IniFilename = m_IniPath.empty() ? nullptr : m_IniPath.c_str(); // project Library/imgui.ini; null in tests
	io.LogFilename = nullptr;

	auto* window = static_cast<GLFWwindow*>(Application::Get().GetWindow().GetNativeWindow());
	ImGui_ImplGlfw_InitForVulkan(window, true); // install_callbacks: chains to the engine's callbacks
	m_Renderer = CreateScope<ImGuiRenderer>(GraphicsDevice::Get());
	m_Renderer->Init();
	LoadFonts();
	ApplyStyle(ImGui_ImplGlfw_GetContentScaleForWindow(window));
	Application::Get().SetUIFrameHost(this);
}
```

GLFW backend facts [src]:

- `InitForVulkan` vs `InitForOther` only matters for multi-viewport surface creation; use
  `InitForVulkan`. The window must be `GLFW_NO_API`.
- `install_callbacks = true` installs focus, cursor-enter, cursor-pos, mouse-button, scroll, key,
  char and (global) monitor callbacks and **calls the previously installed ones first**
  (imgui_impl_glfw.cpp:544-548, 658-673). Window size, framebuffer size, close, drop and
  content-scale callbacks stay the engine's. Rule: the engine installs its callbacks once, at window
  creation, before ImGui; it never re-installs them while ImGui is attached, because
  `ImGui_ImplGlfw_Shutdown` restores the previous pointers.
- On Windows the backend subclasses the HWND (`SetWindowLongPtrW(GWLP_WNDPROC)`) for pen/touch
  detection.
- When the engine sets `GLFW_CURSOR_DISABLED` (editor fly camera), ImGui stops changing the cursor
  (imgui_impl_glfw.cpp:1003). ImGui still receives mouse events: the editor must ignore ImGui input
  while flying (set `ImGuiConfigFlags_NoMouse` temporarily).
- Event blocking follows Hazel: `ImGuiLayer::OnEvent` marks mouse/keyboard events handled when
  `io.WantCaptureMouse/WantCaptureKeyboard` and blocking is enabled.

Shutdown: `m_Renderer->Shutdown()` (after `GraphicsDevice::WaitIdle()`), `m_Renderer.reset()`,
`ImGui_ImplGlfw_Shutdown()`, `ImGui::DestroyContext()`, `SetUIFrameHost(nullptr)`.

### 16.2 Fonts (dynamic font system, 1.92+)

- With `RendererHasTextures`, sizes are not baked up front: load fonts with size `0.0f`, set
  `style.FontSizeBase` (e.g. 15), glyph ranges are unnecessary (`docs/FONTS.md`).
- Load bytes through the engine `FileSystem` (UTF-8 paths, proper error reporting) and use
  `AddFontFromMemoryTTF(data, size, 0.0f, &config)` with `config.FontDataOwnedByAtlas = false`; the
  `ImGuiLayer` keeps the buffers alive for the atlas lifetime ("THE DATA NEEDS TO PERSIST",
  imgui.h:3849). Missing font file → error log + `AddFontDefaultVector()`.
- Inter (UI), JetBrains Mono (console) from `Melaphyre/Resources/Fonts`; the editor merges Font
  Awesome (`MergeMode = true`, `GlyphMinAdvanceX` for monospaced icons) from
  `Melaphyre-Editor/Resources/Fonts`.
- `atlas->TexMinWidth/TexMinHeight = 1024` reduces early atlas growth (each growth = new texture).

### 16.3 DPI

- Per-axis framebuffer scale (macOS Retina, Wayland) is handled by the GLFW backend
  (`io.DisplayFramebufferScale`) and by the renderer (scissor) — fonts rasterize at the higher
  density automatically.
- Content scale (Windows, X11): `ImGui_ImplGlfw_GetContentScaleForWindow` (returns 1 on macOS and
  Wayland on purpose, imgui_impl_glfw.cpp:1154-1169). Apply `style = baseStyle;
  style.ScaleAllSizes(scale); style.FontScaleDpi = scale;` from a pristine base style (ScaleAllSizes
  is lossy), outside `NewFrame/Render`, at startup and on the window content-scale event.
- `GLFW_SCALE_TO_MONITOR` (default false, set by the drafted `GLFWWindow`) makes the initial window
  size logical on Windows/X11; `GLFW_SCALE_FRAMEBUFFER` already defaults to true.
- [unverified] on a real mixed-DPI setup.

### 16.4 Frame

```cpp
void ImGuiLayer::BeginUIFrame()
{
	ImGui_ImplGlfw_NewFrame(); // DisplaySize, DisplayFramebufferScale, DeltaTime, mouse/gamepad
	ImGui::NewFrame();
}

void ImGuiLayer::EndUIFrame()
{
	ImGui::Render();
	ImDrawData* drawData = ImGui::GetDrawData();
	GraphicsDevice& device = GraphicsDevice::Get();
	RunGpuWork("ImGuiLayer::EndUIFrame", [&]() {
		m_CommandList->open();
		{
			nvrhi::utils::ScopedMarker marker(m_CommandList, "ImGui");
			m_Renderer->UpdateTextures(drawData, m_CommandList);
			if (device.HasBackBuffer())
			{
				m_CommandList->clearTextureFloat(device.GetBackBuffer(), nvrhi::AllSubresources, m_ClearColor);
				m_Renderer->RenderDrawData(drawData, m_CommandList, device.GetBackBufferFramebuffer());
			}
		}
		m_CommandList->close();
		device.ExecuteCommandList(m_CommandList);
		m_Renderer->EndFrame();
	});
}
```

The editor calls `ImGui::DockSpaceOverViewport()` at the beginning of its `OnImGuiRender`.

## 17. Application integration

Two small Core interfaces keep the module rule ("a lower module never includes a higher one") while
letting `Application` drive the frame, plus Hazel's `Layer::OnImGuiRender()` hook (absent from the
drafted `Melaphyre/Core/Layer.h`). **These require an amendment to Architecture.md §4.1.**

```cpp
namespace Melaphyre {

	// Melaphyre/Core/GraphicsContext.h — implemented by Renderer/GraphicsDevice
	class GraphicsContext
	{
	public:
		virtual ~GraphicsContext() = default;

		virtual bool BeginFrame() = 0;
		virtual void EndFrame() = 0;
		virtual void OnFramebufferResize(uint32_t width, uint32_t height) = 0;
		virtual void WaitIdle() = 0;
		virtual bool IsLost() const = 0;
	};

	// Melaphyre/Core/UIFrameHost.h — implemented by ImGui/ImGuiLayer
	class UIFrameHost
	{
	public:
		virtual ~UIFrameHost() = default;

		virtual void BeginUIFrame() = 0;
		virtual void EndUIFrame() = 0;
	};

}
```

- `Application` gains `SetGraphicsContext(Scope<GraphicsContext>)` / `GetGraphicsContext()` and a
  non-owning `SetUIFrameHost(UIFrameHost*)`. The client app creates the device right after the base
  constructor opened the window:

```cpp
EditorApp::EditorApp(const ApplicationSpecification& specification)
	: Application(specification)
{
	GraphicsDeviceSpecification graphics;
	graphics.ApplicationName = specification.Name;
	graphics.EnableValidation = IsGraphicsValidationRequested(specification.CommandLineArgs); // MP_DEBUG, --vk-validation or MP_VK_VALIDATION=1
	Result<Scope<GraphicsDevice>> device = GraphicsDevice::Create(graphics, HasWindow() ? &GetWindow() : nullptr);
	if (!device)
	{
		MP_CORE_CRITICAL("Cannot start: {}", device.GetError());
		SetExitCode(1);
		Close();
		return;
	}
	SetGraphicsContext(std::move(device).GetValue());
	if (HasWindow())
		PushOverlay<ImGuiLayer>();
	PushLayer<EditorLayer>();
}
```

- Main-loop placement (the drafted `Application::Run` skips layer updates while minimized and sleeps
  in `WaitEvents`; it then also skips these calls — `GraphicsDevice` needs no call every iteration):

```cpp
if (m_GraphicsContext && m_GraphicsContext->IsLost())
{
	MP_CORE_CRITICAL("The GPU device was lost; closing.");
	SetExitCode(1);
	break;
}
if (m_GraphicsContext)
	m_GraphicsContext->BeginFrame();     // throttle + GC + acquire

for (Layer* layer : m_LayerStack)
	layer->OnUpdate(timestep);           // renderers record their (offscreen) work here

if (m_UIFrameHost)
{
	m_UIFrameHost->BeginUIFrame();
	for (Layer* layer : m_LayerStack)
		layer->OnImGuiRender();
	m_UIFrameHost->EndUIFrame();         // texture updates always; composite into the back buffer if acquired
}

if (m_GraphicsContext)
	m_GraphicsContext->EndFrame();       // present

// after the loop, before layers are detached:
if (m_GraphicsContext)
	m_GraphicsContext->WaitIdle();
```

- `BeginUIFrame`/`EndUIFrame` are what Editor.md §4 calls `ImGuiLayer::Begin()/End()`; presentation
  itself happens in `GraphicsContext::EndFrame()` immediately after `EndUIFrame`.
- `Application::OnWindowResize` (framebuffer-size event) calls
  `GraphicsContext::OnFramebufferResize`; the swapchain still re-reads `Window::GetFramebufferSize()`.
- The graphics context is destroyed after all layers (which own renderer resources) are detached:
  declare `m_GraphicsContext` before `m_LayerStack` in `Application` or reset it explicitly after
  detaching the layers (§8.3).
- Runtime (no editor): no `UIFrameHost`; the runtime layer composites the SceneRenderer output into
  `GetBackBufferFramebuffer()` with a fullscreen pass (NVRHI has no blit). Headless runtime/editor:
  `GraphicsDevice::Create(spec, nullptr)`, no `UIFrameHost`.
- VSync comes from project player settings (`ProjectSettings::Player`) or the editor preference and is
  applied with `GraphicsDevice::SetVSync`.

## 18. Platform and compiler notes

| Platform | Notes |
|----------|-------|
| Windows | Loader `vulkan-1.dll` (system). Layers registered by the SDK installer. NVRHI's PUBLIC `VK_USE_PLATFORM_WIN32_KHR` pulls `windows.h` into `vulkan.h` users (§3.2). Implicit layers from other software (OBS, overlays) emit loader GENERAL warnings — not counted. |
| Linux | `libvulkan.so.1` (vulkan.hpp tries `libvulkan.so` first). Layers from distro packages or `VK_LAYER_PATH` (SDK `setup-env.sh`). X11 and Wayland via GLFW: Wayland reports `currentExtent = 0xFFFFFFFF`, may only offer PRE_MULTIPLIED/INHERIT alpha, content scale comes through the framebuffer scale, and FIFO presentation can block while the window is occluded (hence the 1 s acquire timeout). CPU devices (lavapipe) are accepted at the lowest score for CI. [unverified] |
| macOS | MoltenVK through the loader: portability enumeration (instance) + `VK_KHR_portability_subset` (device). Requires a MoltenVK reporting Vulkan ≥ 1.3 with the three required features. Retina: framebuffer scale 2, content scale handled by framebuffer scale. GLFW prefers `VK_EXT_metal_surface`. `.app` bundling of the loader (GLFW also probes `Frameworks/libvulkan.1.dylib`) is future work. Optional features (anisotropy, min/max samplers, BC) must be queried, not assumed. [unverified] |

Compiler pitfalls:

- MSVC: deprecated NVRHI overloads → C4996 under `/WX`; `size_t → uint32_t` in NVRHI setters → C4267
  (cast explicitly); include third-party headers as SYSTEM (`/external:W0` is applied by CMake) —
  verified clean with `/W4 /permissive- /WX` [run].
- GCC/Clang: C++20 deprecates arithmetic between *different* enumeration types
  (`-Wdeprecated-enum-enum-conversion`, an error under `-Werror`): OR Vulkan flag bits of the same
  `Vk*FlagBits` type only, or cast to the `Vk*Flags` typedef first. Define `_DEBUG` for NVRHI in Debug
  (§3.2). Link `${CMAKE_DL_LIBS}`.
- All: never include `vulkan.hpp` in the PCH or in Renderer headers; `vulkan.hpp` TUs are slow.
  [unverified on GCC/Clang: only MSVC was compiled here]

## 19. Test plan

### 19.1 CPU-only unit tests (suite `renderer`, always run)

| Test | What |
|------|------|
| `ChooseSurfaceFormat` | preference order, `UNDEFINED` single entry, color space filter, sRGB fallback flag, empty list → error |
| `ChoosePresentMode` | VSync on/off with every availability combination |
| `ChooseSwapchainExtent/ImageCount` | `0xFFFFFFFF` extent, clamping, zero extent (minimized), `maxImageCount == 0` |
| `PhysicalDeviceSelection` | fake property/feature/queue-family records: API < 1.3 rejected, missing required feature rejected with the right reason, scoring order, `PreferredDevice` override |
| `ValidationMessagePolicy` | severity × type matrix → counted / logged (GENERAL warning not counted) |
| `ShaderPermutationKey` | canonicalization (order-independent, `A` == `A=1`) |
| `ShaderTableIntegrity` | every entry: magic `0x07230203`, size % 4 == 0, 4-byte aligned pointer, unique keys, every manifest entry present |
| `ImGuiProjection` | Scale/Translate map DisplayPos → (-1, +1) and DisplayPos + DisplaySize → (+1, -1) |
| `ImGuiScissor` | clip-rect conversion with DisplayPos ≠ 0, FramebufferScale 2, negative/oversized rects clamp, empty rect skipped |

### 19.2 GPU test environment (`Melaphyre-Tests/Renderer/GpuTestEnvironment`)

- One headless `GraphicsDevice` per test process (dispatcher constraint, §4.2), created lazily by the
  first GPU test with `EnableValidation = RequireValidation = EnableSyncValidation = true`.
- doctest 2.5.3 has no runtime skip, only the registration-time `doctest::skip` decorator. The test
  `main` (DOCTEST_CONFIG_IMPLEMENT) probes the device once; if unavailable it prints
  `[gpu] SKIPPED: <reason>` and calls `context.addFilter("test-suite-exclude", "gpu")`, so doctest
  reports those cases as skipped. CTest: register the GPU run separately
  (`Melaphyre-Tests --test-suite=gpu`) with `SKIP_REGULAR_EXPRESSION "\\[gpu\\] SKIPPED"`.
  Policy by `GraphicsDeviceError`: `LoaderNotFound`, `NoVulkanDriver`, `NoSuitableDevice` → skipped;
  everything else, notably `ValidationLayerMissing`, → **failure** (a misconfigured machine must not
  silently lose validation). The layer is checked before the driver, so on `ValidationLayerMissing`
  the environment tries once more without validation: no usable GPU then either → skipped (GitHub's
  Windows runners: a loader, no driver, no layer); a device → failure (`ClassifyDeviceFailure`). `MP_GPU_TESTS=require` turns "skipped" into a failure (machines that must
  have a GPU).
- Per test case, a scope object records the validation counters at start; at the end it calls
  `WaitIdle()` + `CollectGarbage()` and `CHECK`s that no message was added, printing
  `TakeValidationMessages()` on failure.
- After `context.run()`, the environment destroys the device; any message emitted then (leaked NVRHI
  objects → `VUID-vkDestroyDevice-device-05137`) makes the process return non-zero.

### 19.3 GPU tests (suite `gpu`)

| Test | Assertions |
|------|------------|
| Device creation | info populated; required features on; `HostMemoryCoherent`; validation enabled |
| Validation plumbing | `vkSubmitDebugUtilsMessageEXT(ERROR, VALIDATION)` increases the Vulkan count by exactly 1 (then reset); an NVRHI-validation error (draw without `setGraphicsState`, rejected by the wrapper before reaching Vulkan) increases the NVRHI count. [run for the first] |
| Clear + readback | `clearTextureFloat(51/255, 102/255, 204/255, 1)` reads back exactly `51,102,204,255` (k/255 values avoid round-half ties) [run] |
| Triangle + orientation | `SV_VertexID` triangle (-1,1),(1,1),(-1,0) with push-constant color: top-left pixel colored, bottom-left background (NDC +Y = top); with `setCullBack()` + `frontCounterClockwise = false` still visible (CW front) [run] |
| Texture upload + sampling | `writeTexture` 4×4, nearest-sampled fullscreen draw reproduces texels; `writeBuffer` > 64 KiB and ≤ 64 KiB paths round-trip through a copy |
| Partial update | staging `copyTexture` into a region leaves the rest untouched |
| Compute | UAV write with `[[vk::image_format]]`, readback |
| Volatile CB | N writes per frame for FramesInFlight+1 frames with `maxVersions = N × FramesInFlight`: no NVRHI error |
| Mip generation | `RGBA32_FLOAT` 4×4 and 5×3 ramps: every mip equals the CPU reference box filter (§14.7 weights) within 1e-6; an `SRGBA8` checkerboard averages in linear space (mid-grey 188, not 128, ±1) |
| Shader library | every engine table entry creates an `nvrhi::IShader` (VVL runs spirv-val at `vkCreateShaderModule`); ImGui pipelines for RGBA8_UNORM, BGRA8_UNORM and SRGBA8 |
| ImGui offscreen | §19.5 [run] |
| Frame loop headless | 10× `BeginFrame/EndFrame` with work in between: frame index advances, no messages, GC releases resources (track a resource's ref count) |

### 19.4 Determinism rules

Exact compares only where the result is exact: clears, flat colors on pixel centers well inside
primitives, nearest sampling at texel centers, integer-aligned ImGui rectangles (1.93 draws
`AddRectFilled` on integer coordinates without AA). No golden images in 1.0; text is checked by
"pixels changed inside the text rectangle, unchanged outside". Fixed `io.DeltaTime = 1/60`,
`io.ConfigInputTextCursorBlink = false`, no mouse input, `io.IniFilename = nullptr`.

### 19.5 ImGui offscreen test (no GLFW)

`ImGui::CreateContext()`, `io.DisplaySize = {256, 256}`, `DeltaTime = 1/60`, renderer `Init()`, a
256×256 `RGBA8_UNORM` target; for 12 frames: `NewFrame`, foreground `AddRectFilled({10,10},{50,50},
blue)`, `AddImage(RegisterTexture(red4x4), {100,10},{140,50})`, a window with text whose size grows
each frame (`PushFont(nullptr, 40 + 7 × frame)`), `Render`, `UpdateTextures` + clear +
`RenderDrawData`, execute, `EndFrame`, GC. Checks [run]: pixel (30,30) = 0,0,255,255; (120,30) =
255,0,0,255; (70,30) = background; ≥ 1 texture created, ≥ 1 update or destroy, 0 unknown IDs, no
validation messages; `Shutdown()` + `DestroyContext()` without asserts.

### 19.6 Windowed smoke test (opt-in)

Suite `gpu-window`, excluded unless `--test-suite=gpu-window` (needs a desktop session): create a
640×360 window, run 180 frames of the ImGui demo through `GraphicsDevice`, resize at frames 60 and
120, minimize/restore once, toggle VSync once; assert ≥ 100 presents and zero validation messages.
The prototype passed this with core validation and with syncval [run]. Not part of the default
`Scripts/test.py` run (opens a window).

## 20. Unverified items and risks

- macOS/MoltenVK and Linux behaviour (all of §18 for those platforms).
- Device-lost and out-of-memory paths (cannot be provoked reliably); the exception sources are from
  reading NVRHI.
- Non-coherent host-visible memory platforms (§10.3).
- Present modes other than FIFO; surface-lost recreation; minimize/restore and VSync toggle (designed,
  not executed).
- dxc versions other than 1.9.0.5399 (the `-MF` dependency-only behaviour may differ).
- GCC/Clang compilation of the sketches; ImGui on real high-DPI or mixed-DPI monitors.

## 21. Known gaps to add to `Docs/Roadmap.md`

- GPU device-loss recovery (1.0 closes the application).
- Async compute/copy queues (needs queue-family ownership transfers NVRHI does not emit).
- `VK_KHR/EXT_swapchain_maintenance1` (present fences, present-mode switching without recreation).
- HDR / wide-gamut swapchains.
- Pipeline cache persistence (NVRHI's internal `VkPipelineCache` is not exposed).
- Hosts whose first host-visible memory type is not coherent (if ever encountered).

## Appendix A. Research harness results (deleted after verification)

Built with MSVC 14.52 (`/W4 /permissive- /WX /external:W0`), Ninja, CMake 4.4.2; NVRHI, GLFW and
ImGui from `Melaphyre/vendor`; shaders compiled by the CMake rules of §13; validation layer
1.4.357; RTX 3090 Ti.

| Check | Result |
|-------|--------|
| Executable imports `vulkan-1.dll` | no (dynamic loading works) |
| Headless device (features of §7.1) | created, NVRHI + validation wrapper |
| Clear 51/102/204 → readback | exact, row pitch 32 bytes for 8 px |
| Triangle orientation / CW front face | NDC +Y top; visible with `CullBack` + `frontCounterClockwise=false` |
| `vkSubmitDebugUtilsMessageEXT` counted | yes |
| `vkCreateBuffer(size 0)` | VVL error reported, call returned `VK_SUCCESS` (not skipped) |
| ImGui offscreen | exact rect/image colors, 7 creates / 10 updates / 5 destroys, 51 draws, 0 unknown IDs |
| Headless validation messages (core) | 0 |
| Headless with syncval (`VK_EXT_layer_settings`) | 0, except the deliberate double clear → `SYNC-HAZARD-WRITE-AFTER-WRITE` |
| Windowed: 180 frames, 2 resizes, ImGui demo + GLFW backend | 180 presented, 0 messages (core and syncval) |
| Renderer destroyed after `vkDestroyDevice` | `VUID-vkDestroyDevice-device-05137` (14 named objects) then segfault |
| Pristine upstream NVRHI CMakeLists (git `HEAD`) with the trimmed copy | generate step fails: `tools/nvrhi.natvis` not found |
| Working-tree NVRHI CMakeLists (natvis guarded by `EXISTS`) | configures and builds (`NVRHI_WITH_DX12=OFF`, `NVRHI_FETCH_VULKAN_HEADERS=OFF`) |
| Own wrapper target (common + validation + vulkan sources) | builds; used by the harness |
| Shader depfile tracking | editing an `.hlsli` rebuilds only dependents; no-op build is empty |
