#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Math/Curve.h"
#include "Melaphyre/Math/Gradient.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

// The ParticleSystem component (Docs/Design/Particles.md §2): Unity's main module, emission, shape, the
// over-lifetime modules, noise, texture sheet animation and the renderer settings in one reflected
// component. Ranges are vec2 (x = min, y = max; equal values = a constant); colours are sRGB.

namespace Melaphyre {

	enum class ParticleSimulationSpace
	{
		Local = 0, // particles move with the entity
		World      // particles stay where they were emitted
	};

	enum class ParticleUpdateMode
	{
		Normal = 0,
		UnscaledTime
	};

	enum class ParticleStopAction
	{
		None = 0,
		Disable,
		Destroy
	};

	enum class ParticleShape
	{
		Point = 0,
		Sphere,
		Hemisphere,
		Cone,
		Box,
		Circle
	};

	enum class ParticleEmitFrom
	{
		Volume = 0,
		Surface
	};

	enum class ParticleTimeMode
	{
		Lifetime = 0,
		FPS
	};

	enum class ParticleRenderMode
	{
		Billboard = 0,
		StretchedBillboard,
		HorizontalBillboard,
		VerticalBillboard
	};

	enum class ParticleBlendMode
	{
		Alpha = 0,
		Additive
	};

	enum class ParticleSortMode
	{
		ByDistance = 0,
		OldestInFront,
		YoungestInFront
	};

	// Count particles at Time seconds into the cycle, then every Interval seconds, Cycles times in total
	// (0 = until the cycle ends), each firing with Probability.
	struct ParticleBurst
	{
		float Time = 0.0f;
		uint32_t Count = 30;
		uint32_t Cycles = 1;
		float Interval = 0.01f;
		float Probability = 1.0f;

		bool operator==(const ParticleBurst&) const = default;
	};

	struct ParticleSystemComponent
	{
		static constexpr uint32_t MaxParticlesLimit = 1000000;
		static constexpr size_t MaxBursts = 64;
		static constexpr uint32_t MaxBurstCount = 100000;
		static constexpr float MinBurstInterval = 0.01f;
		static constexpr float MinDuration = 0.05f;

		// Main
		float Duration = 5.0f;
		bool Looping = true;
		bool Prewarm = false;
		glm::vec2 StartDelay = glm::vec2(0.0f);
		glm::vec2 StartLifetime = glm::vec2(5.0f);
		glm::vec2 StartSpeed = glm::vec2(5.0f);
		glm::vec2 StartSize = glm::vec2(1.0f);
		glm::vec2 StartRotation = glm::vec2(0.0f); // degrees
		glm::vec4 StartColor = glm::vec4(1.0f);
		bool RandomStartColor = false;
		glm::vec4 StartColor2 = glm::vec4(1.0f);
		float GravityModifier = 0.0f;
		ParticleSimulationSpace SimulationSpace = ParticleSimulationSpace::Local;
		float SimulationSpeed = 1.0f;
		ParticleUpdateMode UpdateMode = ParticleUpdateMode::Normal;
		bool PlayOnAwake = true;
		uint32_t MaxParticles = 1000;
		uint32_t Seed = 0; // 0: derived from the entity's ID
		ParticleStopAction StopAction = ParticleStopAction::None;
		uint32_t ParticleCount = 0; // runtime only: live particles, written by the simulation

		// Emission
		float RateOverTime = 10.0f;
		float RateOverDistance = 0.0f;
		std::vector<ParticleBurst> Bursts;

		// Shape (its axis is the local +Y)
		ParticleShape Shape = ParticleShape::Cone;
		ParticleEmitFrom ShapeEmitFrom = ParticleEmitFrom::Volume;
		float ShapeRadius = 1.0f;
		float ShapeAngle = 25.0f; // degrees
		float ShapeArc = 360.0f;  // degrees
		glm::vec3 ShapeBoxSize = glm::vec3(1.0f);
		float ShapeRandomizeDirection = 0.0f;

		// Velocity over lifetime
		bool VelocityOverLifetimeEnabled = false;
		glm::vec3 VelocityOverLifetimeLinear = glm::vec3(0.0f);
		ParticleSimulationSpace VelocityOverLifetimeSpace = ParticleSimulationSpace::Local;
		float VelocityOverLifetimeDrag = 0.0f;

		// Colour over lifetime
		bool ColorOverLifetimeEnabled = false;
		Gradient ColorOverLifetime = { { 0.0f, glm::vec4(1.0f) }, { 1.0f, glm::vec4(1.0f, 1.0f, 1.0f, 0.0f) } };

		// Size over lifetime
		bool SizeOverLifetimeEnabled = false;
		Curve SizeOverLifetime = { { 0.0f, 1.0f }, { 1.0f, 0.0f } };

		// Rotation over lifetime
		bool RotationOverLifetimeEnabled = false;
		glm::vec2 RotationOverLifetime = glm::vec2(45.0f); // degrees per second

		// Noise
		bool NoiseEnabled = false;
		float NoiseStrength = 1.0f;
		float NoiseFrequency = 0.5f;
		float NoiseScrollSpeed = 0.0f;

		// Texture sheet animation (frames are the texture's grid sprites)
		bool TextureSheetEnabled = false;
		uint32_t TextureSheetStartFrame = 0;
		uint32_t TextureSheetFrameCount = 0; // 0: every frame from the start frame
		ParticleTimeMode TextureSheetTimeMode = ParticleTimeMode::Lifetime;
		float TextureSheetCycles = 1.0f;
		float TextureSheetFPS = 30.0f;
		bool TextureSheetRandomStartFrame = false;

		// Renderer
		ParticleRenderMode RenderMode = ParticleRenderMode::Billboard;
		AssetHandle Texture = BuiltinAssets::ParticleTexture;
		ParticleBlendMode BlendMode = ParticleBlendMode::Alpha;
		float Intensity = 1.0f;
		ParticleSortMode SortMode = ParticleSortMode::ByDistance;
		float LengthScale = 2.0f;
		float SpeedScale = 0.0f;
	};

}
