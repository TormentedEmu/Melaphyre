#include <doctest/doctest.h>

#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Particles/ParticleMath.h"
#include "Melaphyre/Particles/ParticleSimulation.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <vector>

using namespace Melaphyre;

// The CPU simulation without scenes (Docs/Design/Particles.md §4, §11). Steps are binary fractions of a
// second (1/64, 1/8, 1/4) so emission counts are exact in float arithmetic.

namespace {

	constexpr glm::vec3 NoGravity(0.0f);
	constexpr float Step = 1.0f / 64.0f;

	// A system that only emits what a test asks for: no rate, long lives, no motion.
	ParticleSystemComponent Quiet()
	{
		ParticleSystemComponent settings;
		settings.RateOverTime = 0.0f;
		settings.StartLifetime = glm::vec2(100.0f);
		settings.StartSpeed = glm::vec2(0.0f);
		settings.Shape = ParticleShape::Point;
		return settings;
	}

	void Run(ParticleSimulation& simulation, const ParticleSystemComponent& settings, float seconds, float step = Step, const glm::mat4& world = glm::mat4(1.0f), const glm::vec3& gravity = NoGravity)
	{
		const int steps = static_cast<int>(std::lround(seconds / step));
		for (int i = 0; i < steps; i++)
			simulation.Update(settings, world, gravity, step);
	}

	float AngleFromUp(const glm::vec3& direction)
	{
		return std::acos(std::clamp(glm::normalize(direction).y, -1.0f, 1.0f));
	}

}

TEST_SUITE("Particles")
{
	TEST_CASE("ParticleSimulation: rate over time emits exactly, however the time is split")
	{
		for (const float step : { 1.0f / 64.0f, 1.0f / 8.0f, 0.25f })
		{
			CAPTURE(step);
			ParticleSystemComponent settings = Quiet();
			settings.RateOverTime = 8.0f;
			ParticleSimulation simulation(1);
			simulation.Play();
			Run(simulation, settings, 1.0f, step);
			CHECK(simulation.GetCount() == 8);
			Run(simulation, settings, 1.5f, step);
			CHECK(simulation.GetCount() == 20);
		}
	}

	TEST_CASE("ParticleSimulation: births are spread over the step, so a long step is not one clump")
	{
		ParticleSystemComponent settings = Quiet();
		settings.RateOverTime = 16.0f;
		settings.StartSpeed = glm::vec2(1.0f);
		ParticleSimulation simulation(2);
		simulation.Play();
		simulation.Update(settings, glm::mat4(1.0f), NoGravity, 0.25f);
		REQUIRE(simulation.GetCount() == 4);
		// Born at 1/16, 2/16, 3/16 and 4/16 s into the step: ages 3/16 ... 0 at its end.
		const std::span<const float> ages = simulation.GetAges();
		CHECK(ages[0] == doctest::Approx(0.1875f));
		CHECK(ages[1] == doctest::Approx(0.125f));
		CHECK(ages[3] == doctest::Approx(0.0f));
		CHECK(glm::length(simulation.GetPositions()[0]) == doctest::Approx(0.1875f));
	}

	TEST_CASE("ParticleSimulation: bursts fire at their time, cycles and interval, with probability, per loop")
	{
		ParticleSystemComponent settings = Quiet();
		settings.Duration = 2.0f;
		settings.Bursts = { { 0.5f, 20, 3, 0.25f, 1.0f } };
		ParticleSimulation simulation(3);
		simulation.Play();
		// A burst at T fires in the step that starts at T (steps cover [t, t + dt)).
		Run(simulation, settings, 0.5f);
		CHECK(simulation.GetCount() == 0);
		Run(simulation, settings, Step);
		CHECK(simulation.GetCount() == 20);
		Run(simulation, settings, 1.0f);
		CHECK(simulation.GetCount() == 60);
		// The cycle loops at 2 s and the burst fires again.
		Run(simulation, settings, 1.0f);
		CHECK(simulation.GetCount() == 80);

		ParticleSystemComponent endless = Quiet();
		endless.Duration = 1.0f;
		endless.Looping = false;
		endless.Bursts = { { 0.0f, 1, 0, 0.25f, 1.0f } };
		ParticleSimulation repeating(4);
		repeating.Play();
		Run(repeating, endless, 2.0f);
		CHECK(repeating.GetCount() == 4); // 0, 0.25, 0.5, 0.75: until the cycle ends

		ParticleSystemComponent never = Quiet();
		never.Bursts = { { 0.0f, 50, 1, 0.01f, 0.0f } };
		ParticleSimulation unlucky(5);
		unlucky.Play();
		Run(unlucky, never, 1.0f);
		CHECK(unlucky.GetCount() == 0);
	}

	TEST_CASE("ParticleSimulation: probability picks firings deterministically per seed")
	{
		ParticleSystemComponent settings = Quiet();
		settings.Duration = 1.0f;
		settings.Bursts = { { 0.0f, 1, 0, 0.01f, 0.5f } };
		auto firings = [&](uint32_t seed) {
			ParticleSimulation simulation(seed);
			simulation.Play();
			Run(simulation, settings, 1.0f);
			return simulation.GetCount();
		};
		const uint32_t count = firings(6);
		CHECK(count == firings(6));
		CHECK(count > 25);
		CHECK(count < 75);
	}

	TEST_CASE("ParticleSimulation: particles die at their lifetime; zero lifetimes are never born")
	{
		ParticleSystemComponent settings = Quiet();
		settings.StartLifetime = glm::vec2(0.5f);
		ParticleSimulation simulation(7);
		CHECK(simulation.Emit(settings, glm::mat4(1.0f), 10) == 10);
		Run(simulation, settings, 0.5f - Step);
		CHECK(simulation.GetCount() == 10);
		Run(simulation, settings, Step);
		CHECK(simulation.GetCount() == 0);

		// Emit reports what it added: nothing, when particles have no life to live.
		settings.StartLifetime = glm::vec2(0.0f);
		CHECK(simulation.Emit(settings, glm::mat4(1.0f), 10) == 0);
		CHECK(simulation.GetCount() == 0);
	}

	TEST_CASE("ParticleSimulation: a step's work is bounded: births that cannot live cost nothing, attempts are capped")
	{
		// Zero lifetimes with the most bursts there can be, endless and as dense as allowed (64 × 100,000
		// births every 0.01 s) and a million a second besides: every birth would be dead at the end of its
		// step, so none is even tried.
		ParticleSystemComponent dead = Quiet();
		dead.StartLifetime = glm::vec2(0.0f);
		dead.RateOverTime = 1000000.0f;
		dead.Bursts.assign(ParticleSystemComponent::MaxBursts, ParticleBurst{ 0.0f, ParticleSystemComponent::MaxBurstCount, 0, ParticleSystemComponent::MinBurstInterval, 1.0f });
		ParticleSimulation simulation(30);
		simulation.Play();
		for (int i = 0; i < 8; i++)
			simulation.Update(dead, glm::mat4(1.0f), NoGravity, ParticleSimulation::MaxStep);
		CHECK(simulation.GetCount() == 0);
		CHECK(simulation.GetBirthAttempts() == 0);
		CHECK(simulation.IsEmitting());
		CHECK(simulation.GetTime() == doctest::Approx(2.0f));

		// Lifetimes up to the step: births may live, so they are tried, but no more often than the step
		// allows (most of these die before the step ends, so the system does not fill).
		ParticleSystemComponent risky = dead;
		risky.StartLifetime = glm::vec2(0.0f, ParticleSimulation::MaxStep);
		risky.MaxParticles = 100;
		simulation.Update(risky, glm::mat4(1.0f), NoGravity, ParticleSimulation::MaxStep);
		CHECK(simulation.GetBirthAttempts() == 2 * 100 + ParticleSimulation::ExtraBirthAttempts);
		CHECK(simulation.GetCount() < 100);

		// Births that live fill the system, and the step stops trying once it is full.
		ParticleSystemComponent lasting = risky;
		lasting.StartLifetime = glm::vec2(10.0f);
		simulation.Update(lasting, glm::mat4(1.0f), NoGravity, ParticleSimulation::MaxStep);
		CHECK(simulation.GetCount() == 100);
		CHECK(simulation.GetBirthAttempts() <= 101);
	}

	TEST_CASE("ParticleSimulation: a long Simulate fills the system as a short one does")
	{
		// 10,000 births a second living 0.2 s, into 1000 places: full however long is simulated, and the
		// cycle where it should be. (Long Simulate steps used to try only each step's oldest births, which
		// were already dead: 0 particles.)
		ParticleSystemComponent settings = Quiet();
		settings.Duration = 1000.0f;
		settings.RateOverTime = 10000.0f;
		settings.MaxParticles = 1000;
		settings.StartLifetime = glm::vec2(0.2f);
		for (const float seconds : { 100.0f, 1000.5f, 99999.0f })
		{
			CAPTURE(seconds);
			ParticleSimulation simulation(31);
			simulation.Play();
			simulation.Simulate(settings, glm::mat4(1.0f), NoGravity, seconds);
			CHECK(simulation.GetCount() == 1000);
			CHECK(*std::max_element(simulation.GetAges().begin(), simulation.GetAges().end()) < 0.2f);
			CHECK(simulation.GetTime() == doctest::Approx(std::fmod(seconds, 1000.0f)).epsilon(1e-3));
			CHECK(simulation.IsPlaying());
		}
	}

	TEST_CASE("ParticleSimulation: Simulate plans its steps by the work MaxParticles allows")
	{
		CHECK(ParticleSimulation::SimulateSteps(1.0f, 1000) == 30);
		CHECK(ParticleSimulation::SimulateSteps(1000.0f, 1000) == ParticleSimulation::MaxSimulateSteps);
		CHECK(ParticleSimulation::SimulateSteps(10.0f, 100000) == 100);
		CHECK(ParticleSimulation::SimulateSteps(20.0f, ParticleSystemComponent::MaxParticlesLimit) == 10);
		CHECK(ParticleSimulation::SimulateSteps(0.001f, ParticleSystemComponent::MaxParticlesLimit) == 1);
		CHECK(ParticleSimulation::SimulateSteps(0.0f, 1000) == 1);
		for (const uint32_t particles : { 1u, 1000u, 54321u, ParticleSystemComponent::MaxParticlesLimit })
		{
			CAPTURE(particles);
			CHECK(static_cast<uint64_t>(ParticleSimulation::SimulateSteps(100000.0f, particles)) * particles <= std::max<uint64_t>(ParticleSimulation::SimulateWork, particles));
		}

		// Only the end is simulated: a system whose particles live 1 s costs the same for a day as for a
		// minute, and ends in its cycle where a day puts it.
		ParticleSystemComponent settings = Quiet();
		settings.Duration = 7.0f;
		settings.RateOverTime = 100.0f;
		settings.StartLifetime = glm::vec2(1.0f);
		settings.Bursts = { { 0.0f, 10, 0, 0.5f, 1.0f } };
		ParticleSimulation day(35);
		day.Play();
		day.Simulate(settings, glm::mat4(1.0f), NoGravity, 86400.0f);
		CHECK(day.GetTime() == doctest::Approx(std::fmod(86400.0f, 7.0f)).epsilon(1e-3));
		CHECK(day.GetCount() >= 100);
		CHECK(day.GetCount() <= 130);
	}

	TEST_CASE("ParticleSimulation: a finish inside Simulate is reported by the next Update")
	{
		ParticleSystemComponent settings = Quiet();
		settings.Duration = 1.0f;
		settings.Looping = false;
		settings.RateOverTime = 8.0f;
		settings.StartLifetime = glm::vec2(0.5f);
		for (const bool paused : { false, true })
		{
			CAPTURE(paused);
			ParticleSimulation simulation(32);
			simulation.Play();
			if (paused)
				simulation.Pause();
			simulation.Simulate(settings, glm::mat4(1.0f), NoGravity, 10.0f);
			CHECK_FALSE(simulation.IsPlaying());
			CHECK_FALSE(simulation.IsPaused()); // a stopped system is not paused
			CHECK(simulation.GetCount() == 0);
			CHECK(simulation.Update(settings, glm::mat4(1.0f), NoGravity, Step));
			CHECK_FALSE(simulation.Update(settings, glm::mat4(1.0f), NoGravity, Step));
		}
	}

	TEST_CASE("ParticleSimulation: restarts replay scrolling noise exactly, and the scroll wraps without a seam")
	{
		ParticleSystemComponent settings = Quiet();
		settings.RateOverTime = 50.0f;
		settings.StartSpeed = glm::vec2(1.0f);
		settings.NoiseEnabled = true;
		settings.NoiseStrength = 2.0f;
		settings.NoiseScrollSpeed = 3.0f;
		ParticleSimulation simulation(33);
		const auto restartAndRun = [&] {
			simulation.Restart(33);
			simulation.Simulate(settings, glm::mat4(1.0f), NoGravity, 1.0f);
			return std::vector<glm::vec3>(simulation.GetPositions().begin(), simulation.GetPositions().end());
		};
		const std::vector<glm::vec3> first = restartAndRun();
		REQUIRE(!first.empty());
		Run(simulation, settings, 2.0f);
		CHECK(restartAndRun() == first);

		// The lattice repeats every NoisePeriod cells along Y, so wrapping the scroll there changes nothing.
		for (const glm::vec3 point : { glm::vec3(0.25f, 0.75f, -1.5f), glm::vec3(-5.5f, -900.25f, 3.0f), glm::vec3(12.0f, 1023.5f, 0.5f) })
		{
			CAPTURE(point.y);
			CHECK(ParticleMath::ValueNoise(point) == ParticleMath::ValueNoise(point + glm::vec3(0.0f, ParticleMath::NoisePeriod, 0.0f)));
		}
	}

	TEST_CASE("ParticleSimulation: sizes stay finite and bounded whatever the size curve holds")
	{
		ParticleSystemComponent settings = Quiet();
		settings.StartSize = glm::vec2(10.0f);
		settings.SizeOverLifetimeEnabled = true;
		REQUIRE(settings.SizeOverLifetime.SetKeys({ { 0.0f, 3.0e38f } }).IsOk());
		ParticleSimulation simulation(34);
		REQUIRE(simulation.Emit(settings, glm::mat4(1.0f), 1) == 1);
		CHECK(simulation.GetSizes()[0] == ParticleSimulation::MaxSize);
		REQUIRE(simulation.GetBounds().IsValid());
		CHECK(std::isfinite(simulation.GetBounds().Max.x));
		CHECK(std::isfinite(simulation.GetBounds().Min.x));

		// Keys of opposite signs at the float limits: never infinite, never below 0 (most of the 100 s life).
		REQUIRE(settings.SizeOverLifetime.SetKeys({ { 0.0f, -3.0e38f }, { 1.0f, 3.0e38f } }).IsOk());
		for (int i = 0; i < 6000; i++)
		{
			simulation.Update(settings, glm::mat4(1.0f), NoGravity, Step);
			REQUIRE(simulation.GetSizes()[0] >= 0.0f);
			REQUIRE(simulation.GetSizes()[0] <= ParticleSimulation::MaxSize);
		}
		CHECK(simulation.GetSizes()[0] == ParticleSimulation::MaxSize);
	}

	TEST_CASE("ParticleSimulation: MaxParticles bounds emission and live particles")
	{
		ParticleSystemComponent settings = Quiet();
		settings.RateOverTime = 1000.0f;
		settings.MaxParticles = 50;
		ParticleSimulation simulation(8);
		simulation.Play();
		Run(simulation, settings, 1.0f);
		CHECK(simulation.GetCount() == 50);
		CHECK(simulation.GetCapacity() == 50);
		CHECK(simulation.Emit(settings, glm::mat4(1.0f), 10) == 0);
		settings.MaxParticles = 20;
		Run(simulation, settings, Step);
		CHECK(simulation.GetCount() == 20);
	}

	TEST_CASE("ParticleSimulation: the arrays stop growing once an effect is steady")
	{
		ParticleSystemComponent settings = Quiet();
		settings.RateOverTime = 600.0f;
		settings.StartLifetime = glm::vec2(1.0f);
		ParticleSimulation simulation(9);
		simulation.Play();
		Run(simulation, settings, 2.0f);
		const uint32_t capacity = simulation.GetCapacity();
		const glm::vec3* positions = simulation.GetPositions().data();
		Run(simulation, settings, 3.0f);
		CHECK(simulation.GetCapacity() == capacity);
		CHECK(simulation.GetPositions().data() == positions);
		CHECK(simulation.GetCount() >= 590);
	}

	TEST_CASE("ParticleSimulation: shapes emit inside their volumes, on their surfaces, in their directions")
	{
		ParticleMath::ShapeSettings shape;
		shape.Radius = 2.0f;
		shape.Angle = glm::radians(25.0f);
		shape.Arc = glm::two_pi<float>();
		shape.BoxSize = glm::vec3(2.0f, 4.0f, 6.0f);
		Random random(10);
		auto sample = [&](ParticleShape kind, ParticleEmitFrom from) {
			shape.Shape = kind;
			shape.EmitFrom = from;
			return ParticleMath::SampleShape(shape, glm::vec4(random.NextFloat(), random.NextFloat(), random.NextFloat(), random.NextFloat()));
		};
		for (int i = 0; i < 2000; i++)
		{
			const ParticleMath::ShapeSample point = sample(ParticleShape::Point, ParticleEmitFrom::Volume);
			REQUIRE(point.Position == glm::vec3(0.0f));
			REQUIRE(point.Direction == glm::vec3(0.0f, 1.0f, 0.0f));

			const ParticleMath::ShapeSample ball = sample(ParticleShape::Sphere, ParticleEmitFrom::Volume);
			REQUIRE(glm::length(ball.Position) <= 2.0001f);
			REQUIRE(glm::length(ball.Direction) == doctest::Approx(1.0f));
			const ParticleMath::ShapeSample skin = sample(ParticleShape::Sphere, ParticleEmitFrom::Surface);
			REQUIRE(glm::length(skin.Position) == doctest::Approx(2.0f));

			const ParticleMath::ShapeSample dome = sample(ParticleShape::Hemisphere, ParticleEmitFrom::Volume);
			REQUIRE(dome.Position.y >= 0.0f);
			REQUIRE(glm::length(dome.Position) <= 2.0001f);

			const ParticleMath::ShapeSample cone = sample(ParticleShape::Cone, ParticleEmitFrom::Volume);
			REQUIRE(cone.Position.y == 0.0f);
			REQUIRE(glm::length(cone.Position) <= 2.0001f);
			REQUIRE(AngleFromUp(cone.Direction) <= glm::radians(25.0f) + 1e-4f);
			// The further out, the more it leans.
			REQUIRE(AngleFromUp(cone.Direction) == doctest::Approx(glm::length(cone.Position) / 2.0f * glm::radians(25.0f)).epsilon(1e-3));
			const ParticleMath::ShapeSample rim = sample(ParticleShape::Cone, ParticleEmitFrom::Surface);
			REQUIRE(glm::length(rim.Position) == doctest::Approx(2.0f));
			REQUIRE(AngleFromUp(rim.Direction) == doctest::Approx(glm::radians(25.0f)));

			const ParticleMath::ShapeSample box = sample(ParticleShape::Box, ParticleEmitFrom::Volume);
			REQUIRE(glm::all(glm::lessThanEqual(glm::abs(box.Position), glm::vec3(1.0f, 2.0f, 3.0f))));
			REQUIRE(box.Direction == glm::vec3(0.0f, 1.0f, 0.0f));
			const ParticleMath::ShapeSample face = sample(ParticleShape::Box, ParticleEmitFrom::Surface);
			const glm::vec3 relative = glm::abs(face.Position) / glm::vec3(1.0f, 2.0f, 3.0f);
			REQUIRE(std::max({ relative.x, relative.y, relative.z }) == doctest::Approx(1.0f));

			const ParticleMath::ShapeSample disc = sample(ParticleShape::Circle, ParticleEmitFrom::Volume);
			REQUIRE(disc.Position.y == 0.0f);
			REQUIRE(glm::length(disc.Position) <= 2.0001f);
			REQUIRE(disc.Direction.y == 0.0f);
			const ParticleMath::ShapeSample ring = sample(ParticleShape::Circle, ParticleEmitFrom::Surface);
			REQUIRE(glm::length(ring.Position) == doctest::Approx(2.0f));
			REQUIRE(glm::dot(glm::normalize(ring.Position), ring.Direction) == doctest::Approx(1.0f));
		}

		// A point cone spreads directions over its cap; an arc limits the azimuth.
		shape.Radius = 0.0f;
		shape.Arc = glm::half_pi<float>();
		for (int i = 0; i < 500; i++)
		{
			const ParticleMath::ShapeSample cone = sample(ParticleShape::Cone, ParticleEmitFrom::Volume);
			REQUIRE(cone.Position == glm::vec3(0.0f));
			REQUIRE(AngleFromUp(cone.Direction) <= glm::radians(25.0f) + 1e-4f);
			REQUIRE(cone.Direction.x >= -1e-6f);
			REQUIRE(cone.Direction.z >= -1e-6f);
		}
	}

	TEST_CASE("ParticleSimulation: world space places births with the emitter; local space keeps them in its frame")
	{
		const glm::mat4 here = glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f));
		const glm::mat4 there = glm::translate(glm::mat4(1.0f), glm::vec3(20.0f, 0.0f, 0.0f));

		ParticleSystemComponent world = Quiet();
		world.SimulationSpace = ParticleSimulationSpace::World;
		ParticleSimulation inWorld(11);
		REQUIRE(inWorld.Emit(world, here, 1) == 1);
		CHECK(inWorld.GetPositions()[0] == glm::vec3(10.0f, 0.0f, 0.0f));
		inWorld.Update(world, there, NoGravity, Step);
		CHECK(inWorld.GetPositions()[0] == glm::vec3(10.0f, 0.0f, 0.0f));
		CHECK(inWorld.GetSpace() == ParticleSimulationSpace::World);

		ParticleSystemComponent local = Quiet();
		ParticleSimulation inLocal(12);
		REQUIRE(inLocal.Emit(local, here, 1) == 1);
		inLocal.Update(local, there, NoGravity, Step);
		CHECK(inLocal.GetPositions()[0] == glm::vec3(0.0f));
		CHECK(inLocal.GetSpace() == ParticleSimulationSpace::Local);

		// Switching the space converts live particles with the emitter's current matrix.
		local.SimulationSpace = ParticleSimulationSpace::World;
		inLocal.Update(local, there, NoGravity, Step);
		CHECK(inLocal.GetSpace() == ParticleSimulationSpace::World);
		CHECK(inLocal.GetPositions()[0] == glm::vec3(20.0f, 0.0f, 0.0f));
		local.SimulationSpace = ParticleSimulationSpace::Local;
		inLocal.Update(local, here, NoGravity, Step);
		CHECK(inLocal.GetPositions()[0].x == doctest::Approx(10.0f));
	}

	TEST_CASE("ParticleSimulation: rate over distance spreads births along the emitter's path")
	{
		ParticleSystemComponent settings = Quiet();
		settings.SimulationSpace = ParticleSimulationSpace::World;
		settings.RateOverDistance = 2.0f;
		ParticleSimulation simulation(13);
		simulation.Play();
		simulation.Update(settings, glm::mat4(1.0f), NoGravity, Step);
		CHECK(simulation.GetCount() == 0);
		simulation.Update(settings, glm::translate(glm::mat4(1.0f), glm::vec3(5.0f, 0.0f, 0.0f)), NoGravity, Step);
		REQUIRE(simulation.GetCount() == 10);
		for (const glm::vec3& position : simulation.GetPositions())
		{
			CHECK(position.x > 0.0f);
			CHECK(position.x < 5.0f);
		}
		CHECK(simulation.GetPositions()[0].x == doctest::Approx(0.25f));
		CHECK(simulation.GetPositions()[9].x == doctest::Approx(4.75f));
	}

	TEST_CASE("ParticleSimulation: gravity, drag, linear velocity and rotation move particles")
	{
		ParticleSystemComponent settings = Quiet();
		settings.SimulationSpace = ParticleSimulationSpace::World;
		settings.GravityModifier = 1.0f;
		ParticleSimulation falling(14);
		REQUIRE(falling.Emit(settings, glm::mat4(1.0f), 1) == 1);
		Run(falling, settings, 0.5f, Step, glm::mat4(1.0f), glm::vec3(0.0f, -10.0f, 0.0f));
		// Semi-implicit Euler: 10 x (1/64)^2 x (32 x 33 / 2) = 1.289 (the exact fall is 1.25).
		CHECK(falling.GetPositions()[0].y == doctest::Approx(-1.2890625f));
		CHECK(falling.GetVelocities()[0].y == doctest::Approx(-5.0f));

		// In local space gravity still points down in the world, whatever the entity's rotation and scale.
		const glm::mat4 turned = glm::scale(glm::rotate(glm::mat4(1.0f), glm::half_pi<float>(), glm::vec3(0.0f, 0.0f, 1.0f)), glm::vec3(2.0f));
		ParticleSystemComponent local = settings;
		local.SimulationSpace = ParticleSimulationSpace::Local;
		ParticleSimulation localFall(15);
		REQUIRE(localFall.Emit(local, turned, 1) == 1);
		Run(localFall, local, 0.5f, Step, turned, glm::vec3(0.0f, -10.0f, 0.0f));
		const glm::vec3 worldPosition = glm::vec3(turned * glm::vec4(localFall.GetPositions()[0], 1.0f));
		CHECK(worldPosition.x == doctest::Approx(0.0f).epsilon(1e-4));
		CHECK(worldPosition.y == doctest::Approx(-1.2890625f));

		ParticleSystemComponent dragging = Quiet();
		dragging.StartSpeed = glm::vec2(4.0f);
		dragging.VelocityOverLifetimeEnabled = true;
		dragging.VelocityOverLifetimeDrag = 1.0f;
		dragging.VelocityOverLifetimeLinear = glm::vec3(1.0f, 0.0f, 0.0f);
		dragging.RotationOverLifetimeEnabled = true;
		dragging.RotationOverLifetime = glm::vec2(90.0f);
		ParticleSimulation dragged(16);
		REQUIRE(dragged.Emit(dragging, glm::mat4(1.0f), 1) == 1);
		Run(dragged, dragging, 1.0f);
		CHECK(glm::length(dragged.GetVelocities()[0]) == doctest::Approx(4.0f * std::exp(-1.0f)));
		CHECK(dragged.GetPositions()[0].x == doctest::Approx(1.0f));
		CHECK(dragged.GetRotations()[0] == doctest::Approx(glm::half_pi<float>()));
	}

	TEST_CASE("ParticleSimulation: size and colour follow their curve and gradient over a life")
	{
		ParticleSystemComponent settings = Quiet();
		settings.StartLifetime = glm::vec2(1.0f);
		settings.StartSize = glm::vec2(2.0f);
		settings.StartColor = glm::vec4(1.0f, 0.5f, 0.0f, 1.0f);
		settings.SizeOverLifetimeEnabled = true;
		settings.ColorOverLifetimeEnabled = true;
		ParticleSimulation simulation(17);
		REQUIRE(simulation.Emit(settings, glm::mat4(1.0f), 1) == 1);
		CHECK(simulation.GetSizes()[0] == 2.0f);
		CHECK(simulation.GetColors()[0] == (255u | (128u << 8u) | (0u << 16u) | (255u << 24u)));
		Run(simulation, settings, 0.5f);
		CHECK(simulation.GetSizes()[0] == doctest::Approx(1.0f).epsilon(0.01));
		const uint32_t color = simulation.GetColors()[0];
		CHECK((color & 0xFFu) == 255u);
		CHECK(static_cast<int>(color >> 24u) == doctest::Approx(128).epsilon(0.02));

		// Disabled modules leave the start values.
		settings.SizeOverLifetimeEnabled = false;
		settings.ColorOverLifetimeEnabled = false;
		Run(simulation, settings, Step);
		CHECK(simulation.GetSizes()[0] == 2.0f);
		CHECK((simulation.GetColors()[0] >> 24u) == 255u);
	}

	TEST_CASE("ParticleSimulation: the same seed and steps give identical particles, another seed others")
	{
		ParticleSystemComponent settings;
		settings.StartSpeed = glm::vec2(1.0f, 4.0f);
		settings.StartSize = glm::vec2(0.5f, 1.5f);
		settings.StartRotation = glm::vec2(0.0f, 360.0f);
		settings.RandomStartColor = true;
		settings.StartColor2 = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
		settings.NoiseEnabled = true;
		settings.Bursts = { { 0.1f, 25, 2, 0.5f, 0.5f } };
		settings.ShapeRandomizeDirection = 0.3f;
		auto simulate = [&](uint32_t seed) {
			ParticleSimulation simulation(seed);
			simulation.Play();
			Run(simulation, settings, 3.0f, 1.0f / 64.0f, glm::rotate(glm::mat4(1.0f), 0.3f, glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(0.0f, -9.81f, 0.0f));
			return std::vector<glm::vec3>(simulation.GetPositions().begin(), simulation.GetPositions().end());
		};
		const std::vector<glm::vec3> first = simulate(42);
		REQUIRE(!first.empty());
		CHECK(simulate(42) == first);
		CHECK(simulate(43) != first);

		// Restart replays the stream of its seed.
		ParticleSimulation restarted(7);
		restarted.Play();
		Run(restarted, settings, 1.0f);
		restarted.Restart(42);
		Run(restarted, settings, 3.0f, 1.0f / 64.0f, glm::rotate(glm::mat4(1.0f), 0.3f, glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(0.0f, -9.81f, 0.0f));
		CHECK(std::vector<glm::vec3>(restarted.GetPositions().begin(), restarted.GetPositions().end()) == first);
	}

	TEST_CASE("ParticleSimulation: play, pause, stop, clear and the end of a non-looping cycle")
	{
		ParticleSystemComponent settings = Quiet();
		settings.Duration = 1.0f;
		settings.Looping = false;
		settings.RateOverTime = 8.0f;
		settings.StartLifetime = glm::vec2(0.5f);
		ParticleSimulation simulation(18);
		CHECK_FALSE(simulation.IsAlive());
		simulation.Play();
		CHECK(simulation.IsPlaying());
		CHECK(simulation.IsEmitting());
		Run(simulation, settings, 0.5f);
		const uint32_t count = simulation.GetCount();
		CHECK(count == 4);

		simulation.Pause();
		CHECK(simulation.IsPaused());
		CHECK_FALSE(simulation.IsEmitting());
		const std::vector<float> ages(simulation.GetAges().begin(), simulation.GetAges().end());
		Run(simulation, settings, 0.25f);
		CHECK(std::vector<float>(simulation.GetAges().begin(), simulation.GetAges().end()) == ages);
		simulation.Play();
		CHECK_FALSE(simulation.IsPaused());

		// The cycle ends at 1 s; the system plays on until its last particle is gone, then reports once.
		bool finished = false;
		int finishes = 0;
		for (int i = 0; i < 128; i++)
		{
			finished = simulation.Update(settings, glm::mat4(1.0f), NoGravity, Step);
			finishes += finished ? 1 : 0;
			if (!simulation.IsEmitting() && simulation.GetCount() > 0)
				CHECK(simulation.IsPlaying());
		}
		CHECK(finishes == 1);
		CHECK_FALSE(simulation.IsPlaying());
		CHECK_FALSE(simulation.IsAlive());

		// Stop without clearing: particles live on, not playing; the finish comes when they are gone.
		simulation.Play();
		Run(simulation, settings, 0.25f);
		REQUIRE(simulation.GetCount() > 0);
		simulation.Stop(false);
		CHECK_FALSE(simulation.IsPlaying());
		CHECK(simulation.IsAlive());
		finishes = 0;
		for (int i = 0; i < 64; i++)
			finishes += simulation.Update(settings, glm::mat4(1.0f), NoGravity, Step) ? 1 : 0;
		CHECK(finishes == 1);
		CHECK(simulation.GetCount() == 0);

		simulation.Play();
		Run(simulation, settings, 0.25f);
		simulation.Stop(true);
		CHECK(simulation.GetCount() == 0);
		CHECK(simulation.Update(settings, glm::mat4(1.0f), NoGravity, Step));
		CHECK(simulation.Emit(settings, glm::mat4(1.0f), 3) == 3);
		simulation.Clear();
		CHECK(simulation.GetCount() == 0);

		// Reset (an entity deactivated): stopped and empty without a finish.
		simulation.Play();
		Run(simulation, settings, 0.25f);
		simulation.Reset();
		CHECK_FALSE(simulation.Update(settings, glm::mat4(1.0f), NoGravity, Step));
	}

	TEST_CASE("ParticleSimulation: start delay, prewarm and Simulate")
	{
		ParticleSystemComponent delayed = Quiet();
		delayed.RateOverTime = 8.0f;
		delayed.StartDelay = glm::vec2(0.5f);
		ParticleSimulation simulation(19);
		simulation.Play();
		Run(simulation, delayed, 0.5f);
		CHECK(simulation.GetCount() == 0);
		Run(simulation, delayed, 0.5f);
		CHECK(simulation.GetCount() == 4);

		ParticleSystemComponent prewarmed = Quiet();
		prewarmed.Duration = 2.0f;
		prewarmed.Prewarm = true;
		prewarmed.RateOverTime = 15.0f;
		prewarmed.StartDelay = glm::vec2(10.0f);
		ParticleSimulation warm(20);
		warm.Play();
		warm.Update(prewarmed, glm::mat4(1.0f), NoGravity, 0.0f);
		// One cycle has run (Simulate's 60 steps of 1/30 s); the delay is skipped.
		CHECK(warm.GetCount() >= 29);
		CHECK(warm.GetCount() <= 30);
		CHECK(warm.IsEmitting());

		ParticleSimulation fast(21);
		fast.Play();
		fast.Simulate(delayed, glm::mat4(1.0f), NoGravity, 1.5f);
		CHECK(fast.GetCount() >= 7);
		CHECK(fast.GetCount() <= 8);
		fast.Pause();
		fast.Simulate(delayed, glm::mat4(1.0f), NoGravity, 0.5f);
		CHECK(fast.GetCount() >= 11);
		CHECK(fast.IsPaused());
	}

	TEST_CASE("ParticleSimulation: bad numbers never reach the particles")
	{
		const float nan = std::numeric_limits<float>::quiet_NaN();
		ParticleSystemComponent settings;
		settings.StartSpeed = glm::vec2(nan);
		settings.StartSize = glm::vec2(-3.0f, nan);
		settings.Duration = nan;
		settings.ShapeRadius = nan;
		settings.GravityModifier = nan;
		settings.StartColor = glm::vec4(nan);
		ParticleSimulation simulation(22);
		simulation.Play();
		Run(simulation, settings, 1.0f, Step, glm::mat4(1.0f), glm::vec3(nan));
		REQUIRE(simulation.GetCount() > 0);
		for (uint32_t i = 0; i < simulation.GetCount(); i++)
		{
			REQUIRE(std::isfinite(simulation.GetPositions()[i].x));
			REQUIRE(std::isfinite(simulation.GetSizes()[i]));
			REQUIRE(simulation.GetSizes()[i] >= 0.0f);
		}
		const glm::mat4 broken(nan);
		const uint32_t count = simulation.GetCount();
		CHECK_FALSE(simulation.Update(settings, broken, NoGravity, Step));
		CHECK(simulation.Emit(settings, broken, 5) == 0);
		CHECK(simulation.GetCount() == count);
		CHECK(simulation.GetBounds().IsValid());
	}
}
