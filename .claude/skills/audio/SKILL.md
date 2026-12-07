---
name: audio
description: Work on Melaphyre's audio (miniaudio) — AudioEngine, AudioClip loading and streaming, AudioSystem playback and spatialization, AudioSource methods, the mixer's buses, volumes and effects (AudioMixer) — and write deterministic audio tests with the offline engine. Use when changing anything under Melaphyre/src/Melaphyre/Audio or when a feature needs sound.
---

# Audio

Contract: `Docs/Architecture.md` §4.10. Design, miniaudio facts and measured numbers:
`Docs/Design/Audio.md` (read §7.2, §9 and §14 before touching voices or spatialization).

## Where things are

| File | What |
|------|------|
| `Audio/AudioEngine.h/.cpp` | Static facade: init/shutdown, Device or Offline mode, `Render`, `Update` (auto pump), `AudioGameClock` + `AdvanceGameClock` (hosts whose game frames are not application frames: the editor), master volume, voice limit, clip provider |
| `Audio/AudioClip.h/.cpp` | Immutable clip: decoded f32 samples or a streamed file + `AudioClipInfo` |
| `Audio/AudioClipLoader.h/.cpp` | The importer: `ReadInfo`, `Decode`, `Load` (Auto / DecompressOnLoad / Streaming) |
| `Audio/AudioClipProvider.h/.cpp` | `IAudioClipProvider` (handle → clip) and `AudioClipLibrary` |
| `Audio/AudioSystem.h/.cpp` | `ISceneSystem`: sources, one-shots, listener, PlayOnAwake, pause |
| `Audio/AudioComponentRegistration.cpp` | Reflection of `AudioSource`/`AudioListener` + the AudioSource `MethodInfo`s |
| `Audio/AudioMixerSettings.h/.cpp` | The project's `Audio` section: buses (parent, dB volume, mute, solo, effects), validation, Value round trip |
| `Audio/AudioMixer.h/.cpp` | The process-wide mixer: bus nodes in the engine graph, runtime volumes, fades, mute, solo, effect parameters (`Docs/Design/AudioMixer.md`) |
| `Audio/Miniaudio/*` | Private: `AudioVoice` (one `ma_sound`), `AudioBus` (scene passthrough node, one per mixer bus used), VFS, engine access, `AudioMixerAccess` |

miniaudio headers are included only by `.cpp` files and `Audio/Miniaudio/`; never from a public
header (the header includes `<pthread.h>` on POSIX and its struct layouts depend on `MA_*` options).

## Recipes

**Play something from C++** (the scene must be running):

```cpp
AudioSystem* audio = scene->GetSystem<AudioSystem>();
audio->Play(entity);                                   // entity has an AudioSourceComponent
audio->PlayOneShot(entity, clipHandle, 0.5f);          // on top, follows the entity
audio->PlayClipAtPoint(clipHandle, position, 1.0f);    // scene-owned 3D one-shot
```

Scripts and remote control use the reflected methods instead:
`ComponentRegistry::Find("AudioSource")->FindMethod("Play")->Invoke(scene, entity, args)`.

**Make clips available**: `AudioEngine::SetClipProvider(provider)`. The asset manager implements
`IAudioClipProvider` (cache clips; called on every Play). For tools/tests:

```cpp
Ref<AudioClipLibrary> library = CreateRef<AudioClipLibrary>();
library->AddFile(handle, absolutePath, { AudioClipLoadType::Auto });   // loaded on first use
library->Add(otherHandle, *AudioClip::CreateFromSamples(samples, 1, 48000));
AudioEngine::SetClipProvider(library);
```

**Add an AudioSource method**: write an `Invoke...` function in
`AudioComponentRegistration.cpp` (use `PrepareCall` for argument count, entity and running scene),
add it in `AddAudioSourceMethods`, implement the behaviour in `AudioSystem`, test it through
`FindMethod(...)->Invoke` in `AudioSystemTests.cpp`, and update Architecture §4.6.

**Change voice behaviour**: all miniaudio calls on a sound live in `AudioVoice`; `AudioSystem`
only hands it `VoiceParameters` (listener-space position and velocity, clamped values). Setters
are atomics and safe while the audio thread mixes; `ma_sound_init*/uninit` are main-thread only.

**Route sound through the mixer**: set `AudioSourceComponent::OutputBus` ("Music", ...; empty =
Master) or pass a bus to `PlayClip`/`PlayClipAtPoint`. Buses come from the project's `Audio` settings
(`AudioMixer::Configure`, done by `Engine::OpenProjectAssets` and the editor); change them at run time
with `AudioMixer::SetVolume(bus, dB, fade)`, `SetMuted`, `SetSoloed`, `SetEffectParameter`. A new effect
type is a miniaudio node in `AudioMixer.cpp` (`InitEffect`, `UninitEffect`, `SetEffectParameter`) plus its
fields in `AudioBusEffect` with validation; never write DSP by hand.

## Testing

Tests live in `Melaphyre-Tests/src/Audio/`. `ScopedAudioEngine` (AudioTestUtils.h) swaps in an
Offline engine (48 kHz stereo, manual stream jobs, no volume ramps) with an `AudioClipLibrary`
provider and restores the process engine afterwards. Drive time with `RunFrame(scene, audio)`
(scene update of 1/60 s, then 800 rendered frames) and inspect the returned samples.

- Use constant clips (`MakeConstantClip(1.0f, frames)`): gains read back exactly. A 3D sound
  straight ahead at `MinDistance` reads 0.5 per channel; 2D mono reads 1.0 on both.
- Expected spatial values are in `Docs/Design/Audio.md` §9.2 (and `AudioSpatialTests.cpp`).
- Voices start one frame late (the pitch resampler), so check the *last* frame or skip frame 0.
- `IsPlaying` turns false within the render that consumed the end; the voice is reaped (and the
  state set to Stopped) at the next scene update.
- Streams: `Play()` posts the load job; it runs after the next `Render`, so audio starts one
  frame later. With `ManualJobProcessing` this is deterministic (compare full buffers).
- Write WAV files with `WriteWav16` into a `TemporaryDirectory`; FLAC/MP3/Ogg samples are in
  `Melaphyre-Tests/Assets/Audio` (see its README for how they were generated).
- Check warnings with `LogWatcher` (`Contains`, `CountContaining`): "once per source" rules are
  part of the contract.
- Mixer tests (`AudioMixerTests.cpp`) configure buses with a `ScopedMixer` (restores the defaults:
  the mixer outlives tests) and read gains from constant clips (-6 dB = 0.501); filters are measured
  with sine clips' peaks after ten frames. `AudioMixer::Update(dt)` advances fades directly.
- The device test is opt-in: `Melaphyre-Tests --test-case="AudioEngine: a device*" --no-skip`.
- Time follows the game frames that ran: the runtime pumps an offline engine per application frame
  (= game frame); the editor holds an `AudioGameClock` and pumps per play frame (`RunPlayFrame`), so
  `play.step`/`play.wait` advance sounds exactly. Editor tests (`EditorFixture`) therefore hear sounds
  advance with play frames on the test process's offline engine; `ScopedAudioEngine(maxVoices, true)`
  gives an auto-pumped test engine for clock tests.

## Pitfalls (details in Design/Audio.md §14)

- `ma_audio_buffer_config_init` leaves `sampleRate = 0` → set it, or clips play at the engine rate.
- Never route voices through `ma_sound_group`: it resamples once more and caches 480 input frames,
  so stopped voices keep sounding ~10 ms. Scenes use `AudioBus` (a passthrough node).
- `ma_sound_set_pitch(<= 0)` is ignored silently; `min >= max` distance disables attenuation;
  the system clamps both (with a warning).
- Streams: init the data source asynchronously and create the `ma_sound` when it is ready; Ogg
  streams report length 0 (use `AudioClipInfo`); uninit the sound before the data source.
- A voice that played to its end is never restarted (`ma_sound_start` on a just-finished sound can
  race miniaudio's end handling): `AudioSystem` releases finished voices and builds new ones.
- `ma_engine_read_pcm_frames` reads 0 frames when nothing is attached (it fills silence): count
  the requested frames as rendered.
- Voices and buses remember the engine generation: after `AudioEngine::Shutdown()` they never
  touch miniaudio again (shutting down under live voices is logged as an error).
