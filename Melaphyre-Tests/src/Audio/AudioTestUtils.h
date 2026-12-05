#pragma once

#include "Melaphyre/Audio/AudioClip.h"
#include "Melaphyre/Audio/AudioClipProvider.h"
#include "Melaphyre/Audio/AudioEngine.h"
#include "Melaphyre/Audio/AudioSystem.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Scene/Entity.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace Melaphyre::Tests {

	// Engine settings of the audio tests: offline, 48 kHz stereo, stream jobs processed inside
	// Render() (no threads), no volume ramps. Everything rendered is deterministic.
	constexpr uint32_t TestSampleRate = 48000;
	constexpr uint32_t TestChannels = 2;
	// One 60 Hz frame of audio.
	constexpr uint32_t FrameSamples = TestSampleRate / 60;

	// Replaces the process's audio engine by a deterministic test engine for the scope, with an
	// AudioClipLibrary as the clip provider, and restores the previous engine and provider afterwards.
	// With `autoPump` the engine advances with Update()/AdvanceGameClock() like an application's.
	class ScopedAudioEngine
	{
	public:
		explicit ScopedAudioEngine(uint32_t maxVoices = 256, bool autoPump = false);
		~ScopedAudioEngine();

		ScopedAudioEngine(const ScopedAudioEngine&) = delete;
		ScopedAudioEngine& operator=(const ScopedAudioEngine&) = delete;

		AudioClipLibrary& GetLibrary() { return *m_Library; }
		// Mixes `frames` frames; returns them interleaved (left, right, left, ...).
		std::vector<float> Render(uint32_t frames);
	private:
		AudioEngineSpecification m_Previous;
		Ref<IAudioClipProvider> m_PreviousProvider;
		Ref<AudioClipLibrary> m_Library;
		bool m_WasInitialized = false;
	};

	// One game frame: the scene advances 1/60 s, then the mixer renders that much audio.
	std::vector<float> RunFrame(Scene& scene, ScopedAudioEngine& audio, uint32_t frames = FrameSamples);
	// Runs `count` frames and returns the audio of the last one.
	std::vector<float> RunFrames(Scene& scene, ScopedAudioEngine& audio, uint32_t count);

	// Scene building blocks. Sources are created with PlayOnAwake.
	Entity AddListener(Scene& scene, const glm::vec3& position = glm::vec3(0.0f), const glm::vec3& eulerDegrees = glm::vec3(0.0f));
	Entity AddSource(Scene& scene, AssetHandle clip, const glm::vec3& position = glm::vec3(0.0f), bool spatial = false, bool loop = true);
	AudioSystem& GetAudioSystem(Scene& scene);

	// A 16-bit PCM WAV file (interleaved samples), written like an asset on disk.
	void WriteWav16(const std::filesystem::path& path, std::span<const int16_t> samples, uint32_t channels, uint32_t sampleRate);
	std::vector<int16_t> MakeSine16(uint32_t frames, uint32_t channels, uint32_t sampleRate, float frequency = 440.0f, float amplitude = 0.5f);
	// A decoded clip whose every sample is `value` (gain measurements read it back exactly).
	Ref<AudioClip> MakeConstantClip(float value, uint32_t frames, uint32_t channels = 1, uint32_t sampleRate = TestSampleRate);

	// The largest absolute sample.
	float Peak(std::span<const float> samples);
	// The last frame of a stereo buffer: x = left, y = right.
	glm::vec2 LastFrame(std::span<const float> samples);
	std::filesystem::path GetAudioAssetPath(std::string_view fileName);

	// Watches the log from construction on.
	class LogWatcher
	{
	public:
		LogWatcher();
		// A warning or error logged since construction contains `text`.
		bool Contains(std::string_view text) const;
		size_t CountContaining(std::string_view text) const;
	private:
		uint64_t m_Start = 0;
	};

}
