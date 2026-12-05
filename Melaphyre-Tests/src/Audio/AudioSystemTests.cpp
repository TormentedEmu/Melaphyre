#include <doctest/doctest.h>

#include "Audio/AudioTestUtils.h"
#include "TestUtils.h"

#include "Melaphyre/Audio/AudioClipLoader.h"
#include "Melaphyre/Audio/AudioEngine.h"
#include "Melaphyre/Audio/AudioSystem.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <limits>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	constexpr AssetHandle LoopClip(7001);  // 0.1 s of 1.0
	constexpr AssetHandle ShortClip(7002); // 1000 frames of 1.0
	constexpr AssetHandle LongClip(7003);  // 2 s of 1.0
	constexpr AssetHandle HalfClip(7004);  // 0.1 s of 0.5

	void AddStandardClips(ScopedAudioEngine& audio)
	{
		audio.GetLibrary().Add(LoopClip, MakeConstantClip(1.0f, 4800));
		audio.GetLibrary().Add(ShortClip, MakeConstantClip(1.0f, 1000));
		audio.GetLibrary().Add(LongClip, MakeConstantClip(1.0f, 96000));
		audio.GetLibrary().Add(HalfClip, MakeConstantClip(0.5f, 4800));
	}

	float Left(std::span<const float> samples)
	{
		return LastFrame(samples).x;
	}

	// Every sample of a stereo buffer from frame `firstFrame` on equals `value`.
	bool IsConstantFrom(std::span<const float> samples, size_t firstFrame, float value)
	{
		for (size_t i = firstFrame * TestChannels; i < samples.size(); i++)
		{
			if (std::abs(samples[i] - value) > 1e-4f)
				return false;
		}
		return true;
	}

	void WriteConstantWav(const std::filesystem::path& path, uint32_t frames, int16_t value)
	{
		const std::vector<int16_t> samples(frames, value);
		WriteWav16(path, samples, 1, TestSampleRate);
	}

}

TEST_SUITE("Audio")
{
	TEST_CASE("AudioSystem: PlayOnAwake plays when the scene starts")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("Awake");
		AddListener(*scene);
		Entity awake = AddSource(*scene, LoopClip);
		Entity quiet = AddSource(*scene, LoopClip);
		quiet.GetComponent<AudioSourceComponent>().PlayOnAwake = false;
		Entity empty = AddSource(*scene, AssetHandle(0));

		LogWatcher log;
		scene->OnRuntimeStart();
		const std::vector<float> samples = RunFrame(*scene, audio);
		AudioSystem& system = GetAudioSystem(*scene);
		CHECK(system.IsPlaying(awake));
		CHECK_FALSE(system.IsPlaying(quiet));
		CHECK_FALSE(system.IsPlaying(empty));
		CHECK(Left(samples) == doctest::Approx(1.0f)); // one source only
		CHECK(IsConstantFrom(samples, 1, 1.0f));       // the resampler delays the start by a frame
		// PlayOnAwake without a clip is silent; an explicit Play() warns once.
		CHECK_FALSE(log.Contains("has no clip"));
		system.Play(empty);
		system.Play(empty);
		CHECK(log.CountContaining("has no clip") == 1);
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: Pause keeps the position, Stop rewinds, Play restarts")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("Transport");
		AddListener(*scene);
		Entity source = AddSource(*scene, LongClip, glm::vec3(0.0f), false, false);
		source.GetComponent<AudioSourceComponent>().PlayOnAwake = false;
		scene->OnRuntimeStart();
		RunFrame(*scene, audio);
		AudioSystem& system = GetAudioSystem(*scene);
		CHECK_FALSE(system.IsPlaying(source));
		CHECK(system.GetTime(source) == 0.0f);

		system.Play(source);
		CHECK(system.IsPlaying(source));
		CHECK(Left(RunFrames(*scene, audio, 3)) == doctest::Approx(1.0f));
		const float playedTime = system.GetTime(source);
		CHECK(playedTime > 0.04f);
		CHECK(playedTime < 0.07f);

		system.Pause(source);
		CHECK_FALSE(system.IsPlaying(source));
		CHECK(Peak(RunFrames(*scene, audio, 2)) == 0.0f);
		CHECK(system.GetTime(source) == playedTime);

		system.UnPause(source);
		CHECK(system.IsPlaying(source));
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(1.0f));
		CHECK(system.GetTime(source) > playedTime);

		// Play() on a paused source resumes it (Unity); on a playing one it restarts.
		system.Pause(source);
		const float pausedTime = system.GetTime(source);
		system.Play(source);
		CHECK(system.GetTime(source) == pausedTime);
		system.Play(source);
		CHECK(system.GetTime(source) == 0.0f);

		system.Stop(source);
		CHECK_FALSE(system.IsPlaying(source));
		CHECK(system.GetTime(source) == 0.0f);
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);
		system.UnPause(source); // not paused: nothing happens
		CHECK_FALSE(system.IsPlaying(source));
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);

		system.Play(source);
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(1.0f));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: finished clips stop and rewind; UnPause does not restart them")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("Finish");
		AddListener(*scene);
		Entity source = AddSource(*scene, ShortClip, glm::vec3(0.0f), false, false);
		scene->OnRuntimeStart();
		AudioSystem& system = GetAudioSystem(*scene);
		RunFrame(*scene, audio);
		CHECK(system.IsPlaying(source));

		RunFrames(*scene, audio, 2);
		CHECK_FALSE(system.IsPlaying(source));
		CHECK(system.GetTime(source) == 0.0f);
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);

		system.Pause(source);
		system.UnPause(source);
		CHECK_FALSE(system.IsPlaying(source));
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);

		system.Play(source);
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(1.0f));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: Play right at the end of a clip restarts it")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("EndRestart");
		AddListener(*scene);
		Entity source = AddSource(*scene, ShortClip, glm::vec3(0.0f), false, false);
		source.GetComponent<AudioSourceComponent>().PlayOnAwake = false;
		scene->OnRuntimeStart();
		RunFrame(*scene, audio);
		AudioSystem& system = GetAudioSystem(*scene);

		// Play() at any point around the end (before, at or after the last frame) restarts the clip;
		// voices that reached their end are replaced, never restarted.
		for (uint32_t frames = 990; frames <= 1010; frames++)
		{
			CAPTURE(frames);
			system.Play(source);
			audio.Render(frames);
			system.Play(source);
			CHECK(Left(audio.Render(FrameSamples)) == doctest::Approx(1.0f));
			CHECK(system.IsPlaying(source));
		}
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: finished one-shots do not replay when the source resumes")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("OneShotEnd");
		AddListener(*scene);
		Entity source = AddSource(*scene, LongClip);
		source.GetComponent<AudioSourceComponent>().PlayOnAwake = false;
		scene->OnRuntimeStart();
		RunFrame(*scene, audio);
		AudioSystem& system = GetAudioSystem(*scene);

		system.PlayOneShot(source, ShortClip);
		audio.Render(1500); // the one-shot ends before the system's next update
		system.Pause(source);
		system.UnPause(source);
		CHECK(Peak(audio.Render(FrameSamples)) == 0.0f);
		system.Play(source);
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(1.0f)); // only the source's own clip
		CHECK(system.GetVoiceCount() == 1);
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: looping clips play seamlessly past their end")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("Loop");
		AddListener(*scene);
		Entity source = AddSource(*scene, ShortClip, glm::vec3(0.0f), false, true);
		scene->OnRuntimeStart();
		RunFrame(*scene, audio);
		for (int frame = 0; frame < 6; frame++)
			CHECK(IsConstantFrom(RunFrame(*scene, audio), 0, 1.0f));
		CHECK(GetAudioSystem(*scene).IsPlaying(source));

		// Turning looping off lets the clip finish.
		source.GetComponent<AudioSourceComponent>().Loop = false;
		RunFrames(*scene, audio, 4);
		CHECK_FALSE(GetAudioSystem(*scene).IsPlaying(source));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: pitch and the clip's sample rate set the playback speed")
	{
		ScopedAudioEngine audio;
		audio.GetLibrary().Add(LongClip, MakeConstantClip(1.0f, 48000));                       // 1 s at 48 kHz
		audio.GetLibrary().Add(ShortClip, MakeConstantClip(1.0f, 12000, 1, TestSampleRate / 2)); // 0.5 s at 24 kHz
		Ref<Scene> scene = CreateRef<Scene>("Pitch");
		AddListener(*scene);
		Entity fast = AddSource(*scene, LongClip, glm::vec3(0.0f), false, false);
		fast.GetComponent<AudioSourceComponent>().Pitch = 2.0f;
		Entity lowRate = AddSource(*scene, ShortClip, glm::vec3(0.0f), false, false);
		scene->OnRuntimeStart();
		AudioSystem& system = GetAudioSystem(*scene);

		// Both last 0.5 s: 30 frames of 1/60 s.
		RunFrames(*scene, audio, 28);
		CHECK(system.IsPlaying(fast));
		CHECK(system.IsPlaying(lowRate));
		RunFrames(*scene, audio, 4);
		CHECK_FALSE(system.IsPlaying(fast));
		CHECK_FALSE(system.IsPlaying(lowRate));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: time can be read and set, also before Play")
	{
		ScopedAudioEngine audio;
		audio.GetLibrary().Add(LongClip, MakeConstantClip(1.0f, 48000));
		Ref<Scene> scene = CreateRef<Scene>("Time");
		AddListener(*scene);
		Entity source = AddSource(*scene, LongClip, glm::vec3(0.0f), false, false);
		source.GetComponent<AudioSourceComponent>().PlayOnAwake = false;
		scene->OnRuntimeStart();
		RunFrame(*scene, audio);
		AudioSystem& system = GetAudioSystem(*scene);

		system.SetTime(source, 0.5f);
		CHECK(system.GetTime(source) == doctest::Approx(0.5f));
		CHECK_FALSE(system.IsPlaying(source));
		system.Play(source);
		RunFrame(*scene, audio);
		CHECK(system.GetTime(source) > 0.5f);
		CHECK(system.GetTime(source) < 0.55f);

		system.SetTime(source, -3.0f);
		CHECK(system.GetTime(source) == 0.0f);
		system.SetTime(source, 99.0f);
		CHECK(system.GetTime(source) == doctest::Approx(47999.0f / 48000.0f));
		LogWatcher log;
		system.SetTime(source, std::numeric_limits<float>::quiet_NaN());
		CHECK(log.Contains("not a finite number"));
		RunFrames(*scene, audio, 2);
		CHECK_FALSE(system.IsPlaying(source));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: PlayOneShot mixes on top of the source and is cleaned up")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("OneShot");
		AddListener(*scene);
		Entity source = AddSource(*scene, LoopClip);
		source.GetComponent<AudioSourceComponent>().Volume = 0.5f;
		scene->OnRuntimeStart();
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(0.5f));
		AudioSystem& system = GetAudioSystem(*scene);

		system.PlayOneShot(source, ShortClip, 0.5f);
		CHECK(system.GetVoiceCount() == 2);
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(0.75f)); // 0.5 + 0.5 * 0.5
		RunFrames(*scene, audio, 2);
		CHECK(system.GetVoiceCount() == 1);
		CHECK(AudioEngine::GetLiveVoiceCount() == 1);
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(0.5f));

		// One-shots follow the source's volume and pause with it; Stop() ends them.
		system.PlayOneShot(source, LongClip);
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(1.0f));
		system.Pause(source);
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);
		system.UnPause(source);
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(1.0f));
		system.Stop(source);
		CHECK(system.GetVoiceCount() == 1); // the source keeps its (stopped) voice
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);

		LogWatcher log;
		system.PlayOneShot(source, AssetHandle(0));
		system.PlayOneShot(source, AssetHandle(424242));
		system.PlayOneShot(source, AssetHandle(424242));
		CHECK(log.Contains("no clip given"));
		CHECK(log.CountContaining("424242") == 1);
		CHECK(system.GetVoiceCount() == 1);
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: pausing the scene freezes its sounds")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("Pause");
		AddListener(*scene);
		Entity source = AddSource(*scene, LongClip, glm::vec3(0.0f), false, false);
		scene->OnRuntimeStart();
		RunFrames(*scene, audio, 3);
		AudioSystem& system = GetAudioSystem(*scene);
		const float time = system.GetTime(source);

		scene->SetPaused(true);
		CHECK(Peak(RunFrames(*scene, audio, 3)) == 0.0f);
		scene->Step(1);
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);
		CHECK(system.GetTime(source) == time);
		CHECK(system.IsPlaying(source)); // paused with the scene, not by the script

		scene->SetPaused(false);
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(1.0f));
		CHECK(system.GetTime(source) > time);
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: with the game clock, sounds advance with game frames, stepped frames included")
	{
		// The editor runs many paused, stepped play frames in one application frame (play.step,
		// play.wait): each must advance the sounds by its own duration, or one-shots pile up to the
		// voice limit.
		ScopedAudioEngine audio(256, true);
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("GameClock");
		AddListener(*scene);
		Entity source = AddSource(*scene, LongClip, glm::vec3(0.0f), false, false);
		source.GetComponent<AudioSourceComponent>().PlayOnAwake = false;
		scene->OnRuntimeStart();
		AudioSystem& system = GetAudioSystem(*scene);
		const float frame = 1.0f / 60.0f;
		auto stepFrame = [&scene, frame] {
			scene->Step(1);
			scene->OnUpdateRuntime(frame);
		};

		// Without the clock the application's frames advance the mixer.
		CHECK_FALSE(AudioEngine::IsDrivenByGameClock());
		system.PlayOneShot(source, ShortClip); // 1000 frames: about 1.25 game frames
		AudioEngine::AdvanceGameClock(Timestep(1.0f)); // nobody holds the clock: no effect
		scene->OnUpdateRuntime(frame);
		CHECK(system.GetVoiceCount() == 1);
		AudioEngine::Update(Timestep(0.1f));
		scene->OnUpdateRuntime(frame);
		CHECK(system.GetVoiceCount() == 0);

		{
			AudioGameClock clock;
			CHECK(AudioEngine::IsDrivenByGameClock());
			scene->SetPaused(true);
			system.PlayOneShot(source, ShortClip);
			// The application's frames no longer move the mixer...
			AudioEngine::Update(Timestep(1.0f));
			stepFrame();
			CHECK(system.GetVoiceCount() == 1);
			// ...the game's do, also while the scene is paused and stepped.
			AudioEngine::AdvanceGameClock(Timestep(frame));
			stepFrame();
			CHECK(system.GetVoiceCount() == 1);
			AudioEngine::AdvanceGameClock(Timestep(frame));
			stepFrame();
			CHECK(system.GetVoiceCount() == 0);
			// Paused without steps, no game time passes and nothing advances.
			system.PlayOneShot(source, ShortClip);
			scene->OnUpdateRuntime(frame);
			CHECK(system.GetVoiceCount() == 1);
		}
		CHECK_FALSE(AudioEngine::IsDrivenByGameClock());
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: runtime stop releases every voice")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("Stop");
		AddListener(*scene);
		Entity source = AddSource(*scene, LoopClip);
		scene->OnRuntimeStart();
		RunFrame(*scene, audio);
		GetAudioSystem(*scene).PlayOneShot(source, LongClip);
		GetAudioSystem(*scene).PlayClip(LongClip);
		CHECK(AudioEngine::GetLiveVoiceCount() == 3);

		scene->OnRuntimeStop();
		CHECK(AudioEngine::GetLiveVoiceCount() == 0);
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);

		// A second run plays on awake again.
		scene->OnRuntimeStart();
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(1.0f));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: destroying, deactivating or removing a source stops it")
	{
		ScopedAudioEngine audio;
		audio.GetLibrary().Add(LoopClip, MakeConstantClip(0.25f, 4800));
		Ref<Scene> scene = CreateRef<Scene>("Lifetime");
		AddListener(*scene);
		Entity destroyed = AddSource(*scene, LoopClip);
		Entity removed = AddSource(*scene, LoopClip);
		Entity parent = scene->CreateEntity("Parent");
		Entity child = AddSource(*scene, LoopClip);
		REQUIRE(scene->SetParent(child, parent).IsOk());
		scene->OnRuntimeStart();
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(0.75f));
		AudioSystem& system = GetAudioSystem(*scene);
		system.PlayOneShot(destroyed, LoopClip);
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(1.0f));

		scene->DestroyEntity(destroyed); // deferred to the end of the frame, one-shots included
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(0.5f));
		removed.RemoveComponent<AudioSourceComponent>();
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(0.25f));
		CHECK(AudioEngine::GetLiveVoiceCount() == 1);

		parent.GetComponent<EntityInfoComponent>().Active = false;
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);
		CHECK_FALSE(system.IsPlaying(child));
		CHECK(AudioEngine::GetLiveVoiceCount() == 0);

		LogWatcher log;
		system.Play(child);
		CHECK(log.Contains("inactive"));
		CHECK_FALSE(system.IsPlaying(child));

		// Re-activation plays on awake again (Unity's OnEnable).
		parent.GetComponent<EntityInfoComponent>().Active = true;
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(0.25f));
		CHECK(system.IsPlaying(child));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: components added at runtime play on awake after their clip is set")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("Added");
		AddListener(*scene);
		scene->OnRuntimeStart();
		RunFrame(*scene, audio);

		Entity spawned = scene->CreateEntity("Spawned");
		spawned.AddComponent<AudioSourceComponent>().Clip = HalfClip;
		spawned.GetComponent<AudioSourceComponent>().Spatial = false;
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(0.5f));

		// A Play() before the first update replaces the deferred PlayOnAwake (no double start).
		Entity scripted = scene->CreateEntity("Scripted");
		scripted.AddComponent<AudioSourceComponent>().Clip = HalfClip;
		scripted.GetComponent<AudioSourceComponent>().Spatial = false;
		GetAudioSystem(*scene).Play(scripted);
		RunFrame(*scene, audio);
		CHECK(GetAudioSystem(*scene).GetVoiceCount() == 2);
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: calls before the first update see PlayOnAwake as done (Unity's order)")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("AwakeOrder");
		AddListener(*scene);
		Entity stopped = AddSource(*scene, LongClip, glm::vec3(0.0f), false, false);
		Entity seeked = AddSource(*scene, LongClip, glm::vec3(0.0f), false, false);
		Entity paused = AddSource(*scene, LongClip, glm::vec3(0.0f), false, false);
		scene->OnRuntimeStart();
		AudioSystem& system = GetAudioSystem(*scene);

		// What a script's Start() might do: the deferred PlayOnAwake must not undo it.
		system.Stop(stopped);
		system.SetTime(seeked, 1.0f);
		system.Pause(paused);
		RunFrame(*scene, audio);
		CHECK_FALSE(system.IsPlaying(stopped));
		CHECK(system.IsPlaying(seeked));
		CHECK(system.GetTime(seeked) > 1.0f);
		CHECK_FALSE(system.IsPlaying(paused));
		system.UnPause(paused);
		CHECK(system.IsPlaying(paused));
		CHECK(AudioEngine::GetLiveVoiceCount() == 3);

		// Audio stops before lower-order systems; calls they make while stopping are ignored.
		system.OnRuntimeStop();
		system.Play(stopped);
		system.PlayOneShot(stopped, ShortClip);
		system.PlayClip(ShortClip);
		system.SetTime(seeked, 0.5f);
		CHECK_FALSE(system.IsPlaying(stopped));
		CHECK(system.GetVoiceCount() == 0);
		CHECK(AudioEngine::GetLiveVoiceCount() == 0);
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: a new clip resets the state even when time is set first")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("ClipThenTime");
		AddListener(*scene);
		Entity source = AddSource(*scene, LoopClip);
		scene->OnRuntimeStart();
		RunFrame(*scene, audio);
		AudioSystem& system = GetAudioSystem(*scene);
		REQUIRE(system.IsPlaying(source));

		source.GetComponent<AudioSourceComponent>().Clip = LongClip;
		system.SetTime(source, 1.0f);
		CHECK_FALSE(system.IsPlaying(source));
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);
		system.Play(source);
		CHECK(system.GetTime(source) == doctest::Approx(1.0f));
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(1.0f));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: field changes apply while playing")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("Fields");
		AddListener(*scene);
		Entity source = AddSource(*scene, LoopClip, glm::vec3(0.0f, 0.0f, -2.0f));
		scene->OnRuntimeStart();
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(1.0f));

		AudioSourceComponent& component = source.GetComponent<AudioSourceComponent>();
		component.Volume = 0.5f;
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(0.5f));
		component.Volume = 1.0f;
		component.Spatial = true; // 2 m away: 1/2, half per channel
		CHECK(Left(RunFrames(*scene, audio, 2)) == doctest::Approx(0.25f).epsilon(0.01));
		component.MinDistance = 2.0f;
		CHECK(Left(RunFrames(*scene, audio, 2)) == doctest::Approx(0.5f).epsilon(0.01));

		// Assigning another clip stops the source; Play() plays the new clip.
		component.Clip = HalfClip;
		component.Spatial = false;
		RunFrame(*scene, audio);
		AudioSystem& system = GetAudioSystem(*scene);
		CHECK_FALSE(system.IsPlaying(source));
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);
		system.Play(source);
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(0.5f));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: invalid component values are clamped with one warning")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("Invalid");
		AddListener(*scene);
		Entity source = AddSource(*scene, LoopClip, glm::vec3(0.0f, 0.0f, -10.0f), true);
		AudioSourceComponent& component = source.GetComponent<AudioSourceComponent>();
		component.Rolloff = AudioRolloff::Linear;
		component.MinDistance = 1.0f;
		component.MaxDistance = 0.5f; // would disable attenuation in miniaudio
		component.Pitch = -1.0f;      // miniaudio would ignore it
		component.Volume = std::numeric_limits<float>::infinity();

		LogWatcher log;
		scene->OnRuntimeStart();
		const std::vector<float> samples = RunFrames(*scene, audio, 3);
		CHECK(GetAudioSystem(*scene).IsPlaying(source));
		CHECK(Peak(samples) == 0.0f); // linear rolloff is silent beyond the corrected MaxDistance
		CHECK(log.CountContaining("out of range") == 1);
		CHECK(log.Contains("Pitch"));
		CHECK(log.Contains("MaxDistance"));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: scene one-shots outlive the entity that started them")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		Ref<Scene> scene = CreateRef<Scene>("SceneOneShots");
		AddListener(*scene);
		Entity caller = scene->CreateEntity("Caller");
		scene->OnRuntimeStart();
		RunFrame(*scene, audio);
		AudioSystem& system = GetAudioSystem(*scene);

		system.PlayClipAtPoint(LoopClip, glm::vec3(0.0f, 0.0f, -2.0f)); // 1/2 at 2 m, half per channel
		system.PlayClip(HalfClip, 0.5f);                                 // 2D: 0.5 * 0.5
		scene->DestroyEntity(caller);
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(0.5f).epsilon(0.01));
		CHECK(system.GetVoiceCount() == 2);
		RunFrames(*scene, audio, 8);
		CHECK(system.GetVoiceCount() == 0);
		CHECK(Peak(RunFrame(*scene, audio)) == 0.0f);

		LogWatcher log;
		system.PlayClip(AssetHandle(31337));
		system.PlayClipAtPoint(AssetHandle(31337), glm::vec3(0.0f));
		CHECK(log.CountContaining("31337") == 1);
		system.PlayClipAtPoint(LoopClip, glm::vec3(std::numeric_limits<float>::quiet_NaN()));
		CHECK(system.GetVoiceCount() == 0);
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: missing clips and failing streams warn without crashing")
	{
		ScopedAudioEngine audio;
		TemporaryDirectory directory("AudioMissing");
		AudioClipInfo info;
		info.Channels = 1;
		info.SampleRate = TestSampleRate;
		info.LengthInFrames = 48000;
		Result<Ref<AudioClip>> gone = AudioClip::CreateStreamed(directory / "gone.wav", info);
		REQUIRE(gone.IsOk());
		audio.GetLibrary().Add(AssetHandle(8001), *gone);

		Ref<Scene> scene = CreateRef<Scene>("Missing");
		AddListener(*scene);
		Entity unknown = AddSource(*scene, AssetHandle(9999));
		Entity streamed = AddSource(*scene, AssetHandle(8001));
		LogWatcher log;
		scene->OnRuntimeStart();
		RunFrame(*scene, audio);
		AudioSystem& system = GetAudioSystem(*scene);
		CHECK_FALSE(system.IsPlaying(unknown));
		CHECK(system.IsPlaying(streamed)); // still opening on the job queue
		RunFrames(*scene, audio, 2);
		CHECK_FALSE(system.IsPlaying(streamed));
		CHECK(log.CountContaining("9999") == 1);
		CHECK(log.CountContaining("gone.wav") == 1);
		system.Play(unknown);
		system.Play(streamed);
		RunFrames(*scene, audio, 3);
		CHECK(log.CountContaining("9999") == 1);
		CHECK(log.CountContaining("gone.wav") == 1);
		CHECK(AudioEngine::GetLiveVoiceCount() == 0);

		// Streams that fail as one-shots are reported too (once per clip).
		system.PlayClip(AssetHandle(8001));
		system.PlayClip(AssetHandle(8001));
		RunFrames(*scene, audio, 3);
		CHECK(log.CountContaining("gone.wav") == 2);
		CHECK(AudioEngine::GetLiveVoiceCount() == 0);

		AudioEngine::SetClipProvider(nullptr);
		system.Play(unknown);
		system.Play(unknown);
		CHECK(log.CountContaining("no audio clip provider") == 1);
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSystem: streamed clips load asynchronously and play deterministically")
	{
		ScopedAudioEngine audio;
		TemporaryDirectory directory("AudioStream");
		// A non-ASCII folder: the default miniaudio file access would fail on Windows.
		const std::filesystem::path folder = directory.GetPath() / std::filesystem::path(u8"töne_日本");
		std::filesystem::create_directories(folder);
		WriteConstantWav(folder / "second.wav", 48000, 16384); // 1 s of 0.5
		WriteConstantWav(folder / "loop.wav", 4800, 16384);    // 0.1 s of 0.5
		std::filesystem::copy_file(GetAudioAssetPath("tone.ogg"), folder / "tone.ogg");

		for (const char* name : { "second.wav", "loop.wav", "tone.ogg" })
		{
			Result<Ref<AudioClip>> clip = AudioClipLoader::Load(folder / name, { AudioClipLoadType::Streaming });
			REQUIRE_MESSAGE(clip.IsOk(), (clip.IsOk() ? "" : clip.GetError()));
			REQUIRE((*clip)->IsStreamed());
		}
		audio.GetLibrary().AddFile(AssetHandle(8001), folder / "second.wav", { AudioClipLoadType::Streaming });
		audio.GetLibrary().AddFile(AssetHandle(8002), folder / "loop.wav", { AudioClipLoadType::Streaming });
		audio.GetLibrary().AddFile(AssetHandle(8003), folder / "tone.ogg", { AudioClipLoadType::Streaming });

		const auto playSecond = [&audio]() {
			Ref<Scene> scene = CreateRef<Scene>("Stream");
			AddListener(*scene);
			Entity source = AddSource(*scene, AssetHandle(8001), glm::vec3(0.0f), false, false);
			scene->OnRuntimeStart();
			AudioSystem& system = GetAudioSystem(*scene);
			std::vector<float> all;
			std::vector<float> first = RunFrame(*scene, audio); // opens the stream (the job runs after the render)
			CHECK(system.IsPlaying(source));
			CHECK(Peak(first) == 0.0f);
			for (int frame = 0; frame < 64; frame++)
			{
				std::vector<float> samples = RunFrame(*scene, audio);
				all.insert(all.end(), samples.begin(), samples.end());
			}
			CHECK(Peak(all) == doctest::Approx(0.5f).epsilon(0.001));
			CHECK_FALSE(system.IsPlaying(source));
			CHECK(system.GetVoiceCount() == 0); // finished streams release their file
			scene->OnRuntimeStop();
			return all;
		};
		const std::vector<float> firstRun = playSecond();
		const std::vector<float> secondRun = playSecond();
		CHECK(firstRun == secondRun);

		Ref<Scene> scene = CreateRef<Scene>("Streams");
		AddListener(*scene);
		Entity loop = AddSource(*scene, AssetHandle(8002), glm::vec3(0.0f), false, true);
		Entity tone = AddSource(*scene, AssetHandle(8003), glm::vec3(0.0f), false, false);
		scene->OnRuntimeStart();
		AudioSystem& system = GetAudioSystem(*scene);
		RunFrames(*scene, audio, 20);
		CHECK(system.IsPlaying(loop));
		CHECK(system.IsPlaying(tone));
		RunFrames(*scene, audio, 15);
		CHECK(system.IsPlaying(loop));
		CHECK_FALSE(system.IsPlaying(tone)); // 0.5 s; the Ogg stream's length comes from the import
		system.Stop(tone);

		// Stopping while the stream is still opening cancels it cleanly.
		system.Stop(loop);
		system.Play(loop);
		system.Stop(loop);
		CHECK_FALSE(system.IsPlaying(loop));
		CHECK(AudioEngine::GetLiveVoiceCount() == 0);
		system.Play(loop);
		RunFrames(*scene, audio, 2);
		CHECK(Left(RunFrame(*scene, audio)) == doctest::Approx(0.5f).epsilon(0.001));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioSource methods: reflection exposes playback to scripts and remote control")
	{
		ScopedAudioEngine audio;
		AddStandardClips(audio);
		const ComponentInfo* info = ComponentRegistry::Find("AudioSource");
		REQUIRE(info);
		for (const char* name : { "Play", "Pause", "UnPause", "Stop", "IsPlaying", "PlayOneShot", "GetTime", "SetTime" })
		{
			CAPTURE(name);
			const MethodInfo* method = info->FindMethod(name);
			REQUIRE(method);
			CHECK(method->Invoke);
			CHECK_FALSE(method->Description.empty());
		}
		CHECK(info->FindMethod("IsPlaying")->ReturnType == ValueType::Bool);
		CHECK(info->FindMethod("PlayOneShot")->Parameters.size() == 2);
		CHECK(info->FindField("DopplerLevel"));

		const auto invoke = [info](Scene& scene, Entity entity, std::string_view name, std::vector<Value> arguments = {}) {
			return info->FindMethod(name)->Invoke(scene, entity.GetHandle(), arguments);
		};

		Ref<Scene> scene = CreateRef<Scene>("Methods");
		AddListener(*scene);
		Entity source = AddSource(*scene, LongClip);
		source.GetComponent<AudioSourceComponent>().PlayOnAwake = false;
		Entity plain = scene->CreateEntity("Plain");

		Result<Value> notRunning = invoke(*scene, source, "Play");
		REQUIRE(notRunning.IsError());
		CHECK(notRunning.GetError().find("not playing") != std::string::npos);

		scene->OnRuntimeStart();
		RunFrame(*scene, audio);
		CHECK(invoke(*scene, source, "IsPlaying")->GetBool() == false);
		REQUIRE(invoke(*scene, source, "Play").IsOk());
		CHECK(invoke(*scene, source, "IsPlaying")->GetBool() == true);
		REQUIRE(invoke(*scene, source, "SetTime", { Value::Float(0.25) }).IsOk());
		CHECK(invoke(*scene, source, "GetTime")->GetFloat() == doctest::Approx(0.25));
		REQUIRE(invoke(*scene, source, "PlayOneShot", { Value::Asset(ShortClip, AssetType::AudioClip), Value::Float(0.5) }).IsOk());
		REQUIRE(invoke(*scene, source, "PlayOneShot", { Value::Int(static_cast<int64_t>(static_cast<uint64_t>(ShortClip))) }).IsOk());
		CHECK(GetAudioSystem(*scene).GetVoiceCount() == 3);
		REQUIRE(invoke(*scene, source, "Pause").IsOk());
		CHECK(invoke(*scene, source, "IsPlaying")->GetBool() == false);
		REQUIRE(invoke(*scene, source, "UnPause").IsOk());
		CHECK(invoke(*scene, source, "IsPlaying")->GetBool() == true);
		REQUIRE(invoke(*scene, source, "Stop").IsOk());
		CHECK(invoke(*scene, source, "IsPlaying")->GetBool() == false);

		CHECK(invoke(*scene, source, "PlayOneShot", { Value::Asset(ShortClip, AssetType::Texture2D) }).IsError());
		CHECK(invoke(*scene, source, "PlayOneShot").IsError());
		CHECK(invoke(*scene, source, "PlayOneShot", { Value::Asset(ShortClip), Value::Float(1.0), Value::Float(1.0) }).IsError());
		CHECK(invoke(*scene, source, "PlayOneShot", { Value::Asset(ShortClip), Value::String("loud") }).IsError());
		CHECK(invoke(*scene, source, "SetTime", { Value::String("soon") }).IsError());
		CHECK(invoke(*scene, source, "SetTime", { Value::Float(std::numeric_limits<double>::infinity()) }).IsError());
		CHECK(invoke(*scene, source, "Play", { Value::Int(1) }).IsError());
		Result<Value> noComponent = invoke(*scene, plain, "Play");
		REQUIRE(noComponent.IsError());
		CHECK(noComponent.GetError().find("Plain") != std::string::npos);
		scene->OnRuntimeStop();
	}
}
