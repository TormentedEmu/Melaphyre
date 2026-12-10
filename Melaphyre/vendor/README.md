# Third-party code

Every dependency is vendored as a trimmed copy of an upstream release (Godot-style), so a
fresh clone builds offline and reproducibly. Only the files the engine needs were kept
(sources, headers, build scripts, licenses, and API docs that help development).

**Rules**

- Never edit vendored files in place without recording the change under *Local changes* below.
- To upgrade a library: replace its folder with the new release (same trimming), update this
  table, rebuild, and run the full test suite.
- Vendored code is compiled with warnings disabled and is excluded from formatting checks.

| Library | Version | Upstream commit | License | Used for |
|---------|---------|-----------------|---------|----------|
| [GLFW](https://github.com/glfw/glfw) | 3.5.1 | `d9d6f0f1f967` | Zlib | Windows, input, Vulkan surface |
| [NVRHI](https://github.com/NVIDIA-RTX/NVRHI) | main | `648f745142a9` | MIT | Rendering hardware interface (Vulkan backend) |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | v1.4.352 | `015e25c3c91b` | Apache-2.0 OR MIT | Vulkan API headers (the version NVRHI pins) |
| [GLM](https://github.com/g-truc/glm) | 1.0.3 | `8d1fd52e5ab5` | MIT | Math |
| [miniaudio](https://github.com/mackron/miniaudio) | 0.11.26 | `877ea4a7c260` | Public domain / MIT-0 | Audio (plus its bundled `stb_vorbis.c` for Ogg Vorbis) |
| [Lua](https://github.com/lua/lua) | 5.4.9 | `312b9efaa106` | MIT | Scripting runtime (compiled as C++) |
| [sol2](https://github.com/ThePhD/sol2) | v3.5.0 | `9190880c593d` | MIT | C++ ↔ Lua bindings |
| [Jolt Physics](https://github.com/jrouwe/JoltPhysics) | v5.7.0 | `cf16769bb0ed` | MIT | 3D physics |
| [EnTT](https://github.com/skypjack/entt) | v3.16.0 | `b4e58bdd364a` | MIT | Entity-component system (single header) |
| [Dear ImGui](https://github.com/ocornut/imgui) | v1.93.1-docking | `144727fad6de` | MIT | Editor UI (core, GLFW backend, `imgui_stdlib`) |
| [ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo) | master | `5b473bc30438` | MIT | Transform gizmos |
| [yaml-cpp](https://github.com/jbeder/yaml-cpp) | 0.9.0 | `56e3bb550c91` | MIT | Scene, prefab, material, project and meta files |
| [spdlog](https://github.com/gabime/spdlog) | v1.17.0 | `79524ddd08a4` | MIT | Logging (bundled fmt) |
| [stb](https://github.com/nothings/stb) | master | `6b5799bae8a1` | MIT / Public domain | Image load/write, TrueType, rect packing |
| [cgltf](https://github.com/jkuhlmann/cgltf) | v1.15 | `360db1a95480` | MIT | glTF 2.0 import |
| [doctest](https://github.com/doctest/doctest) | v2.5.3 | `2d0a9359a60c` | MIT | Unit tests |
| [nlohmann/json](https://github.com/nlohmann/json) | v3.12.0 | `55f93686c015` | MIT | Editor remote-control protocol (JSON-RPC) |
| [MikkTSpace](https://github.com/mmikk/MikkTSpace) | master | `3e895b49d05e` | Zlib-style (see header) | Tangent generation |
| [IconFontCppHeaders](https://github.com/juliettef/IconFontCppHeaders) | master | `210b5a399a64` | Zlib | Font Awesome 6 code points for the editor |
| [fast_float](https://github.com/fastfloat/fast_float) | v8.3.3 | `dbeabeeb3e67` | MIT OR Apache-2.0 OR BSL-1.0 | Floating-point text parsing with `from_chars` rules on every platform (macOS 13 has no floating-point `std::from_chars`) |
| [ENet](https://github.com/lsalzman/enet) | 1.3.18 | `2662c0de09e3` | MIT | Reliable UDP transport of the networking module (`Platform/ENet`) |
| [xxHash](https://github.com/Cyan4973/xxHash) | v0.8.4 | `c87183a77d67` | BSD-2-Clause | XXH3-64 content hashes and checksums of the asset pipeline (import cache keys, artifacts, archives) |
| [ufbx](https://github.com/ufbx/ufbx) | v0.24.0 | `11d3539f95bd` | MIT or Unlicense | FBX import (`Asset/Importers/FbxImporter`) |
| [Recast & Detour](https://github.com/recastnavigation/recastnavigation) | v1.6.0 | `6dc1667f5803` | Zlib | Navmesh baking (Recast), queries and crowds (Detour, DetourCrowd) of the navigation module |
| [zstd](https://github.com/facebook/zstd) | v1.6.0 | `f51e6be603b4` | BSD-3-Clause (or GPL-2.0) | Compression of package archives (exported games' `Assets.mpak`) |
| [bc7enc_rdo](https://github.com/richgel999/bc7enc_rdo) | master | `b9438627eef7` | MIT or Unlicense | BC7 (bc7enc), BC4/BC5 (rgbcx) texture compression at import, and the CPU decoders of the no-BC fallback (bc7decomp, rgbcx) |
| [meshoptimizer](https://github.com/zeux/meshoptimizer) | v1.3 | `9e1f07b159d3` | MIT | Mesh simplification at import: triangle budgets and generated levels of detail |

Fonts and other data live outside `vendor/`:

| Asset | Version | License | Location |
|-------|---------|---------|----------|
| [Inter](https://github.com/rsms/inter) | 4.1 | SIL OFL 1.1 | `Melaphyre/Resources/Fonts/Inter/` |
| [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono) | 2.304 | SIL OFL 1.1 | `Melaphyre/Resources/Fonts/JetBrainsMono/` |
| [Font Awesome Free](https://github.com/FortAwesome/Font-Awesome) (solid) | 6.7.2 | SIL OFL 1.1 (font) | `Melaphyre-Editor/Resources/Fonts/FontAwesome/` |
| Poly Haven HDRIs | 2026-12-04 | CC0 1.0 | `Melaphyre/Resources/HDRI/` |

## Trimming notes

- **fast_float**: the release's single-header `fast_float.h` (SHA-256
  `2a8d07368d7d7280741db8de9dbdc69ea3c2955afbcdd54b8165e67fea02cc04`, as published with the
  release) in `include/fast_float/`, and the three licence files; nothing else.
- **ENet**: the sources of release 1.3.18 (`callbacks.c`, `host.c`, `list.c`, `packet.c`, `peer.c`,
  `protocol.c`, `unix.c`, `win32.c`, `include/enet/*.h`), `LICENSE`, `README` and `ChangeLog`. Dropped:
  the range coder `compress.c` (packet compression is unused), the build scripts (CMake, autotools,
  premake; `CMakeLists.txt` here builds the target), the documentation and the prebuilt Windows
  libraries of the release tarball. Upstream publishes no checksums: the release tarball from
  `http://enet.bespin.org/download/enet-1.3.18.tar.gz` (SHA-256
  `2a8a0c5360d68bb4fcd11f2e4c47c69976e8d2c85b109dd7d60b1181a4f85d36`) and GitHub's archive of the
  tag's commit `2662c0de09e36f2a2030ccc2c528a3e4c9e8138a` were downloaded separately and every vendored
  file is byte-identical in both. Reviewed for the networking design (`Docs/Design/Networking.md` §9.1).
- **GLFW**: kept `CMake/`, `deps/`, `include/`, `src/`; dropped docs, examples, tests.
- **NVRHI**: kept `include/`, `src/`, `cmake/`, `doc/`; dropped tests and CI. NVRHI no longer has
  submodules; it fetches Vulkan-Headers at configure time unless a `Vulkan::Headers` target
  exists, so we vendor Vulkan-Headers ourselves and build with `NVRHI_FETCH_VULKAN_HEADERS=OFF`.
- **Vulkan-Headers**: kept `include/` and the CMake script; dropped the XML registry and tests.
- **Lua**: the GitHub mirror has a flat layout; kept every `.c`/`.h` except the test harness
  (`ltests.*`) and the amalgamation (`onelua.c`). `lua.c` (the standalone interpreter) is kept
  but not compiled. `LICENSE` was extracted from the notice at the end of `lua.h`.
- **Jolt Physics**: kept `Jolt/`, `Build/CMakeLists.txt`, `Build/Config.cmake.in`, `Docs/*.md`.
- **EnTT**: single-header distribution only.
- **Dear ImGui**: core files, the GLFW platform backend, `misc/cpp` (`imgui_stdlib`), the natvis,
  and `docs/`. The renderer backend is our own (NVRHI), not upstream's.
- **ImGuizmo**: `ImGuizmo.cpp/.h` only.
- **miniaudio**: `miniaudio.h`, `miniaudio.c`, and `extras/stb_vorbis.c`.

- **xxHash**: `xxhash.h` and `LICENSE` of release v0.8.4 (GitHub's archive of the tag, SHA-256
  `5738270935e7c3d38a79b3adf7c9692566ce7895a25f67de43ad52ab504acd32`, the checksum Homebrew's
  `xxhash` formula publishes for it); nothing else (the CLI, tests, `xxhash.c`, `xxh3.h` and the x86
  dispatcher are not vendored). `Implementation/XxhashImplementation.c` compiles the header once with
  `XXH_IMPLEMENTATION`. Reviewed: no I/O, no global state; `malloc` only for the streaming state, which
  the engine does not use.

- **Recast & Detour**: `Recast/`, `Detour/` and `DetourCrowd/` (`Include/` and `Source/`), `License.txt`,
  `README.md` and `CHANGELOG.md` of release v1.6.0 (GitHub's archive of the tag, SHA-256
  `d48ca0121962fa0639502c0f56c4e3ae72f98e55d88727225444f500775c0074`), unmodified; DetourTileCache, the debug
  utilities, the demo and the tests are not vendored. `recastnavigation/CMakeLists.txt` is Melaphyre's build
  glue (one static library, optimized in every configuration). Reviewed: no file or network access, no global
  state other than the allocation and assertion hooks; Detour trusts tile data, so the navigation module
  validates every tile before handing it over (`Docs/Design/Navigation.md` §3).
- **ufbx**: `ufbx.c`, `ufbx.h` and `LICENSE` of release v0.24.0 (GitHub's archive of the tag, SHA-256
  `88905580adc06bac03540c5b9bb0320227983ae8314278578d27651cd83999f6`; upstream publishes no checksums, so
  the three files were compared byte for byte with `raw.githubusercontent.com` at the tag's commit
  `11d3539f95bd65216549f2a961fb3f087c6df800`); not vendored: bindgen, data, examples, extra, misc, test.
  `ufbx/CMakeLists.txt` is Melaphyre's build glue (optimized in every configuration). Reviewed: it opens
  files only through `ufbx_load_file` or for external files (`load_external_files`), neither of which the
  engine uses (`ufbx_load_memory` on bytes read through the import context); allocations are bounded by
  `memory_limit`.
- **zstd**: `LICENSE` and `lib/zstd.h`, `lib/zstd_errors.h`, `lib/common`, `lib/compress` and
  `lib/decompress` of release v1.6.0 (`zstd-1.6.0.tar.gz`, SHA-256
  `2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8`, the checksum published with the
  release); not vendored: `huf_decompress_amd64.S` (built with `ZSTD_DISABLE_ASM`), `deprecated`,
  `dictBuilder`, `legacy`, `dll`, the programs, tests, contrib and build scripts. `zstd/CMakeLists.txt` is
  Melaphyre's build glue (single-threaded, optimized in every configuration). zstd's own copy of xxHash is
  namespaced (`XXH_NAMESPACE=ZSTD_`), so it does not clash with `vendor/xxhash`. Reviewed for the archive
  reader: only the one-shot `ZSTD_compress`/`ZSTD_decompress` and `ZSTD_getFrameContentSize` are used.
- **meshoptimizer**: `meshoptimizer.h`, `simplifier.cpp`, `vcacheoptimizer.cpp`, `allocator.cpp` and
  `LICENSE.md` of release v1.3, unchanged; `meshoptimizer/CMakeLists.txt` is ours and compiles it with
  optimizations in Debug too.
- **bc7enc_rdo**: `bc7enc.cpp/.h`, `bc7decomp.cpp/.h`, `rgbcx.cpp/.h`, `rgbcx_table4.h` and `LICENSE` of
  commit `b9438627eef73a1157e84201b6fa6eb2ffd6d9f0` (2026-07-31); nothing else (the RDO encoder, ERT,
  `bc7e.ispc` and its `ispc.exe`, the command-line tool, lodepng, miniz, `rgbcx_table4_small.h`). Upstream
  has no releases or published checksums: GitHub's archive of the commit (SHA-256
  `bbb33d1dbb6178a3a2c044956c3cc0b8ea9fc2f2903824379dd86f87d53b64c6`) and the same files from
  `raw.githubusercontent.com` at the commit were compared byte for byte. `bc7enc_rdo/CMakeLists.txt` is
  Melaphyre's build glue (an optimized target in every configuration). Reviewed: no I/O; the encoders
  fill lookup tables once (`bc7enc_compress_block_init`, `rgbcx::init`), which the engine calls under
  `std::call_once` before any encode, so workers only read them.

## Build configuration

- **Jolt instruction set**: x86-64 builds target x86-64-v2 (SSE4.1/SSE4.2, no AVX/AVX2/FMA/F16C/
  LZCNT/TZCNT) so distributed games run on every x86-64 CPU since ~2009. ARM64 always uses NEON.
  Jolt's CMake only emits the matching `JPH_USE_*` definitions for Visual Studio generators, so
  `Melaphyre/vendor/CMakeLists.txt` adds them for Ninja builds.
- **Jolt RTTI**: Jolt is compiled with C++ RTTI (`CPP_RTTI_ENABLED`, off upstream) so engine classes
  can derive from Jolt classes with out-of-line virtual functions (`JPH::GroupFilter`); without it GCC
  and Clang fail to link them ("undefined reference to typeinfo"), while MSVC links either way.
- **Jolt features**: floating-point exceptions, the profiler and the debug renderer are off (they
  would unmask FP exceptions on worker threads and change Jolt's feature bits); Jolt asserts are on
  in Debug and Release (`JPH_ENABLE_ASSERTS`), off in Dist (see `Docs/Design/Physics.md` §2).
- **Lua** is compiled as C++ (errors unwind as C++ exceptions); see the comment in
  `Melaphyre/vendor/CMakeLists.txt` for the platform defines.
- **yaml-cpp** is built by our own target (its CMake script pulls in CTest dashboards).
- **zstd** is built without threads and assembly, and optimized in Debug too (export tests compress).
- **ufbx** is optimized in Debug too (large FBX characters parse and bake in Debug test runs).
- **Recast & Detour** are optimized in Debug too (bakes voxelize whole scenes; crowds update every frame).
- **bc7enc_rdo** is compiled with optimizations in Debug too (`/O2` without `/RTC1` on MSVC, `-O2`
  elsewhere): a Debug encoder is tens of times slower.
- **Vulkan-Headers** carry `VK_NO_PROTOTYPES` and `VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1` as interface
  definitions, so NVRHI and the engine share one vulkan.hpp configuration; the dispatcher storage
  is defined once in `Melaphyre/src/Platform/Vulkan/VulkanLoader.cpp` (NVRHI only defines it in
  shared-library builds). vulkan.hpp exceptions stay enabled: NVRHI catches `vk::DeviceLostError`.
- **NVRHI** gets `_DEBUG` in Debug builds on GCC/Clang (MSVC defines it), so its `checked_cast` and
  `ASSERT_VK_OK` checks run on every compiler. `nvrhi_vk` is linked against `nvrhi` by our script
  (upstream leaves the dependency out; GNU ld needs it for the link order).
- **Dear ImGui** is configured by `Melaphyre/src/Melaphyre/ImGui/ImGuiConfig.h` through the PUBLIC
  `IMGUI_USER_CONFIG` definition (an absolute path, so the engine sources stay out of imgui's SYSTEM
  include directories); imgui, ImGuizmo and the engine see the same configuration. The target defines
  `GLFW_INCLUDE_NONE` for its GLFW backend, so no OpenGL header is needed.

## Local changes

- Lua: `Implementation/LuaUserConfig.h` is forced into every Lua source file by `CMakeLists.txt`
  (fixed string-hash seed, C89 `os.date` conversions). Configuration only; no vendored file is edited.
- Lua's private structures are read by the engine in one file, `Melaphyre/src/Melaphyre/Scripting/Lua/LuaInternals.cpp`
  (the Lua debugger: `global_State`, `lua_State::allowhook`, `CallInfo`, `Proto`, `luaG_getfuncline`). A
  `static_assert` pins it to 5.4.9: when Lua is upgraded, check those structures against the new
  `lstate.h`, `lobject.h` and `ldebug.h` (Docs/Design/LuaDebugger.md §9), then update the assert.
- `nvrhi/CMakeLists.txt`: the MSVC warning flags are only applied when NVRHI is the top-level
  project (the engine controls warnings), and `tools/nvrhi.natvis` is only listed when it exists
  (`tools/` is not vendored). Both edits are marked "Melaphyre local change".
