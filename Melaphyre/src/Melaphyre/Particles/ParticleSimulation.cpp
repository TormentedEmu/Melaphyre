#include "mppch.h"
#include "ParticleSimulation.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Particles/ParticleMath.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	namespace {

		// The stream every particle simulation draws from (seeds pick the position in it).
		constexpr uint64_t RandomStream = 0x5EED5EEDull;

		float SanitizeFloat(float value, float fallback, float minimum, float maximum)
		{
			return std::clamp(std::isfinite(value) ? value : fallback, minimum, maximum);
		}

		glm::vec2 SanitizeRange(const glm::vec2& range, float fallback, float minimum, float maximum)
		{
			float a = SanitizeFloat(range.x, fallback, minimum, maximum);
			float b = SanitizeFloat(range.y, fallback, minimum, maximum);
			if (b < a)
				std::swap(a, b);
			return glm::vec2(a, b);
		}

		glm::vec4 SanitizeColor(const glm::vec4& color)
		{
			glm::vec4 result;
			for (int i = 0; i < 4; i++)
				result[i] = SanitizeFloat(color[i], 1.0f, 0.0f, 1.0f);
			return result;
		}

		glm::vec3 SanitizeVector(const glm::vec3& vector, float limit)
		{
			glm::vec3 result;
			for (int i = 0; i < 3; i++)
				result[i] = SanitizeFloat(vector[i], 0.0f, -limit, limit);
			return result;
		}

		uint32_t PackColor(const glm::vec4& color)
		{
			const auto channel = [&](int index) { return static_cast<uint32_t>(std::clamp(color[index], 0.0f, 1.0f) * 255.0f + 0.5f); };
			return channel(0) | (channel(1) << 8u) | (channel(2) << 16u) | (channel(3) << 24u);
		}

		uint32_t TableIndex(float normalizedAge)
		{
			const float scaled = normalizedAge * static_cast<float>(ParticleSimulation::TableSize - 1) + 0.5f;
			return static_cast<uint32_t>(std::clamp(scaled, 0.0f, static_cast<float>(ParticleSimulation::TableSize - 1)));
		}

		// The inverse of a 3x3 basis, or zero when it is singular (a scale of 0): nothing converts then.
		glm::mat3 SafeInverse(const glm::mat3& basis)
		{
			const float determinant = glm::determinant(basis);
			if (!std::isfinite(determinant) || std::abs(determinant) < 1e-12f)
				return glm::mat3(0.0f);
			return glm::inverse(basis);
		}

		// The direction of a vector, or `fallback` when it has no length.
		glm::vec3 SafeNormalize(const glm::vec3& vector, const glm::vec3& fallback)
		{
			const float length = glm::length(vector);
			return length > 1e-6f && std::isfinite(length) ? vector / length : fallback;
		}

		float BurstStart(const ParticleBurst& burst)
		{
			return std::isfinite(burst.Time) ? std::max(burst.Time, 0.0f) : 0.0f;
		}

		float BurstInterval(const ParticleBurst& burst)
		{
			return std::max(std::isfinite(burst.Interval) ? burst.Interval : 1.0f, ParticleSystemComponent::MinBurstInterval);
		}

		// The firings of `burst` in a cycle that come before `time`, decided as the emission loop decides
		// (a firing at or after `time` is still to come).
		uint32_t FiringsBefore(const ParticleBurst& burst, float time)
		{
			const float start = BurstStart(burst);
			const float interval = BurstInterval(burst);
			if (!(start < time))
				return 0;
			const double limit = burst.Cycles == 0 ? 4294967295.0 : static_cast<double>(burst.Cycles);
			double firings = std::min(std::floor((static_cast<double>(time) - start) / interval) + 1.0, limit);
			while (firings > 0.0 && start + static_cast<float>(firings - 1.0) * interval >= time)
				firings -= 1.0;
			return static_cast<uint32_t>(firings);
		}

	}

	ParticleSimulation::ParticleSimulation(uint32_t seed)
	{
		Reseed(seed);
	}

	void ParticleSimulation::Reseed(uint32_t seed)
	{
		m_Seed = seed;
		m_Random.Seed(seed, RandomStream);
	}

	void ParticleSimulation::Play()
	{
		if (m_Paused)
		{
			m_Paused = false;
			if (m_Playing)
				return;
		}
		if (m_Playing)
			return;
		m_Playing = true;
		m_Emitting = true;
		m_Time = 0.0f;
		m_RateAccumulator = 0.0f;
		m_DistanceAccumulator = 0.0f;
		// The noise field starts over too: a restart replays the same effect (Restart, particles.restart).
		m_NoiseTime = 0.0f;
		std::fill(m_BurstCycles.begin(), m_BurstCycles.end(), 0u);
		m_DelayPending = true;
		m_PrewarmPending = true;
		m_FinishPending = false;
		// A stale position (before a Stop) must not count as movement for rate over distance.
		m_HasPrevious = false;
	}

	void ParticleSimulation::Pause()
	{
		m_Paused = true;
	}

	void ParticleSimulation::Stop(bool clear)
	{
		if (m_Playing)
			m_FinishPending = true;
		m_Playing = false;
		m_Emitting = false;
		m_Paused = false;
		m_DelayPending = false;
		m_PrewarmPending = false;
		if (clear)
			Clear();
	}

	void ParticleSimulation::Clear()
	{
		m_Count = 0;
		m_Bounds = AABB();
	}

	void ParticleSimulation::Reset()
	{
		Stop(true);
		m_FinishPending = false;
	}

	void ParticleSimulation::Restart(uint32_t seed)
	{
		Stop(true);
		m_FinishPending = false;
		Reseed(seed);
		Play();
	}

	ParticleSimulation::Settings ParticleSimulation::Sanitize(const ParticleSystemComponent& component)
	{
		constexpr float Large = 100000.0f;
		Settings settings;
		settings.Duration = SanitizeFloat(component.Duration, 5.0f, ParticleSystemComponent::MinDuration, Large);
		settings.Looping = component.Looping;
		settings.Prewarm = component.Prewarm;
		settings.StartDelay = SanitizeRange(component.StartDelay, 0.0f, 0.0f, Large);
		settings.StartLifetime = SanitizeRange(component.StartLifetime, 5.0f, 0.0f, Large);
		settings.StartSpeed = SanitizeRange(component.StartSpeed, 5.0f, -Large, Large);
		settings.StartSize = SanitizeRange(component.StartSize, 1.0f, 0.0f, Large);
		settings.StartRotation = glm::radians(SanitizeRange(component.StartRotation, 0.0f, -Large, Large));
		settings.StartColor = SanitizeColor(component.StartColor);
		settings.RandomStartColor = component.RandomStartColor;
		settings.StartColor2 = SanitizeColor(component.StartColor2);
		settings.GravityModifier = SanitizeFloat(component.GravityModifier, 0.0f, -100.0f, 100.0f);
		settings.Space = component.SimulationSpace == ParticleSimulationSpace::World ? ParticleSimulationSpace::World : ParticleSimulationSpace::Local;
		settings.MaxParticles = std::clamp(component.MaxParticles, 1u, ParticleSystemComponent::MaxParticlesLimit);
		settings.RateOverTime = SanitizeFloat(component.RateOverTime, 0.0f, 0.0f, 1000000.0f);
		settings.RateOverDistance = SanitizeFloat(component.RateOverDistance, 0.0f, 0.0f, 1000000.0f);
		settings.Bursts = std::span<const ParticleBurst>(component.Bursts.data(), std::min(component.Bursts.size(), ParticleSystemComponent::MaxBursts));
		settings.Shape.Shape = component.Shape;
		settings.Shape.EmitFrom = component.ShapeEmitFrom;
		settings.Shape.Radius = SanitizeFloat(component.ShapeRadius, 1.0f, 0.0f, Large);
		settings.Shape.Angle = glm::radians(SanitizeFloat(component.ShapeAngle, 25.0f, 0.0f, 90.0f));
		settings.Shape.Arc = glm::radians(SanitizeFloat(component.ShapeArc, 360.0f, 0.0f, 360.0f));
		settings.Shape.BoxSize = glm::max(SanitizeVector(component.ShapeBoxSize, Large), glm::vec3(0.0f));
		settings.ShapeRandomizeDirection = SanitizeFloat(component.ShapeRandomizeDirection, 0.0f, 0.0f, 1.0f);
		settings.Velocity = component.VelocityOverLifetimeEnabled;
		settings.Linear = SanitizeVector(component.VelocityOverLifetimeLinear, Large);
		settings.LinearSpace = component.VelocityOverLifetimeSpace == ParticleSimulationSpace::World ? ParticleSimulationSpace::World : ParticleSimulationSpace::Local;
		settings.Drag = SanitizeFloat(component.VelocityOverLifetimeDrag, 0.0f, 0.0f, 1000.0f);
		settings.ColorOverLifetime = component.ColorOverLifetimeEnabled;
		settings.SizeOverLifetime = component.SizeOverLifetimeEnabled;
		settings.Rotation = component.RotationOverLifetimeEnabled;
		settings.RotationSpeed = glm::radians(SanitizeRange(component.RotationOverLifetime, 0.0f, -Large, Large));
		settings.Noise = component.NoiseEnabled;
		settings.NoiseStrength = SanitizeFloat(component.NoiseStrength, 0.0f, 0.0f, 10000.0f);
		settings.NoiseFrequency = SanitizeFloat(component.NoiseFrequency, 0.5f, 0.0001f, 1000.0f);
		settings.NoiseScrollSpeed = SanitizeFloat(component.NoiseScrollSpeed, 0.0f, -1000.0f, 1000.0f);
		settings.Stretched = component.RenderMode == ParticleRenderMode::StretchedBillboard;
		settings.LengthScale = SanitizeFloat(component.LengthScale, 2.0f, 0.0f, 1000.0f);
		settings.SpeedScale = SanitizeFloat(component.SpeedScale, 0.0f, 0.0f, 1000.0f);
		return settings;
	}

	void ParticleSimulation::Prepare(const ParticleSystemComponent& component, const Settings& settings, const glm::mat4& world)
	{
		if (!m_SpaceKnown)
		{
			m_Space = settings.Space;
			m_SpaceKnown = true;
		}
		else if (m_Space != settings.Space)
		{
			ConvertSpace(settings.Space, world);
		}
		if (m_BurstCycles.size() != settings.Bursts.size())
			m_BurstCycles.resize(settings.Bursts.size(), 0u);
		// Fewer allowed particles than live ones: the newest go.
		if (m_Count > settings.MaxParticles)
			m_Count = settings.MaxParticles;
		BakeTables(component);
	}

	void ParticleSimulation::BakeTables(const ParticleSystemComponent& component)
	{
		// Rebaked only when the curve or gradient changed (copy assignment reuses the keys' storage).
		if (!m_TablesBaked || m_BakedCurve != component.SizeOverLifetime)
		{
			m_BakedCurve = component.SizeOverLifetime;
			m_BakedCurve.Bake(m_SizeTable);
			// Curve values are any finite number; a size multiplier below 0 means no size.
			for (float& multiplier : m_SizeTable)
				multiplier = std::isfinite(multiplier) ? std::max(multiplier, 0.0f) : 0.0f;
		}
		if (!m_TablesBaked || m_BakedGradient != component.ColorOverLifetime)
		{
			m_BakedGradient = component.ColorOverLifetime;
			m_BakedGradient.Bake(m_ColorTable);
		}
		m_TablesBaked = true;
	}

	void ParticleSimulation::ConvertSpace(ParticleSimulationSpace target, const glm::mat4& world)
	{
		const glm::mat3 basis(world);
		const glm::mat4 toTarget = target == ParticleSimulationSpace::World ? world : glm::mat4(SafeInverse(basis)) * glm::translate(glm::mat4(1.0f), -glm::vec3(world[3]));
		const glm::mat3 vectors = target == ParticleSimulationSpace::World ? basis : SafeInverse(basis);
		for (uint32_t i = 0; i < m_Count; i++)
		{
			m_Positions[i] = glm::vec3(toTarget * glm::vec4(m_Positions[i], 1.0f));
			m_Velocities[i] = vectors * m_Velocities[i];
		}
		m_Space = target;
		m_Bounds = AABB();
	}

	ParticleSimulation::StepContext ParticleSimulation::MakeContext(const Settings& settings, const glm::mat4& world, const glm::vec3& gravity, float deltaTime) const
	{
		StepContext context;
		context.World = world;
		context.Basis = glm::mat3(world);
		context.DeltaTime = deltaTime;
		context.Current = glm::vec3(world[3]);
		context.Previous = m_HasPrevious ? m_PreviousPosition : context.Current;
		const glm::mat3 inverse = SafeInverse(context.Basis);
		const glm::vec3 worldGravity = SanitizeVector(gravity, 1.0e6f) * settings.GravityModifier;
		context.Gravity = settings.Space == ParticleSimulationSpace::World ? worldGravity : inverse * worldGravity;
		if (settings.Velocity)
		{
			if (settings.LinearSpace == settings.Space)
				context.Linear = settings.Linear;
			else if (settings.Space == ParticleSimulationSpace::World)
				context.Linear = context.Basis * settings.Linear;
			else
				context.Linear = inverse * settings.Linear;
		}
		return context;
	}

	uint32_t ParticleSimulation::Emit(const ParticleSystemComponent& component, const glm::mat4& world, uint32_t count)
	{
		if (count == 0 || !Math::IsFinite(world))
			return 0;
		const Settings settings = Sanitize(component);
		Prepare(component, settings, world);
		// Born now with no life to live: nothing to draw (and no work for any count).
		if (!(settings.StartLifetime.y > 0.0f))
			return 0;
		StepContext context = MakeContext(settings, world, glm::vec3(0.0f), 0.0f);
		context.Previous = context.Current;
		const uint32_t before = m_Count;
		for (uint32_t i = 0; i < count; i++)
		{
			if (Spawn(settings, context, 0.0f) == Birth::Full)
				break;
		}
		return m_Count - before;
	}

	bool ParticleSimulation::Update(const ParticleSystemComponent& component, const glm::mat4& world, const glm::vec3& gravity, float deltaTime)
	{
		if (!Math::IsFinite(world))
			return false;
		const Settings settings = Sanitize(component);
		Prepare(component, settings, world);
		Prewarm(settings, world, gravity);
		if (m_Paused)
		{
			// Nothing moves; the emitter's motion while paused is not "distance travelled".
			m_PreviousPosition = glm::vec3(world[3]);
			m_HasPrevious = true;
			return TakeFinish();
		}
		const float step = std::clamp(std::isfinite(deltaTime) ? deltaTime : 0.0f, 0.0f, MaxStep);
		Step(settings, world, gravity, step);
		return TakeFinish();
	}

	void ParticleSimulation::Simulate(const ParticleSystemComponent& component, const glm::mat4& world, const glm::vec3& gravity, float seconds)
	{
		if (!Math::IsFinite(world) || !std::isfinite(seconds) || seconds <= 0.0f)
			return;
		const Settings settings = Sanitize(component);
		Prepare(component, settings, world);
		Prewarm(settings, world, gravity);
		Advance(settings, world, gravity, seconds);
	}

	uint32_t ParticleSimulation::SimulateSteps(float seconds, uint32_t maxParticles)
	{
		if (!(seconds > 0.0f))
			return 1;
		const double wanted = std::ceil(static_cast<double>(seconds) / static_cast<double>(SimulateStep));
		const uint64_t affordable = std::max<uint64_t>(1, SimulateWork / std::max(maxParticles, 1u));
		const double limit = static_cast<double>(std::min<uint64_t>(MaxSimulateSteps, affordable));
		return static_cast<uint32_t>(std::clamp(wanted, 1.0, limit));
	}

	void ParticleSimulation::Prewarm(const Settings& settings, const glm::mat4& world, const glm::vec3& gravity)
	{
		if (!m_PrewarmPending)
			return;
		m_PrewarmPending = false;
		if (m_Playing && settings.Looping && settings.Prewarm)
		{
			// As if one cycle had run: the start delay is skipped (Unity).
			m_DelayPending = false;
			m_DelayRemaining = 0.0f;
			Advance(settings, world, gravity, settings.Duration);
		}
	}

	void ParticleSimulation::Advance(const Settings& settings, const glm::mat4& world, const glm::vec3& gravity, float seconds)
	{
		// Only the end matters: a birth more than one longest lifetime before it is gone by then, and the
		// lifetime before that lets a full system settle into its steady turnover. The rest is passed over
		// when every live particle dies in it, so the work depends on lifetimes, not on `seconds`.
		float remaining = seconds;
		const float keep = std::max(2.0f * settings.StartLifetime.y, SimulateStep);
		if (remaining > keep && LongestRemainingLife() <= remaining - keep)
		{
			FastForward(settings, world, remaining - keep);
			remaining = keep;
		}
		const uint32_t steps = SimulateSteps(remaining, settings.MaxParticles);
		const float step = remaining / static_cast<float>(steps);
		for (uint32_t i = 0; i < steps; i++)
			Step(settings, world, gravity, step);
	}

	void ParticleSimulation::FastForward(const Settings& settings, const glm::mat4& world, float seconds)
	{
		Clear();
		// As Step would: the start delay is drawn at the first step after Play and passes first.
		if (m_DelayPending)
		{
			m_DelayPending = false;
			m_DelayRemaining = m_Random.Range(settings.StartDelay.x, settings.StartDelay.y);
		}
		if (m_Playing && m_Emitting)
		{
			const float delay = std::min(m_DelayRemaining, seconds);
			m_DelayRemaining -= delay;
			SkipEmission(settings, static_cast<double>(seconds - delay));
		}
		// The emitter's earlier motion lies in the skipped time: it is not distance travelled at the end.
		m_PreviousPosition = glm::vec3(world[3]);
		m_HasPrevious = true;
		AdvanceNoise(settings, seconds);
	}

	float ParticleSimulation::LongestRemainingLife() const
	{
		float longest = 0.0f;
		for (uint32_t i = 0; i < m_Count; i++)
			longest = std::max(longest, m_Lifetimes[i] - m_Ages[i]);
		return longest;
	}

	void ParticleSimulation::Step(const Settings& settings, const glm::mat4& world, const glm::vec3& gravity, float deltaTime)
	{
		if (m_DelayPending)
		{
			m_DelayPending = false;
			m_DelayRemaining = m_Random.Range(settings.StartDelay.x, settings.StartDelay.y);
		}
		const StepContext context = MakeContext(settings, world, gravity, deltaTime);
		m_LinearVelocity = context.Linear;
		m_Attempts = 0;
		AdvanceNoise(settings, deltaTime);
		AdvanceParticles(settings, context);
		if (m_Playing && m_Emitting && deltaTime > 0.0f)
			EmitStep(settings, context);
		m_PreviousPosition = context.Current;
		m_HasPrevious = true;

		// A finished non-looping cycle stays playing until its last particle is gone (Unity). A stopped
		// system is not paused; the finish waits for TakeFinish (the next Update), so one that happens
		// inside Simulate still runs the stop action.
		if (m_Playing && !m_Emitting && m_Count == 0)
		{
			m_Playing = false;
			m_Paused = false;
			m_FinishPending = true;
		}
	}

	bool ParticleSimulation::TakeFinish()
	{
		if (m_Playing || !m_FinishPending || m_Count > 0)
			return false;
		m_FinishPending = false;
		return true;
	}

	void ParticleSimulation::AdvanceNoise(const Settings& settings, float seconds)
	{
		// The field repeats every NoisePeriod along its scroll axis: wrapping is seamless and keeps the
		// offset small, so it never loses precision however long a system runs.
		const double scrolled = std::fmod(static_cast<double>(m_NoiseTime) + static_cast<double>(seconds) * settings.NoiseScrollSpeed, static_cast<double>(ParticleMath::NoisePeriod));
		m_NoiseTime = static_cast<float>(scrolled < 0.0 ? scrolled + ParticleMath::NoisePeriod : scrolled);
	}

	void ParticleSimulation::AdvanceParticles(const Settings& settings, const StepContext& context)
	{
		const float dt = context.DeltaTime;
		const glm::vec3 gravityStep = context.Gravity * dt;
		const float dragFactor = settings.Velocity && settings.Drag > 0.0f ? std::exp(-settings.Drag * dt) : 1.0f;
		const glm::vec3 noiseScroll(0.0f, m_NoiseTime, 0.0f);
		m_Bounds = AABB();
		uint32_t write = 0;
		for (uint32_t read = 0; read < m_Count; read++)
		{
			const float age = m_Ages[read] + dt;
			// Also drops particles whose numbers went bad (NaN compares false).
			if (!(age < m_Lifetimes[read]))
				continue;
			const glm::vec3 velocity = (m_Velocities[read] + gravityStep) * dragFactor;
			glm::vec3 position = m_Positions[read] + (velocity + context.Linear) * dt;
			if (settings.Noise)
				position += ParticleMath::Noise3(position * settings.NoiseFrequency + noiseScroll) * (settings.NoiseStrength * dt);
			const float spin = settings.Rotation ? glm::mix(settings.RotationSpeed.x, settings.RotationSpeed.y, m_Spins[read]) : 0.0f;
			if (write != read)
			{
				m_Lifetimes[write] = m_Lifetimes[read];
				m_StartSizes[write] = m_StartSizes[read];
				m_Spins[write] = m_Spins[read];
				m_Randoms[write] = m_Randoms[read];
				m_StartColors[write] = m_StartColors[read];
			}
			m_Ages[write] = age;
			m_Velocities[write] = velocity;
			m_Positions[write] = position;
			m_Rotations[write] = m_Rotations[read] + spin * dt;
			UpdateParticleLook(write, settings);
			ExpandBounds(position, ExtentOf(write, settings));
			write++;
		}
		m_Count = write;
	}

	void ParticleSimulation::UpdateParticleLook(uint32_t index, const Settings& settings)
	{
		const float lifetime = m_Lifetimes[index];
		const float normalized = lifetime > 0.0f ? m_Ages[index] / lifetime : 1.0f;
		const uint32_t table = TableIndex(normalized);
		// Bounded whatever the curve holds (an infinite size would reach the GPU and break culling).
		m_Sizes[index] = std::min(m_StartSizes[index] * (settings.SizeOverLifetime ? m_SizeTable[table] : 1.0f), MaxSize);
		const glm::vec4 color = settings.ColorOverLifetime ? m_StartColors[index] * m_ColorTable[table] : m_StartColors[index];
		m_Colors[index] = PackColor(color);
	}

	float ParticleSimulation::ExtentOf(uint32_t index, const Settings& settings) const
	{
		// A rotated square reaches size / sqrt(2) from its centre; a stretched one its whole length.
		const float size = std::abs(m_Sizes[index]);
		if (!settings.Stretched)
			return size * 0.7072f;
		const float speed = glm::length(m_Velocities[index] + m_LinearVelocity);
		return size * (0.5f + settings.LengthScale) + speed * settings.SpeedScale;
	}

	void ParticleSimulation::ExpandBounds(const glm::vec3& position, float extent)
	{
		const glm::vec3 margin(std::isfinite(extent) ? extent : 0.0f);
		m_Bounds.Expand(position - margin);
		m_Bounds.Expand(position + margin);
	}

	void ParticleSimulation::EmitStep(const Settings& settings, const StepContext& context)
	{
		const float dt = context.DeltaTime;
		float offset = 0.0f; // where emission starts inside the step (after the start delay)
		if (m_DelayRemaining > 0.0f)
		{
			if (dt <= m_DelayRemaining)
			{
				m_DelayRemaining -= dt;
				return;
			}
			offset = m_DelayRemaining;
			m_DelayRemaining = 0.0f;
		}
		const float window = dt - offset;
		// The step's work is bounded (§4.3): births older than the longest lifetime at the end of the step
		// are passed over without drawing anything, and at most m_AttemptLimit births and firings are tried.
		const float aliveFrom = std::max(offset, dt - settings.StartLifetime.y); // seconds into the step
		m_AttemptLimit = settings.MaxParticles * 2u + ExtraBirthAttempts;
		bool open = true; // false once the step can add nothing more (full, or no attempts left)

		// Rate over distance: births spread over the path the emitter took during the window.
		if (settings.RateOverDistance > 0.0f)
		{
			const float distance = glm::length(context.Current - context.Previous) * (window / dt);
			if (std::isfinite(distance))
			{
				const double total = static_cast<double>(m_DistanceAccumulator) + static_cast<double>(distance) * settings.RateOverDistance;
				const double births = std::floor(total);
				m_DistanceAccumulator = static_cast<float>(total - births);
				// Birth j is (j + 0.5) / births of the way through the window: start at the first that can live.
				const double first = std::clamp(std::ceil(static_cast<double>(aliveFrom - offset) / window * births - 0.5), 0.0, births);
				for (double j = first; j < births && open; j += 1.0)
					open = Attempt(settings, context, offset + static_cast<float>((j + 0.5) / births) * window);
			}
		}

		// Rate over time and bursts, cycle by cycle, from the first moment whose births can live.
		SkipEmission(settings, static_cast<double>(aliveFrom - offset));
		float position = aliveFrom; // seconds into the step
		uint32_t loops = 0;
		while (position < dt && m_Emitting)
		{
			if (!open || loops >= MaxLoopsPerStep)
			{
				// Nothing more is born this step (or a very short cycle wrapped too often): the cycle moves
				// on to the end of the step all the same.
				SkipEmission(settings, static_cast<double>(dt - position));
				break;
			}
			const float segment = std::max(0.0f, std::min(dt - position, settings.Duration - m_Time));
			if (settings.RateOverTime > 0.0f && segment > 0.0f)
			{
				const double total = static_cast<double>(m_RateAccumulator) + static_cast<double>(settings.RateOverTime) * segment;
				const double births = std::floor(total);
				// Exact birth times: the accumulator crosses each whole number at (j - accumulator) / rate.
				for (double j = 1.0; j <= births && open; j += 1.0)
				{
					const float into = std::min(static_cast<float>((j - m_RateAccumulator) / settings.RateOverTime), segment);
					open = Attempt(settings, context, position + into);
				}
				m_RateAccumulator = static_cast<float>(total - births);
			}
			for (size_t b = 0; b < settings.Bursts.size() && open; b++)
			{
				const ParticleBurst& burst = settings.Bursts[b];
				const float interval = BurstInterval(burst);
				const float start = BurstStart(burst);
				while (open && (burst.Cycles == 0 || m_BurstCycles[b] < burst.Cycles))
				{
					const float fireTime = start + static_cast<float>(m_BurstCycles[b]) * interval;
					if (fireTime >= m_Time + segment || fireTime >= settings.Duration)
						break;
					m_BurstCycles[b]++;
					if (fireTime < m_Time)
						continue; // passed before this cycle position (cannot fire any more)
					open = TakeAttempt();
					const float probability = std::isfinite(burst.Probability) ? std::clamp(burst.Probability, 0.0f, 1.0f) : 1.0f;
					if (!open || m_Random.NextFloat() >= probability)
						continue;
					const uint32_t count = std::min(burst.Count, ParticleSystemComponent::MaxBurstCount);
					const float birth = position + (fireTime - m_Time);
					for (uint32_t k = 0; k < count && open; k++)
						open = Attempt(settings, context, birth);
				}
			}
			m_Time += segment;
			position += segment;
			if (m_Time >= settings.Duration)
			{
				if (!settings.Looping)
				{
					m_Time = settings.Duration;
					m_Emitting = false;
					break;
				}
				m_Time = 0.0f;
				std::fill(m_BurstCycles.begin(), m_BurstCycles.end(), 0u);
				loops++;
			}
		}
		// Firings of the last segment that a full step did not get to have passed as well.
		if (!open)
			SkipEmission(settings, 0.0);
	}

	void ParticleSimulation::SkipEmission(const Settings& settings, double seconds)
	{
		if (!m_Emitting)
			return;
		if (seconds > 0.0)
		{
			if (settings.RateOverTime > 0.0f)
			{
				const double total = static_cast<double>(m_RateAccumulator) + static_cast<double>(settings.RateOverTime) * seconds;
				m_RateAccumulator = static_cast<float>(total - std::floor(total));
			}
			const double time = static_cast<double>(m_Time) + seconds;
			if (time >= static_cast<double>(settings.Duration))
			{
				if (!settings.Looping)
				{
					m_Time = settings.Duration;
					m_Emitting = false;
					return;
				}
				m_Time = static_cast<float>(std::fmod(time, static_cast<double>(settings.Duration)));
				std::fill(m_BurstCycles.begin(), m_BurstCycles.end(), 0u);
			}
			else
			{
				m_Time = static_cast<float>(time);
			}
		}
		for (size_t b = 0; b < settings.Bursts.size(); b++)
			m_BurstCycles[b] = std::max(m_BurstCycles[b], FiringsBefore(settings.Bursts[b], m_Time));
	}

	bool ParticleSimulation::TakeAttempt()
	{
		if (m_Attempts >= m_AttemptLimit)
			return false;
		m_Attempts++;
		return true;
	}

	bool ParticleSimulation::Attempt(const Settings& settings, const StepContext& context, float birthTime)
	{
		return TakeAttempt() && Spawn(settings, context, birthTime) != Birth::Full;
	}

	ParticleSimulation::Birth ParticleSimulation::Spawn(const Settings& settings, const StepContext& context, float birthTime)
	{
		if (m_Count >= settings.MaxParticles)
			return Birth::Full;
		EnsureCapacity(m_Count + 1, settings.MaxParticles);

		// Every particle draws the same numbers in the same order, whatever is enabled (§4.6).
		glm::vec4 shapeRandom;
		for (int i = 0; i < 4; i++)
			shapeRandom[i] = m_Random.NextFloat();
		const float directionU = m_Random.NextFloat();
		const float directionV = m_Random.NextFloat();
		const float lifetimeRandom = m_Random.NextFloat();
		const float speedRandom = m_Random.NextFloat();
		const float sizeRandom = m_Random.NextFloat();
		const float rotationRandom = m_Random.NextFloat();
		const float colorRandom = m_Random.NextFloat();
		const float spinRandom = m_Random.NextFloat();
		const float particleRandom = m_Random.NextFloat();

		const ParticleMath::ShapeSample sample = ParticleMath::SampleShape(settings.Shape, shapeRandom);
		glm::vec3 direction = sample.Direction;
		if (settings.ShapeRandomizeDirection > 0.0f)
			direction = SafeNormalize(glm::mix(direction, ParticleMath::RandomUnitVector(directionU, directionV), settings.ShapeRandomizeDirection), direction);

		const float dt = context.DeltaTime;
		glm::vec3 position = sample.Position;
		if (settings.Space == ParticleSimulationSpace::World)
		{
			// Placed by the emitter's matrix, at the position the emitter had at the birth time.
			const float along = dt > 0.0f ? std::clamp(birthTime / dt, 0.0f, 1.0f) : 1.0f;
			const glm::vec3 emitter = glm::mix(context.Previous, context.Current, along);
			position = context.Basis * position + emitter;
			direction = SafeNormalize(context.Basis * direction, glm::vec3(0.0f, 1.0f, 0.0f));
		}

		const float lifetime = glm::mix(settings.StartLifetime.x, settings.StartLifetime.y, lifetimeRandom);
		const float preAge = std::max(0.0f, dt - birthTime);
		if (!(preAge < lifetime))
			return Birth::Dead;

		const float speed = glm::mix(settings.StartSpeed.x, settings.StartSpeed.y, speedRandom);
		glm::vec3 velocity = direction * speed;
		const float drag = settings.Velocity && settings.Drag > 0.0f ? std::exp(-settings.Drag * preAge) : 1.0f;
		velocity = (velocity + context.Gravity * preAge) * drag;
		position += (velocity + context.Linear) * preAge;
		const float spin = settings.Rotation ? glm::mix(settings.RotationSpeed.x, settings.RotationSpeed.y, spinRandom) : 0.0f;

		const uint32_t index = m_Count;
		m_Positions[index] = position;
		m_Velocities[index] = velocity;
		m_Ages[index] = preAge;
		m_Lifetimes[index] = lifetime;
		m_StartSizes[index] = glm::mix(settings.StartSize.x, settings.StartSize.y, sizeRandom);
		m_Rotations[index] = glm::mix(settings.StartRotation.x, settings.StartRotation.y, rotationRandom) + spin * preAge;
		m_Spins[index] = spinRandom;
		m_Randoms[index] = particleRandom;
		m_StartColors[index] = settings.RandomStartColor ? glm::mix(settings.StartColor, settings.StartColor2, colorRandom) : settings.StartColor;
		UpdateParticleLook(index, settings);
		ExpandBounds(position, ExtentOf(index, settings));
		m_Count++;
		return Birth::Added;
	}

	void ParticleSimulation::EnsureCapacity(uint32_t required, uint32_t limit)
	{
		if (required <= m_Capacity)
			return;
		// Doubling (from MinCapacity) up to the limit: a steady effect stops allocating after warming up.
		uint32_t capacity = std::max(m_Capacity, MinCapacity);
		while (capacity < required)
			capacity = capacity > limit / 2 ? limit : capacity * 2;
		capacity = std::max(std::min(capacity, limit), required);
		m_Positions.resize(capacity);
		m_Velocities.resize(capacity);
		m_Ages.resize(capacity);
		m_Lifetimes.resize(capacity);
		m_StartSizes.resize(capacity);
		m_Sizes.resize(capacity);
		m_Rotations.resize(capacity);
		m_Spins.resize(capacity);
		m_Randoms.resize(capacity);
		m_StartColors.resize(capacity);
		m_Colors.resize(capacity);
		m_Capacity = capacity;
	}

}
