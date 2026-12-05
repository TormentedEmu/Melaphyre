#include "AudioTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Scene/Scene.h"

#include <doctest/doctest.h>

#include <cmath>
#include <numbers>

namespace Melaphyre::Tests {

	namespace {

		void AppendU16(std::vector<uint8_t>& bytes, uint16_t value)
		{
			bytes.push_back(static_cast<uint8_t>(value & 0xFF));
			bytes.push_back(static_cast<uint8_t>(value >> 8));
		}

		void AppendU32(std::vector<uint8_t>& bytes, uint32_t value)
		{
			for (int shift = 0; shift < 32; shift += 8)
				bytes.push_back(static_cast<uint8_t>((value >> shift) & 0xFF));
		}

		void AppendTag(std::vector<uint8_t>& bytes, std::string_view tag)
		{
			bytes.insert(bytes.end(), tag.begin(), tag.end());
		}

	}

	ScopedAudioEngine::ScopedAudioEngine(uint32_t maxVoices, bool autoPump)
	{
		m_WasInitialized = AudioEngine::IsInitialized();
		m_Previous = AudioEngine::GetSpecification();
		m_PreviousProvider = AudioEngine::GetClipProvider();
		AudioEngine::Shutdown();

		AudioEngineSpecification specification;
		specification.Mode = AudioEngineMode::Offline;
		specification.SampleRate = TestSampleRate;
		specification.Channels = TestChannels;
		specification.AutoPump = autoPump;
		specification.ManualJobProcessing = true;
		specification.VolumeSmoothingFrames = 0;
		specification.MaxVoices = maxVoices;
		Result<void> initialized = AudioEngine::Init(specification);
		REQUIRE_MESSAGE(initialized.IsOk(), (initialized.IsOk() ? "" : initialized.GetError()));

		m_Library = CreateRef<AudioClipLibrary>();
		AudioEngine::SetClipProvider(m_Library);
	}

	ScopedAudioEngine::~ScopedAudioEngine()
	{
		AudioEngine::Shutdown();
		AudioEngine::SetClipProvider(m_PreviousProvider);
		if (m_WasInitialized && AudioEngine::Init(m_Previous).IsError())
			MP_CORE_ERROR("The audio tests could not restore the audio engine");
	}

	std::vector<float> ScopedAudioEngine::Render(uint32_t frames)
	{
		std::vector<float> samples(static_cast<size_t>(frames) * TestChannels, -100.0f);
		const uint64_t rendered = AudioEngine::Render(samples);
		CHECK(rendered == frames);
		return samples;
	}

	std::vector<float> RunFrame(Scene& scene, ScopedAudioEngine& audio, uint32_t frames)
	{
		scene.OnUpdateRuntime(1.0f / 60.0f);
		return audio.Render(frames);
	}

	std::vector<float> RunFrames(Scene& scene, ScopedAudioEngine& audio, uint32_t count)
	{
		std::vector<float> last;
		for (uint32_t i = 0; i < count; i++)
			last = RunFrame(scene, audio);
		return last;
	}

	Entity AddListener(Scene& scene, const glm::vec3& position, const glm::vec3& eulerDegrees)
	{
		Entity listener = scene.CreateEntity("Listener");
		listener.GetTransform().Translation = position;
		listener.GetTransform().SetRotationEuler(eulerDegrees);
		listener.AddComponent<AudioListenerComponent>();
		return listener;
	}

	Entity AddSource(Scene& scene, AssetHandle clip, const glm::vec3& position, bool spatial, bool loop)
	{
		Entity source = scene.CreateEntity("Source");
		source.GetTransform().Translation = position;
		AudioSourceComponent& component = source.AddComponent<AudioSourceComponent>();
		component.Clip = clip;
		component.Spatial = spatial;
		component.Loop = loop;
		return source;
	}

	AudioSystem& GetAudioSystem(Scene& scene)
	{
		AudioSystem* system = scene.GetSystem<AudioSystem>();
		REQUIRE(system);
		return *system;
	}

	void WriteWav16(const std::filesystem::path& path, std::span<const int16_t> samples, uint32_t channels, uint32_t sampleRate)
	{
		const uint32_t dataSize = static_cast<uint32_t>(samples.size() * sizeof(int16_t));
		std::vector<uint8_t> bytes;
		AppendTag(bytes, "RIFF");
		AppendU32(bytes, 36 + dataSize);
		AppendTag(bytes, "WAVE");
		AppendTag(bytes, "fmt ");
		AppendU32(bytes, 16);
		AppendU16(bytes, 1); // PCM
		AppendU16(bytes, static_cast<uint16_t>(channels));
		AppendU32(bytes, sampleRate);
		AppendU32(bytes, sampleRate * channels * 2);
		AppendU16(bytes, static_cast<uint16_t>(channels * 2));
		AppendU16(bytes, 16);
		AppendTag(bytes, "data");
		AppendU32(bytes, dataSize);
		for (int16_t sample : samples)
			AppendU16(bytes, static_cast<uint16_t>(sample));
		Result<void> written = FileSystem::WriteBinary(path, bytes);
		REQUIRE_MESSAGE(written.IsOk(), (written.IsOk() ? "" : written.GetError()));
	}

	std::vector<int16_t> MakeSine16(uint32_t frames, uint32_t channels, uint32_t sampleRate, float frequency, float amplitude)
	{
		std::vector<int16_t> samples(static_cast<size_t>(frames) * channels);
		for (uint32_t frame = 0; frame < frames; frame++)
		{
			const double phase = 2.0 * std::numbers::pi * frequency * frame / sampleRate;
			const auto value = static_cast<int16_t>(std::lround(std::sin(phase) * amplitude * 32767.0));
			for (uint32_t channel = 0; channel < channels; channel++)
				samples[static_cast<size_t>(frame) * channels + channel] = value;
		}
		return samples;
	}

	Ref<AudioClip> MakeConstantClip(float value, uint32_t frames, uint32_t channels, uint32_t sampleRate)
	{
		Result<Ref<AudioClip>> clip = AudioClip::CreateFromSamples(std::vector<float>(static_cast<size_t>(frames) * channels, value), channels, sampleRate, "Constant");
		REQUIRE(clip.IsOk());
		return *clip;
	}

	float Peak(std::span<const float> samples)
	{
		float peak = 0.0f;
		for (float sample : samples)
			peak = std::max(peak, std::abs(sample));
		return peak;
	}

	glm::vec2 LastFrame(std::span<const float> samples)
	{
		REQUIRE(samples.size() >= 2);
		return glm::vec2(samples[samples.size() - 2], samples[samples.size() - 1]);
	}

	std::filesystem::path GetAudioAssetPath(std::string_view fileName)
	{
		return std::filesystem::path(MP_TESTS_ASSETS_DIR) / "Audio" / fileName;
	}

	LogWatcher::LogWatcher()
		: m_Start(Log::GetBuffer()->GetLatestSequence())
	{
	}

	bool LogWatcher::Contains(std::string_view text) const
	{
		return CountContaining(text) > 0;
	}

	size_t LogWatcher::CountContaining(std::string_view text) const
	{
		size_t count = 0;
		for (const LogEntry& entry : Log::GetBuffer()->GetEntriesAfter(m_Start))
		{
			if (entry.Level >= LogLevel::Warning && entry.Message.find(text) != std::string::npos)
				count++;
		}
		return count;
	}

}
