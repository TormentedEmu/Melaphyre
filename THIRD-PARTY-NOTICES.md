# Third-party notices

Melaphyre itself is licensed under the MIT License (`LICENSE`). It includes, or links, the
third-party software and data below, each under its own licence. The full licence texts ship next to
the code they cover (the paths below); versions and upstream commits are in
[`Melaphyre/vendor/README.md`](Melaphyre/vendor/README.md). Exported games contain the engine's
libraries and `Resources/` (fonts, HDRIs), so keep these notices with a game you distribute.

## Libraries (vendored in `Melaphyre/vendor/`)

| Library | Licence | Licence file |
|---------|---------|--------------|
| [GLFW](https://github.com/glfw/glfw) | Zlib | `Melaphyre/vendor/glfw/LICENSE.md` |
| [NVRHI](https://github.com/NVIDIA-RTX/NVRHI) | MIT | `Melaphyre/vendor/nvrhi/LICENSE.txt` (its own third-party notices: `ThirdPartyLicenses.txt`) |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | Apache-2.0 OR MIT | `Melaphyre/vendor/Vulkan-Headers/LICENSE.md` |
| [GLM](https://github.com/g-truc/glm) | Happy Bunny License or MIT | `Melaphyre/vendor/glm/copying.txt` |
| [miniaudio](https://github.com/mackron/miniaudio) | Public domain (Unlicense) or MIT-0 | `Melaphyre/vendor/miniaudio/LICENSE` |
| stb_vorbis (bundled with miniaudio) | Public domain or MIT | header of `Melaphyre/vendor/miniaudio/extras/stb_vorbis.c` |
| [Lua](https://github.com/lua/lua) | MIT | `Melaphyre/vendor/lua/LICENSE` |
| [sol2](https://github.com/ThePhD/sol2) | MIT | `Melaphyre/vendor/sol2/LICENSE.txt` |
| [Jolt Physics](https://github.com/jrouwe/JoltPhysics) | MIT | `Melaphyre/vendor/JoltPhysics/LICENSE` |
| [EnTT](https://github.com/skypjack/entt) | MIT | `Melaphyre/vendor/entt/LICENSE` |
| [Dear ImGui](https://github.com/ocornut/imgui) | MIT | `Melaphyre/vendor/imgui/LICENSE.txt` |
| [ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo) | MIT | `Melaphyre/vendor/ImGuizmo/LICENSE` |
| [yaml-cpp](https://github.com/jbeder/yaml-cpp) | MIT | `Melaphyre/vendor/yaml-cpp/LICENSE` |
| [spdlog](https://github.com/gabime/spdlog), with its bundled [{fmt}](https://github.com/fmtlib/fmt) | MIT; {fmt}: MIT | `Melaphyre/vendor/spdlog/LICENSE`; {fmt}: header of `Melaphyre/vendor/spdlog/include/spdlog/fmt/bundled/format.h` |
| [stb](https://github.com/nothings/stb) | MIT or public domain | `Melaphyre/vendor/stb/LICENSE` |
| [cgltf](https://github.com/jkuhlmann/cgltf) | MIT | `Melaphyre/vendor/cgltf/LICENSE` |
| [doctest](https://github.com/doctest/doctest) (tests only) | MIT | `Melaphyre/vendor/doctest/LICENSE.txt` |
| [nlohmann/json](https://github.com/nlohmann/json) | MIT | `Melaphyre/vendor/json/LICENSE.MIT` |
| [MikkTSpace](https://github.com/mmikk/MikkTSpace) | Zlib-style | header of `Melaphyre/vendor/MikkTSpace/mikktspace.h` |
| [fast_float](https://github.com/fastfloat/fast_float) | MIT, Apache-2.0 or BSL-1.0 (Melaphyre uses it under MIT) | `Melaphyre/vendor/fast_float/LICENSE-MIT` (and `LICENSE-APACHE`, `LICENSE-BOOST`) |
| [ENet](https://github.com/lsalzman/enet) | MIT | `Melaphyre/vendor/enet/LICENSE` |
| [xxHash](https://github.com/Cyan4973/xxHash) | BSD 2-Clause | `Melaphyre/vendor/xxhash/LICENSE` |
| [ufbx](https://github.com/ufbx/ufbx) | MIT or public domain (Unlicense); Melaphyre uses it under MIT | `Melaphyre/vendor/ufbx/LICENSE` |
| [Recast & Detour](https://github.com/recastnavigation/recastnavigation) (Recast, Detour, DetourCrowd) | Zlib | `Melaphyre/vendor/recastnavigation/License.txt` |
| [zstd](https://github.com/facebook/zstd) (lib/common, compress, decompress) | BSD 3-Clause (or GPLv2; Melaphyre uses it under BSD) | `Melaphyre/vendor/zstd/LICENSE` |
| [bc7enc_rdo](https://github.com/richgel999/bc7enc_rdo) (bc7enc, bc7decomp, rgbcx) | MIT or public domain (Unlicense); Melaphyre uses it under MIT | `Melaphyre/vendor/bc7enc_rdo/LICENSE` |
| [meshoptimizer](https://github.com/zeux/meshoptimizer) (simplifier, vertex cache optimizer) | MIT | `Melaphyre/vendor/meshoptimizer/LICENSE.md` |
| [IconFontCppHeaders](https://github.com/juliettef/IconFontCppHeaders) (editor only) | Zlib | `Melaphyre/vendor/IconFontCppHeaders/licence.txt` |

## Fonts and images

| Asset | Licence | Licence file |
|-------|---------|--------------|
| [Inter](https://github.com/rsms/inter) | SIL Open Font License 1.1 | `Melaphyre/Resources/Fonts/Inter/LICENSE.txt` |
| [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono) | SIL Open Font License 1.1 | `Melaphyre/Resources/Fonts/JetBrainsMono/OFL.txt` |
| [Font Awesome Free](https://github.com/FortAwesome/Font-Awesome) (solid icon font, editor only) | SIL Open Font License 1.1 (font) | `Melaphyre-Editor/Resources/Fonts/FontAwesome/LICENSE.txt` |
| [Poly Haven](https://polyhaven.com) HDRIs | CC0 1.0 (public domain) | `Melaphyre/Resources/HDRI/README.md`, `Projects/Prismfall/Assets/HDRI/Credits.txt`, `Projects/SuperJump/Assets/HDRI/Credits.txt` |

## Sample projects and test data

| Data | Licence | Credits |
|------|---------|---------|
| [Khronos glTF sample models](https://github.com/KhronosGroup/glTF-Sample-Assets) in `Melaphyre-Tests/Assets/glTF/` (tests only) | CC-BY 4.0 or CC0 1.0, per model | `Melaphyre-Tests/Assets/README.md` and each model's `LICENSE.md` |
| `Projects/FeatureTest/Assets/Models/Box.glb` (the Khronos `Box` model; FeatureTest exports contain it) | CC-BY 4.0, © 2017 Cesium | `Projects/FeatureTest/README.md` |
| `Projects/AnimationDemo/Assets/Models/UAL1_Standard.glb` and `UAL1_Standard_RM.glb` (Universal Animation Library [Standard] by Quaternius: a mannequin and 43 clips) | CC0 1.0 | `Projects/AnimationDemo/Assets/Models/Credits.txt` |

The other sounds, images and models of the sample projects and tests were generated for Melaphyre
and contain no third-party material.

## Linked from the system or an SDK (not vendored)

- **.NET hosting library** (`nethost`, from the .NET SDK's host pack, MIT, the .NET Foundation): linked
  into the executables when the build has C# plugin support.
- The **Vulkan loader** and, in development, the **Khronos validation layers** come from the system or
  the Vulkan SDK; **dxc** (DirectX Shader Compiler) only runs at build time. None of them is
  distributed with the engine.
