# Asset pipeline: import cache, background imports, texture compression, archives, FBX

Status: implemented on `feature/assetpipeline` (one commit per stage). Extends [Assets.md](Assets.md) (handles, `.meta` files,
importers, hot reload) and [Architecture §4.7](../Architecture.md#47-assets-melaphyreasset). Each stage
below is one commit with its tests; §8 lists the measurements and §9 the limits.

| Stage | What | Where |
|-------|------|-------|
| 1 | Import cache in `Library/ImportCache` | `Asset/Cache/` |
| 2 | Background imports on worker threads | `Asset/AssetImportQueue.*`, `EditorAssetManager` |
| 3 | BC7/BC5/BC4 texture compression at import | `Asset/Texture/`, vendored `bc7enc_rdo` |
| 4 | Packed archives (`.mpak`) and the virtual file system | `Core/PackageArchive.*`, `Core/VirtualFileSystem.*`, the exporter |
| 5 | FBX import | `Asset/Importers/FbxImporter.*`, vendored `ufbx` |

---

## 1. Principles

1. **An artifact is a pure function of its inputs.** Importers already are pure CPU functions
   (Assets.md §1). Everything they read is named in the cache key or recorded as a dependency, so a
   cache hit is indistinguishable from an import except in time: the same object, the same messages
   (replayed), the same dependencies (for hot reload).
2. **The cache is never trusted.** Every artifact is length-checked, checksummed and decoded by a
   bounds-checked reader whose results are validated like importer output. A bad artifact is deleted
   and the asset imported again; nothing is logged above a warning.
3. **Nothing changes for code that does not opt in.** `GetAsset` stays synchronous; background imports
   serve callers that ask with `RequestAsset`, and only where the manager has worker threads (the
   windowed editor). Tests, headless runs and games keep their deterministic, synchronous loads.
4. **Exports ship what the editor imported.** The exporter copies the cached artifacts (cooked data)
   into the game's archive, so a game never decodes a PNG or compresses a texture at run time.

---

## 2. Stage 1: the import cache (`Library/ImportCache`)

### 2.1 What is cached

Importers opt in with `AssetImporter::UsesImportCache()`; an artifact needs a codec for the asset type
(`AssetCodecs`). Cached: **Texture2D** (with its mips and compressed forms), **Sprite**, **StaticMesh**,
**Model**, **Skeleton**, **AnimationClip**, glTF/FBX **Material** sub-assets, **Font** (the SDF atlas
is the slowest import the engine has) and **EnvironmentMap**. Not cached, with reasons:

| Type | Why not |
|------|---------|
| Scene, Prefab, LuaScript, `.mat`, `.controller` | Text that parses in microseconds; they also resolve text references through the live registry, which is not a key input. |
| AudioClip | Decoding is the import; decoded PCM is ten times the source, and streamed clips read the source anyway. |
| PluginAssembly | A path, not data. |
| SurfaceShader | Its own cache (`Library/ShaderCache`, `Docs/Design/Materials.md` §4) keys on the engine's shader sources, dxc's arguments and the code, which this key does not name; compiling runs dxc (a process), so it stays off the import workers too. |

Imports that report an error (a part failed) are not cached: the failure may be transient (a file
locked by another program). Neither are imports that read one file twice with different contents, or
whose source changed between the key and the read (§2.2), nor results the artifact reader would refuse
(over its limits, §2.3): `ImportArtifactFormat::EncodeVerified` decodes what it is about to write, and
a result that does not read back is counted as `Uncacheable` and imported every time.

### 2.2 The key

The key is the XXH3-64 of a canonical **key text**; the artifact stores the whole text and a hit
requires it to match byte for byte, so a 64-bit collision can never return the wrong artifact.

```text
MelaphyreArtifact 3                      ImportArtifactFormat::FormatVersion (every codec's format)
ImportCode: 1                            ImportArtifactFormat::ImportCodeVersion (shared import code)
Libraries: stb 6b5799bae8a1, cgltf 1.15, ufbx 0.24.0, ...   vendored decoders and encoders
Platform: windows-x64                    MP_PLATFORM_* and MP_ARCH_*
Importer: Texture 2                      name and AssetImporter::GetVersion()
Asset: 7345981230984512 Texture2D        handle, type and sub-asset key ("" for the main asset)
Settings: {Usage: Color, ...}            normalized settings, flow YAML in schema order
SubAssets: Mesh0=55201...:StaticMesh,... importers with sub-assets only: objects embed these handles
Source: 182311 9f3c51d0a2e4b6c8          size and XXH3-64 of the source file's bytes
```

The handle is part of the key because imported objects embed handles (a model's nodes name its mesh
sub-assets, a glTF material its textures). A moved file keeps its handle and therefore its artifacts.

`ImportCode` and `Libraries` cover what the importers' own versions do not: code every importer shares
(`ImageDecoding`, `TextureCompression`, `MeshProcessing`, `GltfDocument`) and the vendored libraries
that decode and encode (`ImportLibraries` in `ImportPipeline.cpp`). Bump `ImportCodeVersion` when shared
import code changes what it produces; update `ImportLibraries` with every vendored update of those
libraries (AGENTS.md, Known gotchas).

**Dependencies** (a `.gltf` file's `.bin` buffers and images) are only known after an import. The
artifact lists each one as project path, size and XXH3-64; a lookup re-hashes them and misses when one
differs or is gone. Files an import **looked for and did not find** are dependencies too, marked
missing: a buffer a `.gltf` names, or an FBX texture's candidate paths searched before the one found.
The artifact is stale once such a file exists. When it appears under `Assets/`, the open editor's
watcher re-imports the dependents; a file elsewhere in the project (a texture searched in `../Textures`)
is not watched, so the next session's lookup notices it instead. A probe whose name an artifact cannot
hold (a backslash or colon in it) is not recorded at all, so one odd candidate never makes an import
uncacheable. FBX texture names are read with either separator (`Textures\Wood.png` works on Linux). A file an importer reads without recording it (`ImportContext::ReadFile` records) is simply
not in the key: a change to it is not noticed, so importers must not do that.

The **source guard**: an import's own reads record the hash of the bytes it got. A result is stored only
when its source record matches the size and hash the key was made from, and when no file was read twice
with different contents (`ImportContext::InconsistentReads`); `Run` and `Cook` share this check
(`CheckStorable`), so an export cannot store a result that pairs an old hash with new content.

**Hashes** are XXH3-64 (vendored xxHash 0.8.4): ~30 GB/s against FNV-1a's ~1 GB/s, which matters
because every lookup hashes the source. Hashes are memoized per (path, size, modification time) until
the end of the frame (`Update()`) and dropped when the watcher reports changes, so the 40 sub-assets of
one model hash the file once, and a file rewritten within one timestamp tick is never mistaken for the
old one across frames.

### 2.3 The artifact file

`Library/ImportCache/<first two hex digits>/<16 hex digits>.mpa` (256 fan-out folders keep directories
small).

| Offset | Size | Field |
|--------|------|-------|
| 0 | 8 | magic `MPARTIFC` |
| 8 | 4 | container version (1), little-endian |
| 12 | 4 | reserved (0) |
| 16 | 8 | body size N |
| 24 | N | body |
| 24+N | 8 | XXH3-64 of the body |
| 32+N | 8 | end marker `MPARTEND` |

The file size must be exactly 40 + N, so a file cut short anywhere fails before parsing. The body is:
key text, asset type, dependencies, import messages, then the codec's payload; the reader must end
exactly at the body's end. All integers are little-endian and fixed-size; floats are IEEE-754 bit
patterns (artifacts are machine-local, but the format is portable so exports can carry them, §5.4).

**Reading untrusted bytes** (`BinaryReader`): every read checks the remaining size; every count is
checked against the bytes left (a count of N elements of size S needs N·S bytes) before anything is
allocated; enums are range-checked; strings are bounded (the key text by 16 MiB, paths by 1024 bytes as
in the importers, other strings by 64 KiB), dependency and message counts by 65,536; dependency paths
must be relative project paths (no `..`, root, drive or backslash); decoded objects are validated
(`MeshData::Validate`, texture sizes against their format and mips, finite model node transforms with
unit rotations, finite joint transforms and inverse bind matrices, skeleton parents, animation key
times). Any failure → the artifact is deleted, `Rejected` is counted, and the asset is imported. The
writer applies the same limits (`EncodeVerified`), so nothing it stores is refused on the next read.

**Writing**: a temporary file `<name>.<random>.tmp` beside the target, then a rename. There is no
`fsync`: a torn write after a crash is caught by the length and checksum. Write failures are warnings
(the import itself succeeded).

### 2.4 Size management

- `EditorAssetManagerSpecification::ImportCacheMaxBytes` (default 4 GiB; there is no editor preference
  for it yet). When a project opens, and after writes push the total over the limit, the
  least recently used artifacts are deleted until the total is under 80 % of it. Recency is the file's
  modification time; a hit refreshes it.
- Stale temporary files (older than an hour) are removed by the same pass.
- `asset.cache` reports the folder, artifact count, bytes and this session's hits, misses, writes,
  rejections and uncacheable results; `asset.clearCache` deletes every artifact (the next loads import
  again).
- Deleting `Library/` is always safe.

### 2.5 Where it runs

`AssetManagerBase::ImportAssetObject` → `ImportPipeline::Run`: build the key, look up, import on a miss,
store. The editor manager owns an `ImportArtifactCache`; the runtime manager reads cooked artifacts
from the game's archive by handle instead (§5.4). `EditorAssetManagerSpecification::UseImportCache`
turns it off (tests of importers that must run).

---

## 3. Stage 2: background imports

### 3.1 Threads

| Work | Thread |
|------|--------|
| Registry, `.meta` files, scans, file-change processing, events, swaps of imported objects | main |
| Imports of jobs (`Importer::Import`, cache lookups and writes) | `AssetImportQueue` workers |
| File polling | the watcher's thread (unchanged) |
| GPU uploads | main (renderer) |

A job is self-contained: a copy of the record (path, settings, sub-asset table), the handles to import,
the importer pointer (importers are stateless and registered before projects open), its own scratch
`ImportCache`, and a cancellation flag. It has no resolver, no handle generator and no access to the
registry, so only importers that declare `SupportsBackgroundImport()` (texture, glTF, FBX, font,
environment map) run on workers; the rest import synchronously.

### 3.2 Queue, ordering, cancellation

- Workers: `AssetManagerBase::SetImportThreads` (0 = none, the default; a change joins the workers, first
  imports in flight return to `Unloaded`, re-imports of loaded assets are asked for again on the new
  workers or run at once without any); the windowed editor sets
  `EngineSpecification::AssetImportThreads = clamp(hardware threads / 2, 1, 4)`. The worker queue holds at most 64 jobs; more requests wait in a
  main-thread backlog and are submitted as slots free, so the main thread never blocks on submission.
- One job per file and frame: requests for several assets of one file in a frame are merged, so a
  model's sub-assets parse the file once.
- Results are applied on the main thread in `Update()` **in submission order**: a finished job waits
  for every earlier job. The swaps and `AssetEvent`s are therefore in the same order on every run;
  only the frame in which they happen depends on timing (and `asset.waitForImports` removes that).
- A file that changes again while its job runs cancels the job (its flag is set, importers check it
  between steps through `ImportContext::IsCancelled()`, its result is discarded) and queues a new one.
  Closing the project cancels every job and joins the workers before the registry is destroyed.
- Data shared with workers: the job queue and the results (one mutex, one condition variable), the
  artifact cache's statistics (atomics) and its folder (unique temporary names, atomic renames).
  Workers never touch the registry, the loaded-asset table or listeners.

### 3.3 Placeholders and swaps

- `RequestAsset(handle)` returns the loaded object, or queues the import and returns `nullptr` with the
  state `Importing`. The renderer asks this way for textures, meshes and materials and draws
  placeholders meanwhile: textures bind their slot's default (white, flat normal), materials the
  default material, meshes are skipped. When the object arrives its version bumps and the renderer
  rebuilds, as for a hot reload.
- A re-import (file changed, `asset.reimport`, import settings) of a loaded asset keeps the previous
  object usable until the new one is swapped in; a failed re-import keeps it for good (as before).
- `GetAsset` stays synchronous: it imports at once, also for an asset whose first import is queued or
  running; the request is dropped and the worker's result, when it arrives, is ignored.
- Renders that must be exact (`view.screenshot`) use `ScopedSynchronousImports`: it waits for imports in
  flight and makes `RequestAsset` behave like `GetAsset`. Material thumbnails, which are kept until the
  material changes, are retried later while the material or one of its textures imports.
- Requests keep the order of their first call (an insertion-ordered list, not a map keyed by handle), so
  the jobs, and the swaps, follow the order in which assets were asked for.
- `Engine::Shutdown` sets the active manager's import threads to 0 before the importers are unregistered.

### 3.4 Commands and UI

- `asset.importStatus`: threads, requested, queued, running, finished, completed and failed counts and
  the files in progress (`asset.cache` has the cache's statistics). `asset.info` reports the state
  `Importing` while an asset's first import is in flight. `asset.waitForImports {"timeout": seconds}`
  pumps results until nothing is queued or
  running (bounded; returns `timedOut`). Agents call it after changing files or settings and before
  reading state that depends on imports.
- The status bar shows a progress indicator (`Importing 3/12 ...`) while jobs run.

---

## 4. Stage 3: BC7/BC5/BC4 texture compression

### 4.1 Encoder

**bc7enc_rdo** (Rich Geldreich; MIT or public domain): `bc7enc` (BC7 modes 1, 5, 6, 7 with perceptual
and uber levels) and `rgbcx` (BC1–BC5; BC4/BC5 with a high-quality endpoint search), plus `bc7decomp`
and `rgbcx`'s unpackers for the CPU fallback and tests. Chosen over ConvectionKernels and Compressonator
for its quality per second at every level, one-file integration, a licence with no attribution
burden on games, and wide use (Basis Universal's author). The RDO parts are not vendored.

The encoder is compiled with optimizations in every configuration (its own vendor target): a Debug
encoder is 20–50 times slower, which would make Debug imports and the test suites crawl.

### 4.2 Settings and formats

`Compression: Project | None | Fast | Normal | High` on textures, and `TextureCompression` with the same
values on glTF and FBX models (for their textures). **Default `Project`**: what the project's
`Assets.TextureCompression` says (Project Settings ▸ Assets, the `.mproj` file), with two exceptions that
stay uncompressed, textures with the `Point` filter (pixel art would blur) and `ReadWrite` textures (scripts
read their pixels; they are never compressed). A project that says nothing compresses nothing, so projects
made before the setting keep their exact look; the editor's new projects say `Fast`, which costs a quarter
of `Normal`'s time for a third of a decibel (§8.2). `Assets.MaxTextureSize` caps every texture's own
maximum size.

`ImportDefaults` (`Asset/Importers/ImportDefaults`) holds both. `AssetManagerBase::MakeImportContext` applies
them to a copy of the record's settings (`AssetImporter::ApplyDefaults`), so cache keys and cooked artifacts name
the values really used, and the `.meta` files keep saying `Project`. Changing the project's setting imports
the loaded textures it affects again. An exported game applies the same settings from its project file, or its
cooked artifacts would look stale.

| Usage | Source | Format |
|-------|--------|--------|
| Color | any | `BC7_SRGB` |
| Linear | a model's occlusion map used in no other slot | `BC4_UNORM` |
| Linear | otherwise (grey sources too) | `BC7_UNORM` |
| Normal | any | `BC5_UNORM` (X, Y; the shader rebuilds Z) |

BC4 keeps only red: it is chosen only where every reader samples `.r`, which today means the occlusion
maps of glTF and FBX models whose texture is used in no other slot (`TextureImportOptions::RedChannelOnly`).
A grey texture asset of its own may be read in any channel (a surface shader, a script, a UI image), so
it gets BC7. The CPU decode of BC4 returns (R, 0, 0, 1), as the GPU samples it.

16-bit sources are reduced to 8 bits before encoding. Quality levels map to bc7enc's uber levels and
partition counts (Fast: uber 0, 16 partitions; Normal: uber 2, 64; High: uber 4, 64; perceptual channel
weights for sRGB colour, equal weights otherwise) and rgbcx's BC4/BC5 endpoint search radius (1, 3, 5).
A texture's blocks are encoded on the thread that imports it (an import worker in the editor); the
encoder checks the job's cancellation flag between block rows.

The normal-map change is `UnpackNormalMap` in `Include/Surface.hlsli` (every surface, engine and user,
goes through it): it takes X and Y from the map and rebuilds `Z = sqrt(1 - X² - Y²)`, so BC5 maps (which
sample B as 0) and RGB maps shade alike; for unit-length RGB maps the result is the same as before. glTF and FBX normal maps get `Usage: Normal` (and BC5) when the
texture is used as a normal map and in no other linear slot.

### 4.3 Mips

Compressed textures carry their whole mip chain, made on the CPU before encoding
(`TextureCompression::BuildMipChain`): 2×2
box filter in linear light for colour (sRGB decoded, alpha straight), plain for linear data,
renormalized vectors for normal maps; odd sizes repeat the last row/column, as the GPU generator did.
Blocks are 4×4: levels smaller than a block are padded by repeating edge pixels. Uncompressed textures
keep GPU mip generation (fast, and their look is unchanged).

`Texture2D` holds every stored level in one buffer (`GetMipData(level)`), and `TextureSpecification`
gains `MipLevels` (stored levels).

### 4.4 Upload

`RenderResourceCache` uploads the blocks when `queryFormatSupport` reports `Texture` for the format
(desktop Vulkan has `textureCompressionBC`; MoltenVK on Apple Silicon too). Otherwise it decodes each
level to RGBA8 on the CPU (one warning per texture) and uploads that. Levels larger than the device's
limit are skipped instead of downsampled. Tests force the CPU branch with
`RenderResourceCache::SetForceCpuBlockDecode` and compare it with the GPU's blocks.

---

## 5. Stage 4: packed archives and the virtual file system

### 5.1 Layout of an export

```text
<Out>/<Game>[.exe], shared libraries, Resources/, DotNet/   (unchanged)
<Out>/Game/<Game>.mproj                                     project file (read before assets)
<Out>/Game/Assets.mpak                                      every asset, the registry, cooked artifacts,
                                                            compiled surface shaders (Library/ShaderCache)
<Out>/Game/Library/Plugins/<Name>/...                       C# plugins (the .NET loader needs files)
```

`Assets.mpak` holds `AssetRegistry.yaml`, every file of `Assets/` that a game may read (without
`.meta` files), `Cooked/<handle>.mpa` artifacts and `Library/ShaderCache/<handle>.mpshader` (compiled
surface shaders, `Docs/Design/Materials.md` §8; the archive is mounted at the game folder, so that path
is where the importer looks). What only people who write games use stays behind: the editor's resources, the
Lua annotations, the `.md` notes, and (Dist) the plugins' debug symbols. The export reports what each file of
`Assets/` takes in the archive (`ExportReport::Assets`, `build.export`'s `assets`). Sources whose every asset is cooked (textures,
models, fonts, environment maps) are left out; scenes, scripts, materials, audio and unknown files
are kept.

### 5.2 Archive format (`.mpak`, version 1)

| Part | Content |
|------|---------|
| Header (32 bytes) | magic `MPAK\r\n\x1a\n`, version u32, flags u32, TOC offset u64, TOC size u64 |
| Data | entry bodies, each 16-byte aligned |
| TOC | entry count u32; per entry: path (u16 length + UTF-8), offset u64, stored size u64, size u64, compression u8, XXH3-64 of the uncompressed bytes |
| Footer (24 bytes) | XXH3-64 of the TOC, total file size u64, end marker `MPAKEND\0` |

Paths are relative, `/`-separated, unique, without `.`/`..` segments, backslashes, colons or a leading
`/`. Entries are sorted by path (binary search). Compression per entry: `None` or `Zstd` (level 9 at
export: about 50 MB/s to compress and 1.5 GB/s to decompress per core; higher levels gain little on game
data and slow exports down). Already-compressed formats (PNG, JPEG, Ogg, MP3, FLAC, GLB, ZIP) are stored
without trying; everything else, cooked artifacts included, is compressed and kept compressed only when
that saves at least 5 % (the blocks of compressed textures barely shrink, so their artifacts usually end
up stored).

**zstd** (Meta; BSD) is the compressor: decompression at ~1.5 GB/s per core, ratios near LZMA at high
levels, a stable frame format with the content size in the header, and the standard choice for game
packages. Only `lib/common`, `lib/compress` and `lib/decompress` are vendored.

**Untrusted input**: the reader checks the footer's size against the file size, the TOC's checksum,
every entry's range inside the data area (no overlap with the header or TOC), lengths and counts
against the bytes present, paths as above, each decompressed size against the entry's size (and
`ZSTD_getFrameContentSize`), and every entry's checksum when it is read whole. Entries larger than 2 GiB
are refused, and a compressed entry may declare at most 32,768 bytes per stored byte
(`MaxCompressionRatio`: a zstd block holds at most 128 KiB and its smallest form takes 4 bytes, so real
frames stay below it), which bounds what a damaged entry makes a reader allocate. A failure is an
error naming the archive and entry; the game then fails to load that asset (or to start, for a broken
TOC), never crashes. Fuzz-style tests flip and truncate every part.

**What a stream verifies**: `PackageArchive::Read` (whole entries: `VirtualFileSystem::ReadBinary` and
`ReadText`, every importer, the registry, scenes, scripts) checks the size and the checksum.
`VirtualFileSystem::Open` of a compressed entry reads it whole the same way. `Open` of a stored entry
(miniaudio streaming Ogg/MP3/FLAC) checks only the entry's range, which the TOC's checksum covers:
its bytes are read in place without a checksum, like a loose file, and the decoder treats them as
untrusted input. Hashing them would mean reading a whole streamed song before playing it.

### 5.3 The virtual file system

`VirtualFileSystem` (Core) mounts archives at a directory: a read of `<root>/<entry>` is served from
the archive, anything else from disk. `Engine::OpenProjectAssets` mounts `<project>/Assets.mpak` when it
exists (the runtime finds the game by it) and the asset mode becomes Runtime when the registry is found
through the mounts. Every reader of game data goes through it: importers
(`ImportContext::ReadFile`), the asset registry, scenes, prefabs, materials, animator controllers,
Lua scripts and audio (miniaudio's VFS callbacks read stored entries in place, so streaming works;
compressed entries are inflated to memory; loose files stream from disk). Mounts are guarded by a shared
mutex (workers and miniaudio's threads read through it). The editor mounts nothing: loose files.

### 5.4 Cooked artifacts in games

The runtime manager looks up `Cooked/<handle>.mpa` before importing; the artifact's key text must start
with the identity the game computes from its registry (format version, platform, importer and version,
handle, type, normalized settings, sub-asset table: the export and the game have the same build
identity), and the checksum must hold. A stale or damaged artifact is a warning and the shipped source is
imported instead. The exporter fills `Cooked/` through `EditorAssetManager::CookAsset` (the import cache,
importing what is missing); a file whose every asset cooked ships without its source, any cook failure
keeps the source in the archive (the failure is logged at info level).

Sizes and read times: §8.3.

---

## 6. Stage 5: FBX import (ufbx)

**ufbx** (Samuli Raivio; MIT or public domain; one `.c` and one `.h`): binary and ASCII FBX 6100–7700,
safe by design (fuzzed, every allocation bounded by options), with built-in unit and axis conversion,
skin deformers, and animation baking. Assimp would add a large dependency tree (20+ formats we do not
need, a C++ exception-based API and its own scene graph) for no gain on FBX.

- Settings: `ImportScale`, `FlipFacing`, `ImportMaterials`, `ImportSkins`, `ImportAnimations`,
  `RootMotionNode`, `AnimationSampleRate` (30), `TextureMaxSize`, `TextureAnisotropy`,
  `TextureCompression`.
- Conventions: `target_axes = right-handed, +Y up, +Z front` and `target_unit_meters = 1` with
  `space_conversion = MODIFY_GEOMETRY`, so meshes, skeletons and clips arrive in the engine's (glTF's)
  frame whatever the file's axes and units (Maya cm, Blender m, 3ds Max Z-up). ufbx keeps part of an
  axis conversion in top-level node transforms, which the model's nodes carry. The file's declared front
  is not always where its characters face: `FlipFacing` turns the frame 180° about +Y (the target axes
  become -X, +Y, -Z). The Universal Animation Library's Unity FBX needs it to match its glTF twin.
- Sub-assets: `Mesh<i>`, `Material<i>`, `Texture<i>` (textures materials use), `Skeleton<i>` (one per skin
  deformer), `Animation<i>` (one per take). Handles stay with their keys across re-imports (FBX files keep
  their objects' order; unlike glTF there is no matching by name).
- Meshes: polygons triangulated by ufbx, one submesh per material part, corners welded by position,
  normal, UV and colour indices, MikkTSpace tangents per submesh, V flipped (FBX UVs start at the
  bottom). Unskinned vertices move into their node's space (`geometry_to_node`); skinned ones into the
  model's space at bind time (the cluster's `geometry_to_world`), and each joint's inverse bind matrix is
  `inverse(bind_to_world)`, as glTF defines them. Skinned meshes keep their four strongest influences,
  renormalized; one skin per mesh.
- Materials: ufbx's PBR view of the material (it maps Phong/Lambert and the PBR extensions of Maya, 3ds
  Max and Blender): base colour and factor (sRGB, like the engine's material colours), opacity (Blend
  below 1), metalness, roughness, emission; base colour, normal, emission and occlusion maps. Separate
  roughness and metalness maps are not packed into the engine's combined map (an info message says so).
  Textures: embedded content, else the relative or plain file name next to the model, inside the project
  only (`load_external_files` stays off: ufbx itself opens no file).
- Animations: every take is baked (ufbx `ufbx_bake_anim`) into linear T/R/S keys per node at
  `AnimationSampleRate`, which the existing `AnimationClip` and Animator play unchanged.
- Limits on top of ufbx's: file size (512 MiB), ufbx memory (2 GiB of results and 1 GiB of scratch for
  loading, 256 MiB of each per baked clip), nodes (1 M, 1024 levels), vertices (16 M), indices (64 M),
  joints (65536) — the glTF importer's budgets for geometry — and 4 M keys per clip (baked keys are
  doubles, up to 48 bytes each: 4 M fit the bake's 256 MiB, so a longer clip is refused by the key count,
  not by ufbx running out of memory). The memory caps come from the UAL character (23.7 MB): 64 MiB of
  results and 8 MiB of scratch to load (2.8 and 0.34 times the file), about 1 MiB per baked clip; the
  load caps allow 4 and 2 times the largest file accepted. Values outside float's range are refused like
  infinities (converting them would be undefined behaviour). ufbx is optimized in Debug too (its own
  vendor directory).
- Tested with generated ASCII FBX files (a Z-up centimetre box, a skinned bar with two takes, malformed
  files) and, when `MP_TEST_UAL_FBX` names it (the 23.7 MB file is not in the repository), the Universal
  Animation Library character (CC0): its 65 joints stand within 2 cm of the
  same character's glTF joints, the mesh is 1.83 m tall, 43 takes bake, and the instantiated model binds
  its skinned renderer to the bone entities under an Animator.

---

## 7. Tests

| Area | Tests |
|------|-------|
| Cache | key changes with every input; hits after a reopen; replays messages and dependencies; truncated, flipped, garbage, wrong-key and wrong-type artifacts rejected and rebuilt; size trim; clear |
| Codecs | round trip of every type; random byte flips never crash and are rejected |
| Background | jobs finish in submission order; cancellation on change and on close; placeholders then swap; `waitForImports`; failure keeps the old object; no worker touches the registry (ThreadSanitizer-style by design, ASan run) |
| Compression | encode/decode PSNR per format and quality; mips; sRGB; padding of tiny levels; settings; GPU render of compressed against uncompressed within a tolerance |
| Archives | write/read round trip; every malformed variant; VFS fallthrough; export layout; `--verify-report` passes on the FeatureTest export |
| FBX | synthetic ASCII FBX (mesh, axes and units, materials, skin, animation); malformed files; one UAL character importing and animating with the Animator |

## 8. Measurements

Release build, Windows 11, desktop CPU, NVMe SSD; files in the OS cache (each figure is the second of
two runs). Reproduce with `Melaphyre-Tests --no-skip --test-case="Import cache: open-project benchmark"`.

### 8.1 Opening a project (stage 1)

"Open" = `EditorAssetManager` construction, `Scan()` and a `GetAsset` of every registered asset (what a
first frame that shows everything costs).

| Project | Assets | No cache | Cold cache (filling) | Warm cache | Artifacts |
|---------|--------|----------|----------------------|------------|-----------|
| `AnimationDemo` (two 7.6 MB GLB characters, 86 clips) | 116 | 0.10–0.13 s | 0.40–0.43 s | 0.13–0.17 s (0.6–1.0×) | 97, 19.7 MiB |
| `Prismfall` + `UIDemo` + Inter and JetBrains Mono fonts (PNG, HDR, SDF fonts) | 53 | 0.300 s | 0.321 s | 0.049 s (6.1×) | 10, 8.6 MiB |
| The Universal Animation Library FBX (23.8 MB: a mesh, 65 joints, 43 takes baked at 30 Hz) | 48 | 0.251 s | 0.410 s | 0.067 s (3.7×) | 48, 9.7 MiB |

(Two runs each; the GLB row varies most because its work is mostly file reading.)

The cache pays where an import decodes or computes: PNG and HDR decoding and SDF font atlases here, and
BC7 compression and FBX parsing and baking (§8.2, §8.4) far more. glTF binary buffers already load at
memory speed, so a GLB's meshes and clips gain nothing; they are cached anyway because exports ship
artifacts (§5.4) and their cold write is a one-time cost.

### 8.2 Texture compression (stage 3)

Single thread, the whole mip chain; PSNR of level 0 against the source (colour: RGB; normals: X, Y).
`Melaphyre-Tests --no-skip --test-case="TextureCompression: quality and speed benchmark"`.

| Texture | Format | Quality | PSNR | Encode | Size with mips (RGBA8) |
|---------|--------|---------|------|--------|------------------------|
| 1280×720 game screenshot | BC7 sRGB | Fast | 51.45 dB | 0.29 s | 1.17 MiB (4.69 MiB) |
| | | Normal | 51.77 dB | 1.07 s | |
| | | High | 51.86 dB | 1.50 s | |
| 1024×1024 normal map (smooth bumps) | BC5 | Fast | 63.97 dB | 0.17 s | 1.33 MiB (5.33 MiB) |
| | | Normal | 63.97 dB | 0.72 s | |
| | | High | 63.97 dB | 1.62 s | |

Every block format is a quarter of RGBA8 (BC4 an eighth): GPU memory and upload bandwidth fall by 4×.
In Debug the encoder runs at the same speed (its target is optimized). The GPU tests render the same
quad with a BC7 emissive map and with its source, and a lit quad with a BC5 normal map and with its
source: the mean difference is under 1 % and no channel differs by more than 10 %.

### 8.3 Archives (stage 4)

Packed like an export (cooked artifacts, the other files, zstd level 9), then opened and every entry read
and checked. `Melaphyre-Tests --no-skip --test-case="Cooked assets: archive size and read benchmark"`.

| Project | Loose `Assets/` | `Assets.mpak` | Entries (cooked) | Unpacked | Open + read all |
|---------|-----------------|---------------|------------------|----------|-----------------|
| `AnimationDemo` | 14.68 MiB | 5.78 MiB | 117 (97) | 19.83 MiB | 0.035 s |
| `Prismfall` | 1.97 MiB | 1.55 MiB | 38 (1) | 4.43 MiB | 0.016 s |
| `FeatureTest` | 0.16 MiB | 0.06 MiB | 46 (13) | 0.17 MiB | 0.009 s |

The GLB sources of `AnimationDemo` are replaced by their cooked meshes, skeletons and clips, which zstd
packs to 40 % of the sources; a game then decodes no glTF, PNG or HDR at all.

### 8.4 FBX (stage 5)

The Universal Animation Library FBX parses, converts and bakes all 43 takes in 0.25 s (Release, the last
row of §8.1) and loads from the cache in 0.07 s; in Debug the unit test that imports its model, mesh,
skeleton and one take, and its glTF twin for comparison, takes about 1 s.

## 9. Limits and known gaps

Listed in `Docs/Roadmap.md` *Known gaps* when they remain open.

## 10. Reducing meshes (meshoptimizer)

Generated and scanned models often arrive with hundreds of thousands of triangles. Three settings of glTF
and FBX models reduce them at import, so nobody needs a modelling tool for it:

| Setting | Default | Meaning |
|---------|---------|---------|
| `MaxTriangles` | 0 (no limit) | A mesh with more triangles is simplified to about this many |
| `LODLevels` | 0 | Simplified versions generated of each mesh, up to 7 |
| `LODReduction` | 0.5 | The part of the triangles each of those levels keeps of the level before it |

`MeshSimplifier` (`Asset/Mesh`) runs **meshoptimizer**'s simplifier (MIT; `simplifier.cpp` and two helpers of
release 1.3, compiled with optimizations in every configuration) over each submesh, with normals, UVs and colours
in the error metric; every submesh gives up the same share. Vertices are only removed, never moved, so skin
weights, tangents and UVs stay valid and skinned meshes work as they are. When seams keep the result more than
a tenth above its target, a second run may collapse triangles across them; what stays above after that is
reported as a warning. The triangle count decides, not an error limit.

Levels are sub-assets: `Mesh<i>@LOD<n>`, named `<name>_LOD<n>`, next to `Mesh<i>`, which keeps its key and
handle, so turning levels on breaks no reference; a reference to the file where a mesh is expected still means
its only mesh. Placing a model gives each node whose mesh has levels one child per level (`<name>_LOD0`, ...) with
the node's renderer, and so a LOD group (`Instancing.md` §5; children named that way have always made one).
Nodes that already name levels of their own keep those. Instances placed before the setting changed stay as
they are.
