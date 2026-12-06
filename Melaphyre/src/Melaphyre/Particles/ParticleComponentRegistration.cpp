#include "mppch.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Particles/ParticleSceneSystem.h"
#include "Melaphyre/Particles/ParticleSimulation.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <span>
#include <string_view>
#include <vector>

// The ParticleSystem component's reflection and methods for scripting, C# and remote control
// (Docs/Design/Particles.md §2, §8). Registered from RegisterAllComponents().

namespace Melaphyre {

	namespace {

		constexpr double Large = 100000.0;

		// --- Bursts ------------------------------------------------------------------------------------

		Value GetBursts(const ParticleSystemComponent& component)
		{
			ValueArray bursts;
			bursts.reserve(component.Bursts.size());
			for (const ParticleBurst& burst : component.Bursts)
			{
				bursts.push_back(Value::Map({ { "Time", Value::Float(burst.Time) },
					{ "Count", Value::Int(burst.Count) },
					{ "Cycles", Value::Int(burst.Cycles) },
					{ "Interval", Value::Float(burst.Interval) },
					{ "Probability", Value::Float(burst.Probability) } }));
			}
			return Value::Array(std::move(bursts));
		}

		Result<void> SetBursts(ParticleSystemComponent& component, const Value& value)
		{
			if (value.GetType() != ValueType::Array)
				return Error("expected an array of bursts");
			const ValueArray& elements = value.GetArray();
			if (elements.size() > ParticleSystemComponent::MaxBursts)
				return Error("at most {} bursts (got {})", ParticleSystemComponent::MaxBursts, elements.size());
			std::vector<ParticleBurst> bursts;
			bursts.reserve(elements.size());
			for (size_t i = 0; i < elements.size(); i++)
			{
				Result<Reflection::RecordReader> record = Reflection::RecordReader::Open(elements[i], { "Time", "Count", "Cycles", "Interval", "Probability" });
				if (record.IsError())
					return Error("burst {}: {}", i, record.GetError());
				const ParticleBurst defaults;
				Result<float> time = record->ReadFloat("Time", defaults.Time);
				if (time.IsError())
					return Error("burst {}: {}", i, time.GetError());
				Result<int64_t> count = record->ReadInt("Count", defaults.Count);
				if (count.IsError())
					return Error("burst {}: {}", i, count.GetError());
				Result<int64_t> cycles = record->ReadInt("Cycles", defaults.Cycles);
				if (cycles.IsError())
					return Error("burst {}: {}", i, cycles.GetError());
				Result<float> interval = record->ReadFloat("Interval", defaults.Interval);
				if (interval.IsError())
					return Error("burst {}: {}", i, interval.GetError());
				Result<float> probability = record->ReadFloat("Probability", defaults.Probability);
				if (probability.IsError())
					return Error("burst {}: {}", i, probability.GetError());
				ParticleBurst burst;
				burst.Time = std::clamp(*time, 0.0f, static_cast<float>(Large));
				burst.Count = static_cast<uint32_t>(std::clamp<int64_t>(*count, 0, ParticleSystemComponent::MaxBurstCount));
				burst.Cycles = static_cast<uint32_t>(std::clamp<int64_t>(*cycles, 0, 1000000));
				burst.Interval = std::clamp(*interval, ParticleSystemComponent::MinBurstInterval, static_cast<float>(Large));
				burst.Probability = std::clamp(*probability, 0.0f, 1.0f);
				bursts.push_back(burst);
			}
			component.Bursts = std::move(bursts);
			return {};
		}

		// --- Methods -----------------------------------------------------------------------------------

		struct ParticleCall
		{
			ParticleSceneSystem* System = nullptr;
			Entity Emitter;
		};

		Result<ParticleCall> PrepareCall(Scene& scene, entt::entity handle, std::span<const Value> arguments, size_t maxArguments, std::string_view method)
		{
			if (arguments.size() > maxArguments)
				return Error("ParticleSystem.{}: expected at most {} argument(s), got {}", method, maxArguments, arguments.size());
			Entity entity(handle, &scene);
			if (!scene.IsValid(entity))
				return Error("ParticleSystem.{}: the entity does not exist", method);
			if (!entity.HasComponent<ParticleSystemComponent>())
				return Error("ParticleSystem.{}: '{}' has no ParticleSystem component", method, entity.GetName());
			ParticleSceneSystem* system = scene.GetSystem<ParticleSceneSystem>();
			if (!system)
				return Error("ParticleSystem.{}: scene '{}' is not playing", method, scene.GetName());
			return ParticleCall{ system, entity };
		}

		// Lua and C# pass omitted trailing arguments as None.
		bool IsGiven(std::span<const Value> arguments, size_t index)
		{
			return index < arguments.size() && arguments[index].GetType() != ValueType::None;
		}

		Result<Value> ToResult(Result<void> result)
		{
			if (result.IsError())
				return Error(result.GetError());
			return Value();
		}

		Result<Value> InvokePlay(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<ParticleCall> call = PrepareCall(scene, entity, arguments, 0, "Play");
			if (call.IsError())
				return Error(call.GetError());
			return ToResult(call->System->Play(call->Emitter));
		}

		Result<Value> InvokePause(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<ParticleCall> call = PrepareCall(scene, entity, arguments, 0, "Pause");
			if (call.IsError())
				return Error(call.GetError());
			return ToResult(call->System->Pause(call->Emitter));
		}

		Result<Value> InvokeStop(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<ParticleCall> call = PrepareCall(scene, entity, arguments, 1, "Stop");
			if (call.IsError())
				return Error(call.GetError());
			bool clear = false;
			if (IsGiven(arguments, 0))
			{
				Result<bool> given = arguments[0].ToBool();
				if (given.IsError())
					return Error("ParticleSystem.Stop: Clear: {}", given.GetError());
				clear = *given;
			}
			return ToResult(call->System->Stop(call->Emitter, clear));
		}

		Result<Value> InvokeRestart(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<ParticleCall> call = PrepareCall(scene, entity, arguments, 0, "Restart");
			if (call.IsError())
				return Error(call.GetError());
			return ToResult(call->System->Restart(call->Emitter));
		}

		Result<Value> InvokeClear(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<ParticleCall> call = PrepareCall(scene, entity, arguments, 0, "Clear");
			if (call.IsError())
				return Error(call.GetError());
			return ToResult(call->System->Clear(call->Emitter));
		}

		Result<Value> InvokeEmit(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<ParticleCall> call = PrepareCall(scene, entity, arguments, 1, "Emit");
			if (call.IsError())
				return Error(call.GetError());
			if (!IsGiven(arguments, 0))
				return Error("ParticleSystem.Emit: Count is required");
			Result<int64_t> count = arguments[0].ToInt();
			if (count.IsError())
				return Error("ParticleSystem.Emit: Count: {}", count.GetError());
			const uint32_t maximum = call->Emitter.GetComponent<ParticleSystemComponent>().MaxParticles;
			if (*count < 0 || *count > static_cast<int64_t>(maximum))
				return Error("ParticleSystem.Emit: Count must be between 0 and MaxParticles ({}), got {}", maximum, *count);
			Result<uint32_t> emitted = call->System->Emit(call->Emitter, static_cast<uint32_t>(*count));
			if (emitted.IsError())
				return Error(emitted.GetError());
			return Value::Int(*emitted);
		}

		Result<Value> InvokeSimulate(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<ParticleCall> call = PrepareCall(scene, entity, arguments, 1, "Simulate");
			if (call.IsError())
				return Error(call.GetError());
			if (!IsGiven(arguments, 0))
				return Error("ParticleSystem.Simulate: Seconds is required");
			Result<double> seconds = arguments[0].ToFloat();
			if (seconds.IsError())
				return Error("ParticleSystem.Simulate: Seconds: {}", seconds.GetError());
			if (!std::isfinite(*seconds) || *seconds < 0.0 || *seconds > Large)
				return Error("ParticleSystem.Simulate: Seconds must be between 0 and {}, got {}", Large, *seconds);
			return ToResult(call->System->Simulate(call->Emitter, static_cast<float>(*seconds)));
		}

		template<bool (ParticleSimulation::*Query)() const>
		Result<Value> InvokeQuery(Scene& scene, entt::entity entity, std::span<const Value> arguments, std::string_view method)
		{
			Result<ParticleCall> call = PrepareCall(scene, entity, arguments, 0, method);
			if (call.IsError())
				return Error(call.GetError());
			return Value::Bool((ParticleSceneSystem::EnsureSimulation(call->Emitter).*Query)());
		}

		Result<Value> InvokeIsPlaying(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			return InvokeQuery<&ParticleSimulation::IsPlaying>(scene, entity, arguments, "IsPlaying");
		}

		Result<Value> InvokeIsPaused(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			return InvokeQuery<&ParticleSimulation::IsPaused>(scene, entity, arguments, "IsPaused");
		}

		Result<Value> InvokeIsEmitting(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			return InvokeQuery<&ParticleSimulation::IsEmitting>(scene, entity, arguments, "IsEmitting");
		}

		Result<Value> InvokeIsAlive(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			return InvokeQuery<&ParticleSimulation::IsAlive>(scene, entity, arguments, "IsAlive");
		}

		MethodInfo MakeMethod(std::string name, std::string description, std::vector<MethodParameter> parameters, ValueType returnType,
			std::function<Result<Value>(Scene&, entt::entity, std::span<const Value>)> invoke)
		{
			MethodInfo method;
			method.Name = std::move(name);
			method.Description = std::move(description);
			method.Parameters = std::move(parameters);
			method.ReturnType = returnType;
			method.Invoke = std::move(invoke);
			return method;
		}

		void AddParticleMethods(ComponentInfo& info)
		{
			info.Methods.push_back(MakeMethod("Play", "Starts the system (from the beginning when stopped) or resumes it when paused.", {}, ValueType::None, InvokePlay));
			info.Methods.push_back(MakeMethod("Pause", "Freezes the system and its particles until Play.", {}, ValueType::None, InvokePause));
			info.Methods.push_back(MakeMethod("Stop", "Stops emitting; live particles finish their lives unless Clear is true.", { { "Clear", ValueType::Bool } }, ValueType::None, InvokeStop));
			info.Methods.push_back(MakeMethod("Restart", "Stops, clears, restarts the random stream from the seed and plays: the same seed replays the same effect.", {}, ValueType::None, InvokeRestart));
			info.Methods.push_back(MakeMethod("Clear", "Removes every live particle.", {}, ValueType::None, InvokeClear));
			info.Methods.push_back(MakeMethod("Emit", "Emits Count particles now from the shape (0 to MaxParticles), whatever the playback state; returns how many were added (fewer when the system is full).", { { "Count", ValueType::Int } }, ValueType::Int, InvokeEmit));
			info.Methods.push_back(MakeMethod("Simulate",
				"Fast-forwards the system by Seconds (also while paused, after a pending prewarm). Only the last two lifetimes are simulated, in 1/30 s steps, coarser for very large MaxParticles; a finish on the way runs the stop action at the next frame.",
				{ { "Seconds", ValueType::Float } }, ValueType::None, InvokeSimulate));
			info.Methods.push_back(MakeMethod("IsPlaying", "Whether the system plays (a finished non-looping cycle plays until its last particle is gone).", {}, ValueType::Bool, InvokeIsPlaying));
			info.Methods.push_back(MakeMethod("IsPaused", "Whether the system is paused.", {}, ValueType::Bool, InvokeIsPaused));
			info.Methods.push_back(MakeMethod("IsEmitting", "Whether the system emits now (playing, not paused, in its cycle).", {}, ValueType::Bool, InvokeIsEmitting));
			info.Methods.push_back(MakeMethod("IsAlive", "Whether the system plays or still has particles.", {}, ValueType::Bool, InvokeIsAlive));
		}

	}

	void RegisterParticleComponents()
	{
		using C = ParticleSystemComponent;
		ComponentBuilder<C> builder("ParticleSystem", "Effects", "Emits, simulates and draws particles (fire, smoke, sparks, magic).");
		builder.DisplayName("Particle System");

		builder.Field("Duration", &C::Duration).Range(ParticleSystemComponent::MinDuration, Large).Tooltip("Seconds of one cycle");
		builder.Field("Looping", &C::Looping).Tooltip("Restart the cycle at its end");
		builder.Field("Prewarm", &C::Prewarm).Tooltip("A looping system starts as if one cycle had already run");
		builder.Field("StartDelay", &C::StartDelay).RandomRange().Range(0.0, Large).Tooltip("Seconds before emission starts after Play");
		builder.Field("StartLifetime", &C::StartLifetime).RandomRange().Range(0.0, Large).Tooltip("Seconds a particle lives");
		builder.Field("StartSpeed", &C::StartSpeed).RandomRange().Range(-Large, Large).Tooltip("Units per second along the shape's direction");
		builder.Field("StartSize", &C::StartSize).RandomRange().Range(0.0, Large).Tooltip("Width of a particle in world units");
		builder.Field("StartRotation", &C::StartRotation).RandomRange().Range(-Large, Large).Tooltip("Degrees about the view axis");
		builder.Field("StartColor", &C::StartColor).Color().Tooltip("Tint at birth");
		builder.Field("RandomStartColor", &C::RandomStartColor).Tooltip("Each particle starts with a random mix of Start Color and Start Color 2");
		builder.Field("StartColor2", &C::StartColor2).Color().DisplayName("Start Color 2").Tooltip("The second colour of Random Start Color");
		builder.Field("GravityModifier", &C::GravityModifier).Range(-100.0, 100.0).Tooltip("Multiplies the scene's gravity");
		builder.Field("SimulationSpace", &C::SimulationSpace).Enum({ "Local", "World" }).Tooltip("Local: particles move with the entity. World: they stay where they were emitted");
		builder.Field("SimulationSpeed", &C::SimulationSpeed).Range(0.0, 100.0).Tooltip("Multiplies the time step");
		builder.Field("UpdateMode", &C::UpdateMode).Enum({ "Normal", "UnscaledTime" }).Tooltip("UnscaledTime keeps simulating while the time scale is 0");
		builder.Field("PlayOnAwake", &C::PlayOnAwake).Tooltip("Start when the scene starts or the entity appears");
		builder.Field("MaxParticles", &C::MaxParticles).Range(1.0, ParticleSystemComponent::MaxParticlesLimit).Tooltip("Live particles at most; emission beyond it is dropped");
		builder.Field("Seed", &C::Seed).Tooltip("Random seed; 0 derives one from the entity's ID. The same seed, calls and frame times replay the same particles");
		builder.Field("StopAction", &C::StopAction).Enum({ "None", "Disable", "Destroy" }).Tooltip("What happens to the entity once the system stopped and its last particle died (play mode)");
		builder.Field("ParticleCount", &C::ParticleCount).RuntimeOnly().ReadOnly().Tooltip("Live particles");

		builder.Field("RateOverTime", &C::RateOverTime).Range(0.0, 1000000.0).Group("Emission").Tooltip("Particles per second");
		builder.Field("RateOverDistance", &C::RateOverDistance).Range(0.0, 1000000.0).Group("Emission").Tooltip("Particles per unit the entity moves");
		{
			FieldBuilder bursts = builder.Property("Bursts", ValueType::Array, GetBursts, SetBursts);
			bursts.Group("Emission").Tooltip("Count particles at Time seconds into the cycle, then every Interval seconds, Cycles times in total (0 = until the cycle ends), each with Probability");
			bursts.Element("Time", ValueType::Float).Range(0.0, Large).Tooltip("Seconds into the cycle");
			bursts.Element("Count", ValueType::Int).Range(0.0, ParticleSystemComponent::MaxBurstCount).Tooltip("Particles per firing");
			bursts.Element("Cycles", ValueType::Int).Range(0.0, 1000000.0).Tooltip("Firings in total; 0 = until the cycle ends");
			bursts.Element("Interval", ValueType::Float).Range(ParticleSystemComponent::MinBurstInterval, Large).Tooltip("Seconds between firings");
			bursts.Element("Probability", ValueType::Float).Range(0.0, 1.0).Tooltip("Chance of each firing");
		}

		builder.Field("Shape", &C::Shape).Enum({ "Point", "Sphere", "Hemisphere", "Cone", "Box", "Circle" }).Group("Shape").Tooltip("Where particles are born; the axis is the entity's +Y");
		builder.Field("ShapeEmitFrom", &C::ShapeEmitFrom).Enum({ "Volume", "Surface" }).Group("Shape").DisplayName("Emit From").Tooltip("Surface: the sphere's skin, the box's faces, the rim of a cone's base or circle");
		builder.Field("ShapeRadius", &C::ShapeRadius).Range(0.0, Large).Group("Shape").DisplayName("Radius");
		builder.Field("ShapeAngle", &C::ShapeAngle).Range(0.0, 90.0).Group("Shape").DisplayName("Angle").Tooltip("Cone half angle in degrees");
		builder.Field("ShapeArc", &C::ShapeArc).Range(0.0, 360.0).Group("Shape").DisplayName("Arc").Tooltip("Degrees around the axis that emit");
		builder.Field("ShapeBoxSize", &C::ShapeBoxSize).Range(0.0, Large).Group("Shape").DisplayName("Box Size");
		builder.Field("ShapeRandomizeDirection", &C::ShapeRandomizeDirection).Range(0.0, 1.0).Group("Shape").DisplayName("Randomize Direction").Tooltip("0: the shape's direction; 1: a random direction");

		constexpr const char* Velocity = "Velocity over Lifetime";
		builder.Field("VelocityOverLifetimeEnabled", &C::VelocityOverLifetimeEnabled).Group(Velocity).GroupToggle().DisplayName("Enabled").Tooltip("Turns the Velocity over Lifetime module on");
		builder.Field("VelocityOverLifetimeLinear", &C::VelocityOverLifetimeLinear).Range(-Large, Large).Group(Velocity).DisplayName("Linear").Tooltip("Units per second added to every particle's motion");
		builder.Field("VelocityOverLifetimeSpace", &C::VelocityOverLifetimeSpace).Enum({ "Local", "World" }).Group(Velocity).DisplayName("Space").Tooltip("The space of Linear");
		builder.Field("VelocityOverLifetimeDrag", &C::VelocityOverLifetimeDrag).Range(0.0, 1000.0).Group(Velocity).DisplayName("Drag").Tooltip("Velocity loses this fraction per second (exponentially)");

		constexpr const char* ColorGroup = "Color over Lifetime";
		builder.Field("ColorOverLifetimeEnabled", &C::ColorOverLifetimeEnabled).Group(ColorGroup).GroupToggle().DisplayName("Enabled").Tooltip("Turns the Color over Lifetime module on");
		builder.Field("ColorOverLifetime", &C::ColorOverLifetime).Group(ColorGroup).DisplayName("Color").Tooltip("Multiplies the start colour over a particle's life");

		constexpr const char* SizeGroup = "Size over Lifetime";
		builder.Field("SizeOverLifetimeEnabled", &C::SizeOverLifetimeEnabled).Group(SizeGroup).GroupToggle().DisplayName("Enabled").Tooltip("Turns the Size over Lifetime module on");
		builder.Field("SizeOverLifetime", &C::SizeOverLifetime).Group(SizeGroup).DisplayName("Size").Tooltip("Multiplies the start size over a particle's life");

		constexpr const char* RotationGroup = "Rotation over Lifetime";
		builder.Field("RotationOverLifetimeEnabled", &C::RotationOverLifetimeEnabled).Group(RotationGroup).GroupToggle().DisplayName("Enabled").Tooltip("Turns the Rotation over Lifetime module on");
		builder.Field("RotationOverLifetime", &C::RotationOverLifetime).RandomRange().Range(-Large, Large).Group(RotationGroup).DisplayName("Angular Velocity").Tooltip("Degrees per second");

		builder.Field("NoiseEnabled", &C::NoiseEnabled).Group("Noise").GroupToggle().DisplayName("Enabled").Tooltip("Turns the Noise module on");
		builder.Field("NoiseStrength", &C::NoiseStrength).Range(0.0, 10000.0).Group("Noise").DisplayName("Strength").Tooltip("Units per second of turbulent motion");
		builder.Field("NoiseFrequency", &C::NoiseFrequency).Range(0.0001, 1000.0).Group("Noise").DisplayName("Frequency").Tooltip("Features per unit");
		builder.Field("NoiseScrollSpeed", &C::NoiseScrollSpeed).Range(-1000.0, 1000.0).Group("Noise").DisplayName("Scroll Speed").Tooltip("How fast the noise changes over time");

		constexpr const char* Sheet = "Texture Sheet Animation";
		builder.Field("TextureSheetEnabled", &C::TextureSheetEnabled).Group(Sheet).GroupToggle().DisplayName("Enabled").Tooltip("Turns the Texture Sheet Animation module on");
		builder.Field("TextureSheetStartFrame", &C::TextureSheetStartFrame).Range(0.0, 65535.0).Group(Sheet).DisplayName("Start Frame").Tooltip("The first frame (a sprite of the texture's grid)");
		builder.Field("TextureSheetFrameCount", &C::TextureSheetFrameCount).Range(0.0, 65535.0).Group(Sheet).DisplayName("Frame Count").Tooltip("Frames used; 0 = every frame from the start frame");
		builder.Field("TextureSheetTimeMode", &C::TextureSheetTimeMode).Enum({ "Lifetime", "FPS" }).Group(Sheet).DisplayName("Time Mode");
		builder.Field("TextureSheetCycles", &C::TextureSheetCycles).Range(0.0001, 10000.0).Group(Sheet).DisplayName("Cycles").Tooltip("Plays of the animation over a particle's life (Lifetime mode)");
		builder.Field("TextureSheetFPS", &C::TextureSheetFPS).Range(0.0, 1000.0).Group(Sheet).DisplayName("FPS").Tooltip("Frames per second (FPS mode)");
		builder.Field("TextureSheetRandomStartFrame", &C::TextureSheetRandomStartFrame).Group(Sheet).DisplayName("Random Start Frame");

		builder.Field("RenderMode", &C::RenderMode).Enum({ "Billboard", "StretchedBillboard", "HorizontalBillboard", "VerticalBillboard" }).Group("Renderer").Tooltip("Billboards face the camera; stretched ones follow the velocity; horizontal ones lie flat; vertical ones stay upright");
		builder.Field("Texture", &C::Texture).Asset(AssetType::Texture2D).Group("Renderer").Tooltip("The particle image (none: plain squares); grid sprites are the texture sheet's frames");
		builder.Field("BlendMode", &C::BlendMode).Enum({ "Alpha", "Additive" }).Group("Renderer");
		builder.Field("Intensity", &C::Intensity).Range(0.0, 1000.0).Group("Renderer").Tooltip("Multiplies the colour (above 1: HDR glow for bloom)");
		builder.Field("SortMode", &C::SortMode).Enum({ "ByDistance", "OldestInFront", "YoungestInFront" }).Group("Renderer").Tooltip("Draw order of alpha-blended particles (additive ones need none)");
		builder.Field("LengthScale", &C::LengthScale).Range(0.0, 1000.0).Group("Renderer").Tooltip("Stretched billboards: length = size x Length Scale + speed x Speed Scale");
		builder.Field("SpeedScale", &C::SpeedScale).Range(0.0, 1000.0).Group("Renderer").Tooltip("Stretched billboards: seconds of motion added to the length");

		ComponentInfo& info = builder.Register();
		AddParticleMethods(info);
	}

}
