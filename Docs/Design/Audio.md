# Audio design (miniaudio 0.11.26)

Implementation-ready design for `Melaphyre/Audio` (Architecture §4.10) and the `AudioClip` asset
(Architecture §4.7). It is written against `Melaphyre/vendor/miniaudio` (0.11.26, upstream
`877ea4a7c260`) and the bundled `extras/stb_vorbis.c` (stb_vorbis 1.22). Every API named here was
read in that copy. Claims marked **[verified]** were exercised on 2026-12-04 with a throwaway MSVC
14.52 build of the vendored sources (implementation TU exactly as in §2) under `build/research/`
(since deleted); results are in §16. **[unverified]** marks Linux/macOS behaviour that could not be
run on this machine.

Contents: 1 Scope · 2 Build integration · 3 Module layout · 4 AudioEngine · 5 Resource manager and
file access · 6 AudioClip asset · 7 Voices · 8 AudioSystem · 9 Spatialization · 10 Threading ·
11 Errors · 12 Platform notes · 13 Exported games · 14 Pitfalls · 15 Test plan ·
16 Verification log · 17 Contract changes this design needs · 18 Implementation notes

---

## 1. Scope

Phase 2 delivers: the global `AudioEngine` (device or offline), the `AudioClip` asset and importer
(WAV, FLAC, MP3, Ogg Vorbis), decoded and streamed playback, `AudioSystem` (an `ISceneSystem`) driving
`AudioSourceComponent`/`AudioListenerComponent` with Unity semantics (Play, Pause, UnPause, Stop,
PlayOneShot (per source and at a point), PlayOnAwake, isPlaying, time, volume, pitch, loop, 2D/3D, min/max
distance, logarithmic/linear rolloff, doppler), scene pause, and a deterministic offline mode for
tests and headless runs.

Out of scope (extension points): mixer groups/buses, effects (reverb zones, filters), HRTF,
occlusion, audio capture, device selection UI, voice virtualization/priorities.

## 2. Build integration

### 2.1 The implementation translation unit

The vendored `miniaudio.c` is only `#define MINIAUDIO_IMPLEMENTATION` + `#include "miniaudio.h"`.
miniaudio compiles its Vorbis backend **only if the stb_vorbis header was included before the
implementation** (`#ifdef STB_VORBIS_INCLUDE_STB_VORBIS_H` → `MA_HAS_VORBIS`, `miniaudio.h:65546`), so
compiling the vendored `miniaudio.c` gives WAV/FLAC/MP3 only. Do **not** compile it; compile this file
instead (build glue, outside the vendored folder so `vendor/miniaudio` stays pristine, e.g.
`Melaphyre/vendor/MiniaudioImplementation.c`, listed in `vendor/README.md`):

```c
/* Melaphyre build glue: the single miniaudio implementation, with Ogg Vorbis through stb_vorbis. */
#define STB_VORBIS_HEADER_ONLY
#include "miniaudio/extras/stb_vorbis.c"   /* declarations; defines STB_VORBIS_INCLUDE_STB_VORBIS_H */

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio/miniaudio.h"

#ifndef MA_HAS_VORBIS
#error "miniaudio was compiled without Vorbis support"
#endif

#undef STB_VORBIS_HEADER_ONLY
#include "miniaudio/extras/stb_vorbis.c"   /* stb_vorbis implementation (must follow miniaudio's) */
```

**[verified]**: this TU compiles with `cl /TC /W0 /MD`, `MA_HAS_VORBIS` is defined, and an Ogg file
decodes through `ma_decoder_init_memory` with the exact frame count.

CMake (owned by the build, Phase 1):

```cmake
add_library(miniaudio STATIC ${CMAKE_CURRENT_SOURCE_DIR}/MiniaudioImplementation.c)
target_include_directories(miniaudio SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})   # "miniaudio/miniaudio.h"
set_target_properties(miniaudio PROPERTIES LINKER_LANGUAGE C FOLDER "Vendor")
target_compile_definitions(miniaudio PUBLIC MA_NO_ENCODING MA_NO_GENERATION)       # PUBLIC: see ABI rule
if (APPLE)
    target_compile_definitions(miniaudio PRIVATE MA_NO_RUNTIME_LINKING)             # notarization (§12)
    target_link_libraries(miniaudio PRIVATE "-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox")
elseif (UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(miniaudio PRIVATE ${CMAKE_DL_LIBS} Threads::Threads m)
endif()
target_link_libraries(Melaphyre PRIVATE miniaudio)
```

- `project()` must enable `C` (`LANGUAGES C CXX`).
- Compile it with vendored-code flags (warnings off, no `/WX`) and **no precompiled header**: the
  engine PCH is C++ and would break a C TU (keep the file outside the engine's source glob, or set
  `SKIP_PRECOMPILE_HEADERS ON`).
- **ABI rule:** every `MA_*` option that changes the header (`MA_NO_*` feature switches, backend
  enables such as `MA_ENABLE_ONLY_SPECIFIC_BACKENDS`/`MA_NO_WASAPI`, which add or remove members of
  `ma_context`/`ma_device` in the header section, `miniaudio.h:6654`) must be a **PUBLIC** definition
  so every TU that includes `miniaudio.h` sees the same struct layouts. `MA_NO_RUNTIME_LINKING` only
  affects the implementation and may stay PRIVATE. `MA_USE_STDINT` must be a compiler flag, never a
  `#define` before the include (`miniaudio.h:692`).
- `MA_NO_ENCODING` and `MA_NO_GENERATION` trim unused code (tests write WAV files with their own tiny
  writer, §15). Keep decoding, the resource manager, the node graph, the engine and threading.
- miniaudio's header includes `<pthread.h>` on POSIX (`miniaudio.h:3907`). Engine public headers
  must not include `miniaudio.h`; it is included only by `.cpp` files of the Audio module and the
  `AudioClip` decoder (§3).

### 2.2 Compilers

- MSVC: compile as C (`/TC` is implied by the `.c` extension). The header disables C4201/C4214/C4324
  around its declarations; C++ TUs including it are clean at `/W4 /WX` **[verified]** (SYSTEM
  includes are still the rule for vendored headers).
- GCC/Clang: miniaudio recommends `-msse2`/`-mavx2` for its SIMD paths; x86-64 implies SSE2, AVX2
  paths stay disabled unless `-mavx2` is given (keep them disabled, same baseline reasoning as
  Physics §2). Link `-latomic` only if a 32-bit ARM target is ever added.

## 3. Module layout

| File | Module | Contents | Includes miniaudio |
|---|---|---|---|
| `Audio/AudioComponents.h` | Audio | `AudioSourceComponent`, `AudioListenerComponent`, `AudioRolloff { Logarithmic = 0, Linear }` (fields as Architecture §4.6, plus `DopplerLevel`, §17) | no |
| `Audio/AudioComponentRegistration.cpp` | Audio | `RegisterAudioComponents()`; methods `AudioSource.Play/Pause/UnPause/Stop/PlayOneShot`, runtime fields `isPlaying`, `time` | no |
| `Audio/AudioEngine.h/.cpp` | Audio | Static facade over `ma_engine` + `ma_resource_manager` (§4) | `.cpp` only |
| `Audio/AudioSystem.h/.cpp` | Audio | `ISceneSystem` per running scene (§8) | `.cpp` only |
| `Audio/Miniaudio/AudioVoice.h/.cpp` | Audio (private) | RAII `ma_sound` + data source (§7) | yes |
| `Audio/Miniaudio/MiniaudioFileSystem.h/.cpp` | Audio (private) | `ma_vfs` over UTF-8 `std::filesystem::path` (§5.3) | yes |
| `Audio/Miniaudio/MiniaudioLog.h/.cpp` | Audio (private) | `ma_log` callback → `MP_CORE_*` | yes |
| `Asset/AudioClip.h/.cpp` | Asset | `AudioClip` asset (§6) | no |
| `Asset/Importers/AudioClipImporter.h/.cpp` | Asset | Import, metadata, decoding through `ma_decoder` | `.cpp` only |

`AudioClip` lives in the Asset module because the module map puts Asset below Audio and
Architecture §4.7 lists the audio importer among the asset importers; Audio consumes clips, the
Asset module never calls Audio.

## 4. `AudioEngine`

### 4.1 API

```cpp
enum class AudioEngineMode { Device = 0, Offline };

struct AudioEngineSpecification
{
	AudioEngineMode Mode = AudioEngineMode::Device;
	uint32_t SampleRate = 0;                 // 0: device native (Device), 48000 (Offline)
	uint32_t Channels = 0;                   // 0: device native (Device), 2 (Offline)
	bool AutoPump = true;                    // Offline only: Update(ts) renders ts·SampleRate frames and discards them
	bool ManualJobProcessing = false;        // Offline only: resource manager without threads (deterministic tests)
	uint32_t VolumeSmoothingFrames = 256;    // ma_engine_config::defaultVolumeSmoothTimeInPCMFrames; 0 in tests
	uint32_t MaxVoices = 256;
	uint32_t ResourceJobThreads = 1;
};

class AudioEngine
{
public:
	static void Init(const AudioEngineSpecification& specification);   // never fatal: falls back to Offline
	static void Shutdown();
	static bool IsInitialized();

	static AudioEngineMode GetMode();
	static uint32_t GetSampleRate();
	static uint32_t GetChannels();
	static const std::string& GetBackendName();      // "WASAPI", "Core Audio", "PulseAudio", "Null", "Offline"
	static const std::string& GetDeviceName();

	static void SetMasterVolume(float volume);       // clamped to [0, 1], Lua Audio.masterVolume
	static float GetMasterVolume();

	static void Update(Timestep ts);                  // once per frame from Application (main thread)
	static uint64_t Render(std::span<float> interleavedOut);   // Offline only: tests drive the mixer
	static uint32_t GetLiveVoiceCount();
};
```

`Application` owns the lifetime: `Init` after logging and the platform layer, `Shutdown` after every
scene (and its `AudioSystem`) is destroyed. Headless applications (tests, batch, `--headless`)
use `Mode = Offline`. Private accessors for `AudioSystem`/`AudioVoice` (in
`Audio/Miniaudio/AudioEngineAccess.h`): `ma_engine* GetEngine()`, `ma_resource_manager*
GetResourceManager()`, `ma_sound_group* CreateGroup()`.

### 4.2 Initialization

`s_Data` is a file-static `Scope<AudioEngineData>` (stable addresses: miniaudio objects must never
move, miniaudio.h §1 "you must ensure the memory address of your objects remain the same").

```cpp
struct AudioEngineData
{
	ma_log Log;
	MiniaudioFileSystem FileSystem;        // first member: ma_vfs_callbacks
	ma_resource_manager ResourceManager;
	ma_engine Engine;
	AudioEngineSpecification Specification;
	std::vector<float> PumpBuffer;         // reused, no per-frame allocation
	double PumpRemainder = 0.0;
	std::string BackendName, DeviceName;
	bool LogInitialized = false, ResourceManagerInitialized = false, EngineInitialized = false;
};

void AudioEngine::Init(const AudioEngineSpecification& specification)
{
	s_Data = CreateScope<AudioEngineData>();
	ma_log_init(nullptr, &s_Data->Log);
	ma_log_register_callback(&s_Data->Log, ma_log_callback_init(&OnMiniaudioLog, nullptr));

	ma_resource_manager_config rm = ma_resource_manager_config_init();
	rm.pLog = &s_Data->Log;
	rm.pVFS = &s_Data->FileSystem;               // UTF-8 paths on every OS (§5.3)
	rm.decodedFormat = ma_format_f32;
	rm.decodedChannels = 0;                      // native: mono stays mono for spatialization
	rm.decodedSampleRate = 0;                    // native: the sound's engine node resamples
	rm.jobThreadStackSize = 1024 * 1024;         // stb_vorbis uses alloca; macOS secondary threads default to 512 KiB
	if (Offline && specification.ManualJobProcessing)
	{
		rm.jobThreadCount = 0;
		rm.flags = MA_RESOURCE_MANAGER_FLAG_NO_THREADING;   // implies NON_BLOCKING; waits process jobs inline
	}
	else
		rm.jobThreadCount = specification.ResourceJobThreads;
	ma_resource_manager_init(&rm, &s_Data->ResourceManager);   // check result

	ma_engine_config ec = ma_engine_config_init();
	ec.pResourceManager = &s_Data->ResourceManager;            // ours: the engine never uninits it
	ec.pLog = &s_Data->Log;                                    // also used for the device's context
	ec.listenerCount = 1;
	ec.defaultVolumeSmoothTimeInPCMFrames = specification.VolumeSmoothingFrames;
	ec.notificationCallback = &OnDeviceNotification;           // device thread: log only
	if (Offline)
	{
		ec.noDevice = MA_TRUE;
		ec.channels = specification.Channels ? specification.Channels : 2;    // required with noDevice
		ec.sampleRate = specification.SampleRate ? specification.SampleRate : 48000;
	}
	else
	{
		ec.channels = specification.Channels;      // 0 = native
		ec.sampleRate = specification.SampleRate;  // 0 = native
	}
	ma_result result = ma_engine_init(&ec, &s_Data->Engine);
	if (result != MA_SUCCESS && !Offline)
	{
		MP_CORE_WARN("Audio device unavailable ({}); audio runs offline and silent", ma_result_description(result));
		// retry with noDevice + AutoPump so game time still advances sounds (one-shots end, isPlaying works)
	}
	// Device mode: backend = ma_get_backend_name(ma_engine_get_device(&engine)->pContext->backend),
	// device = ma_engine_get_device(&engine)->playback.name; log one INFO line; warn if backend == ma_backend_null.
	ConfigureListener();   // §9: fixed at the origin looking down -Z
}
```

Facts this relies on (`miniaudio.h`, `ma_engine_init` at line 77795):

- With `noDevice`, `channels` and `sampleRate` are mandatory (`MA_INVALID_ARGS` otherwise).
- With a device, the engine adopts the device's channel count, sample rate and period size.
- `ma_engine_init` without `pContext` calls `ma_device_init_ex(NULL, 0, ...)`, which walks **every**
  backend including `ma_backend_null` and keeps the first device that opens. A machine without
  audio hardware therefore usually ends up on the Null backend (a real-time thread consuming audio
  silently), not on an error; log a warning when the backend is Null.
- The engine starts its device automatically (`noAutoStart = false`); `ma_engine_start` on a
  `noDevice` engine returns `MA_INVALID_OPERATION` **[verified]**.

Shutdown order: stop and destroy every voice and group (AudioSystems are already gone; assert the
live-voice counter is 0) → `ma_engine_uninit` (stops the device first, then the node graph) →
`ma_resource_manager_uninit` (posts the quit job, joins job threads) → `ma_log_uninit`.

### 4.3 Log bridge

`void OnMiniaudioLog(void* userData, ma_uint32 level, const char* message)` is called from the main
thread, the audio thread and job threads (`ma_log` serializes callbacks with its own mutex). Strip the
trailing `\n`; map `MA_LOG_LEVEL_ERROR` → `MP_CORE_ERROR`, `WARNING` → `MP_CORE_WARN`, `INFO`/`DEBUG`
→ `MP_CORE_TRACE`, prefixed `[miniaudio]`. The engine logger and `LogBuffer` must be thread-safe
(spdlog `_mt` sinks). Logging on the audio thread can block on the logger mutex; miniaudio only
logs there on errors, which is acceptable.

### 4.4 Offline rendering

```cpp
uint64_t AudioEngine::Render(std::span<float> out)
{
	MP_CORE_ASSERT(GetMode() == AudioEngineMode::Offline);
	ma_uint64 frames = out.size() / GetChannels(), read = 0;
	ma_engine_read_pcm_frames(&s_Data->Engine, out.data(), frames, &read);
	if (s_Data->Specification.ManualJobProcessing)
		while (ma_resource_manager_process_next_job(&s_Data->ResourceManager) == MA_SUCCESS) { }
	return read;
}
```

- In `NO_THREADING` mode `ma_resource_manager_process_next_job` returns `MA_NO_DATA_AVAILABLE` when
  the queue is empty (non-blocking) and `MA_CANCELLED` after the quit job. Processing jobs **after**
  each render keeps streams deterministic: a page consumed during a render is refilled before the next
  one (pages are 1 s, `MA_RESOURCE_MANAGER_PAGE_SIZE_IN_MILLISECONDS`); render in chunks ≤ 1 s
  **[verified: identical output checksums across runs]**.
- `AudioEngine::Update(ts)` with `AutoPump`: `frames = floor(remainder + ts · rate)`, render into
  `PumpBuffer` (resized only when it grows), keep the fractional remainder. This keeps headless runs in
  step with game time (fixed `ts` in `--frames N` runs gives deterministic audio state).
- The game clock: application frames are game frames in the runtime, not in the editor, whose
  `play.step`/`play.wait` run hundreds of paused, stepped play frames inside one application frame.
  Pumped per application frame (wall clock, at most 1 s) and with the paused scene's bus stopped, the
  editor never let one-shots finish: 256 short sounds in one session hit the voice limit (Phase 6
  acceptance). Now `EditorContext` holds an `AudioGameClock` (counted, survives `Init`/`Shutdown`):
  `Update` leaves the mixer alone, `RunPlayFrame` calls `AdvanceGameClock(dt)` after every play frame,
  and `AudioSystem::OnPauseChanged` keeps the bus running while paused when
  `IsDrivenByGameClock()` (no frames run, so nothing advances; stepped frames are heard). Devices are
  unaffected: real time drives them and a paused scene's bus stops.
- `ma_engine_get_time_in_pcm_frames` is the endpoint's local clock and did not advance while nothing
  was attached **[verified]**; nothing in this design depends on engine time.

## 5. Resource manager and file access

### 5.1 Why we own the resource manager

The engine would create one internally with `decodedSampleRate` = engine rate and the default VFS.
We create our own (§4.2) to control the VFS (UTF-8 paths), the job threads (deterministic tests),
the thread stack size and the shutdown order.

### 5.2 Decoded clips bypass the resource manager

The resource manager shares in-memory data buffers through a binary tree keyed by a **32-bit** hash of
the file path or registered name (`ma_resource_manager_data_buffer_node::hashedName32`,
`ma_hash_string_32`; the manual's "64-bit" is outdated). A collision silently plays another clip's
data. Decoded clips therefore never go through file-path loading or `ma_resource_manager_register_*`:
`AudioClip` owns its PCM (§6) and each voice wraps it in its own `ma_audio_buffer` (§7.1). Only
**streams** use the resource manager; streams do not use the tree (`ma_resource_manager_data_stream_init_ex`
posts a load job per instance).

### 5.3 UTF-8 paths: `MiniaudioFileSystem`

On Windows the default VFS opens `char*` paths with `CreateFileA`/`fopen` (active code page, not
UTF-8; `ma_default_vfs_open__win32`, `miniaudio.h:61325`): a UTF-8 path with non-ASCII characters
fails with `MA_DOES_NOT_EXIST` **[verified: "töne_日本.wav" fails through the default VFS, works with
the custom VFS]**. stb_vorbis' own `stb_vorbis_open_filename` uses `fopen` too, so the
`ma_decoder_init_file*` APIs are never used. The engine's VFS opens files through
`std::filesystem::path` built from UTF-8 (`char8_t`), portable C++ with no OS headers:

```cpp
struct MiniaudioFileSystem
{
	ma_vfs_callbacks Callbacks;            // must be the first member: miniaudio casts ma_vfs* to it
	MiniaudioFileSystem();                 // fills the callbacks below
};

static ma_result OnOpen(ma_vfs*, const char* path, ma_uint32 openMode, ma_vfs_file* outFile)
{
	*outFile = nullptr;
	if ((openMode & MA_OPEN_MODE_WRITE) != 0)
		return MA_ACCESS_DENIED;
	try
	{
		std::filesystem::path filePath(std::u8string_view(reinterpret_cast<const char8_t*>(path)));
		auto buffer = std::make_unique<std::filebuf>();
		if (!buffer->open(filePath, std::ios::in | std::ios::binary))
			return MA_DOES_NOT_EXIST;
		*outFile = buffer.release();       // ownership crosses the C boundary; reclaimed in OnClose
		return MA_SUCCESS;
	}
	catch (const std::exception& e)        // invalid UTF-8 → std::filesystem throws; never let it reach C
	{
		MP_CORE_ERROR("[Audio] Cannot open '{}': {}", path, e.what());
		return MA_INVALID_FILE;
	}
}
// OnClose: std::unique_ptr<std::filebuf>(file) → close. OnRead: sgetn; 0 bytes at EOF → MA_AT_END,
// partial reads → MA_SUCCESS with *pBytesRead. OnSeek: pubseekoff(beg/cur/end). OnTell: pubseekoff(0, cur).
// OnInfo: size via pubseekoff(0, end) then restore. OnWrite: MA_ACCESS_DENIED. OnOpenW: MA_NOT_IMPLEMENTED.
```

- Callbacks run on resource-manager job threads; each file handle is used by one thread at a time
  (miniaudio manual §6.2.2), and the VFS object is stateless, so it is thread-safe. No exception may
  leave a callback (C frames).
- Paths given to miniaudio are absolute, generic-format UTF-8 (`path.generic_u8string()`).

### 5.4 Streams

A streamed voice owns a `ma_resource_manager_data_source` initialized **asynchronously**, and its
`ma_sound` is created only once the stream is ready:

```cpp
ma_resource_manager_data_source_config config = ma_resource_manager_data_source_config_init();
config.pFilePath = utf8AbsolutePath;      // generic_u8string() of AudioClip::GetSourcePath()
config.flags = MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_STREAM | MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_ASYNC
	| (looping ? MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_LOOPING : 0);
ma_resource_manager_data_source_init_ex(resourceManager, &config, &voice.Stream);   // returns at once
// every AudioSystem update while the voice is Loading:
ma_result state = ma_resource_manager_data_source_result(&voice.Stream);           // atomic read
// MA_BUSY → keep waiting; MA_SUCCESS → ma_sound_init_from_data_source(engine, &voice.Stream, 0, group, &voice.Sound),
// apply settings, start if Play was requested; any other result → log and destroy the voice.
```

**[verified]**: the call returns `MA_SUCCESS` immediately with the result `MA_BUSY`; after the
load job ran, the result is `MA_SUCCESS`, `ma_sound_init_from_data_source` succeeds and the voice
plays.

Why not `ma_sound_init_ex` with `pFilePath` + `MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_ASYNC`: the sound
API forces `MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_WAIT_INIT` (it needs the channel count,
`ma_sound_init_from_file_internal`), and for streams the wait notification is the load job's init
notification, which fires only after the decoder was created, the length queried and **both pages
decoded** (`ma_job_process__resource_manager__load_data_stream`, `miniaudio.h:73450`). The main thread
would stall for every streamed `Play()`, regardless of `ASYNC`.

Further stream facts:

- Two 1-second pages per voice (≈ 750 KiB for 48 kHz stereo f32) and one open file: destroy streamed
  voices when they stop.
- The load job queries the stream length. For **MP3 this decodes the whole file** on the job thread
  (`ma_decoder_get_length_in_pcm_frames` documentation); long MP3 streams start late. Recommend Ogg
  Vorbis, FLAC or WAV for streamed music (documented in the importer UI).
- Looping streams need the `LOOPING` flag at init (the manual: "If you try loading a very short sound
  as a stream, you will get a glitch" otherwise); `ma_sound_set_looping` later works for long streams.
- **Ogg Vorbis streams report length 0** (`MA_NOT_IMPLEMENTED`): through a VFS, stb_vorbis runs in
  push mode, which cannot know the length (`miniaudio.h:66245`) **[verified]**. Clip length and
  `time` limits always come from `AudioClip` metadata (§6), never from the stream.
- Seeking a Vorbis push-mode stream re-decodes from the start (`ma_stbvorbis_seek_to_pcm_frame`):
  `time` setters on long Ogg streams are slow but correct; looping back to 0 is cheap.
- `ma_resource_manager_data_source_uninit` on a stream posts a free job and **waits** for it (manual
  §6.2.3); with `ManualJobProcessing` the wait processes jobs inline. Uninit the `ma_sound` first.
- In Offline/manual-jobs mode the load job runs when `Render` (or the waiting voice update) processes
  jobs, so readiness is deterministic.

## 6. `AudioClip` asset

### 6.1 Data

```cpp
enum class AudioClipLoadType { Auto = 0, DecompressOnLoad, Streaming };

struct AudioClipInfo
{
	uint32_t Channels = 0;
	uint32_t SampleRate = 0;
	uint64_t LengthInFrames = 0;    // exact, from a full decode at import
	AudioFileFormat Format = AudioFileFormat::None;   // Wav, Flac, Mp3, Vorbis
};

class AudioClip : public Asset
{
public:
	static AssetType GetStaticType() { return AssetType::AudioClip; }

	static Ref<AudioClip> CreateDecoded(std::vector<float> interleaved, uint32_t channels, uint32_t sampleRate);
	static Ref<AudioClip> CreateStreamed(std::filesystem::path sourceFile, const AudioClipInfo& info);

	bool IsStreamed() const { return m_Streamed; }
	const AudioClipInfo& GetInfo() const { return m_Info; }
	float GetLength() const;                                   // seconds
	std::span<const float> GetSamples() const;                 // decoded clips only
	const std::filesystem::path& GetSourcePath() const;        // streamed clips only
private:
	AudioClipInfo m_Info;
	std::vector<float> m_Samples;                               // f32, interleaved, native channels and rate
	std::filesystem::path m_SourcePath;
	bool m_Streamed = false;
};
```

Decoded data is f32 at the file's **native** channel count and sample rate. A clip therefore does
not depend on the engine (tests and the importer run without an `AudioEngine`), and per-voice
resampling happens in the engine node, whose resampler runs anyway because pitch control needs it.

### 6.2 Import (`.meta` importer settings)

```yaml
Importer:
  Type: AudioClip
  LoadType: Auto          # Auto | DecompressOnLoad | Streaming
  Format: Vorbis          # written by the importer
  Channels: 2
  SampleRate: 48000
  LengthInFrames: 384000
```

- Editor import reads the file through the engine `FileSystem` (UTF-8 safe), decodes it fully with
  `ma_decoder_init_memory` + `ma_decoder_read_pcm_frames` in 4096-frame chunks
  (`ma_decoder_config_init(ma_format_f32, 0, 0)` = native channels/rate), validates it, and writes
  `Format`, `Channels`, `SampleRate` and the exact `LengthInFrames` (the decoded count; MP3
  `ma_decoder_get_length_in_pcm_frames` decodes the whole file anyway, and Vorbis/MP3 lengths from
  headers are not trusted). **[verified: WAV, FLAC, MP3 and Ogg all decode to the exact 22050 frames
  of a 0.5 s 44.1 kHz file]**
- `Auto` resolves at import: streamed when the decoded size
  `LengthInFrames · Channels · 4 bytes` exceeds `StreamingThresholdBytes` (Architecture §4.10: ~1 MB;
  project setting, default 1 MiB), else decompressed. Users override per clip (Unity's Load Type).
- Runtime load: `Streaming` → `CreateStreamed(absolutePath, infoFromMeta)` without touching the file
  (a missing file is reported when a voice opens it); `DecompressOnLoad` → read bytes, decode, verify
  the channel count and rate match the metadata (re-import warning otherwise).
- Decoders do not copy the input: keep the byte buffer alive until `ma_decoder_uninit`.
- Encoding detection: set `ma_decoder_config::encodingFormat` from the extension
  (`.wav/.flac/.mp3/.ogg`) for speed; on failure retry with `ma_encoding_format_unknown` (trial and
  error over all decoders) before reporting an error. Unknown or corrupt data: `Result` error with
  the path and `ma_result_description(result)`, asset invalid, never a crash.
- Limits: refuse decoded clips above 1 GiB (error suggesting `Streaming`); stb_vorbis uses 32-bit
  sample positions (seekable length ≈ 6 h at 192 kHz, stb_vorbis header).
- Memory-only clips (procedural audio, tests): `CreateDecoded` with a `Memory` asset handle.

## 7. Voices

### 7.1 `AudioVoice` (private)

One `AudioVoice` = one playing instance (`ma_sound`) and its data source. Heap-allocated through
`Scope<AudioVoice>`; it never moves.

```cpp
class AudioVoice
{
public:
	static Scope<AudioVoice> Create(const Ref<AudioClip>& clip, ma_sound_group* group, bool looping);  // nullptr + log on failure
	~AudioVoice();       // ma_sound_uninit first, then ma_audio_buffer_uninit (the sound reads the buffer)
	ma_sound* GetSound() { return &m_Sound; }
private:
	Ref<AudioClip> m_Clip;            // keeps decoded PCM alive while the mixer reads it
	ma_audio_buffer m_Buffer {};      // decoded clips: wraps the clip's samples, no copy
	ma_resource_manager_data_source m_Stream {};   // streamed clips (§5.4)
	ma_sound m_Sound {};
	VoiceSource m_Source = VoiceSource::Buffer;    // Buffer | Stream
	bool m_SoundInitialized = false;               // false while a stream is Loading
};
```

Decoded clip:

```cpp
ma_audio_buffer_config config = ma_audio_buffer_config_init(ma_format_f32, info.Channels,
	info.LengthInFrames, clip->GetSamples().data(), nullptr);
config.sampleRate = info.SampleRate;   // ma_audio_buffer_config_init sets 0 ("TODO 0.12"); 0 means
                                       // "engine rate" to the engine node → wrong speed [verified: default 0]
ma_audio_buffer_init(&config, &m_Buffer);                       // no copy
ma_sound_config sound = ma_sound_config_init_2(engine);
sound.pDataSource = &m_Buffer;
sound.pInitialAttachment = group;      // the scene's group (§8.5)
sound.flags = looping ? MA_SOUND_FLAG_LOOPING : 0;
ma_sound_init_ex(engine, &sound, &m_Sound);
```

Streamed clip: the voice owns `ma_resource_manager_data_source Stream` (asynchronous init, §5.4) and
starts in the `Loading` state; `ma_sound_init_from_data_source` runs once the stream is ready.
Destruction: `ma_sound_uninit` (if created), then `ma_resource_manager_data_source_uninit`.

Flags never used: `MA_SOUND_FLAG_NO_PITCH` (pitch and doppler need the resampler; with it the
resampler is skipped only when rates match), `MA_SOUND_FLAG_DECODE`/`ASYNC` for decoded clips
(we decode ourselves), `MA_SOUND_FLAG_NO_SPATIALIZATION` (`Spatial` can change at runtime, so
`ma_sound_set_spatialization_enabled` is used instead).

Do not use `ma_engine_play_sound`/`_ex` for one-shots: those "inline" sounds are created with
`ASYNC | NO_DEFAULT_ATTACHMENT | NO_PITCH | NO_SPATIALIZATION` (`miniaudio.h:78583`), load through the
path-hashed resource manager, have no per-call volume or position, and their memory is only recycled
by a later play call or `ma_engine_uninit`.

### 7.2 Playback state (main thread)

| Operation | miniaudio |
|---|---|
| start / resume | `ma_sound_start` (if the sound is at its end it seeks to 0 and clears `atEnd` itself, `miniaudio.h:79031`) |
| pause | `ma_sound_stop` (cursor kept) |
| stop and rewind | `ma_sound_stop` + `ma_sound_seek_to_pcm_frame(0)` |
| restart while playing | `ma_sound_seek_to_pcm_frame(0)` (applied by the mixer) |
| finished? | `ma_sound_at_end(sound) && !looping` |
| position | `ma_sound_get_cursor_in_pcm_frames` / clip sample rate |
| set position | `ma_sound_seek_to_pcm_frame(frames)` |
| volume, pitch, looping, spatial | `ma_sound_set_volume`, `ma_sound_set_pitch`, `ma_sound_set_looping`, `ma_sound_set_spatialization_enabled` (atomics, safe while playing) |

Semantics observed in 0.11.26 **[verified]**:

- **End of data**: the mixer sets `atEnd` when the data source returns `MA_AT_END`; in its *next*
  processing pass it stops the node and fires the end callback once. `ma_sound_at_end` is therefore
  the reliable "finished" signal; `ma_sound_is_playing` can stay true for up to one period.
- **Read-ahead**: `ma_sound_get_cursor_in_pcm_frames` reports the data source cursor, which runs ahead
  of what was heard by the sound's processing cache (512 frames offline, one device period otherwise;
  after 480 rendered frames the cursor was 512). `time` is approximate to that amount.
- **Deferred seek**: `ma_sound_seek_to_pcm_frame` only stores a target that the mixer applies on its
  next pass; until then the cursor getter returns the target.
- **Pitch**: values `≤ 0` are silently ignored (`ma_sound_set_pitch`), so the engine validates first.
  Pitch 2 finished a 1000-frame clip after ~550 output frames.
- **Latency**: with pitch enabled the linear resampler delays output by one frame (first frame 0).
- **Looping**: `ma_sound_set_looping(true)` on an `ma_audio_buffer` loops seamlessly (no zero samples
  across the wrap, `atEnd` stays false).

## 8. `AudioSystem` (`ISceneSystem`, one per running scene)

### 8.1 Components (Architecture §4.6)

`AudioSourceComponent { Clip, Volume = 1, Pitch = 1, Loop = false, PlayOnAwake = true, Spatial = true,
MinDistance = 1, MaxDistance = 50, Rolloff = Logarithmic }` plus the proposed `DopplerLevel = 1`
(§17). `AudioListenerComponent {}`. Reflection metadata: `Volume` [0, 1], `Pitch` [0.01, 3] (Unity's
range minus negative pitch, which miniaudio cannot play), `MinDistance` ≥ 0.01, `MaxDistance` ≥ 0.02,
`DopplerLevel` [0, 5].

### 8.2 State

```cpp
struct SourceState
{
	Scope<AudioVoice> Voice;                     // main voice (Play/Pause/Stop), kept for decoded clips
	std::vector<Scope<AudioVoice>> OneShots;     // PlayOneShot voices following this source
	enum class PlaybackState : uint8_t { Stopped = 0, Playing, Paused } State = PlaybackState::Stopped;
	AssetHandle VoiceClip = 0;                   // clip the main voice was built for
	AudioSourceComponent Cached;                 // field diffing
	glm::vec3 PreviousWorldPosition{ 0.0f };     // velocity for doppler
	bool HasPreviousPosition = false;
	bool WasActive = false;
	bool AwakePending = true;
};
// std::map<UUID, SourceState> m_Sources (ordered: deterministic iteration);
// std::vector<Scope<AudioVoice>> m_SceneOneShots (Audio.PlayOneShot)
// ma_sound_group m_Group (heap-allocated, attached to the engine endpoint)
```

### 8.3 Unity semantics

| API | Behaviour |
|---|---|
| `Play()` | Clip missing/invalid → warning once per entity, nothing plays. Clip changed since the voice was built → destroy it. Create the voice if needed, apply all fields, `seek(0)` if it was playing or paused, `start`. State = Playing. |
| `Pause()` | Playing → `stop` (main voice and this source's one-shots); state = Paused. |
| `UnPause()` | Paused → `start` all; state = Playing. No effect otherwise (a finished clip does not restart). |
| `Stop()` | Stop + rewind the main voice, destroy this source's one-shots; state = Stopped. Streamed main voices are destroyed (free pages and file handle). |
| `isPlaying` | `State == Playing && !ma_sound_at_end(voice)` (scene pause does not change it). |
| `time` get/set | Cursor / seek on the main voice (§7.2); 0 when there is no voice. Set clamps to `[0, length)`. |
| `PlayOneShot(clip, volumeScale)` | New voice: source's current volume × `volumeScale`, pitch, spatial settings, position; not looping; follows the source each frame; does not affect the main voice. |
| `Audio.PlayOneShot(clip, position, volume)` | Unity's `AudioSource.PlayClipAtPoint`: scene-owned spatial voice at a fixed position, default 3D settings (min 1, max 500, logarithmic, the defaults of the temporary source Unity creates), destroyed when finished. |
| `Audio.PlayOneShot(clip, volume)` | Scene-owned non-spatial voice. |
| `PlayOnAwake` | When a source becomes live (runtime start, created/instantiated at runtime, component added, entity re-activated) it is marked `AwakePending`; the next `AudioSystem` update plays it if `PlayOnAwake` and a clip are set. **Deviation:** Unity evaluates it inside `Awake`/`OnEnable`; deferring to the end of the frame lets a script set the clip after `AddComponent`. |
| Entity becomes inactive | Stop and destroy its voices (Unity stops sources on disable). |
| Entity destroyed | `OnEntityDestroyed` destroys its voices immediately (one-shots too, as Unity). |
| Field changed (inspector, script) | Diffed each update and applied: volume, pitch, loop, spatial, distances, rolloff, doppler; clip change stops the main voice. |

Unity's documentation does not say whether `Stop()` affects `PlayOneShot` voices; we stop them, which
gives scripts a way to silence a source completely.

Streamed voices start in `Loading` (§5.4): `Play`/`Pause`/`Stop`/`time` requests made while loading
are recorded and applied when the sound is created, `isPlaying` reports the requested state, and a
`Stop` during loading destroys the voice.

Pitch outside `(0, 3]`, volume outside `[0, 1]`, `MaxDistance ≤ MinDistance`: clamp (`MaxDistance =
MinDistance + 0.01`; miniaudio returns gain 1, no attenuation at all, when `min >= max`) and warn once
per entity.

### 8.4 Update (main thread, once per frame, after transform propagation)

```text
OnAfterTransformPropagation(ts):            proposed hook, §17
 1. Activation changes (WasActive vs IsActiveInHierarchy) → stop/destroy or AwakePending
 2. AwakePending sources → Play
 3. Listener: first active AudioListenerComponent, else the primary camera entity, else origin
    (warning once per runtime start); compute its world pose and velocity (§9)
 4. For each live source with voices (UUID order): diff fields → setters; world position →
    listener-space position (§9); velocity → doppler; apply to the main voice and its one-shots
 5. Loading streamed voices: poll ma_resource_manager_data_source_result → create the sound,
    apply settings and pending requests, or log and destroy on error
 6. Reap finished one-shots and scene one-shots (ma_sound_at_end) → destroy (main thread);
    finished non-looping main voices → state Stopped (streamed voices destroyed)
```

Voice creation beyond `MaxVoices` live voices is refused with a warning (at most once per second);
there is no virtualization. `AudioEngine::GetLiveVoiceCount` counts every `AudioVoice`.

### 8.5 Lifecycle

- `OnRuntimeStart`: create the scene group (`ma_sound_group_init(engine, 0, nullptr, &group)`;
  groups default to no spatialization), mark every source live/`AwakePending`.
- Scene pause (`Scene::SetPaused`, editor Pause/Step): `ma_sound_group_stop(&group)` freezes every
  voice of the scene (a stopped node does not pull its inputs, `ma_node_read_pcm_frames`), resume with
  `ma_sound_group_start` **[verified: child cursor frozen at 512 while stopped, output silent,
  `ma_sound_is_playing` still true]**. Needs a pause notification hook (§17).
- `OnRuntimeStop`: `ma_sound_group_stop` first (so detaching voices never waits for the mixer), then
  destroy all voices, then `ma_sound_group_uninit`.
- Editor clip preview (Phase 4) uses an editor-owned group created through `AudioEngine`, independent
  of scene pause.

### 8.6 End callbacks

`ma_sound_set_end_callback`/`ma_sound_config::endCallback` run on the **audio thread** (or the thread
calling `ma_engine_read_pcm_frames` in Offline mode), once, in the processing pass after the end was
reached; it does not fire for scheduled stops, and it is delayed while the scene group is stopped.
The callback must not start, stop, seek or uninitialize the sound (miniaudio forbids it) and must not
touch engine state. The design does not need it: finished voices are found by polling
`ma_sound_at_end` on the main thread, which is deterministic in Offline mode. If an
"audio finished" script event is added later, the callback may only set a `std::atomic<bool>` on
the voice; dispatch happens in step 6 of §8.4. `pEndCallbackUserData` must outlive the sound;
`ma_sound_uninit` guarantees no callback runs after it returns (it detaches the node and waits for
the mixer).

## 9. Spatialization

### 9.1 Listener-space positioning

miniaudio builds the listener basis from `direction` and `config.worldUp` (`axisX = cross(forward,
worldUp)`, `ma_spatializer_get_relative_position_and_direction`). `ma_spatializer_listener_set_world_up`
writes `config.worldUp` **non-atomically** while the mixer reads it (`miniaudio.h:52211`), and the
basis degenerates when looking straight up or down. Instead:

- The listener stays at the origin, facing −Z, world-up +Y; set once at init and never changed (the
  engine's convention is OpenGL's, +X right, +Y up, −Z forward, the same as ours).
- Every frame each spatial voice gets `ma_sound_set_position(inverse(listenerWorldRT) · p_world)`
  (listener-space coordinates). Camera roll and any view direction are then exact.
- Velocities for doppler are measured in **world space** (`(p − p_prev) / dt`) and rotated into
  listener space (`R_listenerᵀ · v`); the listener's own world velocity, rotated the same way, goes to
  `ma_engine_listener_set_velocity`. Never derive velocities from listener-space position deltas
  (camera rotation would fake doppler).
- Position, velocity and distance setters are spinlock/atomic protected
  (`ma_atomic_vec3f_set`, `ma_atomic_exchange_f32`), safe from the main thread while mixing.

**[verified]**: a listener facing +X hears a sound at world (0, 0, 2) on the right (L 0.10, R 0.50),
confirming the basis; listener-space positioning reproduces the same numbers with an identity
listener.

### 9.2 Attenuation

miniaudio's models (`miniaudio.h:51863`), `d` clamped to `[min, max]`:

- inverse: `gain = min / (min + rolloff · (d − min))`
- linear: `gain = 1 − rolloff · (d − min) / (max − min)`
- `min ≥ max` → gain 1 (no attenuation)

Mapping with `rolloff = 1`: Unity **Logarithmic** = `ma_attenuation_model_inverse` (`min/d`, constant
beyond `MaxDistance`), Unity **Linear** = `ma_attenuation_model_linear` (reaches 0 at `MaxDistance`).
`ma_sound_set_min_gain(0)`, `ma_sound_set_max_gain(1)` (defaults).

Per-channel panning on stereo output: `channelGain = gain · max((dot(dir, channelDir) + 1) / 2, 0.2)`
with side-left/side-right channel directions. A sound straight ahead therefore plays at **half
amplitude per channel**, a non-spatial mono sound at full amplitude on both channels (−6 dB
difference), a sound at the listener position (distance 0) unpanned at full gain **[verified]**:

| Listener-space position, min 1, max 50 | Model | L | R |
|---|---|---|---|
| (0, 0, −0.5) | inverse | 0.500 | 0.500 |
| (0, 0, −1) | inverse | 0.500 | 0.500 |
| (0, 0, −2) | inverse | 0.250 | 0.250 |
| (0, 0, −10) | inverse | 0.050 | 0.050 |
| (0, 0, −100) | inverse | 0.010 | 0.010 |
| (0, 0, −25.5) | linear | 0.250 | 0.250 |
| (0, 0, −50) | linear | 0.000 | 0.000 |
| (2, 0, 0) | inverse | 0.100 | 0.500 |
| (−2, 0, 0) | inverse | 0.500 | 0.100 |
| (0, 0, 2) (behind) | inverse | 0.250 | 0.250 |
| (0, 0, 0) | inverse | 1.000 | 1.000 |
| non-spatial mono | — | 1.000 | 1.000 |

(Values after the 8 ms gain smoothing settled; DC input 1.0.) Front/back are not distinguished on
stereo output (no HRTF).

### 9.3 Doppler

`ma_sound_set_doppler_factor(DopplerLevel)`; speed of sound 343.3 m/s (listener default). The pitch
ratio (`ma_doppler_pitch`, `miniaudio.h:51900`) is `(c − f·v_ls) / (c − f·v_ss)` with velocities
clamped to `c / f`; a source velocity reaching that clamp makes the denominator 0 (infinite pitch).
Clamp every velocity handed to miniaudio to `0.5 · c / max(f, 1e-3)`, and use zero velocity on the
first frame of a voice and after a teleport (a position jump larger than `MaxTeleportDistance`
per frame, default 10 m). `DopplerLevel = 0` disables doppler.

### 9.4 Spatial toggle

`Spatial = false` → `ma_sound_set_spatialization_enabled(false)`: mono is duplicated to both channels
at full volume (`monoExpansionMode` default), stereo plays as authored, positions are ignored.

## 10. Threading model

| Thread | Work |
|---|---|
| Main | All `AudioEngine`/`AudioSystem`/`AudioVoice` calls: init/uninit of sounds, streams and groups, start/stop/seek, setters, polling `at_end` and stream readiness, offline `Render`, log calls. |
| Audio device thread (miniaudio, Device mode) | `ma_engine_read_pcm_frames` → node graph mixing; end callbacks; posts stream page jobs. |
| Resource-manager job thread(s) | Stream page decoding and decoder initialization; VFS callbacks. |
| Any of the above | `ma_log` callbacks → engine logger (thread-safe). |

Rules:

- `ma_sound_*` setters are atomic and safe while the mixer runs. `ma_sound_init_*`/`ma_sound_uninit`
  take spinlocks and may wait up to one mixer pass (`ma_node_detach_output_bus` waits for the audio
  thread if it is processing that node); never call them from audio-thread callbacks.
- In Offline mode everything runs on the main thread except job threads (none with
  `ManualJobProcessing`), which makes tests fully deterministic.
- Data crosses threads only through miniaudio's own atomics and (if ever added) atomic end flags.
  No engine object is accessed from miniaudio threads except the logger and the VFS.

## 11. Errors

| Situation | Handling |
|---|---|
| No device / device init fails | Warning, Offline mode with `AutoPump`; games run silently. |
| Null backend selected | Warning "no audio device; output is discarded". |
| Device stopped/rerouted (`notificationCallback`) | Info log from the device thread; WASAPI and Core Audio follow the default device automatically (manual §17). |
| Clip import/decode failure | `Result` error with path and `ma_result_description`; invalid asset. |
| Streamed file missing at play time | The stream's result turns into an error while `Loading` (`ma_resource_manager_data_source_result`) → warning once per entity+clip, voice destroyed, `isPlaying` false. |
| Invalid component values | Clamped, warning once per entity (§8.3). |
| `MaxVoices` reached | Request refused, rate-limited warning. |
| Any miniaudio call failure | Logged with the operation, the entity/clip and `ma_result_description`; never an assert (asserts are for engine invariants only). |

## 12. Platform notes

- **Windows**: WASAPI first, then DirectSound, WinMM, Null. miniaudio calls
  `CoInitializeEx(NULL, COINIT_MULTITHREADED)` on the thread that initializes the context (the main
  thread) and keeps it (`MA_COINIT_VALUE`, `miniaudio.h:12201`); it tolerates `RPC_E_CHANGED_MODE`.
  If the editor needs a single-threaded apartment on the main thread (OLE drag and drop, some shell
  dialogs), the Platform layer must call `CoInitializeEx(..., COINIT_APARTMENTTHREADED)` **before**
  `AudioEngine::Init`, otherwise those later calls fail with `RPC_E_CHANGED_MODE`. UTF-8 paths need
  the custom VFS (§5.3). Low-latency shared mode is lost when forcing a sample rate that differs from
  the device's; we use the native rate.
- **Linux**: PulseAudio, ALSA and JACK are loaded at runtime with `dlopen`; no development packages
  are needed to build; link `-ldl -lpthread -lm` **[unverified]**. Headless CI without a sound server
  falls through to the Null backend; tests use Offline mode anyway.
- **macOS**: Core Audio. miniaudio links frameworks at runtime by default, which can fail Apple
  notarization (manual §2.2); define `MA_NO_RUNTIME_LINKING` and link `CoreFoundation`,
  `CoreAudio`, `AudioToolbox` (§2.1) **[unverified]**. Secondary threads default to 512 KiB stacks,
  hence `jobThreadStackSize = 1 MiB`.
- **All**: the miniaudio header must see identical `MA_*` definitions in every TU (§2.1).

## 13. File paths in exported games

- `Melaphyre-Runtime` loads `<exe dir>/Game/` (Architecture §4.16); the `RuntimeAssetManager`
  resolves an `AudioClip` handle to `<exe dir>/Game/<path from AssetRegistry.yaml>` and passes the
  absolute path to `AudioClip::CreateStreamed`/the decoder. Nothing in Audio builds paths itself or
  depends on the working directory.
- Clip metadata (`Format`, `Channels`, `SampleRate`, `LengthInFrames`, resolved `LoadType`) travels
  with the asset registry (importer settings), so streamed clips need no probing at runtime.
- `build.export` copies audio files byte for byte; export verification launches the game headless,
  where Offline mode with `AutoPump` exercises the same voice code paths.
- Paths are case-exact (Linux/macOS) and UTF-8 everywhere; the custom VFS makes non-ASCII project
  paths work on Windows.
- A future packed-asset format only needs a different `MiniaudioFileSystem` backend (decoded clips
  already load from bytes).

## 14. Pitfalls (summary)

1. Vendored `miniaudio.c` has no Vorbis → compile the glue TU of §2.1 instead (never both).
2. Header-affecting `MA_*` defines must be PUBLIC (struct layouts).
3. Default VFS (`CreateFileA`/`fopen`) breaks non-ASCII UTF-8 paths on Windows → custom VFS; never
   `ma_decoder_init_file*`.
4. `ma_audio_buffer_config_init` leaves `sampleRate = 0` → set it, or clips play at the wrong speed.
5. Resource-manager buffers are keyed by a 32-bit name hash → decoded clips bypass it.
6. `ma_engine_play_sound` one-shots: no pitch, no spatialization, async, no volume, lazily recycled
   → own one-shot voices.
7. Ogg streams report length 0 → use import metadata.
8. Cursor reads ahead by the processing cache; seeks are deferred to the mixer.
9. `ma_sound_set_pitch(≤ 0)` is silently ignored.
10. `ma_sound_is_playing` lags the end by up to a period → `ma_sound_at_end`.
11. End callbacks run on the audio thread, later, once; never manage sound lifetime there.
12. `ma_sound`, `ma_engine`, `ma_resource_manager`, groups and the VFS must not move → heap/`Scope`.
13. Uninit order: sounds → buffers → groups → engine → resource manager → log.
14. Short non-looping streams glitch; looping streams need the `LOOPING` flag at init.
15. `ma_sound_init_*` on a file blocks until both stream pages are decoded even with `ASYNC` → init
    the stream data source asynchronously and create the sound when it is ready.
16. `world_up` is written non-atomically and degenerates looking straight up → listener-space
    positioning.
17. Doppler divides by zero when a velocity reaches `c / factor` → clamp velocities, zero on teleport.
18. Centered spatial sounds are half amplitude per channel (−6 dB vs 2D).
19. `min >= max` distance disables attenuation silently → validate.
20. `ma_engine_start/stop` are invalid on Offline engines; engine time does not advance with nothing
    attached.
21. COM apartment conflicts on Windows → Platform initializes STA first if the editor needs it.
22. macOS notarization → `MA_NO_RUNTIME_LINKING` + frameworks.
23. Logging from the audio thread may block → miniaudio logs there only on errors; never log per
    buffer from engine callbacks.
24. MP3 streams decode the whole file once at load to learn their length → prefer Ogg/FLAC/WAV for
    streamed music.

## 15. Test plan

doctest, `Melaphyre-Tests/Audio/` and `Melaphyre-Tests/Asset/AudioClip*`, registered with CTest.
Every test initializes `AudioEngine` in Offline mode with `ManualJobProcessing = true`,
`AutoPump = false`, `VolumeSmoothingFrames = 0`, 48 kHz stereo, and shuts it down at the end (cheap;
no shared state between tests). Output is produced only by `AudioEngine::Render` in fixed chunks
(e.g. 480 frames), so every number is deterministic. No device, no sleeps, no wall clock.

Test data:

- Generated at test time: mono/stereo PCM16 WAV files written by a 30-line test helper
  (`WriteWav16(path, samples, channels, rate)` through the engine `FileSystem`), including a file
  under a non-ASCII UTF-8 directory name (`töne_日本`), in a per-test temporary directory.
- Checked in (`Melaphyre-Tests/Assets/Audio/`, binary per `.gitattributes`), synthesized so they
  carry no third-party rights, generated once with:
  `ffmpeg -f lavfi -i "sine=frequency=440:sample_rate=44100:duration=0.5" -ac 1 -c:a libvorbis -q:a 4 tone.ogg`
  (same input with `-c:a flac tone.flac`, `-c:a libmp3lame -b:a 128k tone.mp3`), and an 8 s stereo
  48 kHz Ogg for streaming tests. Record the commands in the folder's README.
- DC buffers (all samples 1.0) for gain tests: exact expected values.

### Build and decoding

- `MA_HAS_VORBIS` compiled in (static check in the glue TU) and runtime: `tone.ogg` decodes to 22050
  mono frames at 44100 Hz.
- WAV/FLAC/MP3/Ogg import: format, channels, rate, exact length; `.meta` round trip; wrong extension
  still decodes (trial and error); corrupt/truncated/empty files → error result, no crash.
- `Auto` load type picks streaming above the threshold and decompression below.

### Engine

- Offline init/shutdown repeated 3× in one test (no leaks of global state); `GetMode`, rate,
  channels; `ma_engine_start` misuse guarded.
- `SetMasterVolume(0.5)` halves a non-spatial DC voice; values outside [0, 1] clamp.
- Device-mode smoke test: `Init(Device)` then `Shutdown()` succeeds on any machine (real backend
  or Null, or Offline fallback) and reports a backend name; no output assertions.
- VFS: open/read/seek/tell/size on a generated file; non-ASCII path streams (regression for the
  `CreateFileA` pitfall); missing file → `MA_DOES_NOT_EXIST`; write mode refused.

### Voices

- Decoded clip at 24 kHz plays at the correct speed on a 48 kHz engine (finishes after ~2× its frame
  count; regression for the `sampleRate = 0` pitfall).
- End: 1000-frame clip → `ma_sound_at_end` true within the render call that consumed it; voice reaped
  by `AudioSystem` at the next update.
- Looping: no zero samples across the loop point; `at_end` never true.
- Pitch 2 halves duration; pitch ≤ 0 clamps with a warning (no silent no-op).
- Stop rewinds (`time == 0`), Pause keeps the cursor, UnPause after the end does nothing, Play
  restarts from 0.
- Streamed clip: `Loading` → ready after the next job processing; `isPlaying` is true right after
  `Play()` while loading; plays to the end with identical output checksums across two runs; looping
  stream wraps; Ogg stream length comes from metadata; stopping during `Loading` cancels cleanly.

### AudioSystem (scene-level, Offline)

- PlayOnAwake at runtime start; not when the clip is unset; again after deactivate/activate.
- Deactivating or destroying a source entity stops its voices (render shows silence next chunk).
- `PlayOneShot` overlaps the main voice (sum of both signals), uses `volumeScale`, is reaped when
  done, and is stopped by `Stop()`.
- `Audio.PlayOneShot(clip, position)` continues after the calling entity is destroyed.
- Field edits during playback (volume, pitch, loop, spatial, distances, rolloff) take effect on the
  next update.
- Scene pause freezes playback (cursor unchanged, silence), resume continues from the same cursor;
  runtime stop destroys all voices (`GetLiveVoiceCount() == 0`).
- `MaxVoices` reached → refused with warning, no crash.

### Spatialization (expected values from §9.2)

Spatial gains are smoothed over 8 ms (`ma_engine_config::gainSmoothTimeInMilliseconds` default,
independent of `VolumeSmoothingFrames`): render at least 480 frames before sampling.

- Each row of the table in §9.2 reproduced through `AudioSourceComponent` + listener entities
  (listener at the origin facing −Z), within 1e-3.
- Listener rotation and roll: listener yawed 90° (facing +X), source at world (0, 0, 2) → right
  channel louder; listener rolled 180° → left/right swap; listener looking straight up → no NaN, still
  panned.
- Linear rolloff reaches 0 at `MaxDistance`; logarithmic stays at `min/max` beyond it.
- Doppler: source approaching at 34.33 m/s with `DopplerLevel = 1` → pitch ratio ≈ 1.11 (measured as
  duration change of a fixed clip); `DopplerLevel = 0` → none; a 10 km teleport produces no pitch
  spike.
- No `AudioListenerComponent`: primary camera used; neither: origin and one warning.

### Lua / FeatureTest (Phase 3–4)

`AudioSource:*`, `Audio.PlayOneShot`, `Audio.masterVolume` covered in
`Melaphyre-Tests/Lua/Audio*.lua`; both audio components appear in `FeatureTest.scene`; the
FeatureTest runtime runs with Offline `AutoPump`.

## 16. Verification log (2026-12-04, MSVC 14.52, Offline engine 48 kHz stereo, manual jobs)

| Probe | Result |
|---|---|
| Glue TU | Compiles as C with `/W0`; `MA_HAS_VORBIS` defined. Also with `MA_NO_ENCODING MA_NO_GENERATION` on both sides; `miniaudio.h` included from C++ is clean at `/W4 /WX` even without SYSTEM includes. |
| Decoding from memory | WAV, FLAC, MP3, Ogg: f32, 1 ch, 44100 Hz, length query and decoded count both 22050. |
| Default VFS, UTF-8 non-ASCII path | `MA_DOES_NOT_EXIST`; same file through `ma_sound_init_from_file_w`: success. |
| Custom VFS stream (UTF-8 path) | Success, one file open; `at_end` after ~24480 output frames (22050 @ 44.1 kHz → 24000 @ 48 kHz); identical checksum on two runs. |
| Ogg stream via VFS | Length 0 (`MA_NOT_IMPLEMENTED`). |
| Async stream data source | `ma_resource_manager_data_source_init_ex` with `STREAM` + `ASYNC` returns at once with result `MA_BUSY`; one processed job later `MA_SUCCESS`; `ma_sound_init_from_data_source` then plays it. |
| Spatial numbers | Table in §9.2. |
| Non-spatial mono | First frame 0 (resampler latency), then 1.0/1.0; volume 0.25 applied immediately without smoothing. |
| `ma_audio_buffer_config_init` | `sampleRate == 0`. |
| End semantics (1000 frames) | After 480: cursor 512, playing; 960: cursor 1000, not at end; 1440: `at_end` 1, `is_playing` 0, end callback count 1 (stays 1). |
| Restart / seek | `ma_sound_start` after end: `at_end` 0, playing. Seek 100 → cursor reports 100 before mixing, 612 after 10 frames. |
| Pitch | `set_pitch(-1)` ignored (stays 2.0); pitch 2: end after ~550 output frames. |
| Group stop | Child cursor 512 frozen over 300 frames, output 0, `is_playing` 1; unchanged after restart (cache). |
| Looping buffer | 4800 frames of a 1000-frame loop: no sample below 0.5 after the first frame, `at_end` 0, cursor 120. |
| Rotated listener | Facing +X, source at world (0, 0, 2): L 0.10, R 0.50. |
| Engine | `ma_engine_start` on noDevice: `MA_INVALID_OPERATION`; engine time 0 after rendering with nothing attached. |

## 17. Contract changes this design needs

To apply to `Docs/Architecture.md` with the implementation:

1. **§4.6** `AudioSourceComponent`: add `DopplerLevel: 1` (Unity's `dopplerLevel`; 0 disables).
   Document `Pitch` range (0, 3] (no reverse playback).
2. **§4.7/§4.10**: `AudioClip` and its importer live in the Asset module; importer settings
   (`LoadType`, `Format`, `Channels`, `SampleRate`, `LengthInFrames`); `StreamingThresholdBytes`
   project setting (default 1 MiB, per §4.10).
3. **§4.5 `ISceneSystem`**: a hook after transform propagation (update step 7, "Audio
   listener/source updates") and a pause notification (`Scene::SetPaused`), plus the activation hook
   requested by Physics (`OnEntityActiveChanged`).
4. **§4.1 Application**: owns `AudioEngine` (`Init` after logging and platform COM setup, `Shutdown`
   last); headless applications select Offline mode with `AutoPump`.
5. **Platform (Windows)**: initialize COM as STA on the main thread before `AudioEngine::Init` if the
   editor needs an STA main thread.

## 18. Implementation notes (Phase 2, 2026-12-05)

The implementation follows this design with these deliberate differences (Architecture §4.10 is
the contract):

1. **`AudioClip` lives in the Audio module** (`Audio/AudioClip.h`, importer `Audio/AudioClipLoader`),
   not in `Asset/`: the asset system was written in parallel. Clips are found through
   `IAudioClipProvider` (`AudioEngine::SetClipProvider`); the asset manager implements it at
   integration and registers `AudioClipLoader::Load` as the AudioClip importer. `AudioClip` does
   not derive from `Asset` yet.
2. **Components stay in `Scene/Components.h`**; only their registration moved to
   `Audio/AudioComponentRegistration.cpp` (with the methods). `DopplerLevel` was added (§17.1).
   `isPlaying` and `time` are methods (`IsPlaying`, `GetTime`, `SetTime`): reflected fields have
   no access to the scene.
3. **Scene voices go through a passthrough node (`AudioBus`), not an `ma_sound_group`.** Measured:
   a voice stopped inside a group kept sounding for up to 480 frames, because a group is an engine
   node with an input bus that caches 480 input frames and resamples them once more (one more
   frame of latency). A passthrough node reads its input directly, supports start/stop (freeze)
   and output volume, and stops are immediate.
4. **Doppler uses relative velocity.** The miniaudio listener's velocity stays zero; each voice
   gets `Rᵀ(v_source − v_listener)`, clamped to `0.5 · c / level`. The shift equals miniaudio's
   two-velocity formula to first order and no listener state is shared between scenes.
5. **`Play()` on a paused source resumes it** (Unity's documented behaviour, see `UnPause`);
   on a playing source it restarts. `SetTime` before `Play` sets the start position.
6. **Assigning another clip stops the source** (checked each update); the next `Play()` uses it.
7. **The engine is owned by `Engine::Initialize/Shutdown`** (the engine-wide init point), the
   auto pump runs from `EngineLayer::OnUpdate`. The AudioSystem updates in the existing
   `OnPostUpdate` hook (after the final transform update) and polls activation changes each
   update (no activation hook exists yet).
8. **End detection is polled** on the main thread (`ma_sound_at_end`); no end callbacks are
   registered, so no engine code runs on the audio thread.
9. `MA_NO_ENCODING`/`MA_NO_GENERATION` are not defined (the existing build target was kept as is;
   tests write WAV files with their own writer).
10. **Finished voices are released, never restarted** (§7.2 "start / resume" is not used after the
    end): `Play()` on a finished source builds a new voice, `time` reads 0 again, streams close.
11. **Open gap — device loss**: if the device stops without being rerouted (all outputs gone), the
    mixer stops; voices freeze (`IsPlaying` stays true) until the device returns. Recovering into
    the offline pump needs a main-thread switch that never reads the graph while the device does.
