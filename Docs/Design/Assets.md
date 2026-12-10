# Assets: design

Status: design input for Phase 2 (Subsystems I). Implements [Architecture §4.7](../Architecture.md#47-assets-melaphyreasset)
and the asset parts of §5. Companion document: [SceneRenderer.md](SceneRenderer.md) (GPU side of every
asset type: uploads, mip generation, IBL, binding).

Everything below is written against the vendored library versions in `Melaphyre/vendor/`:
cgltf **v1.15**, stb_image **v2.34**, stb_truetype **v1.28**, stb_rect_pack **v1.02**,
stb_image_write **v1.19**, MikkTSpace (`3e895b49d05e`), miniaudio **0.11.26** (+ stb_vorbis v1.22),
yaml-cpp **0.9.0**, glm **1.0.3**.

Verification legend used throughout:

| Tag | Meaning |
|-----|---------|
| **[V]** | Verified by reading the vendored source (file and line given). |
| **[T]** | Verified with a throwaway program on 2026-12-04 (MSVC 14.52, `/O2`), built under `build/research/` and deleted afterwards. |
| **[S]** | Taken from the glTF 2.0 specification or a Khronos extension README (raw.githubusercontent.com, KhronosGroup/glTF `main`). |
| **[U]** | Not verified; an assumption or a value from literature. Verify while implementing. |

Normative words: **must**, **should**, **may**.

---

## 1. Goals and non-goals

Goals

1. Unity-like asset workflow: every file under `Assets/` has a `.meta` sidecar holding a stable
   handle and import settings; references survive renames and moves.
2. Importers are **pure CPU functions** (no GPU, no global state): they run in headless unit tests
   and can later run on worker threads without changes.
3. Bad input never crashes: malformed glTF, truncated images, missing files and unsupported
   features produce logged errors with the file, the object (mesh, material, image index) and the
   reason, and the asset falls back to "missing" (renderer uses defaults).
4. Deterministic: the same source bytes and settings produce the same CPU data on every run on a
   given compiler. Cross-compiler results agree within documented tolerances (§17.4).
5. Text formats (YAML), stable key order, diff-friendly; atomic writes.

Non-goals for 1.0 (each needs a `Docs/Roadmap.md` *Known gaps* entry if referenced by code):
morph targets, KTX2/BasisU, WebP, Draco, meshopt decoding, EXR, CFF-outline
fonts (§12.2). glTF skins and animations: [`Animation.md`](Animation.md) §3. The import cache,
background imports, texture compression, archives and FBX came later: [`AssetPipeline.md`](AssetPipeline.md).

---

## 2. Layering and file layout

The module map puts `Asset` *above* `Scene` and `Reflection`. But the reflection `Value` type
(Architecture §4.4) and component fields (`Mesh: Asset<StaticMesh>`) need the asset identity types,
and `Scene::Instantiate(prefab, …)` needs the prefab type. A lower module must not include a higher
one, so the identity types and the abstract base move down:

| Type | Lives in | Why |
|------|----------|-----|
| `AssetHandle`, `AssetType`, `AssetTypeToString/FromString` | `Melaphyre/Core/AssetHandle.h` | used by Reflection `Value`, components, Lua/C# |
| `Asset` (abstract base: handle, type, flags) | `Melaphyre/Core/Asset.h` | `Prefab` derives from it inside `Scene` |
| `Prefab` (serialized entity subtree) | `Melaphyre/Scene/Prefab.h` | `Scene::Instantiate` consumes it |
| `IAssetProvider` (resolve a handle to `Ref<Asset>`) | `Melaphyre/Scene/IAssetProvider.h` | lets Scene/Lua resolve prefab handles without including `Asset/` |
| Everything else | `Melaphyre/Asset/` | |

**Open issue for Architecture.md**: record this placement in §4.1/§4.7 in the same change that
implements it.

```text
Melaphyre/src/Melaphyre/Asset/
  AssetManager.h                AssetManagerBase interface + static AssetManager facade
  EditorAssetManager.h/.cpp     scan, .meta create/repair, import on demand, hot reload, dependencies
  RuntimeAssetManager.h/.cpp    reads AssetRegistry.yaml, never writes
  AssetMetadata.h               AssetMetadata, SubAssetEntry
  AssetMeta.h/.cpp              .meta read/write (YAML)
  ImportSettings.h/.cpp         per-type settings structs + YAML conversion
  AssetRegistry.h/.cpp          in-memory registry; AssetRegistry.yaml read/write
  AssetDatabaseCache.h/.cpp     Library/AssetDatabase.yaml (sizes, times, hashes, dependencies)
  AssetFileWatcher.h/.cpp       polling thread
  AssetDependencyGraph.h/.cpp
  AssetPath.h/.cpp              project-relative path normalisation, "#Sub" references
  AssetHandleGenerator.h/.cpp   random (production) / seeded (tests)
  BuiltinAssets.h/.cpp          reserved handles and their creation
  Texture2D.h, EnvironmentMap.h, StaticMesh.h, Material.h, Model.h,
  AudioClip.h, Font.h, LuaScript.h, SceneAsset.h, PluginAssembly.h
  Mesh/MeshData.h               CPU mesh representation (SoA), Submesh, AABB
  Mesh/MeshProcessing.h/.cpp    topology conversion, flat normals, welding, bounds
  Mesh/TangentGenerator.h/.cpp  MikkTSpace wrapper
  Mesh/PrimitiveMeshes.h/.cpp   Cube, Sphere, Plane, Quad, Cylinder, Capsule, Cone, Torus
  Importers/AssetImporter.h     importer interface + registry by extension
  Importers/TextureImporter.h/.cpp        PNG/JPG/TGA/BMP (8/16-bit)
  Importers/EnvironmentMapImporter.h/.cpp .hdr
  Importers/GltfImporter.h/.cpp           orchestration, sub-asset table, extensions
  Importers/GltfAccessors.h/.cpp          accessor unpacking (incl. sparse fix)
  Importers/GltfMaterials.h/.cpp          material + texture + sampler mapping
  Importers/GltfImages.h/.cpp             image source resolution and decoding
  Importers/GltfNodes.h/.cpp              node hierarchy -> ModelDescription
  Importers/FontImporter.h/.cpp           SDF atlas (stb_truetype + stb_rect_pack)
  Importers/AudioClipImporter.h/.cpp      miniaudio metadata
  Importers/LuaScriptImporter.h/.cpp
  ModelInstantiator.h/.cpp      ModelDescription -> entities (uses Scene's public API)
  ThirdParty/CgltfImpl.cpp      #define CGLTF_IMPLEMENTATION
  ThirdParty/StbImageImpl.cpp   #define STB_IMAGE_IMPLEMENTATION (+ STBI_MAX_DIMENSIONS)
  ThirdParty/StbTrueTypeImpl.cpp, StbRectPackImpl.cpp, StbImageWriteImpl.cpp
```

The `ThirdParty/*Impl.cpp` translation units **must** be compiled with warnings disabled
(`/W0` or `-w`) and `_CRT_SECURE_NO_WARNINGS`, through `set_source_files_properties` in CMake:
compiling cgltf's implementation under our `/W4 /WX` fails with C4996 on `fopen`/`strncpy`/
`strcpy` **[T]** (cgltf.h:1045, 1284–1289, 1819…). `mikktspace.c` is C: the CMake project must
enable the `C` language for the vendored MikkTSpace target. These are build glue, not edits of
vendored files.

Base `Core/Base.h` helpers expected from Phase 1: `Ref`, `Scope`, `UUID`, `Result<T>` (an
`std::expected`-like type; C++20 has no `std::expected`), `Buffer`, `Hash` (FNV-1a 64),
`FileSystem` (UTF-8 aware read/write, atomic write). If Phase 1 lands different names, adapt.

---

## 3. Identity: handles

`AssetHandle` wraps a 64-bit `UUID`.

| Range / bit | Meaning |
|-------------|---------|
| `0` | invalid / "none" |
| `1 … 1023` | built-in assets (§10), stable forever |
| `1024 … 2^63-1` | persistent project assets and sub-assets (written in `.meta`) |
| bit 63 set | **memory asset** (created at run time, never serialized) |

```cpp
class AssetHandle
{
public:
	static constexpr uint64_t MemoryBit = 1ull << 63;
	static constexpr uint64_t FirstPersistent = 1024;

	bool IsValid() const { return m_Value != 0; }
	bool IsBuiltin() const { return m_Value != 0 && m_Value < FirstPersistent; }
	bool IsMemory() const { return (m_Value & MemoryBit) != 0; }
	uint64_t GetValue() const { return m_Value; }
private:
	uint64_t m_Value = 0;
};

class AssetHandleGenerator
{
public:
	explicit AssetHandleGenerator(uint64_t seed);          // tests: fixed seed
	static AssetHandleGenerator CreateNondeterministic(); // seeded from std::random_device
	AssetHandle GeneratePersistent();  // draws until (value & ~MemoryBit) >= FirstPersistent
	AssetHandle GenerateMemory();      // draw | MemoryBit
private:
	std::mt19937_64 m_Engine;
};
```

- The generator **must** be injectable; tests pass a fixed seed so `.meta` output is byte-identical.
- Every new handle is checked against the registry; on collision draw again.
- YAML writes handles as unsigned decimal integers. **Note for the command layer**: JSON numbers above
  2^53 lose precision in JavaScript/MCP clients; the RPC design should transport handles as decimal
  strings (nlohmann/json itself handles `uint64_t` exactly).

**Duplicate handles** (a user copied `a.png` + `a.png.meta` in a file browser): during a scan, if two
`.meta` files carry the same `Handle`, the asset whose `.meta` has the older modification time
keeps it (tie: lexicographically smaller path); the other gets a fresh handle, its `.meta` is
rewritten, and a warning names both paths. Sub-asset handles are checked the same way.

---

## 4. Asset types and CPU representations

| `AssetType` | Source extensions | CPU class | Notes |
|-------------|-------------------|-----------|-------|
| `Scene` | `.scene` | `SceneAsset` (path only) | loaded by `SceneSerializer` |
| `Prefab` | `.prefab` | `Prefab` (Scene module) | parsed entity subtree |
| `Model` | `.gltf`, `.glb` | `Model` → `ModelDescription` | main asset of a glTF file |
| `StaticMesh` | sub-asset of Model; built-ins | `StaticMesh` → `MeshData` | |
| `Material` | `.mat`; sub-asset of Model | `Material` | |
| `Texture2D` | `.png .jpg .jpeg .tga .bmp`; sub-asset of Model | `Texture2D` | |
| `EnvironmentMap` | `.hdr` | `EnvironmentMap` | equirectangular |
| `AudioClip` | `.wav .flac .mp3 .ogg` | `AudioClip` (metadata + path) | decoding belongs to Audio |
| `LuaScript` | `.lua` | `LuaScript` (UTF-8 source) | |
| `Font` | `.ttf .otf .ttc` | `Font` (SDF atlas + metrics) | |
| `PluginAssembly` | `.dll` under `Plugins/*/bin` (registered by the plugin system) | `PluginAssembly` (path) | not under `Assets/` |

```cpp
class Asset   // Core/Asset.h
{
public:
	virtual ~Asset() = default;
	virtual AssetType GetType() const = 0;
	AssetHandle Handle;
};

#define MP_ASSET_TYPE(type) \
	static AssetType GetStaticType() { return AssetType::type; } \
	AssetType GetType() const override { return GetStaticType(); }
```

Asset classes **never** reference NVRHI. Architecture §4.7 mentions `Texture2D::GetGPUTexture()`;
implement this as `RenderResourceCache::GetTexture(handle)` in the Renderer instead (open issue:
reword §4.7). The renderer detects changes through the per-handle **version** kept by the asset
manager (§9.3), not through pointers.

---

## 5. The `.meta` file

`<file>.meta` next to every asset file (not for folders). YAML, UTF-8, LF, two-space indent,
PascalCase keys, `FileVersion`, keys in the order shown, written atomically (temp + rename).

```yaml
# Assets/Textures/wood_albedo.png.meta
FileVersion: 1
Handle: 7345981230984512
Type: Texture2D
Importer:
  Name: Texture
  Version: 1
Settings:
  Usage: Color            # Color | Normal | Linear
  FlipGreen: false        # Normal only: convert DirectX-style (green down) to OpenGL-style
  GenerateMipmaps: true
  Filter: Trilinear       # Point | Bilinear | Trilinear
  Anisotropy: 8           # 1..16
  WrapU: Repeat           # Repeat | Clamp | Mirror
  WrapV: Repeat
  MaxSize: 8192           # power of two 32..16384; larger sources are downsampled
  ReadWrite: false        # keep CPU pixels after GPU upload
SubAssets: []
```

```yaml
# Assets/Models/Helmet.glb.meta
FileVersion: 1
Handle: 1093847561029384756
Type: Model
Importer:
  Name: glTF
  Version: 1
Settings:
  ImportScale: 1
  Tangents: ImportOrGenerate   # ImportOrGenerate | Generate
  ImportMaterials: true
  ImportCameras: false
  ImportLights: false
  LightIntensityScale: 1
  TextureMaxSize: 8192
  TextureAnisotropy: 8
  MaterialRemaps: {}           # { Material0: 5522331 } after "Extract Material"
SubAssets:
  - { Key: Material0, Name: Visor, Type: Material, Handle: 4410293847561 }
  - { Key: Mesh0, Name: Helmet, Type: StaticMesh, Handle: 5520193847561 }
  - { Key: Texture0, Name: Albedo, Type: Texture2D, Handle: 6610293847562 }
  - { Key: Texture1, Name: Normal, Type: Texture2D, Handle: 6610293847563 }
```

Other types:

| Type | `Settings` keys (defaults) |
|------|----------------------------|
| `EnvironmentMap` | `CubeSize: Auto` (`Auto`, 64…2048; `Auto` = clamp(prevPow2(width/4), 64, 1024)), `MaxSourceWidth: 8192` |
| `AudioClip` | `LoadType: Auto` (`Auto` = stream when decoded size > 1 MiB, `Decompress`, `Stream`) |
| `Font` | `FontIndex: 0`, `GlyphSize: 48`, `Padding: 6`, `CharacterSets: [BasicLatin, Latin1Supplement, GeneralPunctuation]`, `CustomCharacters: ""`, `AtlasMaxSize: 4096` |
| `LuaScript`, `Scene`, `Prefab`, `Material` | none (`Settings: {}`) |

Rules

- `SubAssets` is sorted by `Key` (ordinal string compare) so diffs are stable.
- Unknown keys produce a warning and are dropped on the next write; missing keys take defaults.
- `FileVersion` greater than supported → error "meta written by a newer Melaphyre", asset not
  imported, file left untouched.
- `Importer.Version` lower than the importer's current version → re-import (settings kept).
- Sub-asset texture settings are **derived** from the glTF sampler and usage on every import (not
  editable); model-level `TextureMaxSize` and `TextureAnisotropy` apply to them.
- Imported materials are read-only. "Extract Material" (editor command `asset.extractMaterial`)
  writes `<Name>.mat` beside the model and adds `MaterialRemaps: { Material<i>: <new handle> }`;
  the model instantiator then uses the extracted material (Unity's flow).

Ignored files (no `.meta`, never imported): names starting with `.`, `*.meta`, `*.tmp`, `~*`,
`.#*`, `Thumbs.db`, `desktop.ini`, `.DS_Store`.

---

## 6. Sub-assets and stable keys (glTF)

| Kind | Key | Name | One per |
|------|-----|------|---------|
| Mesh | `Mesh<i>` | `mesh.name` (JSON-unescaped) or `Mesh<i>` | glTF mesh `i` |
| Generated level of detail | `Mesh<i>@LOD<n>` | `<mesh's name>_LOD<n>` | mesh and level (`LODLevels`, AssetPipeline.md §10) |
| Material | `Material<i>` | `material.name` or `Material<i>` | glTF material `i` |
| Texture | `Texture<t>` | `texture.name` → `image.name` → `Texture<t>` | glTF texture `t` (image + sampler) |
| Texture (second colour space) | `Texture<t>@Linear` or `Texture<t>@sRGB` | as above | conflicting usage (rare) |

The main asset (the `.meta`'s own `Handle`, type `Model`) is the `ModelDescription` (§11.9).

Colour space of `Texture<t>` = colour space of its first use, iterating materials by index and slots
in the order BaseColor (sRGB), MetallicRoughness (linear), Normal (linear), Occlusion (linear),
Emissive (sRGB). A later use with the other colour space creates the `@` variant and logs a warning
(the glTF spec says a texture **should not** be shared across transfer functions **[S]** l.2667).

**Re-import matching** keeps handles stable when the source file changes:

1. Match by `(Kind, Name)` where the name is non-empty and unique among both old and new entries of
   that kind (survives reordering in the DCC tool).
2. Remaining entries: match by `Key` (index).
3. Remaining new entries get fresh handles. Old unmatched entries are removed from the `.meta`; a
   warning lists them (references to them become "missing").

**Path references** (accepted on load anywhere a handle is expected, Architecture §4.7):
`Assets/Models/Helmet.glb#Mesh0` (by key) or `Assets/Models/Helmet.glb#Mesh:Visor` (by name, must
be unique). `#` preceded by a non-space is not a YAML comment and `:` not followed by a space keeps
the scalar plain, so both forms are valid unquoted YAML.

---

## 7. Managers and registries

### 7.1 Interface

```cpp
class AssetManagerBase
{
public:
	virtual ~AssetManagerBase() = default;

	virtual Ref<Asset> GetAsset(AssetHandle handle) = 0;          // loads on demand; nullptr + log on failure
	virtual bool IsAssetHandleValid(AssetHandle handle) const = 0;  // known (loaded or not)
	virtual bool IsAssetLoaded(AssetHandle handle) const = 0;
	virtual AssetType GetAssetType(AssetHandle handle) const = 0;   // AssetType::None if unknown
	virtual const AssetMetadata* GetMetadata(AssetHandle handle) const = 0;
	virtual AssetHandle ResolveReference(std::string_view reference) const = 0; // path, "#sub", "Builtin/x"
	virtual uint64_t GetAssetVersion(AssetHandle handle) const = 0; // bumps on every reload
	virtual AssetHandle AddMemoryAsset(Ref<Asset> asset) = 0;
	virtual void RemoveMemoryAsset(AssetHandle handle) = 0;
};

class AssetManager   // static facade, Hazel style; resolves through Project::GetActive()
{
public:
	template<typename T>
	static Ref<T> GetAsset(AssetHandle handle)
	{
		Ref<Asset> asset = GetActiveManager().GetAsset(handle);
		if (!asset)
			return nullptr;
		if (asset->GetType() != T::GetStaticType())
		{
			MP_CORE_ERROR("Asset {} is a {}, expected {}", handle, AssetTypeToString(asset->GetType()), AssetTypeToString(T::GetStaticType()));
			return nullptr;
		}
		return std::static_pointer_cast<T>(asset);
	}
};
```

`AssetMetadata { AssetHandle Handle; AssetType Type; std::string Path; std::string SubAssetKey;
AssetHandle Parent; ImportSettings Settings; AssetState State (Unloaded, Importing, Loaded, Missing, Failed); }`.
`Path` is project-relative with `/` separators in the case found on disk (`Assets/Textures/a.png`).

### 7.2 EditorAssetManager

Additional (editor-only) API: `Scan()`, `Update()` (main thread, processes watcher batches),
`ImportAsset(path)`, `ReimportAsset(handle)`, `CreateAssetFile(path, contents)`,
`MoveAsset(from, to)` (moves file and `.meta` together, updates registry immediately),
`DuplicateAsset(path)` (new handles, also for sub-assets), `DeleteAsset(path)`,
`GetDependents(handle)`, and the event list `OnAssetReloaded(handle)` / `OnAssetRemoved(handle)`
(the Renderer and Audio subscribe; a lower module offering an event to higher modules respects the
module rules).

`Scan()` on project open:

1. Enumerate `Assets/` recursively (`std::filesystem::recursive_directory_iterator` with the
   `std::error_code` overloads; skip ignored names and symlink loops).
2. For each asset file: read its `.meta` (create it if missing: new handle, default settings,
   sub-asset table from a structure-only import), validate, register.
3. Delete orphan `.meta` files (asset gone) after logging them (Unity does the same).
4. Compare against `Library/AssetDatabase.yaml` (§7.4): files whose size or time changed are hashed;
   a changed hash marks the asset stale (re-import on next load).
5. Resolve duplicate handles (§3).

Loading is **synchronous on the main thread** (`GetAsset`); a model import blocks the editor for its
duration (as in Unity). Because importers are pure, an async queue can be added later without API
changes (Known gap: asynchronous imports).

### 7.3 RuntimeAssetManager and `AssetRegistry.yaml`

The exported game reads only `<exe dir>/Game/AssetRegistry.yaml`; it never reads `.meta` files and
never writes. The registry is the union of all `.meta` contents plus paths:

```yaml
FileVersion: 1
Assets:
  - Handle: 7345981230984512
    Type: Texture2D
    Path: Assets/Textures/wood_albedo.png
    Settings: { Usage: Color, FlipGreen: false, GenerateMipmaps: true, Filter: Trilinear, Anisotropy: 8, WrapU: Repeat, WrapV: Repeat, MaxSize: 8192, ReadWrite: false }
  - Handle: 1093847561029384756
    Type: Model
    Path: Assets/Models/Helmet.glb
    Settings: { ImportScale: 1, Tangents: ImportOrGenerate, ImportMaterials: true, ImportCameras: false, ImportLights: false, LightIntensityScale: 1, TextureMaxSize: 8192, TextureAnisotropy: 8, MaterialRemaps: {} }
    SubAssets:
      - { Key: Mesh0, Name: Helmet, Type: StaticMesh, Handle: 5520193847561 }
```

Entries sorted by `Path`, then sub-assets by `Key`. Written by `build.export` with an atomic write.
Export copies every file under `Assets/` (Lua can load any asset by path at run time).

### 7.4 `Library/AssetDatabase.yaml` (machine-local cache)

Per source file: `Path`, `Handle`, `Size`, `Time` (raw `std::filesystem::file_time_type` tick count,
compared for equality only, never converted; epochs differ between standard libraries), `Hash`
(FNV-1a 64 of the bytes, hex), `MetaHash`, `Importer`, `ImporterVersion`, `Dependencies` (paths),
and `Info` (type-specific metadata for the editor without importing: texture width/height/channels,
audio channels/sample rate/frames, model counts). Lost or corrupt cache → full rescan, never an
error.

### 7.5 Reference resolution

`ResolveReference(ref)`:

1. `Builtin/<Name>` → built-in table (§10).
2. Split at the first `#`: file part + optional sub-asset part.
3. Normalise the file part: `/` separators, strip leading `./`, reject `..` segments and absolute
   paths (error).
4. Exact (case-sensitive) lookup in the path index. If none: case-insensitive lookup; a unique match
   resolves **with a warning** `path case mismatch: 'assets/x.PNG' refers to 'Assets/x.png'`; several
   matches → error. Resolution goes through the registry, never through the file system, so it
   behaves identically on Windows, Linux and macOS; the warning only keeps files tidy.
5. Sub-asset part: `Kind<i>` key or `Kind:Name`.
6. Editor only: a path that exists on disk but is not registered yet (an agent just wrote the file)
   is imported synchronously before giving up.

Unresolvable references load as handle 0 with a warning naming the file and field; the editor
Console lists "missing references" for the scene.

---

## 8. Threading model

| Work | Thread |
|------|--------|
| Scan, import, registry, `.meta` writes, events | main |
| File polling (`AssetFileWatcher`) | its own `std::jthread`; only reads directory metadata |
| Hand-off | watcher → mutex-protected batch queue → `EditorAssetManager::Update()` on main |
| GPU upload | main thread, Renderer (`RenderResourceCache`) |
| Audio decoding / streaming | miniaudio's threads (Audio module) |

No importer touches global mutable state. Library-specific global state that must never be set:
`stbi_set_flip_vertically_on_load` (process-global flag, stb_image.h:1177–1182 **[V]**),
`stbi_set_unpremultiply_on_load`, `stbi_convert_iphone_png_to_rgb`, `stbi_hdr_to_ldr_*`,
`stbi_ldr_to_hdr_*`, `stbi_write_png_compression_level` (global). `stbi_failure_reason()` is
thread-local on all our compilers (stb_image.h:1028–1033 **[V]**). MikkTSpace's `genTangSpace*` are
documented thread-safe (mikktspace.h). cgltf has no globals.

---

## 9. Lifecycle, dependencies and hot reload

### 9.1 Load

`GetAsset(h)`: loaded → return. Built-in → create. Memory → return or null. Otherwise find the
importer for the metadata type, build an `ImportContext`, import, store the `Ref<Asset>`, record
dependencies, set `State = Loaded`. On failure: `State = Failed`, error logged once per version,
`nullptr` returned (callers use defaults).

```cpp
struct ImportContext
{
	std::filesystem::path SourcePath;           // absolute
	std::string ProjectPath;                    // "Assets/Models/Helmet.glb"
	const ImportSettings* Settings = nullptr;
	AssetMeta* Meta = nullptr;                  // sub-asset table (in/out)
	AssetHandleGenerator* Handles = nullptr;
	std::string_view RequestedSubAsset;         // "" = main asset
	std::vector<std::filesystem::path> Dependencies; // out: every file read
	std::vector<ImportMessage> Messages;        // out: warnings/errors with context
};

class AssetImporter
{
public:
	virtual ~AssetImporter() = default;
	virtual std::string_view GetName() const = 0;
	virtual uint32_t GetVersion() const = 0;
	virtual Result<ImportResult> Import(ImportContext& context) const = 0; // const: no state
};
```

glTF sub-assets are imported **lazily**: loading `Mesh2` parses the document and processes only that
mesh; textures decode only when requested. A `GltfDocumentCache` keeps at most two parsed documents
(keyed by path + file time) and is cleared at the end of `EditorAssetManager::Update()`, so loading a
model's 40 sub-assets in one frame parses the file once.

### 9.2 Dependencies

`AssetDependencyGraph` stores *file-level* edges `dependent → dependency` (reverse index for
look-ups):

| Dependent | Dependencies |
|-----------|--------------|
| `.gltf` model | its external `.bin` buffers and image files (recorded by the cgltf read callback and the image resolver) |
| `.mat` | referenced textures (asset handles; used for "find references" and re-binding) |
| `.prefab`, `.scene` | referenced assets (handles) |
| `.meta` | its asset file (settings change → re-import) |

A changed dependency re-imports the dependent (`Helmet.bin` changed → `Helmet.gltf` and all its
loaded sub-assets reload). Handle-level dependencies (material → texture) do **not** trigger
re-imports; consumers re-resolve on version change.

### 9.3 Versions and events

Re-importing replaces the stored `Ref<Asset>` by a new object and increments
`GetAssetVersion(handle)`. Then `OnAssetReloaded(handle)` fires. The renderer compares versions on
access (integer compare) and rebuilds GPU resources; old objects die with their last reference.

### 9.4 Hot reload by polling

```cpp
class AssetFileWatcher
{
public:
	AssetFileWatcher(std::filesystem::path root, std::chrono::milliseconds interval /* 500 ms */);
	~AssetFileWatcher();                         // stops and joins
	std::vector<FileChange> TakeChanges();       // main thread
private:
	void Run(std::stop_token stopToken);         // snapshot: path -> { size, time }
};
```

- Poll interval 500 ms (editor preference). One snapshot per poll; diff → `Added`, `Modified`,
  `Removed`.
- **Debounce**: a modified or added file is reported only after two consecutive polls observed the
  same `{size, time}` (no half-written files). A file that cannot be opened (Windows sharing
  violation while another program saves) is retried on later polls; an error is logged after 10 s.
- **Move detection**: in one processed batch, `Removed(a)` + `Added(b)` where `b.meta` carries `a`'s
  handle → move (handle kept). `Removed(a)` + `Added(b)` without `b.meta` and with equal content hash
  → move the `.meta` to `b`. Otherwise `a` becomes `Missing` (references show as missing, entry kept
  until the next full scan) and `b` gets a new handle.
- `.meta` modified → reload settings → re-import.
- Moves done inside the editor go through `MoveAsset` and are already consistent when the watcher
  sees them.
- The runtime never watches files.

Hot reload while playing is allowed; assets are swapped on the next frame.

---

## 10. Built-in assets

Created in memory at start-up (editor and runtime), handles fixed forever (`BuiltinAssets.h`):

| Handle | Reference | Type | Content |
|--------|-----------|------|---------|
| 1 | `Builtin/Cube` | StaticMesh | §13 |
| 2 | `Builtin/Sphere` | StaticMesh | §13 |
| 3 | `Builtin/Plane` | StaticMesh | §13 |
| 4 | `Builtin/Quad` | StaticMesh | §13 |
| 5 | `Builtin/Cylinder` | StaticMesh | §13 |
| 6 | `Builtin/Capsule` | StaticMesh | §13 |
| 7 | `Builtin/Cone` | StaticMesh | §13 |
| 8 | `Builtin/Torus` | StaticMesh | §13 |
| 16 | `Builtin/DefaultMaterial` | Material | white, metallic 0, roughness 0.5 |
| 32 | `Builtin/White` | Texture2D | 1×1 (255,255,255,255) sRGB |
| 33 | `Builtin/Black` | Texture2D | 1×1 (0,0,0,255) |
| 34 | `Builtin/FlatNormal` | Texture2D | 1×1 (128,128,255,255) linear (decodes to (0.0039, 0.0039, 1), a 0.3° tilt; acceptable) |
| 64 | `Builtin/Inter` | Font | `Resources/Fonts/Inter/Inter-Regular.ttf` (lazy) |
| 65 | `Builtin/JetBrainsMono` | Font | `Resources/Fonts/JetBrainsMono/JetBrainsMono-Regular.ttf` (lazy) |
| 96 | `Builtin/DefaultSky` | EnvironmentMap | `Resources/HDRI/kloppenheim_06_puresky_2k.hdr` (lazy) |
| 97 | `Builtin/StudioSmall` | EnvironmentMap | `Resources/HDRI/studio_small_09_1k.hdr` (lazy) |
| 98 | `Builtin/VeniceSunset` | EnvironmentMap | `Resources/HDRI/venice_sunset_1k.hdr` (lazy) |

All three bundled fonts are TrueType-outline files (sfnt `0x00010000`, `glyf` table present) **[T]**.

---

## 11. glTF 2.0 importer (cgltf v1.15)

### 11.1 Pipeline

```text
read + parse (cgltf_parse_file, our file callbacks)
 → cgltf_load_buffers (GLB BIN, base64 data URIs, external .bin via our callbacks)
 → cgltf_validate                      (after buffers: index-bound checks need data)
 → our checks: extensionsRequired, alignment, limits, attribute types
 → sub-asset table (create/match, §6)
 → requested sub-asset: Mesh | Material | Texture | ModelDescription
 → cgltf_free
```

### 11.2 File callbacks (UTF-8 paths, dependencies)

cgltf's default reader calls `fopen(path, "rb")` (cgltf.h:1045 **[V]**): on Windows a UTF-8 path with
non-ASCII characters fails (the CRT interprets it in the ANSI code page). Always install callbacks:

```cpp
// Contract (cgltf.h:1039-1100, 1293-1318 [V]):
// - path is UTF-8: the glTF path, or dir(glTF path) + percent-decoded URI (cgltf_combine_paths + cgltf_decode_uri).
// - if *size != 0, read exactly *size bytes (external buffers pass their byteLength); fail if the file is shorter.
// - if *size == 0, read the whole file and set *size.
// - memory returned here is released only through our release callback.
static cgltf_result ReadFile(const cgltf_memory_options*, const cgltf_file_options* fileOptions,
	const char* path, cgltf_size* size, void** data)
{
	auto& context = *static_cast<GltfReadContext*>(fileOptions->user_data);
	std::filesystem::path filePath = FileSystem::PathFromUtf8(path);
	if (!context.IsAllowed(filePath))      // must stay inside the project's Assets/ (editor) or Game/ (runtime)
		return cgltf_result_file_not_found;
	context.Dependencies.push_back(filePath);
	Result<Buffer> bytes = FileSystem::ReadBinary(filePath, *size); // *size == 0: whole file
	if (!bytes)
		return bytes.Error().Kind == FileError::NotFound ? cgltf_result_file_not_found : cgltf_result_io_error;
	*size = bytes->Size;
	*data = bytes->Release();             // ownership to cgltf until ReleaseFile
	return cgltf_result_success;
}

cgltf_options options = {};               // value-init: memory callbacks default to malloc/free
options.file.read = &ReadFile;
options.file.release = &ReleaseFile;
options.file.user_data = &readContext;
cgltf_data* data = nullptr;
cgltf_result result = cgltf_parse_file(&options, utf8Path.c_str(), &data);
if (result == cgltf_result_success)
	result = cgltf_load_buffers(&options, data, utf8Path.c_str());
if (result == cgltf_result_success)
	result = cgltf_validate(data);
// on any failure: cgltf_free(data) (null-safe), report CgltfResultToString(result) + path
```

- `cgltf_load_buffers` handles: GLB `BIN` for `buffers[0]` without `uri` (checks
  `bin_size >= byteLength`), base64 `data:` URIs, relative files; anything containing `://` →
  `cgltf_result_unknown_format` (cgltf.h:1478–1546 **[V]**). Non-base64 data URIs → unknown format.
- Buffer URIs are percent-decoded by cgltf but **not JSON-unescaped** (a `\/` in a buffer URI is
  not supported; image URIs are handled by us, §11.7).
- `FileSystem::PathFromUtf8`/`PathToUtf8` are needed because C++20 `path::u8string()` returns
  `std::u8string` (`char8_t`), not `std::string`.

### 11.3 Validation beyond `cgltf_validate`

`cgltf_validate` (cgltf.h:1592–1801 **[V]**) checks accessor/bufferView bounds, index bounds (only
when buffer data is loaded, hence the order above), sparse index bounds, node cycles, attribute
count equality and primitive types. It does **not** check, so we do:

| Check | Action on failure |
|-------|-------------------|
| `extensionsRequired` ⊄ supported set (§11.12) | import fails, message lists the extensions |
| accessor `bufferView.offset + accessor.offset` and `stride` multiples of the component size | import fails (also prevents unaligned reads inside cgltf's pointer-cast readers, UB on ARM) |
| attribute component/type per semantic (POSITION/NORMAL `VEC3 float`, TANGENT `VEC4 float`, TEXCOORD `VEC2 float/unorm8/unorm16`, COLOR `VEC3/VEC4 float/unorm8/unorm16` **[S]** l.1659–1676; quantized forms when `KHR_mesh_quantization` is used) | primitive skipped, error |
| triangle index count `% 3 == 0`, strip/fan ≥ 3 | primitive skipped |
| limits: ≤ 2^28 vertices per primitive, ≤ 2^30 indices, total decoded mesh memory ≤ 2 GiB | import fails (malicious files) |
| sparse indices strictly increasing and `< count` **[S]** l.1531–1544 | import fails |
| buffer data size ≥ `byteLength` | guaranteed by `cgltf_load_buffers` |

### 11.4 Accessor unpacking (with the cgltf 1.15 sparse fix)

`cgltf_accessor_unpack_floats` (cgltf.h:2375–2449 **[V]**) converts any component type to float and
applies normalisation, but two behaviours must be worked around:

1. **Sparse values are read with the base accessor's stride**, `reader_head += accessor->stride`
   (cgltf.h:2436), and `stride` is the base bufferView's `byteStride` (cgltf.h:6670–6678). The spec
   says sparse values are always tightly packed **[S]** l.1504. With an interleaved base view and
   ≥ 2 replacements the second value is read out of bounds: the probe produced
   `[10 11 12] [4 5 6] [1.17e-38 5.1e-30 7.8e-41]` instead of `[10 11 12] [4 5 6] [13 14 15]` **[T]**.
   `cgltf_validate` does not catch it.
2. **snorm values are not clamped**: `-128/127 = -1.007874` (cgltf.h:2259–2263) **[T]**; the spec
   requires `max(c/127, -1)` and `max(c/32767, -1)` **[S]** l.1218–1232.

Therefore never call it on a sparse accessor. Apply sparse data ourselves, from tightly packed values:

```cpp
// GltfAccessors.cpp
bool UnpackFloats(const cgltf_accessor& accessor, uint32_t expectedComponents, std::vector<float>& out, ImportErrors& errors)
{
	const cgltf_size components = cgltf_num_components(accessor.type);
	if (components != expectedComponents)
		return errors.Add("accessor {}: {} components, expected {}", Index(accessor), components, expectedComponents);

	out.assign(accessor.count * components, 0.0f);       // no bufferView: zeros [S] l.1148

	if (accessor.buffer_view)
	{
		cgltf_accessor dense = accessor;                 // shallow copy of a C struct; never freed
		dense.is_sparse = 0;
		if (cgltf_accessor_unpack_floats(&dense, out.data(), out.size()) != out.size())
			return errors.Add("accessor {}: failed to read base data", Index(accessor));
	}
	ClampSignedNormalized(accessor, out);

	if (!accessor.is_sparse)
		return true;

	const cgltf_accessor_sparse& sparse = accessor.sparse;
	cgltf_accessor indices = {};
	indices.component_type = sparse.indices_component_type; // u8/u16/u32 (validated)
	indices.type = cgltf_type_scalar;
	indices.buffer_view = sparse.indices_buffer_view;
	indices.offset = sparse.indices_byte_offset;
	indices.count = sparse.count;
	indices.stride = cgltf_component_size(sparse.indices_component_type);

	cgltf_accessor values = {};
	values.component_type = accessor.component_type;
	values.normalized = accessor.normalized;
	values.type = accessor.type;
	values.buffer_view = sparse.values_buffer_view;
	values.offset = sparse.values_byte_offset;
	values.count = sparse.count;
	values.stride = cgltf_calc_size(accessor.type, accessor.component_type); // tightly packed

	std::vector<uint32_t> sparseIndices(sparse.count);
	std::vector<float> sparseValues(sparse.count * components);
	if (cgltf_accessor_unpack_indices(&indices, sparseIndices.data(), sizeof(uint32_t), sparse.count) != sparse.count ||
		cgltf_accessor_unpack_floats(&values, sparseValues.data(), sparseValues.size()) != sparseValues.size())
		return errors.Add("accessor {}: failed to read sparse data", Index(accessor));
	ClampSignedNormalized(values, sparseValues);

	for (cgltf_size i = 0; i < sparse.count; ++i)
	{
		const uint32_t target = sparseIndices[i];
		if (target >= accessor.count || (i > 0 && target <= sparseIndices[i - 1]))
			return errors.Add("accessor {}: sparse index {} invalid", Index(accessor), target);
		std::copy_n(&sparseValues[i * components], components, &out[target * components]);
	}
	return true;
}
```

`cgltf_validate` already checked that both sparse views are large enough for tightly packed data
(it computes `values_req_size` with the element size), so the temporary accessors stay in bounds.

**Indices** (`UnpackIndices`): non-sparse → `cgltf_accessor_unpack_indices(&acc, out, 4, count)`
(widens u8/u16/u32 to `uint32_t`; returns 0 for sparse accessors and when the output component is
smaller, cgltf.h:2634–2689 **[V]**). Sparse index accessors (legal, rare) → same sparse procedure with
an integer path (never through `float`: indices above 2^24 are not representable). Primitive restart
is disabled by NVRHI (only the topology is set) and glTF forbids the maximum value as an index
**[S]**, so no special value exists.

### 11.5 Primitive modes

| `cgltf_primitive_type` | Handling |
|------------------------|----------|
| `triangles` | as is (index count `% 3 == 0`) |
| `triangle_strip` | triangle `i` = `{v_i, v_{i+(1+i%2)}, v_{i+(2-i%2)}}` **[S]** l.1801 |
| `triangle_fan` | triangle `i` = `{v_{i+1}, v_{i+2}, v_0}` **[S]** l.1809 |
| `points`, `lines`, `line_loop`, `line_strip` | skipped with one warning per mesh (`StaticMesh` is triangles only) |

Non-indexed primitives get sequential indices first. After conversion, triangles that repeat a vertex
index are dropped (the spec says they **should not** exist **[S]** l.1811). A primitive with zero
triangles left is skipped.

### 11.6 Attributes and the engine vertex layout

CPU representation (structure of arrays; every array has `VertexCount` entries, optional data is
filled with defaults so every mesh has the same GPU layout):

```cpp
struct Submesh
{
	uint32_t IndexOffset = 0;     // into MeshData::Indices
	uint32_t IndexCount = 0;
	uint32_t BaseVertex = 0;      // indices are relative to BaseVertex
	uint32_t VertexCount = 0;
	AABB Bounds;
	AssetHandle DefaultMaterial;  // glTF primitive material sub-asset (0 = default material)
	std::string Name;
};

struct MeshData
{
	std::vector<glm::vec3> Positions;
	std::vector<glm::vec3> Normals;   // unit length
	std::vector<glm::vec4> Tangents;  // xyz unit, w = +-1 (bitangent = cross(N, T.xyz) * w)
	std::vector<glm::vec2> UV0;       // glTF convention: (0,0) = top-left of the image
	std::vector<glm::vec2> UV1;       // default: copy of UV0
	std::vector<glm::vec4> Colors;    // linear RGBA; default (1,1,1,1)
	std::vector<uint32_t> Indices;    // per-submesh relative to BaseVertex
	std::vector<Submesh> Submeshes;
	AABB Bounds;
};
```

| glTF attribute | Engine | Default when absent |
|----------------|--------|---------------------|
| `POSITION` | `Positions` × `ImportScale` | primitive skipped (spec: skip rendering **[S]**) |
| `NORMAL` | `Normals`, renormalised | flat normals (below) |
| `TANGENT` | `Tangents` (xyz renormalised, w forced to ±1, 0 → +1) | MikkTSpace (§11.8) |
| `TEXCOORD_0` | `UV0` | (0,0) |
| `TEXCOORD_1` | `UV1` | copy of `UV0` |
| `COLOR_0` (vec3 → alpha 1) | `Colors` (linear multiplier of base colour **[S]** l.2705) | (1,1,1,1) |
| `TEXCOORD_n≥2`, `COLOR_n≥1`, `JOINTS_n`, `WEIGHTS_n`, custom `_*` | ignored (one info message) | |

Flat normals (no `NORMAL`): de-index (3 unique vertices per triangle, all attributes copied), face
normal = `normalize(cross(p1 - p0, p2 - p0))` (zero area → (0,1,0)), provided tangents are ignored
**[S]** l.1818, then weld identical vertices (§11.8 welding). Zero-length or NaN normals in provided
data: replaced by the area-weighted average of the adjacent face normals, else (0,1,0); one warning
with the count. NaN/Inf positions or UVs: the primitive is skipped with an error.

GPU layout (built by the renderer from `MeshData`; see SceneRenderer §6.3): stream 0 = `float3`
position (12 B); stream 1 = normal `float3`, tangent `float4`, uv0 `float2`, uv1 `float2`, colour
`RGBA16_FLOAT` (52 B). Index format per mesh: `R16_UINT` if every submesh has `VertexCount ≤ 65536`,
else `R32_UINT`; drawn with `startVertexLocation = BaseVertex`.

One `StaticMesh` per glTF mesh; one `Submesh` per triangle primitive, in primitive order. All
primitives of a mesh share one vertex/index array. Bounds are computed from final positions (never
from accessor `min`/`max`).

### 11.7 Images

Sources, in order of precedence per `cgltf_texture`:

1. `KHR_texture_basisu` / `EXT_texture_webp` images are unsupported; use `texture->image` (the core
   fallback) if present, else the texture is missing (error; import fails only if the extension is
   in `extensionsRequired`).
2. `image->buffer_view` (GLB or glTF): bytes = `cgltf_buffer_view_data(view)` (cgltf.h:2330 **[V]**),
   size = `view->size`. `mime_type` is informational; the decoder sniffs content.
3. `image->uri` starting with `data:`: `data:[<mediatype>][;base64],<payload>`; only base64 is
   supported. Decode with `Core/Base64::Decode` (our own, strict, ignores nothing, tested). We do not
   use `cgltf_load_buffer_base64` for images: it decodes exactly a caller-given size, does not skip
   whitespace and allocates through cgltf's allocator (cgltf.h:1320–1365 **[V]**).
4. Relative `uri`: copy the string, `cgltf_decode_string` (JSON escapes; cgltf stores strings raw,
   cgltf.h:2803–2820 **[V]**), then `cgltf_decode_uri` (percent escapes), reject schemes (`:` before
   the first `/`), absolute paths and `..` escaping the project, resolve against the glTF file's
   directory, record the dependency, read through `FileSystem`.

Decoding: stb_image from memory (§12.1 rules). Image bytes decoded once per import even when
several textures (with different samplers) use them. The spec says ICC/gAMA information **must** be
ignored **[S]** l.2447; stb_image never applies it.

### 11.8 Tangents (MikkTSpace) for indexed meshes

glTF: when tangents are absent and the material has a normal texture, compute MikkTSpace tangents
from positions, normals and the texture coordinates **associated with the normal texture**
**[S]** l.1826. Because any material can later be assigned to any mesh renderer, Melaphyre generates
tangents for every primitive that has UVs (`Tangents: ImportOrGenerate`), from `UV1` when the
primitive's material samples its normal map with `TEXCOORD_1` (including a `KHR_texture_transform`
`texCoord` override), else `UV0`. Primitives without UVs get an orthonormal basis from the normal
(Duff et al. 2017 "Building an Orthonormal Basis, Revisited") with `w = +1`.

MikkTSpace returns results **per face corner** and the header warns: *"averaging/overwriting tangent
spaces by using an already existing index list WILL produce INCORRECT results"* (mikktspace.h). The
correct procedure for indexed meshes:

1. Expose the mesh as `faceCount = indexCount / 3` triangles; every callback reads through the index
   buffer (`Indices[face * 3 + vert] + BaseVertex`).
2. **Feed `(u, 1 - v)`**. glTF UVs have v pointing down; MikkTSpace assumes v up. With raw UVs a
   +Z quad (u → +X, v → -Y) yields `tangent = +X, sign = -1`; with `1 - v` it yields
   `tangent = +X, sign = +1` **[T]**. glTF requires `bitangent = cross(normal, tangent.xyz) * w`
   pointing to image-up for +Y-up normal maps **[S]** l.1665, which is `w = +1` for that quad.
   (three.js negates the sign for glTF for the same reason **[U]**.) Store `fSign` as `w` directly.
3. Collect `m_setTSpaceBasic(tangent, sign, face, vert)` into an array of `faceCount * 3` corners.
4. **Re-weld**: map `(sourceVertexIndex, quantised tangent)` → new vertex index; quantise each
   tangent component to `round(t * 2^20)` and the sign to ±1 so tiny cross-compiler float differences
   (FMA contraction) cannot change vertex counts. Corners that share a source vertex and tangent share
   the new vertex; others duplicate it (all other attributes copied). Rewrite the index buffer.
5. `genTangSpaceDefault` returns `0` on allocation failure → import error.

```cpp
struct MikkContext { const MeshData* Mesh; const Submesh* Part; const std::vector<glm::vec2>* UVs; std::vector<glm::vec4>* Corners; };

static void GetTexCoord(const SMikkTSpaceContext* context, float out[], int face, int vert)
{
	const auto& c = *static_cast<const MikkContext*>(context->m_pUserData);
	const glm::vec2 uv = (*c.UVs)[VertexIndex(c, face, vert)];
	out[0] = uv.x;
	out[1] = 1.0f - uv.y;   // glTF v-down -> MikkTSpace v-up (see step 2)
}

static void SetTSpaceBasic(const SMikkTSpaceContext* context, const float tangent[], float sign, int face, int vert)
{
	auto& c = *static_cast<MikkContext*>(context->m_pUserData);
	(*c.Corners)[face * 3 + vert] = glm::vec4(tangent[0], tangent[1], tangent[2], sign < 0.0f ? -1.0f : 1.0f);
}
```

Authored tangents (`TANGENT` present, normals present, `Tangents: ImportOrGenerate`) are used as
given. `Tangents: Generate` always regenerates. Test: regenerating NormalTangentMirrorTest must match
its authored tangents (§17.2).

### 11.9 Node hierarchy → ModelDescription

```cpp
struct ModelNode
{
	std::string Name;               // JSON-unescaped; "" -> "Node<i>"
	int32_t Parent = -1;            // index into Nodes
	glm::vec3 Translation{0.0f};
	glm::quat Rotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 Scale{1.0f};
	AssetHandle Mesh;               // StaticMesh sub-asset, 0 = none
	std::vector<AssetHandle> Materials; // one per submesh (0 = default material)
	std::optional<ModelCamera> Camera;  // only with ImportCameras
	std::optional<ModelLight> Light;    // only with ImportLights
};

struct ModelDescription
{
	std::vector<ModelNode> Nodes;    // depth-first, children in glTF order
	std::vector<uint32_t> Roots;
};
```

- Scene selection: `data->scene` if set, else `scenes[0]`, else every node without a parent (in index
  order). Nodes outside the selected scene are not instantiated (their meshes remain sub-assets).
- `has_matrix` nodes: decompose with `Math::DecomposeTransform`; failure (shear) → warning, use the
  polar-decomposition rotation and the column lengths as scale. TRS nodes copy T/R/S directly
  (`translation` × `ImportScale`). `FlipFacing` turns the whole file half a turn about +Y, positions,
  directions, bind matrices, node transforms and clips alike (not the root nodes: clips animate them, and a
  mesh used by itself has none).
- A node referenced by several parents cannot happen (cgltf rejects it during pointer fix-up,
  cgltf.h:6752–6762 **[V]**).
- Mesh instancing: several nodes may reference one mesh; they share the sub-asset.
- `ModelInstantiator::Instantiate(scene, model, parent)` creates a root entity named after the file
  stem, one entity per node with `Transform` (+ `MeshRenderer { Mesh, Materials (with
  MaterialRemaps applied), CastShadows: true, ReceiveShadows: true }`, `Camera`, `Light`), in node
  order. Instances are plain entities in 1.0 (no prefab link to the model; Known gap).
- Level of detail (Unity's convention, glTF and FBX alike): an entity with two or more children named
  `<name>_LOD<n>` (different `n`, `_lod` in any case) gets a `LODGroup` whose level `k` shows the
  renderers under the `k`-th lowest `n`; the file's scene roots count as children of the root entity.
  Default thresholds 0.5, 0.25, ... halving (the last 0.01), bounds from the meshes
  (`Asset/LODGroupSetup.h`, Design/Instancing.md §5.4). Built at instantiation from the node names, so
  the import cache and importer versions are unaffected.

Coordinate conventions: glTF is right-handed, +Y up, metres, front of the asset faces +Z; cameras and
spot/directional lights point down their local −Z; UV (0,0) is the top-left image corner; front faces
are counter-clockwise **[S]**. Melaphyre uses exactly the same conventions (Architecture §4.3), and
textures are uploaded top row first (stb_image's first pixel is top-left), so **no axis flip, no
winding change and no UV flip** happens anywhere. A node whose global transform has a negative
determinant uses clockwise front faces **[S]** l.2205–2213; the renderer handles that per draw
(SceneRenderer §3.4).

Cameras (`ImportCameras`): perspective `yfov` (rad) → `FieldOfView` (deg), `znear` → `NearClip`,
`zfar` → `FarClip` (absent: 1000); orthographic `ymag` → `OrthographicSize`. Lights (`ImportLights`,
`KHR_lights_punctual`): type, colour (linear → sRGB, §11.10), `Intensity = intensity ×
LightIntensityScale` (glTF uses lux/candela; Melaphyre intensities are artist units, so imported
values usually need scaling), `Range` (absent → 0 means "infinite" in glTF; use
`sqrt(intensity / 0.001)` clamped to 1000 m), spot cone half-angles (rad → deg; Melaphyre stores
half-angles, see SceneRenderer §9.2).

### 11.10 Materials

Colour convention (applies to the whole engine; **proposed for Architecture §4.4/§5**): `Color3` and
`Color4` fields store **sRGB-encoded** values as Unity does (`BackgroundColor (0.19, 0.30, 0.47)` is
Unity's default and is sRGB); alpha is linear. The renderer converts to linear when building GPU
constants. glTF factors are linear, so the importer encodes them with the exact sRGB OETF.

| glTF (cgltf field) | Melaphyre `Material` | Notes |
|--------------------|----------------------|-------|
| `pbr_metallic_roughness.base_color_factor` | `BaseColor` (rgb → sRGB, a as is) | defaults 1 even without `pbrMetallicRoughness` (cgltf.h:4699–4701 **[V]**) |
| `…base_color_texture` | `BaseColorMap`, `BaseColorMapUVSet` | sRGB texture |
| `metallic_factor`, `roughness_factor` | `Metallic`, `Roughness` | glTF defaults are **1** and 1 (the editor's "new material" uses 0 / 0.5) |
| `…metallic_roughness_texture` | `MetallicRoughnessMap` | linear; G = roughness, B = metallic **[S]** l.2740 |
| `normal_texture` (+`.scale`) | `NormalMap`, `NormalScale` | linear; **read `scale` only if `texture != NULL`**: a missing texture view is zero-filled, so `scale` is 0 (cgltf.h:3806 sets 1 only when the object exists **[V]**) |
| `occlusion_texture` (+`.scale` = strength) | `OcclusionMap`, `OcclusionStrength` | linear, R channel; same `texture != NULL` rule |
| `emissive_factor` | `Emissive` (→ sRGB) | |
| `emissive_strength` | `EmissiveIntensity` | use `has_emissive_strength ? emissive_strength.emissive_strength : 1.0f`; the field is 0 when the extension is absent (default 1 is set only inside the extension parser, cgltf.h:4233–4234 **[V]**) |
| `emissive_texture` | `EmissiveMap` | sRGB |
| `alpha_mode`, `alpha_cutoff` | `AlphaMode`, `AlphaCutoff` | cutoff default 0.5 (cgltf.h:4710 **[V]**) |
| `double_sided` | `DoubleSided` | |
| `KHR_texture_transform` | `Tiling`, `Offset`, `UVRotation` (one transform per material) | below |
| `unlit` | ignored, warning | Melaphyre has no unlit shading model |
| `has_pbr_specular_glossiness` only | approximation: diffuse → base colour, metallic 0, roughness = 1 − glossiness; warning | archived extension |
| clearcoat, transmission, volume, ior, specular, sheen, iridescence, anisotropy, dispersion, diffuse transmission, variants | ignored, one info line per material | |

**KHR_texture_transform.** The README's GLSL listing writes the rotation matrix as
`mat3(cos, sin, 0, -sin, cos, 0, 0, 0, 1)`; read as GLSL (column-major) it does **not** reproduce
the README's own example (offset (0,1), rotation π/2, scale 0.5 must select the lower-left quadrant)
**[S]**. The transform consistent with the example, with the Khronos sample viewer and with three.js
is:

```text
u' =  cos(r)·sx·u + sin(r)·sy·v + ox
v' = -sin(r)·sx·u + cos(r)·sy·v + oy        (scale, then rotation, then offset)
```

The renderer stores the two rows `(cos·sx, sin·sy, ox)` and `(−sin·sx, cos·sy, oy)` (SceneRenderer
§7.4). TextureTransformTest validates it (§17.2). `texcoord` override: `transform.has_texcoord ?
transform.texcoord : view.texcoord`. Melaphyre materials have **one** UV transform shared by all maps:
the importer takes the transform of the base colour texture (else the first textured slot) and, if
other slots use a different transform, logs a warning naming the material. Per-slot UV set (0/1) is
kept (`*MapUVSet`); references to `TEXCOORD_2+` fall back to 0 with a warning.

**Material file format v1** (Architecture §5 plus the proposed keys marked `# new`):

```yaml
FileVersion: 1
Material:
  BaseColor: [1, 1, 1, 1]           # sRGB rgb, linear a
  BaseColorMap: 0
  BaseColorMapUVSet: 0              # new: 0 | 1
  Metallic: 0
  Roughness: 0.5
  MetallicRoughnessMap: 0
  MetallicRoughnessMapUVSet: 0      # new
  NormalMap: 0
  NormalMapUVSet: 0                 # new
  NormalScale: 1
  OcclusionMap: 0
  OcclusionMapUVSet: 0              # new
  OcclusionStrength: 1
  Emissive: [0, 0, 0]               # sRGB
  EmissiveIntensity: 1              # linear multiplier, may exceed 1 (HDR)
  EmissiveMap: 0
  EmissiveMapUVSet: 0               # new
  AlphaMode: Opaque                 # Opaque | Mask | Blend
  AlphaCutoff: 0.5
  DoubleSided: false
  Tiling: [1, 1]                    # = KHR_texture_transform scale
  Offset: [0, 0]
  UVRotation: 0                     # new: degrees, counter-clockwise as in KHR_texture_transform
```

**Samplers → texture sub-asset settings** (spec default when a texture has no sampler: repeat +
auto filtering **[S]**; cgltf leaves filters `0` = undefined and wraps `REPEAT`, cgltf.h:4495–4496
**[V]**):

| glTF | Setting |
|------|---------|
| `magFilter == NEAREST` | `Filter: Point` |
| `minFilter ∈ {NEAREST, LINEAR}` | `GenerateMipmaps: false` (non-mipmapped minification) |
| `minFilter ∈ {NEAREST_MIPMAP_NEAREST, LINEAR_MIPMAP_NEAREST}` | `Filter: Bilinear` (unless Point above) |
| otherwise / undefined | `Filter: Trilinear` |
| `wrapS/wrapT`: `REPEAT`, `CLAMP_TO_EDGE`, `MIRRORED_REPEAT` | `Repeat`, `Clamp`, `Mirror` |
| — | `Anisotropy = TextureAnisotropy`, `MaxSize = TextureMaxSize`, `Usage` from first use (§6) |

NVRHI's sampler has no LOD clamp (its Vulkan backend always sets `minLod 0, maxLod FLT_MAX`,
vulkan-texture.cpp:870–871 **[V]**), so "no mipmaps" must be expressed by not generating mip levels.

### 11.11 Names

Every name (`mesh.name`, `material.name`, `node.name`, …) is copied to `std::string` and passed
through `cgltf_decode_string` (JSON escapes such as `é`; cgltf stores raw token text). The
result is UTF-8. Unicode❤♻Test covers file, material and mesh names.

### 11.12 Extensions

| Extension | Status |
|-----------|--------|
| `KHR_texture_transform`, `KHR_materials_emissive_strength`, `KHR_mesh_quantization` | supported (quantised attributes go through the same unpacking) |
| `KHR_lights_punctual` | supported when `ImportLights` |
| `KHR_materials_unlit`, other `KHR_materials_*`, `KHR_materials_variants` | parsed by cgltf, ignored with info |
| `EXT_mesh_gpu_instancing` | ignored (one instance rendered), warning |
| `KHR_draco_mesh_compression`, `EXT_meshopt_compression`, `KHR_texture_basisu`, `EXT_texture_webp` | unsupported; fall back to uncompressed data when present |

If any `extensionsRequired` entry is not in the first three rows plus `KHR_lights_punctual`, the
import fails with a message listing them (the spec requires loaders to fail).

### 11.13 Error and warning reporting

Every message carries: file path, object kind and index/name (`mesh 3 "Wheel" primitive 1`), reason.
Severity: `Error` = the asset or sub-asset failed; `Warning` = data changed or ignored; `Info` =
unsupported optional feature. Messages are aggregated (one line per kind per file with a count when
repeated).

---

## 12. Textures (stb_image v2.34)

### 12.1 Decoding

```text
bytes (≤ INT_MAX: stb uses int sizes)
 → info = stbi_info2_from_memory(bytes, size)        // type, x, y, comp, is_16_bit, is_hdr [V] l.536-549
 → reject: type == STBI_type_unsupported, x or y == 0, x*y*4 overflow
 → is_hdr:  only via EnvironmentMap importer (stbi_loadf_from_memory, desired_channels = 3)
 → is_16_bit: stbi_load_16_from_memory(…, desired_channels = 4)
 → else:    stbi_load_from_memory(…, desired_channels = 4)
 → nullptr: error "stb_image: <stbi_failure_reason()>" + path
```

- `desired_channels = 4` expands grey, grey+alpha and RGB (alpha 255/65535); `channels_in_file`
  is kept as metadata (`HasAlpha = comp is 2 or 4 and any alpha < max`).
- `STBI_MAX_DIMENSIONS` defaults to 2^24 (stb_image.h:856–858 **[V]**); define it as `32768` in
  `StbImageImpl.cpp`. Sources larger than `MaxSize` are downsampled on the CPU by repeated 2×2 box
  filtering (in linear space for sRGB data) until they fit.
- 8-bit: `Usage: Color` → `RGBA8_SRGB`; `Normal`/`Linear` → `RGBA8_UNORM`. `FlipGreen` inverts G.
- **16-bit**: no 16-bit sRGB GPU format exists (and the spec discourages 16-bit sRGB PNGs
  **[S]** l.2470–2475). `Color` → decode with the exact sRGB EOTF to `RGBA16_FLOAT` (linear);
  `Normal`/`Linear` → `RGBA16_UNORM`.
- Formats: PNG, JPEG (baseline/progressive; no 12-bit, no arithmetic coding), TGA, BMP. GIF/PSD/PNM
  are compiled out (`STBI_ONLY_PNG`, `STBI_ONLY_JPEG`, `STBI_ONLY_TGA`, `STBI_ONLY_BMP`,
  `STBI_ONLY_HDR`).
- No vertical flip, ever (top-left first matches glTF UVs and the GPU texture origin).

```cpp
struct TextureSpecification
{
	uint32_t Width = 1, Height = 1;
	TextureFormat Format = TextureFormat::RGBA8_SRGB; // RGBA8_SRGB | RGBA8_UNORM | RGBA16_UNORM | RGBA16_FLOAT | R8_UNORM
	bool GenerateMipmaps = true;
	TextureFilter Filter = TextureFilter::Trilinear;
	uint32_t Anisotropy = 8;
	TextureWrap WrapU = TextureWrap::Repeat, WrapV = TextureWrap::Repeat;
};

class Texture2D : public Asset
{
public:
	MP_ASSET_TYPE(Texture2D)
	const TextureSpecification& GetSpecification() const { return m_Specification; }
	const Buffer& GetPixels() const { return m_Pixels; }  // mip 0, tightly packed rows
	void ReleaseCpuData();                               // called by the renderer after upload when !ReadWrite
private:
	TextureSpecification m_Specification;
	Buffer m_Pixels;
};
```

### 12.2 Mipmaps

Generated on the GPU by the renderer at upload (SceneRenderer §11.1): full chain,
`floor(log2(max(w, h))) + 1` levels, exact box filter including odd dimensions, sRGB-correct
(hardware decode on read, encode on write). Uncompressed textures store no mips; block-compressed
ones store their whole chain, made on the CPU before encoding ([AssetPipeline.md](AssetPipeline.md) §4.3).

### 12.3 Environment maps (`.hdr`)

- `stbi_loadf_from_memory(…, desired_channels = 3)` returns linear floats (RGBE decode, no gamma
  applied to HDR files). Three channels keep a 16k×8k source at 1.5 GiB; with four channels the
  loader's `stbi__mad4sizes_valid(width, height, req_comp, sizeof(float))` int-overflow check fails
  with "HDR image is too large" (stb_image.h:7063–7064 **[V]**).
- Downsample (2×2 box) until `width ≤ MaxSourceWidth`.
- Sanitise: NaN/Inf/negative → 0; clamp to 65504 (half-float max), then convert to `RGBA16_FLOAT`
  (alpha 1) with `glm::packHalf4x16`. Clamping is required: direct sun pixels in Poly Haven skies can
  exceed the half range and would become `inf`, then NaN in convolution. The bundled HDRIs peak at
  54.1 (kloppenheim), 526 (studio_small_09) and 6480 (venice_sunset) **[T]**, all within range.
- `EnvironmentMap` holds `{ Width, Height, RGBA16F pixels, CubeSize }`; IBL precomputation happens on
  the GPU (SceneRenderer §10.5).

---

## 13. Built-in primitive meshes

All primitives: unit-scale like Unity, centred at the origin (pivot at the centre), counter-clockwise
front faces seen from outside, unit normals, MikkTSpace-compatible tangents with `w = +1`, UV
(0,0) = top-left of the image as seen from outside with the face's "up" direction up, `UV1 = UV0`,
colour white, 32-bit indices on the CPU. Generated in `Mesh/PrimitiveMeshes.cpp` with `double`
trigonometry rounded to `float` (bit-stable on all compilers).

**Grid triangulation rule** (used by every parametric surface): for a quad with corners
`a = (i, j)` top-left, `b = (i+1, j)` top-right, `c = (i, j+1)` bottom-left,
`d = (i+1, j+1)` bottom-right in UV space, emit `(a, c, d)` and `(a, d, b)`. When `u` grows to the
right and `v` downwards as seen from outside, these are counter-clockwise.

**Tangent rule**: `T = normalize(∂P/∂u)`; with `u` rightwards and `v` downwards,
`cross(N, T)` points to decreasing `v` (image up), so `w = +1`.

| Mesh | Parameters | Vertices | Indices |
|------|------------|----------|---------|
| Cube | size 1 | 24 | 36 |
| Sphere | r 0.5, 32 segments, 16 rings | 559 | 2880 |
| Plane | 10×10 in XZ, 10×10 cells, +Y | 121 | 600 |
| Quad | 1×1 in XY, faces +Z | 4 | 6 |
| Cylinder | r 0.5, height 2, 32 segments, capped | 132 | 384 |
| Capsule | r 0.5, height 2, 32 segments, 8 rings per hemisphere | 592 | 3072 |
| Cone | base r 0.5, height 1 (y −0.5…0.5), 32 segments | 98 | 192 |
| Torus | major R 0.375, minor r 0.125 (outer radius 0.5), 32×16 | 561 | 3072 |

**Cube.** Six faces with (N, R = u-direction, U = up = −v-direction), `cross(N, R) = U`:

| Face | N | R | U |
|------|---|---|---|
| +X | (1,0,0) | (0,0,−1) | (0,1,0) |
| −X | (−1,0,0) | (0,0,1) | (0,1,0) |
| +Y | (0,1,0) | (1,0,0) | (0,0,−1) |
| −Y | (0,−1,0) | (1,0,0) | (0,0,1) |
| +Z | (0,0,1) | (1,0,0) | (0,1,0) |
| −Z | (0,0,−1) | (−1,0,0) | (0,1,0) |

Corners `0.5·N ± 0.5·R ± 0.5·U`: TL = `−R +U` uv (0,0), TR = `+R +U` (1,0), BL = `−R −U` (0,1),
BR = `+R −U` (1,1); tangent `(R, +1)`; indices by the grid rule.

**Sphere / UV parametrisation** (θ polar from +Y, φ around Y):
`P = r·(sinθ·sinφ, cosθ, sinθ·cosφ)`, `N = P / r`, `T = (cosφ, 0, −sinφ)`, `u = φ/2π`, `v = θ/π`.
At φ = 0 the surface faces +Z and grows towards +X with φ, so the texture is not mirrored when seen
from outside. Rings `j = 1…15` (θ = πj/16) have 33 vertices (φ = 2πi/32, i = 0…32; seam
duplicated). Each pole has 32 vertices (one per segment) at `u = (i + 0.5)/32`, `v = 0` (top) or 1,
normal ±Y, tangent at φ = 2π(i + 0.5)/32. Triangles: top fan `(pole_i, ring1_i, ring1_{i+1})`,
bands by the grid rule, bottom fan `(ring15_i, pole_i, ring15_{i+1})`.

**Plane.** `P = (−5 + 10u, 0, −5 + 10v)`, u, v ∈ {0, 0.1, …, 1}; N = +Y; T = +X. Seen from above
with −Z up on screen, `u` grows right and `v` down.

**Quad.** TL (−0.5, 0.5, 0) uv (0,0), TR (0.5, 0.5, 0) (1,0), BL (−0.5, −0.5, 0) (0,1),
BR (0.5, −0.5, 0) (1,1); N = +Z; T = +X; indices (TL, BL, BR), (TL, BR, TR).

**Cylinder.** Side: `P = (0.5·sinφ, 1 − 2v, 0.5·cosφ)`, `N = (sinφ, 0, cosφ)`, `T = (cosφ, 0, −sinφ)`,
33 × 2 vertices, grid rule. Caps (separate vertices, planar UV): top `N = +Y`, centre + 32 rim
vertices, `uv = (0.5 + x, 0.5 + z)` (x, z ∈ [−0.5, 0.5]), `T = +X`, triangles
`(centre, rim_i, rim_{i+1})`; bottom `N = −Y`, `uv = (0.5 + x, 0.5 − z)`, `T = +X`, triangles
`(centre, rim_{i+1}, rim_i)` (rim_i at φ = 2πi/32).

**Capsule.** Hemisphere centres (0, ±0.5, 0). Rings: top pole (32 vertices), top hemisphere
θ_k = (π/2)·k/8 for k = 1…8, bottom hemisphere θ = π/2 + (π/2)·k/8 for k = 0…7, bottom pole. Ring
vertex `N = (sinθ·sinφ, cosθ, sinθ·cosφ)`, `P = centre(θ ≤ π/2 ? top : bottom) + 0.5·N`; the band
between the two equator rings is the cylinder. `v` = arc length from the top pole / total arc length
(`π·0.5 + 1`). Triangulation as for the sphere.

**Cone.** Apex (0, 0.5, 0), base ring y = −0.5. Side normal `N = normalize(sinφ, 0.5, cosφ)` (height
1, radius 0.5), `T = (cosφ, 0, −sinφ)`. 32 apex vertices (u = (i + 0.5)/32, v = 0, normal at that φ) plus
33 base vertices (v = 1); triangles `(apex_i, base_i, base_{i+1})`. Base cap as the cylinder's
bottom cap (centre + 32 rim vertices).

**Torus.** `P = ((R + r·cosψ)·sinφ, r·sinψ, (R + r·cosψ)·cosφ)` with `φ = 2πu`, `ψ = −2πv`
(minus so that `v` grows downwards on the outer side), `N = (cosψ·sinφ, sinψ, cosψ·cosφ)`,
`T = (cosφ, 0, −sinφ)`; 33 × 17 vertices (seams duplicated); grid rule.

Bounds: Cube ±0.5; Sphere r 0.5; Plane ±5 × 0 × ±5; Quad ±0.5 × ±0.5 × 0; Cylinder and Capsule
r 0.5 × ±1; Cone r 0.5 × ±0.5; Torus r 0.5 × ±0.125. These match the collider defaults (Box size 1,
Sphere radius 0.5, Capsule height 2 radius 0.5).

---

## 14. Fonts: SDF atlas (stb_truetype v1.28, stb_rect_pack v1.02)

### 14.1 Import

```text
bytes → offset = stbtt_GetFontOffsetForIndex(bytes, FontIndex)   (-1 → error; .ttc collections supported)
      → stbtt_InitFont(&info, bytes, offset) == 0 → error
      → info.cff.size != 0 → error (CFF outlines, see below)
scale = stbtt_ScaleForMappingEmToPixels(&info, GlyphSize)          // em size in pixels
stbtt_GetFontVMetrics(&info, &ascent, &descent, &lineGap)          // font units
for each codepoint in the character sets (+ U+FFFD, '?'):
	glyph = stbtt_FindGlyphIndex(&info, cp); 0 → missing (skipped, logged once with the count)
	stbtt_GetGlyphHMetrics(&info, glyph, &advance, &leftBearing)
	sdf = stbtt_GetGlyphSDF(&info, scale, glyph, Padding, 128, 128.0f / Padding, &w, &h, &xoff, &yoff)
	      (NULL for empty glyphs such as space: metrics only; free with stbtt_FreeSDF)
pack: stbrp rects (w + 1, h + 1) — 1-texel gutter — into 512², 1024², 2048², 4096² (≤ AtlasMaxSize);
      stbrp_init_target with num_nodes = width; failure at the maximum → error "reduce GlyphSize or character set"
kerning: for each pair (a, b) in the set: k = stbtt_GetGlyphKernAdvance(&info, ga, gb); store k ≠ 0
```

- **SDF encoding**: `onedge_value = 128`, `pixel_dist_scale = 128 / Padding`: values > 128 are
  inside, ±`Padding` pixels map to 0…255 (stb_truetype.h:965–1013 **[V]**). The renderer's edge value
  is 128/255 (SceneRenderer §12.13).
- **CFF fonts are rejected.** `stbtt_GetGlyphSDF` and its winding test only handle line and
  quadratic segments; cubic segments of CFF (`.otf` PostScript-flavoured) outlines are silently ignored,
  producing broken fields (stb_truetype.h:4584–4640, 4738–4756 **[V]**). Known gap: rasterise at high
  resolution with `stbtt_MakeGlyphBitmap` (which handles cubics) and compute an exact Euclidean
  distance transform.
- **Kerning**: stb_truetype reads GPOS pair adjustments (lookup types 2 and 9) through
  `stbtt_GetGlyphKernAdvance` (stb_truetype.h:2583–2596 **[V]**). `stbtt_GetKerningTable` reads only
  the legacy `kern` table, which Inter does not have: `stbtt_GetKerningTableLength = 0`, but
  `GetCodepointKernAdvance('A','V') = -140` font units and 935 non-zero ASCII pairs computed in 1.2 ms
  **[T]**. So compute pairs with `stbtt_GetGlyphKernAdvance`.
- Cost: 94 ASCII glyphs at 48 px, padding 6: 112,634 SDF texels in 40 ms **[T]**; Latin-1 roughly
  doubles it. Cached per import; fine at start-up for `Builtin/Inter`.
- stb_rect_pack sorts with a tie-break on the original index (stb_rect_pack.h:525–538 **[V]**), so
  packing is deterministic for identical glyph sizes.
- stb_truetype is documented as unsafe on untrusted fonts (stb_truetype.h:6 **[V]**): fonts are
  project content, never downloaded at run time.

### 14.2 Data

```cpp
struct FontGlyph
{
	uint32_t Codepoint;
	glm::u16vec4 AtlasRect;     // x, y, w, h in texels (incl. padding)
	glm::vec4 PlaneBounds;      // left, top, right, bottom in em units relative to the pen; y down
	float Advance;              // em units
};

class Font : public Asset
{
public:
	MP_ASSET_TYPE(Font)
	float GetAscent() const, GetDescent() const, GetLineGap() const;   // em units
	const FontGlyph* FindGlyph(uint32_t codepoint) const;              // falls back to U+FFFD, then '?'
	float GetKerning(uint32_t left, uint32_t right) const;             // em units, 0 if none
	uint32_t GetGlyphSize() const, GetPadding() const;
	const Buffer& GetAtlas() const; uint32_t GetAtlasSize() const;     // R8_UNORM, square
};
```

`PlaneBounds = (xoff, yoff, xoff + w, yoff + h) / GlyphSize`; `Advance = advance · scale / GlyphSize`;
metrics similarly divided by the em size. Glyph lookup is a sorted vector + binary search; kerning an
`std::unordered_map<uint64_t, float>` keyed `(left << 32) | right`. Character sets: `BasicLatin`
U+0020–007E, `Latin1Supplement` U+00A0–00FF, `GeneralPunctuation` (U+2013, 2014, 2018, 2019, 201C,
201D, 2022, 2026, 20AC), plus `CustomCharacters` (UTF-8).

Layout (UTF-8 decoding, kerning, line breaks, alignment, anchors) is CPU code in the Renderer
(`TextLayout`, SceneRenderer §12.13).

---

## 15. Audio clip metadata (miniaudio 0.11.26)

The Asset module records metadata and settings; decoding and streaming belong to the Audio module.

```cpp
struct AudioClipInfo
{
	AudioCodec Codec;        // Wav, Flac, Mp3, Vorbis (sniffed by the decoder, not by extension)
	uint32_t Channels = 0;
	uint32_t SampleRate = 0;
	uint64_t LengthFrames = 0;
	double Duration = 0.0;   // LengthFrames / SampleRate
	uint64_t DecodedSizeBytes = 0; // LengthFrames * Channels * sizeof(float)
};
```

Procedure: read the file with `FileSystem` (UTF-8 safe), then
`ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);`
`ma_decoder_init_memory(bytes, size, &config, &decoder)`;
`ma_decoder_get_data_format(&decoder, &format, &channels, &sampleRate, nullptr, 0)`;
`ma_decoder_get_length_in_pcm_frames(&decoder, &length)`; `ma_decoder_uninit`
(miniaudio.h:10049–10102 **[V]**).

- `ma_decoder_get_length_in_pcm_frames` decodes the whole file for MP3, and returns **0 for Vorbis
  decoders in push mode** (miniaudio.h:10095 and 66246 **[V]**). If it returns 0 (or an error) for a
  non-empty file, count frames by decoding to the end with `ma_decoder_read_pcm_frames` into a
  scratch buffer (import time only; cached in `AssetDatabase.yaml`).
- Vorbis support exists only if `stb_vorbis.c` is included before the miniaudio implementation
  (`STB_VORBIS_INCLUDE_STB_VORBIS_H` guard, miniaudio.h:65546 **[V]**); that is the Audio module's
  build glue.
- `LoadType: Auto` streams when `DecodedSizeBytes > 1 MiB` (Architecture §4.10).
- Failure (`MA_*` error code) → error with `ma_result_description(result)`.

---

## 16. Error handling summary

| Situation | Behaviour |
|-----------|-----------|
| Source file missing | `State = Missing`; `GetAsset` returns `nullptr` once-logged; references stay |
| `.meta` unparsable | warning; the original is renamed `<name>.meta.corrupt`, a new meta is created (new handle); the editor shows the asset as "re-created meta" |
| Import throws a third-party exception (yaml-cpp) | caught inside the importer, converted to `Result` error; never crosses the module |
| Unsupported required glTF extension | import fails with the list |
| Partial glTF failures (one primitive/texture) | that piece skipped/missing, rest imported, warnings |
| Image decode failure | texture sub-asset `Failed`; materials use the default texture |
| Out-of-range settings in `.meta` | clamped, warning |
| Duplicate handles | §3 |
| Path case mismatch in references | resolved with warning (§7.5) |

No `MP_CORE_ASSERT` on any of these: assertions are for programmer errors only (AGENTS.md).

---

## 17. Test plan

All CPU tests run in `Melaphyre-Tests/Asset/` (doctest), deterministic: fixed handle seed, no
wall-clock, no network. Test assets live in `Melaphyre-Tests/Assets/` (committed, see §18).

### 17.1 Unit tests (no GPU)

- **AssetHandle**: ranges, memory bit, generator determinism with a seed, collision retry.
- **AssetPath**: normalisation, `..` rejection, `#Mesh0` / `#Mesh:Name` parsing, case-insensitive
  fallback with warning, ambiguity error.
- **.meta**: write → read round-trip byte-identical; key order; unknown keys warned; newer
  `FileVersion` refused; atomic write (temp file removed on success).
- **Registry**: duplicate-handle resolution rule; `AssetRegistry.yaml` round-trip; runtime manager
  never writes (spy file system).
- **Watcher** (with a fake clock and an in-memory directory snapshot provider): debounce (two equal
  polls), move with `.meta`, move by hash without `.meta`, removed → missing, `.meta` edit →
  re-import; no sleeps.
- **Base64**: RFC 4648 vectors, padding, invalid characters, empty payload.
- **Primitive meshes**: vertex/index counts (§13 table), all normals unit, tangents orthogonal to
  normals (|dot| < 1e-5), `w = +1`, every triangle counter-clockwise from outside
  (`dot(cross(p1 - p0, p2 - p0), averageNormal) > 0`), bounds as listed, UV ranges [0,1], no
  degenerate triangles; MikkTSpace on Cube/Plane/Quad reproduces the analytic tangents exactly.
- **MikkTSpace wrapper**: the +Z quad gives `T = +X, w = +1` (regression for the v-flip); a mirrored-UV
  quad gives `w = −1`; welding keeps vertex counts for the cube and splits across UV mirror seams.
- **Accessors** (synthetic corpus, §17.3): u8/u16/u32 indices, unorm8/unorm16 UVs, snorm8/snorm16
  clamping (−128 → −1.0), no-bufferView zeros, sparse over interleaved base (cgltf stride bug
  regression), sparse with no base view, sparse index accessor, unsorted sparse indices rejected.
- **Topology**: strip and fan conversions against hand-computed index lists; degenerate removal;
  points/lines skipped with a warning.
- **Materials**: defaults when `pbrMetallicRoughness` absent; `normalTexture` absent keeps
  `NormalScale = 1`; `emissive_strength` absent → 1; sRGB encoding of factors; KHR_texture_transform
  rows for the README example (offset (0,1), rotation π/2, scale 0.5 maps the unit square onto
  u∈[0,0.5], v∈[0.5,1]); sampler mapping table.
- **Images**: data URI decode, percent-encoded and JSON-escaped relative URIs, `..` escape rejected,
  16-bit PNG + sRGB → RGBA16F linear values (exact EOTF), 16-bit linear → RGBA16_UNORM, grey PNG
  expansion, JPEG round-trip through `stbi_write_jpg_to_func` (tolerance ±6), truncated PNG → error
  without crash, `MaxSize` downsampling.
- **HDR**: bundled HDRIs load (2048×1024 / 1024×512, `is_hdr`), clamping of synthetic 1e6 → 65504,
  NaN → 0.
- **Fonts**: Inter imports; glyph count; `PlaneBounds` of 'A' inside the em box; kerning('A','V') < 0;
  CFF rejection: the importer first checks the sfnt version tag (`'OTTO'` = CFF-flavoured OpenType)
  before `stbtt_InitFont`, then `info.cff.size`; test the tag check with a 12-byte header buffer;
  atlas packing deterministic (identical atlas bytes for two imports in one process).
- **Audio**: generated WAV (sine, 48 kHz stereo, written by the test with miniaudio's encoder or a
  hand-written RIFF header) → channels, rate, exact frame count, `Auto` streaming threshold.
- **Model description**: OrientationTest node TRS; matrix decomposition; scene selection rules;
  NegativeScaleTest negative determinants preserved; Unicode names.

### 17.2 Integration tests with Khronos samples

| Sample | Assertions |
|--------|-----------|
| Box (GLB) | 1 mesh, 1 submesh, 24 vertices, 36 indices; bounds ±0.5 |
| BoxInterleaved | identical `MeshData` to Box (interleaved strides) |
| TriangleWithoutIndices | 1 triangle; flat normals generated; default material |
| SimpleSparseAccessor | positions equal to the README's substituted values |
| MeshPrimitiveModes | triangles/strip/fan imported with the expected triangle counts; 4 line/point primitives skipped with warnings |
| TextureCoordinateTest (glTF, GLB, Embedded) | the three variants produce identical meshes and identical decoded texture bytes (external file vs bufferView vs data URI) |
| NormalTangentMirrorTest | regenerated tangents (`Tangents: Generate`) match the authored ones: angle < 1° for 99% of vertices and equal sign for 100% |
| TextureTransformTest | every material's transform rows equal the expected values |
| EmissiveStrengthTest | `EmissiveIntensity` values as authored |
| TextureSettingsTest | sampler mapping and `DoubleSided` |
| NegativeScaleTest | node scales negative; determinant signs |
| Unicode❤♻Test | loads through a UTF-8 path on Windows; names decoded |

Each test also asserts **no errors** and the exact list of warnings.

### 17.3 Synthetic glTF corpus

`Melaphyre-Tests/Assets/glTF/Synthetic/generate.py` (pure Python, deterministic, committed together
with its output) writes small `.gltf` files with embedded base64 buffers covering: every index type;
normalized and quantised attributes (`KHR_mesh_quantization`); sparse cases above; `TEXCOORD_1` used
by `occlusionTexture`; `KHR_texture_transform.texCoord` override; data-URI PNG (generated with
`zlib` + CRC); 16-bit and grey PNGs; percent-encoded and `\/`-escaped URIs; a missing external file;
`extensionsRequired: [KHR_draco_mesh_compression]`; a node with `matrix`; malformed files (truncated
GLB header, wrong chunk magic, invalid JSON, accessor out of bounds, index out of range, node cycle,
huge `count` without bufferView). Malformed files must fail with the expected `cgltf_result` or our
error, never crash (run the whole corpus under ASan in the Linux CI preset when available).

### 17.4 Determinism and cross-platform notes

- CPU float results (MikkTSpace, SDF, half conversion) may differ in the last bits between compilers
  (FMA contraction: GCC contracts by default in GNU modes, Clang `-ffp-contract=on`, MSVC does not).
  Tests compare floats with tolerances (positions 1e-6 relative, tangents 1e-4, SDF ±1 LSB) and
  never hash float-derived data across platforms. Recommendation for the build owner: compile engine
  code with `-ffp-contract=off` on GCC/Clang to match MSVC.
- Paths: case-sensitive file systems (Linux), NFD-normalised names on HFS+ (macOS; compared
  byte-wise, a documented limitation), 2 s timestamp granularity on FAT/exFAT (the debounce still
  works because size usually changes; a same-size edit within 2 s is missed until the next change).

---

## 18. Khronos glTF-Sample-Assets selection

Source repository: `KhronosGroup/glTF-Sample-Assets` branch `main`. File URL pattern:
`https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/main/Models/<Model>/<Variant>/<File>`.
Licenses verified 2026-12-04 from each model's `LICENSE.md` (auto-generated, SPDX) and the `Legal`
section of its `README.md`, both at `…/main/Models/<Model>/`. Sizes are HTTP `Content-Length` of the
listed files (HEAD requests; nothing was downloaded into the repository).

When vendoring into `Melaphyre-Tests/Assets/glTF/<Model>/`, copy the model's `LICENSE.md` and
`README.md` next to it (CC-BY-4.0 requires attribution), add a row to an index file
`Melaphyre-Tests/Assets/glTF/README.md`, and record SHA-256 hashes of the downloaded files.

### 18.1 Core test set (≈1.79 MB)

| Model | Variant / files (bytes) | License (SPDX) | Attribution | Covers |
|-------|-------------------------|----------------|-------------|--------|
| Box | `glTF-Binary/Box.glb` (1,664) | CC-BY-4.0 | © 2017 Cesium | GLB basics |
| BoxInterleaved | `glTF-Binary/BoxInterleaved.glb` (1,632) | CC-BY-4.0 | © 2017 Cesium | byteStride |
| TriangleWithoutIndices | `glTF-Embedded/TriangleWithoutIndices.gltf` (804) | CC0-1.0 | Marco Hutter | non-indexed, no normals, no material, data URI buffer |
| SimpleSparseAccessor | `glTF-Embedded/SimpleSparseAccessor.gltf` (1,683) | CC-BY-4.0 ¹ | © 2017 Marco Hutter | sparse |
| MeshPrimitiveModes | `glTF-Embedded/MeshPrimitiveModes.gltf` (4,374) | CC0-1.0 | Marco Hutter | all 7 modes |
| TextureCoordinateTest | `glTF/TextureCoordinateTest.gltf` (15,191) + `.bin` (648) + `TextureCoordinateTemplate.png` (7,284); `glTF-Binary/TextureCoordinateTest.glb` (14,232); `glTF-Embedded/TextureCoordinateTest.gltf` (25,772) | CC0-1.0 | © 2017 AGI (Ed Mackey) | external / bufferView / data-URI images; UV orientation |
| NormalTangentMirrorTest | `glTF-Binary/NormalTangentMirrorTest.glb` (1,567,084) | CC-BY-4.0 | © 2018 AGI (Ed Mackey) | authored tangents, mirrored UVs |
| TextureTransformTest | `glTF/TextureTransformTest.gltf` (9,179) + `.bin` (136) + `UV.png` (12,345), `Arrow.png` (867), `Correct.png` (2,457), `NotSupported.png` (3,291), `Error.png` (2,273) | CC0-1.0 | © 2018 Microsoft | KHR_texture_transform (offset, rotation, scale), clamp sampler without mips |
| EmissiveStrengthTest | `glTF-Binary/EmissiveStrengthTest.glb` (10,668) | CC-BY-4.0 | © 2022 AGI (Ed Mackey) | KHR_materials_emissive_strength |
| TextureSettingsTest | `glTF-Binary/TextureSettingsTest.glb` (42,840) | CC-BY-4.0 | © 2017 AGI (Ed Mackey) | samplers, double-sided |
| NegativeScaleTest | `glTF-Binary/NegativeScaleTest.glb` (62,568) | CC-BY-4.0 | © 2023 AGI (Ed Mackey) | mirrored transforms, winding |
| Unicode❤♻Test | `glTF/Unicode❤♻Test.gltf` (2,711) + `Unicode❤♻Binary.bin` (152) + `Unicode❤♻Texture.png` (4,203) | CC0-1.0 | Viktor Kovács | UTF-8 file names and object names |

¹ SimpleSparseAccessor: `LICENSE.md` and the README `Legal` section say CC-BY-4.0, but the README's
older "License Information" paragraph says "Public domain (CC0)". Treat it as **CC-BY-4.0** (the
stricter, machine-generated statement).

### 18.2 Render-test extras (≈4.88 MB, Phase 3)

| Model | File (bytes) | License | Attribution | Covers |
|-------|--------------|---------|-------------|--------|
| NormalTangentTest | `glTF-Binary/NormalTangentTest.glb` (1,796,996) | CC0-1.0 | © 2018 AGI | generated tangents |
| AlphaBlendModeTest | `glTF-Binary/AlphaBlendModeTest.glb` (2,978,812) | CC-BY-4.0 | © 2018 AGI | alpha modes, cutoff |
| OrientationTest | `glTF-Binary/OrientationTest.glb` (38,920) | CC-BY-4.0 | © 2017 (author "Unknown", credit "Khronos") | node rotations |
| VertexColorTest | `glTF-Binary/VertexColorTest.glb` (26,220) | CC-BY-4.0 | © 2018 AGI | COLOR_0 |
| TextureEncodingTest | `glTF-Binary/TextureEncodingTest.glb` (21,612) | CC0-1.0 | lexaknyazev | sRGB vs linear transfer |
| TextureLinearInterpolationTest | `glTF-Binary/TextureLinearInterpolationTest.glb` (13,468) | CC0-1.0 | lexaknyazev | filtering after sRGB decode |

### 18.3 FeatureTest project

| Model | File (bytes) | License | Attribution |
|-------|--------------|---------|-------------|
| WaterBottle | `glTF-Binary/WaterBottle.glb` (8,966,700) | CC0-1.0 | © 2017 Microsoft |
| BoomBox (optional, emissive panel) | `glTF-Binary/BoomBox.glb` (10,614,184) | CC0-1.0 | © 2017 Microsoft |

### 18.4 Deliberately excluded

| Model | Reason |
|-------|--------|
| DamagedHelmet (3,773,916 B) | `LICENSE.md` lists **CC-BY-NC-4.0** (non-commercial) for the original model by theblueturtle_ in addition to CC-BY-4.0: not acceptable in an engine repository |
| BoxTextured, BoxTexturedNonPowerOfTwo | texture contains the Cesium logo (trademark excluded from the license, "non-Khronos mark" issue tag); TextureCoordinateTest covers the same image paths |
| MultiUVTest | texture contains the glTF logo (Khronos trademark); `TEXCOORD_1` is covered by the synthetic corpus |
| MetalRoughSpheres (11,221,356 B) | too large for unit tests; the FeatureTest scene builds a metal/roughness grid from `Builtin/Sphere` |

---

## 19. Open issues for review

1. Move `AssetHandle`, `AssetType`, `Asset` to Core and `Prefab` to Scene (§2); update Architecture.
2. Colour convention: `Color3/Color4` fields are sRGB-encoded (§11.10); state it in Architecture §4.4.
3. Material format additions: `*MapUVSet`, `UVRotation` (§11.10); update Architecture §5.
4. Reword "`Texture2D::GetGPUTexture()`" in §4.7 to `RenderResourceCache` (§4).
5. Known gaps to add to the Roadmap when code references them: async imports, import artifact cache,
   CFF fonts, model instances linked to their source (prefab-like apply/revert), BCn compression,
   KTX2/WebP/Draco/meshopt.
