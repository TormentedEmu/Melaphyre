#include <doctest/doctest.h>

#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Particles/ParticleSceneSystem.h"
#include "Melaphyre/Particles/ParticleSimulation.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Renderer/SceneRendererTestUtils.h"

#include <glm/gtc/matrix_transform.hpp>

#include <chrono>
#include <cstdint>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// Opt-in benchmarks of 100,000 live particles (Docs/Design/Particles.md §10): run a Release build with
// Melaphyre-Tests --no-skip --test-case="Particles benchmark*" (the GPU one also needs --test-suite=GPU). They
// print timings and assert only what they simulated, never a duration.

namespace {

	using Clock = std::chrono::steady_clock;

	double Milliseconds(Clock::duration duration)
	{
		return std::chrono::duration<double, std::milli>(duration).count();
	}

	// 50,000 particles a second living 2 seconds: 100,000 live once warm, with gravity, drag, colour and size
	// over lifetime, in world space.
	ParticleSystemComponent BenchmarkSettings()
	{
		ParticleSystemComponent settings;
		settings.MaxParticles = 100000;
		settings.RateOverTime = 50000.0f;
		settings.StartLifetime = glm::vec2(2.0f);
		settings.StartSpeed = glm::vec2(1.0f, 4.0f);
		settings.StartSize = glm::vec2(0.05f, 0.1f);
		settings.GravityModifier = 0.2f;
		settings.SimulationSpace = ParticleSimulationSpace::World;
		settings.Shape = ParticleShape::Sphere;
		settings.VelocityOverLifetimeEnabled = true;
		settings.VelocityOverLifetimeDrag = 0.5f;
		settings.ColorOverLifetimeEnabled = true;
		settings.SizeOverLifetimeEnabled = true;
		return settings;
	}

}

TEST_SUITE("Particles")
{
	TEST_CASE("Particles benchmark: simulating 100,000 live particles" * doctest::skip())
	{
		const ParticleSystemComponent settings = BenchmarkSettings();
		ParticleSimulation simulation(1);
		simulation.Play();
		constexpr float Step = 1.0f / 60.0f;
		const glm::vec3 gravity(0.0f, -9.81f, 0.0f);
		for (int i = 0; i < 150; i++)
			simulation.Update(settings, glm::mat4(1.0f), gravity, Step);
		REQUIRE(simulation.GetCount() >= 99000);

		constexpr int Frames = 300;
		const Clock::time_point start = Clock::now();
		for (int i = 0; i < Frames; i++)
			simulation.Update(settings, glm::mat4(1.0f), gravity, Step);
		const double perFrame = Milliseconds(Clock::now() - start) / Frames;
		MESSAGE("Update of " << simulation.GetCount() << " particles (about 833 born, 833 dead per frame): " << perFrame << " ms per frame");

		ParticleSimulation burst(2);
		ParticleSystemComponent quiet = settings;
		quiet.RateOverTime = 0.0f;
		const Clock::time_point emitStart = Clock::now();
		REQUIRE(burst.Emit(quiet, glm::mat4(1.0f), 100000) == 100000);
		MESSAGE("Emit(100000) at once: " << Milliseconds(Clock::now() - emitStart) << " ms");

		ParticleSystemComponent noisy = settings;
		noisy.NoiseEnabled = true;
		const Clock::time_point noiseStart = Clock::now();
		for (int i = 0; i < 60; i++)
			simulation.Update(noisy, glm::mat4(1.0f), gravity, Step);
		MESSAGE("Update with noise: " << Milliseconds(Clock::now() - noiseStart) / 60.0 << " ms per frame");

		// Simulate's bounded work: a long fast-forward costs the last two lifetimes, in steps MaxParticles
		// allows (100 steps at 100,000), however many seconds are asked for.
		for (const uint32_t maxParticles : { 100000u, ParticleSystemComponent::MaxParticlesLimit })
		{
			ParticleSystemComponent large = settings;
			large.MaxParticles = maxParticles;
			large.RateOverTime = static_cast<float>(maxParticles) / 2.0f;
			ParticleSimulation forward(3);
			forward.Play();
			const Clock::time_point simulateStart = Clock::now();
			forward.Simulate(large, glm::mat4(1.0f), gravity, 100.0f);
			MESSAGE("Simulate(100) with MaxParticles " << maxParticles << " (" << forward.GetCount() << " live at the end): " << Milliseconds(Clock::now() - simulateStart) << " ms");
			CHECK(forward.GetCount() > maxParticles / 2);
		}
	}
}

TEST_SUITE("GPU")
{
	TEST_CASE("Particles benchmark: drawing 100,000 sorted alpha particles" * doctest::skip())
	{
		GpuTestScope gpu;
		Scene scene("Benchmark");
		AddCamera(scene, glm::vec3(0.0f, 2.0f, 12.0f), glm::vec3(0.0f));
		AddNeutralPostProcess(scene);
		Entity emitter = scene.CreateEntity("Emitter");
		ParticleSystemComponent& particles = emitter.AddComponent<ParticleSystemComponent>();
		particles = BenchmarkSettings();
		particles.RateOverTime = 0.0f;
		ParticleSimulation& simulation = ParticleSceneSystem::EnsureSimulation(emitter);
		REQUIRE(simulation.Emit(particles, glm::mat4(1.0f), 100000) == 100000);
		simulation.Simulate(particles, glm::mat4(1.0f), glm::vec3(0.0f, -9.81f, 0.0f), 0.5f);

		SceneRenderer renderer({ .Width = 1280, .Height = 720 });
		scene.UpdateWorldTransforms();
		REQUIRE(RenderImage(renderer, scene));
		constexpr int Frames = 60;
		double prepare = 0.0;
		const Clock::time_point start = Clock::now();
		for (int i = 0; i < Frames; i++)
		{
			const Clock::time_point frame = Clock::now();
			REQUIRE(renderer.Render(scene));
			prepare += Milliseconds(Clock::now() - frame);
		}
		REQUIRE(renderer.ReadPixels());
		const double total = Milliseconds(Clock::now() - start);
		CHECK(renderer.GetStats().Particles.Particles == 100000);
		MESSAGE("Render (extraction, sort, instances, submission) of 100000 particles: " << prepare / Frames << " ms CPU per frame; " << total / Frames
																						 << " ms per frame with the GPU finishing");
	}
}
