---
name: assets
description: Work with Melaphyre's asset system — importing files, .meta files and handles, text references, built-in assets, hot reload, and adding an importer for a new asset type or file format (including from another module such as Audio). Use whenever code loads, creates or imports assets, or a new file type must be supported.
---

# Assets

Design: `Docs/Design/Assets.md`. Contract: `Docs/Architecture.md` §4.7. Code: `Melaphyre/src/Melaphyre/Asset/`.
Tests: `Melaphyre-Tests/src/Asset/` (`python Scripts/test.py --filter "*glTF*"`, or
`Melaphyre-Tests --test-suite=Asset`).

## Loading assets

```cpp
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/StaticMesh.h"

Ref<StaticMesh> cube = AssetManager::GetAsset<StaticMesh>(BuiltinAssets::Cube);
Result<AssetHandle> handle = AssetManager::GetActive().ResolveReference("Assets/Models/Crate.glb#Mesh0");
if (handle)
	Ref<StaticMesh> crate = AssetManager::GetAsset<StaticMesh>(*handle); // nullptr if missing/failed (logged once)
```

- `GetAsset` imports on first use (synchronous, main thread) and caches. Failures are logged once and
  return `nullptr`; use the built-in defaults then (`Builtin/DefaultMaterial`, `Builtin/White`, ...).
- Keep handles, not `Ref`s, in components. Re-imports replace the object and bump
  `GetAssetVersion(handle)`; compare versions (or listen with `AddListener`) to rebuild derived data.
- Text references accepted everywhere a handle is read from YAML/JSON: `Builtin/Cube`,
  `Assets/Materials/Red.mat`, `Assets/Models/Helmet.glb#Mesh0` (key), `...#Animation:Walk_Loop`,
  `...#Skeleton:Armature`, `...#Material:Visor` (kind and
  name: `Mesh`, `Material`, `Texture`, `Skeleton`, `Animation`). Pass the manager as the resolver:
  `SceneLoadOptions options; options.Resolver = &AssetManager::GetActive();`.
- Run-time assets (material instances): `AssetManager::AddMemoryAsset(asset)` → a handle with bit 63
  set, never serialized. After editing a shared material in place call `MarkAssetModified(handle)`.

## Projects, .meta files and handles

- Every importable file under `Assets/` gets `<file>.meta` (handle, importer name/version, settings,
  sub-assets). Commit `.meta` files with their assets; never edit handles by hand.
- `EditorAssetManager::Scan()` runs when a project opens (`Engine::OpenProjectAssets()`): creates
  missing `.meta` files, repairs bad ones (`.meta.corrupt` keeps the unreadable original), gives
  copied files new handles (the older `.meta` keeps its handle), deletes orphan `.meta` files.
- Prefer the editor API for file operations (`CreateAsset`, `MoveAsset`, `DuplicateAsset`,
  `DeleteAsset`, `SetImportSettings`): they keep the registry consistent at once. Changes made
  outside the editor are picked up by the watcher within ~1 s (`Update()` every frame).
- Exported games read `AssetRegistry.yaml` (`EditorAssetManager::WriteRegistry`) through
  `RuntimeAssetManager`; `.meta` files are not needed there.
- Tests use `Tests::TestProject` (temporary project, seeded handles, no watcher thread) and call
  `PollFileChanges()` twice before `Update()` to simulate the watcher deterministically.

## Adding an importer

1. If the type is new, add it to `AssetType` (`AssetTypes.h/.cpp`) — a file format change: never
   renumber existing values; names are written to files.
2. The asset class: CPU data only, `class MyAsset : public Asset { public: MP_ASSET_TYPE(MyType) ... };`
   in the owning module (`Melaphyre/<Module>/`), never GPU handles.
3. The importer: derive from `AssetImporter` (`Asset/Importers/AssetImporter.h`):
   - `GetName()` (stable, written to `.meta`), `GetVersion()` (bump when output changes),
     `GetAssetType()`, `GetExtensions()` (lower-case with the dot).
   - `GetSettingsSchema()`: `ImportSettingInfo::MakeChoice/MakeInt/...`; read values with
     `context.Settings.GetString("LoadType", "Auto")` (already normalized against the schema).
   - `Import(ImportContext& context)`: read only `context.SourcePath` (and record any other file in
     `context.Dependencies`); report partial problems with `context.Warn(...)`/`Fail(...)`; return
     `Error(...)` without the file path (the manager adds it). No global state, no GPU, no asserts on
     file contents.
   - Files with sub-assets: `HasSubAssets()` + `UpdateSubAssets()` rebuilding `context.SubAssets`
     (keep handles of entries that still exist; `context.AllocateHandle()` for new ones).
4. Register it during `Engine::Initialize`, after `AssetImporterRegistry::RegisterBuiltinImporters()`
   and before the project's assets open (they open last):
   `AssetImporterRegistry::Register(CreateScope<AudioClipImporter>());`
5. Tests in `Melaphyre-Tests/src/<Module>/`: real files under `Melaphyre-Tests/Assets/` (add sources
   and licenses to its `README.md`), malformed input returns errors, `Tests::DirectImport` runs an
   importer without a manager.

- Importers that need a tool (surface shaders need dxc) cache their output under the project's
  `Library/` and check `ImportContext::AllowCompilation`: it is false in exported games, which read only
  the cache the export copied (`SurfaceShaderImporter`, the `materials` skill). A problem in the content
  (a compile error) is a diagnostic of an imported asset plus `context.Fail` messages, not a failed import;
  fail only when the file cannot be read.

## Import cache (`Library/ImportCache`)

Design: `Docs/Design/AssetPipeline.md` §2. Code: `Asset/Cache/` (`ImportPipeline`, `ImportArtifactCache`,
`ImportArtifact`, `AssetCodecs`).

- An importer opts in with `UsesImportCache()`; it must read **every** file through
  `context.ReadFile(path)` (or `ImportContext::ReadRecorded` + `context.RecordFile` for a document shared
  through the per-frame `ImportCache`), so the artifact knows each file's hash. A file read any other way
  is simply absent from the key: when it changes, the stale artifact still hits. A file the importer
  looks for and does not find goes through `context.RecordMissing(path)` (`ReadFile` does this for
  reads that fail), so the import is stale once the file appears.
- Every type it produces needs a codec in `AssetCodecs` (write all fields; read with `BinaryReader`,
  bound every count, range-check enums, validate the object). **Changing an encoding or what an importer
  produces?** Bump `ImportArtifactFormat::FormatVersion` (codecs), the importer's `GetVersion()` (one
  importer), or `ImportArtifactFormat::ImportCodeVersion` (code shared by importers); a vendored decoder
  or encoder update changes `ImportLibraries` in `ImportPipeline.cpp`.
- A hit replays the import's messages and dependencies, so tests behave the same with a warm cache. Tests
  get the cache by default (`TestProject::CreateManager`); turn it off with
  `EditorAssetManagerSpecification::UseImportCache = false` when a test must watch an importer run.
- Commands: `asset.cache` (artifacts, bytes, limit, hits/misses/rejected), `asset.clearCache`.

## Texture compression

`Docs/Design/AssetPipeline.md` §4; `Asset/Texture/TextureCompression.*` (vendored bc7enc_rdo, optimized in
Debug too). `Compression: Project | None | Fast | Normal | High` on textures (models: `TextureCompression`;
`Project`, the default, follows Project Settings ▸ Assets) makes
`ImageDecoding::CreateTexture` build CPU mips and store BC7/BC5/BC4 blocks (`MipLevels > 1`,
`GetMipData(level)`; `GetPixels()` is level 0). `ReadWrite` textures never compress. Code that reads
`Texture2D` pixels must check `IsBlockCompressedFormat(format)` (decode with `TextureCompression::Decompress`).

A setting that follows the project is resolved in `AssetImporter::ApplyDefaults` (called by
`MakeImportContext` for every import), never inside `Import`: cache keys must hold the value used.
Importers run directly (`DirectImport` in tests) see `Project` and treat it as `None`.

## Meshes: triangle budgets and generated LODs

`Docs/Design/AssetPipeline.md` §10; `Asset/Mesh/MeshSimplifier`, `Asset/Importers/ModelMeshSettings` (vendored
meshoptimizer). Models (glTF, FBX): `MaxTriangles` simplifies each mesh, `LODLevels`/`LODReduction` add
`Mesh<i>@LOD<n>` sub-assets, and placing the model makes LOD groups of them. Several files at once:

```json
asset.setImportSettings {"folder": "Assets/Models", "settings": {"MaxTriangles": 20000, "LODLevels": 2}}
```

## Background imports

Design: `Docs/Design/AssetPipeline.md` §3. Code: `Asset/AssetImportQueue.*`, the background part of
`AssetManager.cpp`.

- `GetAsset` is always synchronous. `RequestAsset` (the renderer, thumbnails) returns `nullptr` with state
  `Importing` while a worker imports the asset, when the manager has import threads (the windowed editor:
  `EngineSpecification::AssetImportThreads`); draw a placeholder and ask again next frame. Re-imports of
  loaded assets keep the old object until `Update()` swaps the new one in (in submission order).
- An importer runs on workers only with `SupportsBackgroundImport()`: no `context.Resolver`, no handle
  allocation, nothing global; check `context.IsCancelled()` between expensive steps.
- Tests: `manager->SetImportThreads(n)`, then `WaitForImports(timeout)`; never sleep. Exact renders use
  `AssetManagerBase::ScopedSynchronousImports` (`view.screenshot` does). Commands: `asset.importStatus`,
  `asset.waitForImports`.

## FBX

`Asset/Importers/FbxImporter.cpp` (vendored ufbx). The same sub-asset kinds as glTF; files are converted to
right-handed +Y-up metres by ufbx (`MODIFY_GEOMETRY`), `FlipFacing` turns them 180° about +Y. Skinned
vertices are in bind (model) space with `inverse(bind_to_world)` inverse bind matrices. Synthetic test files
come from `Melaphyre-Tests/Assets/Synthetic/generate.py` (`write_fbx`); the UAL character test (checked
against its glTF twin) runs when `MP_TEST_UAL_FBX` names `UAL1_Standard.fbx`, which is not in the repository.

## Gotchas

- cgltf 1.15's `cgltf_accessor_unpack_floats` reads sparse values with the base view's stride and
  does not clamp snorm values; always go through `GltfAccessors`.
- Never call stb_image's global setters (`stbi_set_flip_vertically_on_load` & co.): nothing is
  flipped anywhere (glTF UVs, stb_image and the GPU all start at the top-left).
- stb_truetype trusts its input: `FontValidator` mirrors every read stb_truetype 1.28 makes (tables,
  the cmap it selects, glyph outlines, kern, GPOS) and must be re-checked when stb_truetype is
  upgraded. CFF (`OTTO`) fonts are refused.
- Case-insensitive file systems (Windows, macOS) find `Wood.png.meta` for `wood.png`: compare files
  with `std::filesystem::equivalent`, register paths in their on-disk case (`FindOnDiskPath`).
- Generated test data comes from `Melaphyre-Tests/Assets/Synthetic/generate.py`; edit the script,
  re-run it, and commit both.
