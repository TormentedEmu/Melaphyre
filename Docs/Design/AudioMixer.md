# Audio mixer design

Design of Melaphyre's audio buses: the project's mixer settings, the miniaudio node graph they become, how
scenes and sources feed it, runtime volumes with fades, mute and solo, per-bus effects, the scripting, C#,
editor and command surfaces and the tests. Contract: Architecture §4.10 (audio); the audio module's design is
`Design/Audio.md`.

Contents: 1 Scope · 2 Settings · 3 Graph · 4 Scenes and sources · 5 Runtime control · 6 Scripting and C# ·
7 Editor and commands · 8 Errors and limits · 9 Test plan · 10 Rejected alternatives

---

## 1. Scope

Goals (an independent review: "every sound plays on one bus; games need Music and Effects sliders, ducking and
muffled rooms"):

- Buses with a parent, a volume in decibels, mute and solo, stored in the project's `Audio` section. Every
  project has Master; new projects (and projects without the section) also get Music, Effects, Voice and UI
  under Master.
- Effects per bus from miniaudio's own nodes: low-pass and high-pass filters (second order) and a delay
  (echo with feedback, wet and dry levels).
- `AudioSource.OutputBus` picks the bus a source plays on; `Audio.PlayOneShot` and `Audio.PlayClipAtPoint`
  take an optional bus.
- Runtime control from Lua and C#: volumes (with fades in unscaled time), mute, solo, effect parameters; what
  a settings menu's sliders need.
- Deterministic offline tests: -6 dB is half amplitude, mute is silence, a parent scales its children, a
  low-pass filter attenuates high frequencies.

Non-goals for 1.0 (Roadmap "Known gaps"):

- **Reverb.** miniaudio's core has no reverb node (its `extras` folder has a Freeverb node, which is not part of
  the vendored release and not maintained with it), and a hand-written reverb is out of scope. The delay
  effect gives echoes; a reverb needs a vendored DSP library later.
- Effect zones (a volume that changes a bus's effects while the listener is inside): scripts do it with a
  trigger and `AudioMixer.SetEffectParameter`.
- Snapshots (named sets of volumes and effect values to blend between), sends (a bus feeding two others),
  side-chain ducking, compressors and limiters, per-bus metering, and changing an effect's type or delay time
  while the mixer runs.

## 2. Settings

`Audio/AudioMixerSettings.h` (plain data, used by the Project module): `AudioMixerSettings::Buses`, a list of
`AudioBusDefinition`:

| Field | Default | Meaning |
|-------|---------|---------|
| `Name` | | 1 to 64 characters, unique; "Master" must exist |
| `Parent` | "Master" | the bus it feeds; empty for Master only; parents never form a cycle |
| `Volume` | 0 | decibels: 0 = unchanged, -6 ≈ half amplitude, -80 and below = silence, at most +20 |
| `Mute` | false | silences the bus and everything under it |
| `Solo` | false | while any bus is soloed, only soloed buses, their descendants and their ancestors (with the sounds played on an ancestor directly) are heard |
| `Effects` | [] | up to 8 `AudioBusEffect`s, applied in order before the volume |

`AudioBusEffect`: `Type` (LowPass, HighPass, Delay), `Enabled`, `Cutoff` (10 to 24,000 Hz; clamped below
half the sample rate when made), `DelayTime` (0.001 to 2 s), `Feedback` (0 to 0.95), `Wet` and `Dry` (0 to 1).

In the `.mproj` file:

```yaml
Audio:
  Buses:
    - Name: Master
      Parent: ""
    - Name: Music
      Volume: -6
    - Name: Effects
      Effects:
        - Type: LowPass
          Cutoff: 800
          Enabled: false
```

`FromValue` validates everything with errors that name the bus, effect and field (`Audio.Buses[2] 'Music'.
Effects[0] 'LowPass'.Cutoff: must be 10 to 24000 Hz (got 0)`); unknown keys are errors. A project whose
section is invalid does not load (like its other sections); `AudioMixer::Configure` falls back to the defaults
with an error for settings that reach it some other way.

## 3. Graph

`Audio/AudioMixer.cpp`: a process-wide mixer (like the engine) built in the engine's node graph:

```
scene buses (one per scene and mixer bus) ─┐
child buses' gain nodes ───────────────────┴─▶ Input ─▶ effect ─▶ effect ─▶ Gain ─▶ parent's Input … Master's Gain ─▶ endpoint
```

- **Input** is a passthrough node every feeder attaches to, so switching an effect on or off rewires only the
  bus's own chain and never moves its feeders.
- **Effects** are `ma_lpf_node`, `ma_hpf_node` and `ma_delay_node`. A disabled effect is detached from the
  chain (no processing, no latency). Switching one only touches the connections that change (the bus keeps
  a list of its edges), and a delay switched on again starts with an empty line (no echoes from before).
- **Gain** is our passthrough node (miniaudio hands a passthrough node one buffer for input and output) that
  scales the frames in place, ramping to a new gain over the engine's `VolumeSmoothingFrames` (no clicks; the
  tests use 0). The main thread stores the target gain in an atomic; only the audio thread touches the ramp.
- `AudioEngine::SetMasterVolume` still scales the endpoint, after the mixer.

`Configure(settings)` destroys and rebuilds the graph (a few nodes; it happens when the project opens, when
its Audio settings change in the editor, and when play stops) and increments `GetGraphVersion()`.
`AudioEngine::Init` and `Shutdown` rebuild and drop the nodes with the engine (`OnEngineInitialized`,
`OnEngineShutdown`), so tests that replace the engine get a fresh graph with the current settings.

## 4. Scenes and sources

`AudioSystem` (one per running scene) keeps one `AudioBus` (its scene bus: a passthrough node) per mixer bus its
voices use, made on first use and attached to that mixer bus's Input. Pausing the scene stops its scene buses,
which freezes only its voices; the listener's `AudioListener.Volume` scales its scene buses. When the mixer's
graph version changes, every scene bus attaches to its bus again.

`AudioSourceComponent::OutputBus` (a string; empty = Master) names the bus. A name the mixer does not have
plays on Master with one warning per source. Changing `OutputBus` while a source plays moves its voices (main
voice and one-shots) to the new bus without restarting them.

## 5. Runtime control

`AudioMixer` (static, main thread): `FindBus`, `GetBusName`, `GetParent`, `GetVolume` (moving during a fade),
`GetTargetVolume`, `SetVolume(bus, dB, fadeSeconds)` (linear in decibels over unscaled game time: advanced by
`AudioEngine::Update` / `AdvanceGameClock`), `IsMuted`/`SetMuted`, `IsSoloed`/`SetSoloed`,
`GetEffectiveGain(bus)` (the product of the bus's and its ancestors' gains: what a voice on it gets from the
mixer), `GetEffectCount`, `Get/SetEffectParameter(bus, effect, parameter, value)` with `Enabled`, `Cutoff`,
`Feedback`, `Wet` and `Dry`.

Runtime changes belong to the process: they survive `Scene.Load` (a settings menu sets them once), and the
editor resets them to the project's settings when play stops. Games that want the player's volumes back at the
next start keep them in `Prefs` and set them at start.

## 6. Scripting and C#

Lua `AudioMixer` namespace (bus names are strings; effect indices count from 1 like every Lua index):

```lua
AudioMixer.SetVolume("Music", AudioMixer.LinearToDecibels(slider.value))   -- a settings slider
AudioMixer.SetVolume("Music", -80, 2.0)                                      -- fade out over 2 s
AudioMixer.SetMuted("Effects", true)
AudioMixer.SetEffectParameter("Effects", 1, "Enabled", 1)                    -- muffle (low-pass) the effects
Audio.PlayOneShot("Audio/Click.wav", 1.0, "UI")
```

`GetBuses()`, `HasBus`, `GetVolume`, `SetVolume`, `IsMuted`, `SetMuted`, `IsSoloed`, `SetSoloed`,
`GetEffectiveGain`, `GetEffectCount`, `GetEffectParameter`, `SetEffectParameter`, `DecibelsToLinear`,
`LinearToDecibels`. Unknown buses, effects and parameters raise errors that list what exists.

C#: `Melaphyre.AudioMixer` with the same functions (effect indices from 0, like C#), through
`NativeApi::InvokeEngineJson("AudioMixer.<Function>")`; `DecibelsToLinear` and `LinearToDecibels` are
computed in C#.

## 7. Editor and commands

Project Settings ▸ Audio lists the buses: name, parent, volume slider (dB), mute and solo, and each bus's
effects (type, enabled, parameters) with add and remove buttons. Every edit is a command.

- `audio.mixer`: the settings, and in play mode the runtime volumes, mutes, solos and effective gains.
- `audio.setBus {bus: {Name, Parent?, Volume?, Mute?, Solo?, Effects?}}`: adds a bus or replaces the bus with
  the same name, fields as in the project file (undoable, saved).
- `audio.removeBus {name}`: removes a bus; its children move to its parent. Master cannot be removed.
- `audio.setVolume {bus, volume?, mute?, solo?, fade?}`: a bus's runtime volume (dB, with an optional fade in
  seconds), mute and solo in play mode (like a game's slider); play stop restores the project's values.
- `project.getSettings` / `project.setSettings` carry the whole `Audio` section.

## 8. Errors and limits

At most 64 buses and 8 effects per bus. Volumes are clamped to -80..+20 dB at run time (NaN is an error).
Effect parameter changes from the main thread recompute filter coefficients while the audio thread may read
them: at worst one block mixes old and new coefficients (no crash; sizes never change). Building a node that
miniaudio refuses logs an error and leaves that effect out of the chain.

## 9. Test plan

- `Melaphyre-Tests/src/Audio/AudioMixerTests.cpp` (offline engine, constant and sine clips): -6 dB gives
  half amplitude (0.501), mute and -80 dB give silence, a parent's volume scales its children, solo silences
  the other buses but keeps the soloed bus's ancestors, fades reach their target in unscaled time, a low-pass
  filter attenuates a 10 kHz sine and keeps a 100 Hz one, a high-pass the opposite, the delay echoes and
  starts empty when switched on again, a source moves buses while playing (also a one-shot started in the
  frame of the change), unknown buses play on Master with one warning, project volumes below -80 dB start at
  -80, `Configure` and engine restarts keep scenes playing.
- `AudioMixerSettingsTests`: defaults, validation errors (names, parents, cycles, ranges, limits), the Value
  round trip, project files with and without the section.
- Lua `Audio/AudioMixer.test.lua`, editor `audio.*` command and UI tests, a C# plugin test, and the FeatureTest
  `AudioMixer` suite.

## 10. Rejected alternatives

- **`ma_sound_group` per bus.** A sound group is a full `ma_sound` (resampler, spatializer, a cache of up to 480
  frames): it delays everything once more and keeps sounds audible after a stop (Design/Audio.md §7). A bus
  needs only a gain.
- **One mixer per scene.** Buses are a project setting and a settings menu changes them for the whole game; a
  scene-owned mixer would reset at every `Scene.Load`. Scenes keep their own pausable bus per mixer bus instead.
- **A hand-written reverb.** Easy to write badly (metallic, denormals, CPU spikes); left until a vendored,
  tested DSP library is chosen.
- **Linear volumes in the settings.** Decibels match how mixers and users think (-6 dB, -12 dB); Lua and C# have
  `LinearToDecibels` for 0..1 sliders.
