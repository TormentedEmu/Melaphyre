#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Reflection/Value.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The project's mixer (Docs/Design/AudioMixer.md §2): buses with a parent, a volume in decibels, mute, solo and
// a chain of effects. Plain data, usable by the Project module without the rest of Audio.

namespace Melaphyre {

	enum class AudioEffectType : uint8_t
	{
		LowPass = 0, // removes frequencies above Cutoff (miniaudio's second-order low-pass node)
		HighPass,    // removes frequencies below Cutoff
		Delay        // an echo: DelayTime, Feedback (decay), Wet and Dry levels (miniaudio's delay node)
	};

	std::string_view AudioEffectTypeToString(AudioEffectType type);
	std::optional<AudioEffectType> AudioEffectTypeFromString(std::string_view name);

	struct AudioBusEffect
	{
		static constexpr float MinCutoff = 10.0f;
		static constexpr float MaxCutoff = 24000.0f;
		static constexpr float MaxDelayTime = 2.0f;
		static constexpr float MaxFeedback = 0.95f;

		AudioEffectType Type = AudioEffectType::LowPass;
		bool Enabled = true;
		float Cutoff = 1000.0f;   // hertz (LowPass, HighPass); clamped below half the sample rate
		float DelayTime = 0.25f;  // seconds (Delay), 0.001 to MaxDelayTime; fixed while the mixer runs
		float Feedback = 0.4f;    // how much of the echo repeats (Delay), 0 to MaxFeedback
		float Wet = 0.5f;         // echo level (Delay), 0 to 1
		float Dry = 1.0f;         // direct sound level (Delay), 0 to 1

		bool operator==(const AudioBusEffect&) const = default;
	};

	struct AudioBusDefinition
	{
		std::string Name;
		std::string Parent = "Master"; // "" for Master only
		float Volume = 0.0f;           // decibels: 0 = unchanged, -6 ≈ half amplitude, -80 = silent; at most +20
		bool Mute = false;
		bool Solo = false;
		std::vector<AudioBusEffect> Effects;

		bool operator==(const AudioBusDefinition&) const = default;
	};

	struct AudioMixerSettings
	{
		static constexpr size_t MaxBuses = 64;
		static constexpr size_t MaxEffectsPerBus = 8;
		static constexpr size_t MaxNameLength = 64;
		static constexpr float MinVolume = -80.0f; // and below: silence
		static constexpr float MaxVolume = 20.0f;
		static constexpr std::string_view MasterBus = "Master";

		std::vector<AudioBusDefinition> Buses;

		// Master with Music, Effects, Voice and UI under it, all at 0 dB without effects.
		static AudioMixerSettings MakeDefault();

		// Names are 1 to MaxNameLength characters without control characters, unique; "Master" exists, has
		// no parent and every other bus reaches it through parents (no cycles); values are in range. Errors
		// name the bus, effect and field.
		Result<void> Validate() const;

		const AudioBusDefinition* FindBus(std::string_view name) const;
		AudioBusDefinition* FindBus(std::string_view name);

		// The settings as maps and arrays with PascalCase keys (project files and commands), and back;
		// FromValue validates everything ("Audio.Buses[2] 'Music'.Effects[0].Cutoff: ...").
		Value ToValue() const;
		static Result<AudioMixerSettings> FromValue(const Value& value);

		bool operator==(const AudioMixerSettings&) const = default;
	};

}
