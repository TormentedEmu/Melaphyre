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
		StepContext context = MakeContext(settings, world, glm::vec3(0.0f), 0.0f);
		context.Previous = context.Current;
		uint32_t emitted = 0;
		while (emitted < count && Spawn(settings, component, context, 0.0f))
			emitted++;
		return emitted;
	}

	bool ParticleSimulation::Update(const ParticleSystemComponent& component, const glm::mat4& world, const glm::vec3& gravity, float deltaTime)
	{
		if (!Math::IsFinite(world))
			return false;
		const Settings settings = Sanitize(component);
		Prepare(component, settings, world);
		if (m_PrewarmPending)
		{
			m_PrewarmPending = false;
			if (m_Playing && settings.Looping && settings.Prewarm)
			{
				// As if one cycle had run: the start delay is skipped (Unity).
				m_DelayPending = false;
				m_DelayRemaining = 0.0f;
				Simulate(component, world, gravity, settings.Duration);
			}
		}
		if (m_Paused)
		{
			// Nothing moves; the emitter's motion while paused is not "distance travelled".
			m_PreviousPosition = glm::vec3(world[3]);
			m_HasPrevious = true;
			return false;
		}
		const float step = std::clamp(std::isfinite(deltaTime) ? deltaTime : 0.0f, 0.0f, MaxStep);
		return Step(component, settings, world, gravity, step);
	}

	bool ParticleSimulation::Simulate(const ParticleSystemComponent& component, const glm::mat4& world, const glm::vec3& gravity, float seconds)
	{
		if (!Math::IsFinite(world) || !std::isfinite(seconds) || seconds <= 0.0f)
			return false;
		const Settings settings = Sanitize(component);
		Prepare(component, settings, world);
		const uint32_t steps = std::clamp(static_cast<uint32_t>(std::min(std::ceil(seconds / SimulateStep), static_cast<float>(MaxSimulateSteps))), 1u, MaxSimulateSteps);
		const float step = seconds / static_cast<float>(steps);
		m_PrewarmPending = false;
		bool finished = false;
		for (uint32_t i = 0; i < steps; i++)
			finished = Step(component, settings, world, gravity, step) || finished;
		return finished;
	}

	bool ParticleSimulation::Step(const ParticleSystemComponent& component, const Settings& settings, const glm::mat4& world, const glm::vec3& gravity, float deltaTime)
	{
		if (m_DelayPending)
		{
			m_DelayPending = false;
			m_DelayRemaining = m_Random.Range(settings.StartDelay.x, settings.StartDelay.y);
		}
		const StepContext context = MakeContext(settings, world, gravity, deltaTime);
		m_LinearVelocity = context.Linear;
		m_NoiseTime += deltaTime * settings.NoiseScrollSpeed;
		AdvanceParticles(settings, context);
		if (m_Playing && m_Emitting && deltaTime > 0.0f)
			EmitStep(settings, component, context);
		m_PreviousPosition = context.Current;
		m_HasPrevious = true;

		// A finished non-looping cycle stays playing until its last particle is gone (Unity).
		if (m_Playing && !m_Emitting && m_Count == 0)
		{
			m_Playing = false;
			m_FinishPending = true;
		}
		if (!m_Playing && m_FinishPending && m_Count == 0)
		{
			m_FinishPending = false;
			return true;
		}
		return false;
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
		m_Sizes[index] = m_StartSizes[index] * (settings.SizeOverLifetime ? m_SizeTable[table] : 1.0f);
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

	void ParticleSimulation::EmitStep(const Settings& settings, const ParticleSystemComponent& component, const StepContext& context)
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

		// Rate over distance: births spread over the path the emitter took during the window.
		if (settings.RateOverDistance > 0.0f)
		{
			const float distance = glm::length(context.Current - context.Previous) * (window / dt);
			if (std::isfinite(distance))
			{
				const float total = m_DistanceAccumulator + distance * settings.RateOverDistance;
				const float births = std::floor(total);
				m_DistanceAccumulator = total - births;
				const uint32_t count = static_cast<uint32_t>(std::min(births, static_cast<float>(settings.MaxParticles)));
				for (uint32_t j = 0; j < count; j++)
				{
					const float fraction = (static_cast<float>(j) + 0.5f) / static_cast<float>(count);
					if (!Spawn(settings, component, context, offset + fraction * window))
						break;
				}
			}
		}

		// Rate over time and bursts, cycle by cycle.
		float processed = 0.0f;
		uint32_t loops = 0;
		while (processed < window && m_Emitting)
		{
			const float segment = std::max(0.0f, std::min(window - processed, settings.Duration - m_Time));
			const float segmentStart = offset + processed;
			if (settings.RateOverTime > 0.0f && segment > 0.0f)
			{
				const float total = m_RateAccumulator + settings.RateOverTime * segment;
				const float births = std::floor(total);
				const uint32_t count = static_cast<uint32_t>(std::min(births, static_cast<float>(settings.MaxParticles)));
				// Exact birth times: the accumulator crosses each whole number at (j - accumulator) / rate.
				for (uint32_t j = 1; j <= count; j++)
				{
					const float into = std::min((static_cast<float>(j) - m_RateAccumulator) / settings.RateOverTime, segment);
					if (!Spawn(settings, component, context, segmentStart + into))
						break;
				}
				m_RateAccumulator = total - births;
			}
			for (size_t b = 0; b < settings.Bursts.size(); b++)
			{
				const ParticleBurst& burst = settings.Bursts[b];
				const float interval = std::max(std::isfinite(burst.Interval) ? burst.Interval : 1.0f, ParticleSystemComponent::MinBurstInterval);
				const float start = std::isfinite(burst.Time) ? std::max(burst.Time, 0.0f) : 0.0f;
				while (burst.Cycles == 0 || m_BurstCycles[b] < burst.Cycles)
				{
					const float fireTime = start + static_cast<float>(m_BurstCycles[b]) * interval;
					if (fireTime >= m_Time + segment || fireTime >= settings.Duration)
						break;
					m_BurstCycles[b]++;
					if (fireTime < m_Time)
						continue; // passed before this cycle position (cannot fire any more)
					const float probability = std::isfinite(burst.Probability) ? std::clamp(burst.Probability, 0.0f, 1.0f) : 1.0f;
					if (m_Random.NextFloat() >= probability)
						continue;
					const uint32_t count = std::min(burst.Count, ParticleSystemComponent::MaxBurstCount);
					const float birth = segmentStart + (fireTime - m_Time);
					for (uint32_t k = 0; k < count; k++)
					{
						if (!Spawn(settings, component, context, birth))
							break;
					}
				}
			}
			m_Time += segment;
			processed += segment;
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
				if (++loops >= MaxLoopsPerStep)
					break;
			}
		}
	}

	bool ParticleSimulation::Spawn(const Settings& settings, const ParticleSystemComponent& component, const StepContext& context, float birthTime)
	{
		if (m_Count >= settings.MaxParticles)
			return false;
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

		ParticleMath::ShapeSettings shape;
		shape.Shape = component.Shape;
		shape.EmitFrom = component.ShapeEmitFrom;
		shape.Radius = SanitizeFloat(component.ShapeRadius, 1.0f, 0.0f, 100000.0f);
		shape.Angle = glm::radians(SanitizeFloat(component.ShapeAngle, 25.0f, 0.0f, 90.0f));
		shape.Arc = glm::radians(SanitizeFloat(component.ShapeArc, 360.0f, 0.0f, 360.0f));
		shape.BoxSize = glm::max(SanitizeVector(component.ShapeBoxSize, 100000.0f), glm::vec3(0.0f));
		ParticleMath::ShapeSample sample = ParticleMath::SampleShape(shape, shapeRandom);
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
			return true; // born already dead: nothing to add, keep emitting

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
		return true;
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
