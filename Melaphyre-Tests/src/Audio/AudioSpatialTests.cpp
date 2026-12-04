#include <doctest/doctest.h>

#include "Audio/AudioTestUtils.h"

#include "Melaphyre/Audio/AudioSystem.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <cmath>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	constexpr AssetHandle ToneClip(7101);     // 0.1 s of 1.0, looped by the sources
	constexpr AssetHandle FiniteClip(7102);   // 0.5 s of 1.0
	constexpr float GainTolerance = 2e-3f;

	struct SpatialCase
	{
		glm::vec3 Position;
		AudioRolloff Rolloff;
		float Left;
		float Right;
	};

	// The left/right gains of a mono 1.0 signal heard from `position` (listener at the origin facing
	// -Z, MinDistance 1, MaxDistance 50).
	glm::vec2 MeasureGains(ScopedAudioEngine& audio, const glm::vec3& position, AudioRolloff rolloff, const glm::vec3& listenerEuler = glm::vec3(0.0f))
	{
		Ref<Scene> scene = CreateRef<Scene>("Spatial");
		AddListener(*scene, glm::vec3(0.0f), listenerEuler);
		Entity source = AddSource(*scene, ToneClip, position, true);
		source.GetComponent<AudioSourceComponent>().Rolloff = rolloff;
		scene->OnRuntimeStart();
		const glm::vec2 gains = LastFrame(RunFrames(*scene, audio, 2));
		scene->OnRuntimeStop();
		return gains;
	}

	// How many 1/60 s frames a 0.5 s clip plays while its source moves `step` per frame toward the
	// listener (from 60 m ahead).
	int FramesUntilFinished(ScopedAudioEngine& audio, float dopplerLevel, const glm::vec3& step)
	{
		Ref<Scene> scene = CreateRef<Scene>("Doppler");
		AddListener(*scene);
		Entity source = AddSource(*scene, FiniteClip, glm::vec3(0.0f, 0.0f, -60.0f), true, false);
		AudioSourceComponent& component = source.GetComponent<AudioSourceComponent>();
		component.DopplerLevel = dopplerLevel;
		component.MaxDistance = 100000.0f;
		scene->OnRuntimeStart();
		AudioSystem& system = GetAudioSystem(*scene);
		int frames = 0;
		for (; frames < 100; frames++)
		{
			source.GetTransform().Translation += step;
			RunFrame(*scene, audio);
			if (frames > 0 && !system.IsPlaying(source))
				break;
		}
		scene->OnRuntimeStop();
		return frames;
	}

}

TEST_SUITE("Audio")
{
	TEST_CASE("Spatial audio: distance attenuation and panning match the rolloff models")
	{
		ScopedAudioEngine audio;
		audio.GetLibrary().Add(ToneClip, MakeConstantClip(1.0f, 4800));

		// Values measured from miniaudio's models (Docs/Design/Audio.md §9.2): a sound straight
		// ahead plays at half amplitude per channel on stereo output.
		const SpatialCase cases[] = {
			{ glm::vec3(0.0f, 0.0f, -0.5f), AudioRolloff::Logarithmic, 0.5f, 0.5f },   // inside MinDistance
			{ glm::vec3(0.0f, 0.0f, -1.0f), AudioRolloff::Logarithmic, 0.5f, 0.5f },
			{ glm::vec3(0.0f, 0.0f, -2.0f), AudioRolloff::Logarithmic, 0.25f, 0.25f }, // min / distance
			{ glm::vec3(0.0f, 0.0f, -10.0f), AudioRolloff::Logarithmic, 0.05f, 0.05f },
			{ glm::vec3(0.0f, 0.0f, -100.0f), AudioRolloff::Logarithmic, 0.01f, 0.01f }, // held at MaxDistance
			{ glm::vec3(2.0f, 0.0f, 0.0f), AudioRolloff::Logarithmic, 0.1f, 0.5f },     // right
			{ glm::vec3(-2.0f, 0.0f, 0.0f), AudioRolloff::Logarithmic, 0.5f, 0.1f },    // left
			{ glm::vec3(0.0f, 0.0f, 2.0f), AudioRolloff::Logarithmic, 0.25f, 0.25f },   // behind
			{ glm::vec3(0.0f, 0.0f, 0.0f), AudioRolloff::Logarithmic, 1.0f, 1.0f },     // at the listener
			{ glm::vec3(0.0f, 0.0f, -25.5f), AudioRolloff::Linear, 0.25f, 0.25f },
			{ glm::vec3(0.0f, 0.0f, -50.0f), AudioRolloff::Linear, 0.0f, 0.0f },        // silent at MaxDistance
			{ glm::vec3(0.0f, 0.0f, -80.0f), AudioRolloff::Linear, 0.0f, 0.0f },
		};
		for (const SpatialCase& expected : cases)
		{
			CAPTURE(expected.Position);
			CAPTURE(static_cast<int>(expected.Rolloff));
			const glm::vec2 gains = MeasureGains(audio, expected.Position, expected.Rolloff);
			CHECK(std::abs(gains.x - expected.Left) < GainTolerance);
			CHECK(std::abs(gains.y - expected.Right) < GainTolerance);
		}

		// Attenuation never increases with distance.
		float previous = 2.0f;
		for (float distance : { 0.5f, 1.0f, 1.5f, 3.0f, 7.0f, 20.0f, 49.0f, 200.0f })
		{
			const float gain = MeasureGains(audio, glm::vec3(0.0f, 0.0f, -distance), AudioRolloff::Logarithmic).x;
			CHECK(gain <= previous + 1e-6f);
			previous = gain;
		}
	}

	TEST_CASE("Spatial audio: 2D sources ignore their position")
	{
		ScopedAudioEngine audio;
		audio.GetLibrary().Add(ToneClip, MakeConstantClip(1.0f, 4800));
		Ref<Scene> scene = CreateRef<Scene>("2D");
		AddListener(*scene);
		AddSource(*scene, ToneClip, glm::vec3(100.0f, 30.0f, 0.0f), false);
		scene->OnRuntimeStart();
		const glm::vec2 gains = LastFrame(RunFrames(*scene, audio, 2));
		CHECK(gains.x == doctest::Approx(1.0f));
		CHECK(gains.y == doctest::Approx(1.0f));
		scene->OnRuntimeStop();
	}

	TEST_CASE("Spatial audio: the listener's orientation decides left and right")
	{
		ScopedAudioEngine audio;
		audio.GetLibrary().Add(ToneClip, MakeConstantClip(1.0f, 4800));

		// Facing +X: +Z is on the right.
		glm::vec2 gains = MeasureGains(audio, glm::vec3(0.0f, 0.0f, 2.0f), AudioRolloff::Logarithmic, glm::vec3(0.0f, -90.0f, 0.0f));
		CHECK(std::abs(gains.x - 0.1f) < GainTolerance);
		CHECK(std::abs(gains.y - 0.5f) < GainTolerance);

		// Upside down (rolled 180 degrees): left and right swap.
		gains = MeasureGains(audio, glm::vec3(2.0f, 0.0f, 0.0f), AudioRolloff::Logarithmic, glm::vec3(0.0f, 0.0f, 180.0f));
		CHECK(std::abs(gains.x - 0.5f) < GainTolerance);
		CHECK(std::abs(gains.y - 0.1f) < GainTolerance);

		// Looking straight up is no special case.
		gains = MeasureGains(audio, glm::vec3(2.0f, 0.0f, 0.0f), AudioRolloff::Logarithmic, glm::vec3(90.0f, 0.0f, 0.0f));
		CHECK(std::abs(gains.x - 0.1f) < GainTolerance);
		CHECK(std::abs(gains.y - 0.5f) < GainTolerance);
	}

	TEST_CASE("Spatial audio: the first active listener hears, else the primary camera, else the origin")
	{
		ScopedAudioEngine audio;
		audio.GetLibrary().Add(ToneClip, MakeConstantClip(1.0f, 4800));
		Ref<Scene> scene = CreateRef<Scene>("Listeners");
		Entity first = AddListener(*scene);
		Entity second = AddListener(*scene, glm::vec3(0.0f, 0.0f, -2.0f)); // on top of the source
		AddSource(*scene, ToneClip, glm::vec3(0.0f, 0.0f, -2.0f), true);

		LogWatcher log;
		scene->OnRuntimeStart();
		AudioSystem& system = GetAudioSystem(*scene);
		CHECK(LastFrame(RunFrames(*scene, audio, 2)).x == doctest::Approx(0.25f).epsilon(0.01));
		CHECK(system.GetListenerEntity() == first);
		CHECK(log.CountContaining("active audio listeners") == 1);

		first.GetComponent<EntityInfoComponent>().Active = false;
		CHECK(LastFrame(RunFrames(*scene, audio, 2)).x == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(system.GetListenerEntity() == second);

		// No listener: the primary camera (with the highest depth) hears.
		second.RemoveComponent<AudioListenerComponent>();
		Entity camera = scene->CreateEntity("Camera");
		camera.AddComponent<CameraComponent>().Depth = 1;
		camera.GetTransform().Translation = glm::vec3(0.0f, 0.0f, -2.0f);
		Entity secondary = scene->CreateEntity("Secondary");
		secondary.AddComponent<CameraComponent>().Depth = 0;
		CHECK(LastFrame(RunFrames(*scene, audio, 2)).x == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(system.GetListenerEntity() == camera);

		// Neither: the origin, with one warning.
		camera.RemoveComponent<CameraComponent>();
		secondary.RemoveComponent<CameraComponent>();
		CHECK(LastFrame(RunFrames(*scene, audio, 2)).x == doctest::Approx(0.25f).epsilon(0.01));
		CHECK_FALSE(system.GetListenerEntity());
		RunFrames(*scene, audio, 2);
		CHECK(log.CountContaining("heard from the origin") == 1);
		scene->OnRuntimeStop();
	}

	TEST_CASE("Spatial audio: the listener's volume scales the scene")
	{
		ScopedAudioEngine audio;
		audio.GetLibrary().Add(ToneClip, MakeConstantClip(1.0f, 4800));
		Ref<Scene> scene = CreateRef<Scene>("ListenerVolume");
		Entity listener = AddListener(*scene);
		listener.GetComponent<AudioListenerComponent>().Volume = 0.5f;
		AddSource(*scene, ToneClip);
		scene->OnRuntimeStart();
		CHECK(LastFrame(RunFrame(*scene, audio)).x == doctest::Approx(0.5f));
		listener.GetComponent<AudioListenerComponent>().Volume = 0.25f;
		CHECK(LastFrame(RunFrame(*scene, audio)).x == doctest::Approx(0.25f));
		scene->OnRuntimeStop();
	}

	TEST_CASE("Spatial audio: doppler raises the pitch of approaching sources")
	{
		ScopedAudioEngine audio;
		audio.GetLibrary().Add(FiniteClip, MakeConstantClip(1.0f, 24000));

		const glm::vec3 approach(0.0f, 0.0f, 34.33f / 60.0f); // a tenth of the speed of sound
		const int still = FramesUntilFinished(audio, 1.0f, glm::vec3(0.0f));
		const int approaching = FramesUntilFinished(audio, 1.0f, approach);
		const int disabled = FramesUntilFinished(audio, 0.0f, approach);
		const int teleporting = FramesUntilFinished(audio, 1.0f, glm::vec3(0.0f, 0.0f, 5000.0f));
		CAPTURE(still);
		CAPTURE(approaching);
		CHECK(still >= 30);
		CHECK(still <= 32);
		// Pitch c / (c - v) = 1.11: about 27 frames instead of 30.
		CHECK(approaching >= still - 4);
		CHECK(approaching <= still - 2);
		CHECK(disabled == still);
		CHECK(teleporting == still); // jumps are not movement
	}
}
