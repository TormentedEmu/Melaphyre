#include <doctest/doctest.h>

#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Particles/ParticleSceneSystem.h"
#include "Melaphyre/Particles/ParticleSimulation.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <cmath>
#include <string>
#include <vector>

using namespace Melaphyre;

// The Particles scene system in running scenes and the ParticleSystem methods (Docs/Design/Particles.md
// §5.2, §8). Frames are 1/64 s so emission counts are exact.

namespace {

	constexpr float Frame = 1.0f / 64.0f;

	struct World
	{
		Ref<Scene> Level = CreateRef<Scene>("Particles");
		Entity Emitter;

		explicit World(bool playOnAwake = true)
		{
			Emitter = Level->CreateEntity("Emitter");
			ParticleSystemComponent& particles = Emitter.AddComponent<ParticleSystemComponent>();
			particles.RateOverTime = 8.0f;
			particles.StartLifetime = glm::vec2(100.0f);
			particles.StartSpeed = glm::vec2(1.0f);
			particles.PlayOnAwake = playOnAwake;
			particles.Seed = 5;
		}

		ParticleSystemComponent& Particles() { return Emitter.GetComponent<ParticleSystemComponent>(); }

		void Run(float seconds)
		{
			const int frames = static_cast<int>(seconds / Frame + 0.5f);
			for (int i = 0; i < frames; i++)
				Level->OnUpdateRuntime(Timestep(Frame));
		}

		Result<Value> Call(std::string_view method, std::vector<Value> arguments = {})
		{
			const MethodInfo* info = ComponentRegistry::Find("ParticleSystem")->FindMethod(method);
			REQUIRE_MESSAGE(info, std::string(method));
			return info->Invoke(*Level, Emitter.GetHandle(), arguments);
		}
	};

}

TEST_SUITE("Particles")
{
	TEST_CASE("ParticleSceneSystem: systems play on awake in a running scene and report their count")
	{
		World world;
		CHECK(ParticleSceneSystem::FindSimulation(world.Emitter) == nullptr);
		world.Level->OnRuntimeStart();
		REQUIRE(ParticleSceneSystem::FindSimulation(world.Emitter) != nullptr);
		world.Run(1.0f);
		CHECK(world.Particles().ParticleCount == 8);
		CHECK(world.Call("IsPlaying")->GetBool());
		CHECK(world.Call("IsEmitting")->GetBool());
		CHECK(world.Call("IsAlive")->GetBool());
		CHECK_FALSE(world.Call("IsPaused")->GetBool());
		world.Level->OnRuntimeStop();
		CHECK(ParticleSceneSystem::FindSimulation(world.Emitter) == nullptr);
		CHECK(world.Particles().ParticleCount == 0);
	}

	TEST_CASE("ParticleSceneSystem: methods play, pause, stop, restart, clear, emit and simulate")
	{
		World world(false);
		const Result<Value> notPlaying = world.Call("Play");
		REQUIRE(notPlaying.IsError());
		CHECK(notPlaying.GetError().find("is not playing") != std::string::npos);

		world.Level->OnRuntimeStart();
		world.Run(0.5f);
		CHECK(world.Particles().ParticleCount == 0);
		CHECK_FALSE(world.Call("IsPlaying")->GetBool());

		REQUIRE(world.Call("Play").IsOk());
		world.Run(0.5f);
		CHECK(world.Particles().ParticleCount == 4);
		REQUIRE(world.Call("Pause").IsOk());
		CHECK(world.Call("IsPaused")->GetBool());
		world.Run(0.5f);
		CHECK(world.Particles().ParticleCount == 4);
		REQUIRE(world.Call("Play").IsOk());
		world.Run(0.5f);
		CHECK(world.Particles().ParticleCount == 8);

		// Emit writes the count at once; it refuses counts outside 0..MaxParticles.
		CHECK(world.Call("Emit", { Value::Int(5) })->GetInt() == 5);
		CHECK(world.Particles().ParticleCount == 13);
		CHECK(world.Call("Emit", { Value::Int(-1) }).IsError());
		CHECK(world.Call("Emit", { Value::Int(5000) }).IsError());
		CHECK(world.Call("Emit", {}).IsError());

		REQUIRE(world.Call("Stop", { Value() }).IsOk());
		CHECK_FALSE(world.Call("IsPlaying")->GetBool());
		CHECK(world.Call("IsAlive")->GetBool());
		CHECK(world.Particles().ParticleCount == 13);
		REQUIRE(world.Call("Stop", { Value::Bool(true) }).IsOk());
		CHECK(world.Particles().ParticleCount == 0);

		REQUIRE(world.Call("Restart").IsOk());
		REQUIRE(world.Call("Simulate", { Value::Float(1.0) }).IsOk());
		CHECK(world.Particles().ParticleCount >= 7);
		CHECK(world.Call("Simulate", { Value::Float(-1.0) }).IsError());
		CHECK(world.Call("Simulate", {}).IsError());
		REQUIRE(world.Call("Clear").IsOk());
		CHECK(world.Particles().ParticleCount == 0);
		CHECK(world.Call("Play", { Value::Int(1) }).IsError());

		Entity plain = world.Level->CreateEntity("Plain");
		const Result<Value> missing = ComponentRegistry::Find("ParticleSystem")->FindMethod("Play")->Invoke(*world.Level, plain.GetHandle(), {});
		REQUIRE(missing.IsError());
		CHECK(missing.GetError().find("has no ParticleSystem") != std::string::npos);
	}

	TEST_CASE("ParticleSceneSystem: deactivation stops and clears, reactivation replays on awake")
	{
		World world;
		world.Level->OnRuntimeStart();
		world.Run(0.5f);
		REQUIRE(world.Particles().ParticleCount == 4);
		world.Level->SetEntityActive(world.Emitter, false);
		CHECK(world.Particles().ParticleCount == 0);
		CHECK_FALSE(world.Call("IsPlaying")->GetBool());
		world.Run(0.5f);
		CHECK(world.Particles().ParticleCount == 0);
		world.Level->SetEntityActive(world.Emitter, true);
		CHECK(world.Call("IsPlaying")->GetBool());
		world.Run(0.5f);
		CHECK(world.Particles().ParticleCount == 4);
	}

	TEST_CASE("ParticleSceneSystem: stop actions disable or destroy the entity once the effect is over")
	{
		for (const ParticleStopAction action : { ParticleStopAction::Disable, ParticleStopAction::Destroy })
		{
			World world;
			ParticleSystemComponent& particles = world.Particles();
			particles.Looping = false;
			particles.Duration = 0.25f;
			particles.RateOverTime = 0.0f;
			particles.Bursts = { { 0.0f, 5, 1, 0.01f, 1.0f } };
			particles.StartLifetime = glm::vec2(0.5f);
			particles.StopAction = action;
			const UUID id = world.Emitter.GetUUID();
			world.Level->OnRuntimeStart();
			world.Run(0.25f);
			CHECK(world.Particles().ParticleCount == 5);
			world.Run(0.5f);
			Entity emitter = world.Level->GetEntityByUUID(id);
			if (action == ParticleStopAction::Destroy)
			{
				CHECK_FALSE(emitter);
			}
			else
			{
				REQUIRE(emitter);
				CHECK_FALSE(emitter.IsActive());
			}
		}
	}

	TEST_CASE("ParticleSceneSystem: a one-shot fast-forwarded past its end still runs its stop action")
	{
		// Simulate used to take the finish for itself, so the stop action never came and the effect leaked.
		World world;
		ParticleSystemComponent& particles = world.Particles();
		particles.Looping = false;
		particles.Duration = 2.0f;
		particles.StartLifetime = glm::vec2(0.5f);
		particles.StopAction = ParticleStopAction::Destroy;
		const UUID id = world.Emitter.GetUUID();
		world.Level->OnRuntimeStart();
		world.Run(Frame);
		REQUIRE(world.Call("Simulate", { Value::Float(10.0) }).IsOk());
		CHECK_FALSE(world.Call("IsAlive")->GetBool());
		CHECK(world.Level->GetEntityByUUID(id)); // the stop action runs with the next frame
		world.Run(Frame);
		CHECK_FALSE(world.Level->GetEntityByUUID(id));
	}

	TEST_CASE("ParticleSceneSystem: time scale, unscaled time and simulation speed")
	{
		World scaled;
		scaled.Level->OnRuntimeStart();
		scaled.Level->SetTimeScale(0.0f);
		scaled.Run(1.0f);
		CHECK(scaled.Particles().ParticleCount == 0);

		World unscaled;
		unscaled.Particles().UpdateMode = ParticleUpdateMode::UnscaledTime;
		unscaled.Particles().SimulationSpeed = 2.0f;
		unscaled.Level->OnRuntimeStart();
		unscaled.Level->SetTimeScale(0.0f);
		unscaled.Run(1.0f);
		CHECK(unscaled.Particles().ParticleCount == 16);
	}

	TEST_CASE("ParticleSceneSystem: a changed Seed restarts the stream; equal seeds give equal particles")
	{
		auto positions = [](World& world) {
			const ParticleSimulation* simulation = ParticleSceneSystem::FindSimulation(world.Emitter);
			REQUIRE(simulation);
			return std::vector<glm::vec3>(simulation->GetPositions().begin(), simulation->GetPositions().end());
		};
		World first;
		World second;
		first.Level->OnRuntimeStart();
		second.Level->OnRuntimeStart();
		first.Run(1.0f);
		second.Run(1.0f);
		CHECK(positions(first) == positions(second));

		const ComponentInfo& info = *ComponentRegistry::Find("ParticleSystem");
		REQUIRE(second.Level->SetComponentField(second.Emitter, info, *info.FindField("Seed"), Value::Int(6)).IsOk());
		REQUIRE(first.Call("Clear").IsOk());
		REQUIRE(second.Call("Clear").IsOk());
		first.Run(1.0f);
		second.Run(1.0f);
		CHECK(positions(first) != positions(second));
		CHECK(ParticleSceneSystem::GetEffectiveSeed(UUID(1), 9) == 9);
		CHECK(ParticleSceneSystem::GetEffectiveSeed(UUID(1), 0) != ParticleSceneSystem::GetEffectiveSeed(UUID(2), 0));
	}

	TEST_CASE("ParticleSceneSystem: components added at run time start, removed ones and destroyed entities go")
	{
		World world;
		world.Level->OnRuntimeStart();
		Entity spawned = world.Level->CreateEntity("Spawned");
		spawned.AddComponent<ParticleSystemComponent>().RateOverTime = 8.0f;
		REQUIRE(ParticleSceneSystem::FindSimulation(spawned) != nullptr);
		world.Run(0.5f);
		CHECK(spawned.GetComponent<ParticleSystemComponent>().ParticleCount == 4);

		REQUIRE(world.Level->RemoveComponent(spawned, *ComponentRegistry::Find("ParticleSystem")).IsOk());
		CHECK_FALSE(spawned.HasComponent<ParticleSystemState>());
		const UUID emitter = world.Emitter.GetUUID();
		world.Level->DestroyEntity(world.Emitter);
		world.Run(0.25f);
		CHECK_FALSE(world.Level->GetEntityByUUID(emitter));
	}

	TEST_CASE("ParticleSceneSystem: particles fall with the running physics scene's gravity")
	{
		World world;
		ParticleSystemComponent& particles = world.Particles();
		particles.RateOverTime = 0.0f;
		particles.StartSpeed = glm::vec2(0.0f);
		particles.GravityModifier = 1.0f;
		particles.Shape = ParticleShape::Point;
		particles.SimulationSpace = ParticleSimulationSpace::World;
		world.Level->OnRuntimeStart();
		PhysicsScene* physics = world.Level->GetSystem<PhysicsScene>();
		REQUIRE(physics);
		physics->SetGravity(glm::vec3(4.0f, 0.0f, 0.0f));
		CHECK(ParticleSceneSystem::GetGravity(*world.Level) == glm::vec3(4.0f, 0.0f, 0.0f));
		REQUIRE(world.Call("Emit", { Value::Int(1) }).IsOk());
		world.Run(0.5f);
		const ParticleSimulation* simulation = ParticleSceneSystem::FindSimulation(world.Emitter);
		REQUIRE(simulation);
		REQUIRE(simulation->GetCount() == 1);
		CHECK(simulation->GetPositions()[0].x > 0.4f);
		CHECK(simulation->GetPositions()[0].y == 0.0f);

		// Without a physics scene (an edit scene): the default or the project's gravity.
		Scene edit("Edit");
		CHECK(std::isfinite(ParticleSceneSystem::GetGravity(edit).y));
	}
}
