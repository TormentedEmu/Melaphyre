#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Math/Curve.h"
#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Math/Gradient.h"
#include "Melaphyre/Math/Random.h"
#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Particles/ParticleMath.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace Melaphyre {

	// One emitter and its particles (Docs/Design/Particles.md §4), independent of scenes: every call
	// receives the component's settings, the emitter's world matrix and, for steps, the world gravity.
	// Particles are stored as structure of arrays in the simulation space (the entity's local space or
	// the world) and stay in emission order. Deterministic: the same seed, calls and steps give the same
	// particles. Main thread only (no internal synchronization).
	class ParticleSimulation
	{
	public:
		static constexpr float MaxStep = 0.25f;             // longer steps are clamped
		static constexpr float SimulateStep = 1.0f / 30.0f; // Simulate's step when MaxParticles allows it
		static constexpr uint32_t MaxSimulateSteps = 3000;
		static constexpr uint64_t SimulateWork = 10000000;  // Simulate's steps × MaxParticles at most
		static constexpr uint32_t MaxLoopsPerStep = 1000;   // cycle wraps of one step (very short durations)
		static constexpr uint32_t ExtraBirthAttempts = 1024; // a step tries at most 2 × MaxParticles + this many births and firings
		static constexpr float MaxSize = 100000.0f;         // particle sizes stay in [0, MaxSize] whatever the curve says
		static constexpr uint32_t TableSize = 256;          // samples of the baked curve and gradient
		static constexpr uint32_t MinCapacity = 64;

		explicit ParticleSimulation(uint32_t seed = 0);

		// Restarts the random stream from `seed`.
		void Reseed(uint32_t seed);
		uint32_t GetSeed() const { return m_Seed; }

		// From stopped: the cycle starts over (time 0, a new start delay, bursts reset, the noise field back
		// at its start, prewarm at the next step). From paused: resumes.
		void Play();
		// Freezes everything until Play().
		void Pause();
		// Ends emission; live particles finish their lives unless `clear`.
		void Stop(bool clear);
		void Clear();
		// Stop, clear, reseed and play: the same seed replays the same effect.
		void Restart(uint32_t seed);
		// Stopped and empty without a finish (no stop action): an entity that was deactivated.
		void Reset();

		// Emits `count` particles now from the shape, whatever the playback state. Returns how many were
		// added (fewer when MaxParticles is reached, the matrix is not finite or lifetimes are 0).
		uint32_t Emit(const ParticleSystemComponent& settings, const glm::mat4& world, uint32_t count);
		// Advances `deltaTime` seconds (clamped to [0, MaxStep]) with the emitter at `world`. Returns true
		// once when the system has become stopped and empty after playing (the stop action's moment), also
		// when that happened inside Simulate. A non-finite matrix skips the step.
		bool Update(const ParticleSystemComponent& settings, const glm::mat4& world, const glm::vec3& gravity, float deltaTime);
		// Fast-forwards `seconds` with the emitter not moving, also while paused, after a pending prewarm.
		// The work is bounded, not the steps (Docs/Design/Particles.md §4.2): what is gone before the end
		// is passed over, so only the last two longest lifetimes are simulated, in SimulateSteps() equal steps.
		// A finish on the way is reported by the next Update.
		void Simulate(const ParticleSystemComponent& settings, const glm::mat4& world, const glm::vec3& gravity, float seconds);
		// How many equal steps Simulate takes for `seconds` it simulates in full: SimulateStep long, fewer
		// when steps × maxParticles would exceed SimulateWork, at most MaxSimulateSteps, at least one.
		static uint32_t SimulateSteps(float seconds, uint32_t maxParticles);

		bool IsPlaying() const { return m_Playing; }
		bool IsPaused() const { return m_Paused; }
		bool IsEmitting() const { return m_Playing && m_Emitting && !m_Paused; }
		bool IsAlive() const { return m_Playing || m_Count > 0; }
		// Seconds into the current cycle.
		float GetTime() const { return m_Time; }
		uint32_t GetCount() const { return m_Count; }
		uint32_t GetCapacity() const { return m_Capacity; }
		// The space the particle data is in (it follows the settings at the next step).
		ParticleSimulationSpace GetSpace() const { return m_Space; }
		// The particles' bounds in the simulation space, sizes included (invalid without particles).
		const AABB& GetBounds() const { return m_Bounds; }
		// The velocity over lifetime of the last step in the simulation space (stretched billboards add it).
		const glm::vec3& GetLinearVelocity() const { return m_LinearVelocity; }
		// Births and burst firings the last step tried (at most 2 × MaxParticles + ExtraBirthAttempts).
		uint32_t GetBirthAttempts() const { return m_Attempts; }

		// GetCount() values each, in emission order.
		std::span<const glm::vec3> GetPositions() const { return { m_Positions.data(), m_Count }; }
		std::span<const glm::vec3> GetVelocities() const { return { m_Velocities.data(), m_Count }; }
		std::span<const float> GetSizes() const { return { m_Sizes.data(), m_Count }; }
		std::span<const float> GetRotations() const { return { m_Rotations.data(), m_Count }; } // radians
		std::span<const uint32_t> GetColors() const { return { m_Colors.data(), m_Count }; }     // RGBA8, sRGB
		std::span<const float> GetAges() const { return { m_Ages.data(), m_Count }; }
		std::span<const float> GetLifetimes() const { return { m_Lifetimes.data(), m_Count }; }
		std::span<const float> GetRandoms() const { return { m_Randoms.data(), m_Count }; } // [0, 1) per particle
	private:
		// The component's numbers made safe (finite, in range, ordered ranges, radians) for one call.
		struct Settings
		{
			float Duration = 5.0f;
			bool Looping = true;
			bool Prewarm = false;
			glm::vec2 StartDelay = glm::vec2(0.0f);
			glm::vec2 StartLifetime = glm::vec2(5.0f);
			glm::vec2 StartSpeed = glm::vec2(5.0f);
			glm::vec2 StartSize = glm::vec2(1.0f);
			glm::vec2 StartRotation = glm::vec2(0.0f);
			glm::vec4 StartColor = glm::vec4(1.0f);
			bool RandomStartColor = false;
			glm::vec4 StartColor2 = glm::vec4(1.0f);
			float GravityModifier = 0.0f;
			ParticleSimulationSpace Space = ParticleSimulationSpace::Local;
			uint32_t MaxParticles = 1000;
			float RateOverTime = 0.0f;
			float RateOverDistance = 0.0f;
			std::span<const ParticleBurst> Bursts;
			ParticleMath::ShapeSettings Shape;
			float ShapeRandomizeDirection = 0.0f;
			bool Velocity = false;
			glm::vec3 Linear = glm::vec3(0.0f);
			ParticleSimulationSpace LinearSpace = ParticleSimulationSpace::Local;
			float Drag = 0.0f;
			bool ColorOverLifetime = false;
			bool SizeOverLifetime = false;
			bool Rotation = false;
			glm::vec2 RotationSpeed = glm::vec2(0.0f);
			bool Noise = false;
			float NoiseStrength = 0.0f;
			float NoiseFrequency = 1.0f;
			float NoiseScrollSpeed = 0.0f;
			bool Stretched = false;
			float LengthScale = 0.0f;
			float SpeedScale = 0.0f;
		};

		// Per-step values shared by the update loop and the births of the step.
		struct StepContext
		{
			glm::mat4 World = glm::mat4(1.0f);
			glm::mat3 Basis = glm::mat3(1.0f);
			glm::vec3 Gravity = glm::vec3(0.0f); // simulation space
			glm::vec3 Linear = glm::vec3(0.0f);  // simulation space
			glm::vec3 Previous = glm::vec3(0.0f); // the emitter's world position at the start of the step
			glm::vec3 Current = glm::vec3(0.0f);
			float DeltaTime = 0.0f;
		};

		enum class Birth : uint8_t
		{
			Added,
			Dead, // its lifetime was over before the end of the step: nothing added
			Full  // MaxParticles reached: nothing added
		};

		static Settings Sanitize(const ParticleSystemComponent& component);
		void Prepare(const ParticleSystemComponent& component, const Settings& settings, const glm::mat4& world);
		StepContext MakeContext(const Settings& settings, const glm::mat4& world, const glm::vec3& gravity, float deltaTime) const;
		// Runs a pending prewarm (the first Update or Simulate after Play).
		void Prewarm(const Settings& settings, const glm::mat4& world, const glm::vec3& gravity);
		// Simulate's work: a fast-forward over what cannot matter at the end, then the planned steps.
		void Advance(const Settings& settings, const glm::mat4& world, const glm::vec3& gravity, float seconds);
		// Passes `seconds` in which every live particle dies and nothing born outlives the end of the call.
		void FastForward(const Settings& settings, const glm::mat4& world, float seconds);
		void Step(const Settings& settings, const glm::mat4& world, const glm::vec3& gravity, float deltaTime);
		// True once when the system has become stopped and empty after playing.
		bool TakeFinish();
		void AdvanceNoise(const Settings& settings, float seconds);
		void AdvanceParticles(const Settings& settings, const StepContext& context);
		void EmitStep(const Settings& settings, const StepContext& context);
		// Moves the cycle on by `seconds` without births (none of them could be alive at the end of the step,
		// or the step can take no more): time, wraps, the end of a non-looping cycle, the rate's fraction and
		// the bursts' passed firings.
		void SkipEmission(const Settings& settings, double seconds);
		// Takes one of the step's attempts; false when they are used up.
		bool TakeAttempt();
		// A birth of the step's emission, counted as an attempt. False when the step can add nothing more
		// (MaxParticles reached or no attempts left).
		bool Attempt(const Settings& settings, const StepContext& context, float birthTime);
		// One birth `birthTime` seconds into the step (the particle starts deltaTime - birthTime along).
		Birth Spawn(const Settings& settings, const StepContext& context, float birthTime);
		// The longest time a live particle has left.
		float LongestRemainingLife() const;
		void EnsureCapacity(uint32_t required, uint32_t limit);
		void ConvertSpace(ParticleSimulationSpace target, const glm::mat4& world);
		void BakeTables(const ParticleSystemComponent& component);
		void UpdateParticleLook(uint32_t index, const Settings& settings);
		void ExpandBounds(const glm::vec3& position, float extent);
		float ExtentOf(uint32_t index, const Settings& settings) const;
	private:
		uint32_t m_Seed = 0;
		Random m_Random;

		bool m_Playing = false;
		bool m_Paused = false;
		bool m_Emitting = false;
		bool m_DelayPending = false;
		bool m_PrewarmPending = false;
		bool m_FinishPending = false;
		float m_Time = 0.0f;
		float m_DelayRemaining = 0.0f;
		float m_RateAccumulator = 0.0f;
		float m_DistanceAccumulator = 0.0f;
		float m_NoiseTime = 0.0f; // the noise field's scroll, wrapped to [0, ParticleMath::NoisePeriod]
		uint32_t m_Attempts = 0;  // births and firings the current (or last) step tried
		uint32_t m_AttemptLimit = 0;
		std::vector<uint32_t> m_BurstCycles; // per burst: firings (or skips) in this cycle
		glm::vec3 m_PreviousPosition = glm::vec3(0.0f);
		bool m_HasPrevious = false;
		ParticleSimulationSpace m_Space = ParticleSimulationSpace::Local;
		bool m_SpaceKnown = false;
		glm::vec3 m_LinearVelocity = glm::vec3(0.0f);

		uint32_t m_Count = 0;
		uint32_t m_Capacity = 0;
		std::vector<glm::vec3> m_Positions;
		std::vector<glm::vec3> m_Velocities;
		std::vector<float> m_Ages;
		std::vector<float> m_Lifetimes;
		std::vector<float> m_StartSizes;
		std::vector<float> m_Sizes;
		std::vector<float> m_Rotations;
		std::vector<float> m_Spins; // per particle, where its rotation speed lies in RotationOverLifetime (0..1)
		std::vector<float> m_Randoms;
		std::vector<glm::vec4> m_StartColors;
		std::vector<uint32_t> m_Colors;
		AABB m_Bounds;

		std::array<float, TableSize> m_SizeTable = {};
		std::array<glm::vec4, TableSize> m_ColorTable = {};
		Curve m_BakedCurve;
		Gradient m_BakedGradient;
		bool m_TablesBaked = false;
	};

	// The simulation of an entity's ParticleSystem, in play mode or in the editor's preview. Deliberately
	// not registered with reflection: never serialized, copied, undone or shown, and destroyed with its
	// entity (Docs/Design/Particles.md §5.1).
	struct ParticleSystemState
	{
		Scope<ParticleSimulation> Simulation;
		uint32_t ConfiguredSeed = 0; // the component's Seed the stream was last started from
		bool Active = true;          // the entity's activity in the hierarchy as the system last saw it
	};

}
