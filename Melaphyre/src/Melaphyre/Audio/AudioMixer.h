#pragma once

#include "Melaphyre/Audio/AudioMixerSettings.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	// What an effect parameter of a running bus can be set to (SetEffectParameter).
	enum class AudioEffectParameter : uint8_t
	{
		Enabled = 0, // 0 or 1
		Cutoff,      // hertz (LowPass, HighPass)
		Feedback,    // 0 to 0.95 (Delay)
		Wet,         // 0 to 1 (Delay)
		Dry          // 0 to 1 (Delay)
	};

	std::optional<AudioEffectParameter> AudioEffectParameterFromString(std::string_view name);

	// The process-wide mixer (Docs/Design/AudioMixer.md): the project's buses as a miniaudio node graph between
	// the scenes' voices and the engine's endpoint. Each bus is its effects (low-pass, high-pass, delay nodes)
	// followed by a gain node that applies its volume, mute and solo, feeding its parent's first node; Master
	// feeds the endpoint (where AudioEngine::SetMasterVolume applies). Voices of AudioSources reach their
	// OutputBus through their scene's bus node, so pausing a scene still freezes only its voices.
	//
	// Volumes are decibels (0 = unchanged, -6 ≈ half amplitude, MinVolume and below = silence); runtime changes
	// (volumes with optional fades, mutes, solos, effect parameters) belong to the process and are reset by
	// Configure. Main thread only; the audio thread reads gains through atomics.
	class AudioMixer
	{
	public:
		static float DecibelsToLinear(float decibels);
		// 0 and below: MinVolume (silence).
		static float LinearToDecibels(float linear);

		// Rebuilds the buses from the settings (invalid settings: the defaults, with an error). Scenes reattach
		// their voices at their next update. Called by Engine::OpenProjectAssets and when the project's Audio
		// settings change; the graph is made again after AudioEngine::Init.
		static void Configure(const AudioMixerSettings& settings);
		static const AudioMixerSettings& GetSettings();
		// Counts every rebuild of the node graph (Configure, a new engine).
		static uint64_t GetGraphVersion();

		static uint32_t GetBusCount();
		static std::optional<uint32_t> FindBus(std::string_view name);
		// The bus a voice with OutputBus `name` plays on: the bus, or Master for "" and unknown names.
		static uint32_t ResolveBus(std::string_view name);
		static const std::string& GetBusName(uint32_t bus);
		// The parent's index, or std::nullopt for Master.
		static std::optional<uint32_t> GetParent(uint32_t bus);

		// The current volume in decibels (moving while a fade runs).
		static float GetVolume(uint32_t bus);
		// The volume a fade ends at (the current one without a fade).
		static float GetTargetVolume(uint32_t bus);
		// Sets the volume (clamped to MaxVolume; NaN refused), at once or linearly in decibels over `fadeSeconds`
		// of unscaled game time.
		static Result<void> SetVolume(uint32_t bus, float decibels, float fadeSeconds = 0.0f);
		static bool IsMuted(uint32_t bus);
		static void SetMuted(uint32_t bus, bool muted);
		static bool IsSoloed(uint32_t bus);
		// While any bus is soloed, only soloed buses, their ancestors and descendants are heard.
		static void SetSoloed(uint32_t bus, bool soloed);
		// The linear gain a voice on the bus gets from the mixer: its own and its ancestors' volumes, mutes and
		// solos (not the master volume or the listener).
		static float GetEffectiveGain(uint32_t bus);

		static uint32_t GetEffectCount(uint32_t bus);
		static Result<void> SetEffectParameter(uint32_t bus, uint32_t effect, AudioEffectParameter parameter, float value);
		static float GetEffectParameter(uint32_t bus, uint32_t effect, AudioEffectParameter parameter);

		// Advances fades (AudioEngine::Update or AdvanceGameClock: once per game frame, unscaled).
		static void Update(float deltaSeconds);

		// AudioEngine's lifecycle: the nodes live in the engine's graph.
		static void OnEngineInitialized();
		static void OnEngineShutdown();
	};

}
