# Test assets

Files the Asset tests (`Melaphyre-Tests/src/Asset/`) import. Keep this folder small: add a file only when a
test needs it, and record where it comes from below.

## `glTF/`: Khronos glTF sample models

Downloaded on 2026-12-05 from [KhronosGroup/glTF-Sample-Assets](https://github.com/KhronosGroup/glTF-Sample-Assets),
branch `main`, URL pattern
`https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/main/Models/<Model>/<File>`. Each model folder
keeps the model's `LICENSE.md` and `README.md` next to the files (attribution for CC-BY-4.0). The license is
the one `LICENSE.md` states for the model files; the metadata files themselves are CC-BY-4.0. Models whose
textures carry logos (BoxTextured, MultiUVTest) or with non-commercial terms (DamagedHelmet) are deliberately
not used (Docs/Design/Assets.md §18.4).

| Model | License (SPDX) | Attribution |
|-------|----------------|-------------|
| Box | CC-BY-4.0 | © 2017 Cesium |
| BoxInterleaved | CC-BY-4.0 | © 2017 Cesium |
| TriangleWithoutIndices | CC0-1.0 | Marco Hutter |
| SimpleSparseAccessor | CC-BY-4.0 | © 2017 Marco Hutter |
| MeshPrimitiveModes | CC0-1.0 | Marco Hutter |
| TextureCoordinateTest | CC0-1.0 | © 2017 AGI (Ed Mackey) |
| NormalTangentMirrorTest | CC-BY-4.0 | © 2018 AGI (Ed Mackey) |
| TextureTransformTest | CC0-1.0 | © 2018 Microsoft |
| EmissiveStrengthTest | CC-BY-4.0 | © 2022 AGI (Ed Mackey) |
| TextureSettingsTest | CC-BY-4.0 | © 2017 AGI (Ed Mackey) |
| NegativeScaleTest | CC-BY-4.0 | © 2023 AGI (Ed Mackey) |
| Unicode❤♻Test | CC0-1.0 | Viktor Kovács |

SHA-256 of every downloaded file:

| File | Bytes | SHA-256 |
|------|-------|---------|
| `Box/LICENSE.md` | 771 | `2759bbffe3b8aebe789958875a098045fe4039eb3e2291ef0fd09c65994bdddc` |
| `Box/README.md` | 898 | `ae63b4ad1c8136b881686e66faf930c9b9e71fa823a7a4b1738076ae06739c35` |
| `Box/glTF-Binary/Box.glb` | 1664 | `ed52f7192b8311d700ac0ce80644e3852cd01537e4d62241b9acba023da3d54e` |
| `BoxInterleaved/LICENSE.md` | 819 | `6dcf1154496aa50218f142330ba7b73db274e79d4d0a620e55414b605e156d33` |
| `BoxInterleaved/README.md` | 1049 | `6cedb2eff1d0249ba5bfc0ab1275189a8c1baa74e8bc7e4a99160cd112583edb` |
| `BoxInterleaved/glTF-Binary/BoxInterleaved.glb` | 1632 | `b2ae631f118f1d13f829cdf9d9dc0fe7cb582de20b8c51d17f81f77a1cbf290c` |
| `EmissiveStrengthTest/LICENSE.md` | 790 | `9c35d0375eb3052e456ecbd63f3725f2cfd194602ba2387e28213e74a83dedf6` |
| `EmissiveStrengthTest/README.md` | 2636 | `9bf3926c75ec145faec3afa3a9ca86cd726feed1f13255a6d01842fe054ca6ab` |
| `EmissiveStrengthTest/glTF-Binary/EmissiveStrengthTest.glb` | 10668 | `074898ec4c3636230faffe0cacac7403c3f6135db61f943da28ffaa88ca2a39f` |
| `MeshPrimitiveModes/LICENSE.md` | 782 | `4f963b97a9c02730f1b778417740e7b87946150a845c59d25b32412fd6328b94` |
| `MeshPrimitiveModes/README.md` | 1935 | `7d7fb2a1e729420f7ed20b50bfe9e4f298e75f286b1103866ee43638d568254a` |
| `MeshPrimitiveModes/glTF-Embedded/MeshPrimitiveModes.gltf` | 4374 | `9c6dd4c66dd5f4f15c052224b5c1446947ada7f935c521137520dbebbc7f2312` |
| `NegativeScaleTest/LICENSE.md` | 787 | `cd4ddad73c19a5d845bde25c9b054b15cd9d5304d9b50c5f78fe8eed2d290628` |
| `NegativeScaleTest/README.md` | 4035 | `8263f649b088541b821d58e7fe97eb5924440d831f8706bfc5b799ed443d286f` |
| `NegativeScaleTest/glTF-Binary/NegativeScaleTest.glb` | 62568 | `ea8c41fd0630f03adcf7a5c06bf86d7b850fa510b6f07cc51eb1fccc205a50f2` |
| `NormalTangentMirrorTest/LICENSE.md` | 794 | `048b704438cc7ece1920d7593931b6742bd8796ca97dd27a8a848e97e9d90eb5` |
| `NormalTangentMirrorTest/README.md` | 4436 | `f7a39616f1e33b7b743dbac044a1fff1eb262c8488a718b1a2b7873b381997d8` |
| `NormalTangentMirrorTest/glTF-Binary/NormalTangentMirrorTest.glb` | 1567084 | `31ce5f3c873fc55531a17ccacf001e3d1d482a508695aa826fa79cc196e0ce78` |
| `SimpleSparseAccessor/LICENSE.md` | 790 | `d15b68f4cc30de63630d357b8ca2a8acca7e67adb1304b1374f9b647d45773a1` |
| `SimpleSparseAccessor/README.md` | 1294 | `3281bb3b677f543b91db2bf66ed8cc303084041e921cd5f0a693d3d60e310a3c` |
| `SimpleSparseAccessor/glTF-Embedded/SimpleSparseAccessor.gltf` | 1683 | `895d36d90acbecad1f228047d008b854d5940261198bcc747c2833211eaf4987` |
| `TextureCoordinateTest/LICENSE.md` | 785 | `bf3b3f5a2c65a06c73cd5f89be8f99df78aeb9248d0f5759c99baeba72bc235f` |
| `TextureCoordinateTest/README.md` | 1611 | `32f006e23ae1aa9ec5917e1bcfa7169724e8ef4fff0b24d9e0a0efc7ac5574a8` |
| `TextureCoordinateTest/glTF-Binary/TextureCoordinateTest.glb` | 14232 | `fe75a63a0423c9a682bf46c3045b6328ae9c55abefc9a50adf3ec1d6dc6ea3b9` |
| `TextureCoordinateTest/glTF-Embedded/TextureCoordinateTest.gltf` | 25772 | `34a6f3559308a79df53c225a2b4ef84f4d086843fc4257e0cd99598c4afb7d00` |
| `TextureCoordinateTest/glTF/TextureCoordinateTemplate.png` | 7284 | `07728c817d1f3d0b86d1fcc4610ed5ae4cf5064cb7f245bb891e84fb95fe28c8` |
| `TextureCoordinateTest/glTF/TextureCoordinateTest.bin` | 648 | `428cf36c6431d3252568295ea9bd5301813c96bb9cdd0f141de7a40a5abc9858` |
| `TextureCoordinateTest/glTF/TextureCoordinateTest.gltf` | 15191 | `424f373518a4451c612d952290dc3aa217de8f17008c4030e378da0d582ab1da` |
| `TextureSettingsTest/LICENSE.md` | 789 | `40c4c4b0e904799d1ae45975ceb0c94c28956b5e444b72b3838ac7a75168dea7` |
| `TextureSettingsTest/README.md` | 2745 | `516bd161fe38421047a302ce48b9a955cf3494401e6ffa9e9f239f41185d30d7` |
| `TextureSettingsTest/glTF-Binary/TextureSettingsTest.glb` | 42840 | `44013a0602cbbdcaf703905ed47cc6b6fb49f067d7de0e1a0a568a5bbfa9d769` |
| `TextureTransformTest/LICENSE.md` | 784 | `93e698e0f4c7bca4f51e71a3b989acc488be5e069ed724074ae58947ced3ff83` |
| `TextureTransformTest/README.md` | 2353 | `1022ad635f6ead720586d36477a53843fcb4c3b8f543308b684ec21a83eb12b7` |
| `TextureTransformTest/glTF/Arrow.png` | 867 | `5df5b251fed0ac306cf859a30b59a4953d152483a4bed2b84e5bba1c667a1e64` |
| `TextureTransformTest/glTF/Correct.png` | 2457 | `3a14b12635ebbcee3ea427fbdb4d20da73e4740ec7a51683d700a2d6b4b7861a` |
| `TextureTransformTest/glTF/Error.png` | 2273 | `8d1032ef535a5c379bf78f9f565d3180ee3fc2d1cfef6892dee6e567728b619c` |
| `TextureTransformTest/glTF/NotSupported.png` | 3291 | `1fbdeca7e5c105d677a39578e4bab82b89c8aa9f406ee681ede05635ea0f8c74` |
| `TextureTransformTest/glTF/TextureTransformTest.bin` | 136 | `d0cdd23f2fa0996a0db99d4932fb9912a51a34e27c8bf832d072dc856ee9a7af` |
| `TextureTransformTest/glTF/TextureTransformTest.gltf` | 9179 | `c22c8c6c96c0ea4bcbb9b47ea245a093c5ef59acc5fd425effa4c00da4cdf164` |
| `TextureTransformTest/glTF/UV.png` | 12345 | `ac37ff52fe06a4c8c35ad4e1e7e8da039dfa8afc9b629d40a44ca8b8cfe9d03d` |
| `TriangleWithoutIndices/LICENSE.md` | 786 | `5ee0c6763c0aae952044bff22e16426a76eb5b3fbe77fb832df4517fff57e699` |
| `TriangleWithoutIndices/README.md` | 1427 | `9b214bef86948440f734c364cff992a46e0167f56b6e635e460267720c8e346c` |
| `TriangleWithoutIndices/glTF-Embedded/TriangleWithoutIndices.gltf` | 804 | `ee329910d99e32017cc8462eb880a42496b3c2ea56692e7b7ee613af331d631d` |
| `Unicode❤♻Test/LICENSE.md` | 779 | `972d69e29989fde24342849a15b1bccd3436efbbf32916e3fc178ca29e923848` |
| `Unicode❤♻Test/README.md` | 1178 | `d2739932386c709583155b9f9d3ed7d7f903d6c36dace088384d3aed2d62306a` |
| `Unicode❤♻Test/glTF/Unicode❤♻Binary.bin` | 152 | `6b85548532b3d27f75b17a830ea4ca82ffea93e33fc3911561809ebe0f2af922` |
| `Unicode❤♻Test/glTF/Unicode❤♻Test.gltf` | 2711 | `4b578d1e97bda3a356a9e722dbe0a9d3f9d033d79d35a54382055d5161ba3cf9` |
| `Unicode❤♻Test/glTF/Unicode❤♻Texture.png` | 4203 | `790e56d92356d9cf607e19ef864e9028d16d8b0806b1579cf1ce335be73becf6` |

## The Universal Animation Library FBX (not in the repository)

One FBX test (and the open-project benchmark) uses `UAL1_Standard.fbx`, the Unity FBX of
[Universal Animation Library [Standard]](https://quaternius.com) by Quaternius (a mannequin with 65 joints
and 43 animations, CC0 1.0). At 23.7 MB it is kept out of the repository: set `MP_TEST_UAL_FBX` to its path
to run that test, which compares it with the same character's glTF in `Projects/AnimationDemo`; without the
variable the test reports that it skipped. CI covers the importer with the generated files in
`Synthetic/FBX/`.

## `Synthetic/`: generated files

Written by [`Synthetic/generate.py`](Synthetic/generate.py) (standard library only, deterministic; run it
again after editing it and commit its output). They are Melaphyre's own test data:

- `Images/`: PNG files (8-bit RGBA, RGB, grey, grey + alpha, 16-bit RGB, a truncated file, a 64x64 gradient),
  TGA and BMP versions of one 2x2 picture, a Radiance HDR with an out-of-range pixel, a GIF and a text file
  named `.png` (both refused by the importer). JPEG files are written by the tests with `stb_image_write`.
- `glTF/`: small `.gltf` files with embedded buffers for accessor types, quantization, sparse accessors,
  topologies, two UV sets, image URI forms, node matrices, cameras and lights, material factors and
  extensions, a mesh with two material slots side by side, plus malformed files (invalid JSON, wrong GLB magic, truncated GLB, out-of-bounds accessors and
  indices, a node cycle, a huge element count, misaligned data, a missing buffer, an unsupported required
  extension) that must fail with an error and never crash.
- `FBX/`: ASCII FBX 7.4 files: a 2 x 4 x 6 m box authored Z-up in centimetres, a bar skinned to two
  bones with two takes (Bend, Lift), and malformed files (not FBX, a binary header with garbage, an ASCII
  file cut in half).

Fonts and HDRIs come from the engine's own `Melaphyre/Resources` (see `Melaphyre/vendor/README.md`).
