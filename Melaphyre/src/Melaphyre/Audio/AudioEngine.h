#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/Timestep.h"

#include <cstdint>
#include <span>
#include <string>

namespace Melaphyre {

	class IAudioClipProvider;

	enum class AudioEngineMode
	{
		Device = 0, // mixes into the default playback device on miniaudio's audio thread
		Offline     // no device: the mixer runs only when Render() or the automatic pump asks for frames
	};

	struct AudioEngineSpecification
	{
		AudioEngineMode Mode = AudioEngineMode::Device;
		uint32_t SampleRate = 0; // 0: the device's native rate (Device), 48000 (Offline)
		uint32_t Channels = 0;   // 0: the device's native channel count (Device), 2 (Offline)
		// Offline only: Update(timestep) renders timestep * SampleRate frames and discards them, so
		// sounds advance with game time in headless runs (one-shots end, isPlaying turns false).
		bool AutoPump = true;
		// Offline only: no resource-manager threads; stream jobs run inside Render(). Makes streaming
		// fully deterministic (tests).
		bool ManualJobProcessing = false;
		uint32_t VolumeSmoothingFrames = 256; // ramp length of volume changes; 0 in tests
		uint32_t MaxVoices = 256;             // playing instances beyond this are refused with a warning
		uint32_t ResourceJobThreads = 1;      // stream decoding threads (ignored with ManualJobProcessing)
	};

	// The process-wide audio engine (Docs/Architecture.md §4.10): miniaudio's ma_engine and resource
	// manager, the master volume and the source of audio clips. Main thread only. Init() never fails
	// because of the machine: without a usable device the engine runs offline and silent.
	class AudioEngine
	{
	public:
		static Result<void> Init(const AudioEngineSpecification& specification = {});
		// Every voice (and therefore every running scene) must be gone first.
		static void Shutdown();
		static bool IsInitialized();

		// The values in effect (a Device request may have fallen back to Offline; rates and channel
		// counts resolved). Before Init(): Offline and the defaults.
		static AudioEngineMode GetMode();
		static const AudioEngineSpecification& GetSpecification();
		static uint32_t GetSampleRate();
		static uint32_t GetChannels();
		// "WASAPI", "Core Audio", "PulseAudio", ..., "Null" (no device found) or "Offline".
		static const std::string& GetBackendName();
		static const std::string& GetDeviceName();

		// Linear gain applied to everything, clamped to [0, 1].
		static void SetMasterVolume(float volume);
		static float GetMasterVolume();

		// Once per frame on the main thread (EngineLayer). Offline with AutoPump: advances the mixer
		// by the frame's duration, unless a host holds the game clock (AudioGameClock).
		static void Update(Timestep timestep);
		// Offline with AutoPump, while an AudioGameClock exists: advances the mixer by one game frame's
		// duration. Hosts whose game frames do not follow their application frames (the editor runs many
		// play frames in one application frame for play.step and play.wait) call it after every game
		// frame instead, so sounds advance exactly with game time. Does nothing otherwise.
		static void AdvanceGameClock(Timestep timestep);
		// An Offline, AutoPump engine whose time passes only with game frames (an AudioGameClock
		// exists): a paused scene is frozen without stopping its voices, and its stepped frames are heard.
		static bool IsDrivenByGameClock();
		// Offline only: mixes `interleavedOut.size() / GetChannels()` frames into the buffer (32-bit
		// float, interleaved) and returns the number of frames written. Tests drive the mixer with it.
		static uint64_t Render(std::span<float> interleavedOut);

		// Every playing instance (scene voices and one-shots) alive in the engine.
		static uint32_t GetLiveVoiceCount();

		// Where AudioSystems get clips from (the asset manager once integrated, fakes in tests). The
		// provider survives Init()/Shutdown(); set nullptr to disconnect it.
		static void SetClipProvider(Ref<IAudioClipProvider> provider);
		static const Ref<IAudioClipProvider>& GetClipProvider();
	private:
		friend class AudioGameClock;
		static void AddGameClockHolder();
		static void RemoveGameClockHolder();
		// Offline with AutoPump: renders `timestep` of audio and discards it (at most one second a call).
		static void Pump(Timestep timestep);
	};

	// Gives the audio clock to the host while it exists (AudioEngine::AdvanceGameClock): the
	// application's frames no longer advance an offline engine, the host's game frames do. Counted, so
	// overlapping holders keep it until the last one is gone; survives Init()/Shutdown(). Main thread.
	class AudioGameClock
	{
	public:
		AudioGameClock();
		~AudioGameClock();

		AudioGameClock(const AudioGameClock&) = delete;
		AudioGameClock& operator=(const AudioGameClock&) = delete;
	};

}
