#include <doctest/doctest.h>

#include "Audio/AudioTestUtils.h"

#include "Melaphyre/Audio/AudioEngine.h"
#include "Melaphyre/Audio/AudioSystem.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <limits>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

TEST_SUITE("Audio")
{
	TEST_CASE("AudioEngine: offline engines start and stop repeatedly")
	{
		ScopedAudioEngine audio;
		for (int round = 0; round < 3; round++)
		{
			CAPTURE(round);
			AudioEngine::Shutdown();
			CHECK_FALSE(AudioEngine::IsInitialized());
			CHECK(AudioEngine::GetLiveVoiceCount() == 0);
			CHECK(AudioEngine::GetSampleRate() == 0);

			AudioEngineSpecification specification;
			specification.Mode = AudioEngineMode::Offline;
			specification.ManualJobProcessing = round % 2 == 0;
			specification.SampleRate = round == 2 ? 44100 : 0;
			REQUIRE(AudioEngine::Init(specification).IsOk());
			CHECK(AudioEngine::IsInitialized());
			CHECK(AudioEngine::GetMode() == AudioEngineMode::Offline);
			CHECK(AudioEngine::GetSampleRate() == (round == 2 ? 44100u : 48000u));
			CHECK(AudioEngine::GetChannels() == 2);
			CHECK(AudioEngine::GetBackendName() == "Offline");
			CHECK(AudioEngine::GetMasterVolume() == 1.0f);
			CHECK(AudioEngine::Init(specification).IsError()); // already initialized

			std::vector<float> silence(512, 1.0f);
			CHECK(AudioEngine::Render(silence) == 256);
			CHECK(Peak(silence) == 0.0f);
		}
	}

	TEST_CASE("AudioEngine: invalid specifications are refused")
	{
		ScopedAudioEngine audio;
		AudioEngine::Shutdown();

		AudioEngineSpecification specification;
		specification.Mode = AudioEngineMode::Offline;
		specification.Channels = 300;
		CHECK(AudioEngine::Init(specification).IsError());
		specification.Channels = 2;
		specification.SampleRate = 100;
		CHECK(AudioEngine::Init(specification).IsError());
		specification.SampleRate = 48000;
		specification.MaxVoices = 0;
		CHECK(AudioEngine::Init(specification).IsError());
		CHECK_FALSE(AudioEngine::IsInitialized());
	}

	TEST_CASE("AudioEngine: master volume scales everything and is clamped")
	{
		ScopedAudioEngine audio;
		audio.GetLibrary().Add(AssetHandle(7001), MakeConstantClip(1.0f, 4800));
		Ref<Scene> scene = CreateRef<Scene>("Master");
		AddListener(*scene);
		AddSource(*scene, AssetHandle(7001));
		scene->OnRuntimeStart();
		glm::vec2 frame = LastFrame(RunFrame(*scene, audio));
		CHECK(frame.x == doctest::Approx(1.0f));
		CHECK(frame.y == doctest::Approx(1.0f));

		AudioEngine::SetMasterVolume(0.5f);
		CHECK(AudioEngine::GetMasterVolume() == 0.5f);
		frame = LastFrame(RunFrame(*scene, audio));
		CHECK(frame.x == doctest::Approx(0.5f));
		CHECK(frame.y == doctest::Approx(0.5f));

		AudioEngine::SetMasterVolume(3.0f);
		CHECK(AudioEngine::GetMasterVolume() == 1.0f);
		AudioEngine::SetMasterVolume(-1.0f);
		CHECK(AudioEngine::GetMasterVolume() == 0.0f);
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);
		LogWatcher log;
		AudioEngine::SetMasterVolume(std::numeric_limits<float>::quiet_NaN());
		CHECK(AudioEngine::GetMasterVolume() == 0.0f);
		CHECK(log.Contains("master volume"));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioEngine: the automatic pump advances sounds with game time")
	{
		ScopedAudioEngine audio;
		AudioEngine::Shutdown();
		AudioEngineSpecification specification;
		specification.Mode = AudioEngineMode::Offline;
		specification.AutoPump = true;
		specification.ManualJobProcessing = true;
		REQUIRE(AudioEngine::Init(specification).IsOk());

		audio.GetLibrary().Add(AssetHandle(7001), MakeConstantClip(1.0f, 4800)); // 0.1 s
		Ref<Scene> scene = CreateRef<Scene>("Pump");
		AddListener(*scene);
		Entity source = AddSource(*scene, AssetHandle(7001), glm::vec3(0.0f), false, false);
		scene->OnRuntimeStart();
		scene->OnUpdateRuntime(1.0f / 60.0f);
		AudioSystem& system = GetAudioSystem(*scene);
		CHECK(system.IsPlaying(source));

		// Nothing else renders: only the pump moves the clip to its end.
		for (int frame = 0; frame < 6; frame++)
			AudioEngine::Update(1.0f / 60.0f);
		CHECK(system.IsPlaying(source));
		for (int frame = 0; frame < 4; frame++)
			AudioEngine::Update(1.0f / 60.0f);
		scene->OnUpdateRuntime(1.0f / 60.0f);
		CHECK_FALSE(system.IsPlaying(source));

		// A long hitch renders at most one second.
		AudioEngine::Update(3600.0f);
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioEngine: the voice limit refuses new sounds with one warning")
	{
		ScopedAudioEngine audio(2);
		audio.GetLibrary().Add(AssetHandle(7001), MakeConstantClip(0.25f, 48000));
		Ref<Scene> scene = CreateRef<Scene>("Voices");
		AddListener(*scene);
		Entity source = AddSource(*scene, AssetHandle(7001));
		scene->OnRuntimeStart();
		RunFrame(*scene, audio);
		AudioSystem& system = GetAudioSystem(*scene);

		LogWatcher log;
		system.PlayOneShot(source, AssetHandle(7001));
		CHECK(AudioEngine::GetLiveVoiceCount() == 2);
		system.PlayOneShot(source, AssetHandle(7001));
		system.PlayOneShot(source, AssetHandle(7001));
		CHECK(AudioEngine::GetLiveVoiceCount() == 2);
		CHECK(system.GetVoiceCount() == 2);
		CHECK(log.CountContaining("voices are playing") == 1);
		CHECK(LastFrame(RunFrame(*scene, audio)).x == doctest::Approx(0.5f));

		scene->OnRuntimeStop();
		CHECK(AudioEngine::GetLiveVoiceCount() == 0);
	}

	TEST_CASE("AudioEngine: shutting down under live voices is reported and safe")
	{
		ScopedAudioEngine audio;
		audio.GetLibrary().Add(AssetHandle(7001), MakeConstantClip(0.25f, 48000));
		Ref<Scene> scene = CreateRef<Scene>("Leaky");
		Entity source = AddSource(*scene, AssetHandle(7001));
		scene->OnRuntimeStart();
		RunFrame(*scene, audio);
		REQUIRE(AudioEngine::GetLiveVoiceCount() == 1);

		LogWatcher log;
		AudioEngine::Shutdown();
		CHECK(log.Contains("voices still alive"));

		// A new engine while the scene still runs: the scene's bus and voices belong to the old one,
		// so the scene stays silent instead of touching freed miniaudio objects.
		AudioEngineSpecification specification;
		specification.Mode = AudioEngineMode::Offline;
		specification.ManualJobProcessing = true;
		specification.AutoPump = false;
		REQUIRE(AudioEngine::Init(specification).IsOk());
		AudioSystem& system = GetAudioSystem(*scene);
		system.Play(source);
		system.PlayOneShot(source, AssetHandle(7001));
		system.PlayClip(AssetHandle(7001));
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);
		CHECK(AudioEngine::GetLiveVoiceCount() == 0);
		scene->OnRuntimeStop();
		CHECK(AudioEngine::GetLiveVoiceCount() == 0);
	}

	TEST_CASE("AudioEngine: a device engine starts on any machine" * doctest::skip())
	{
		// Opt-in (--no-skip): opens the default playback device (or falls back to offline).
		ScopedAudioEngine audio;
		AudioEngine::Shutdown();
		REQUIRE(AudioEngine::Init().IsOk());
		CHECK(AudioEngine::IsInitialized());
		CHECK_FALSE(AudioEngine::GetBackendName().empty());
		CHECK(AudioEngine::GetSampleRate() > 0);
		CHECK(AudioEngine::GetChannels() > 0);
		MESSAGE("Audio backend: " << AudioEngine::GetBackendName() << " (" << AudioEngine::GetDeviceName() << ")");
		AudioEngine::Update(1.0f / 60.0f);
		AudioEngine::Shutdown();
	}
}
