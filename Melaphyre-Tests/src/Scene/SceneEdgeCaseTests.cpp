#include <doctest/doctest.h>

#include "Melaphyre/Core/InputState.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Math/Projection.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/SceneSerializer.h"

#include <nlohmann/json.hpp>

// Regression tests for scene edge cases found in review.

using namespace Melaphyre;

namespace {

	class CountingSystem : public ISceneSystem
	{
	public:
		explicit CountingSystem(std::vector<std::string>& log)
			: m_Log(log)
		{
		}

		void OnFixedUpdate(Timestep) override { m_Log.push_back("fixed"); }
		void OnEntityCreated(Entity entity) override { m_Log.push_back("created " + entity.GetName()); }
		void OnComponentAdded(Entity entity, const ComponentInfo& component) override { m_Log.push_back("added " + component.Name + " " + entity.GetName()); }
	private:
		std::vector<std::string>& m_Log;
	};

	struct ScopedCountingSystem
	{
		explicit ScopedCountingSystem(std::vector<std::string>& log)
		{
			SceneSystemRegistry::Register({ "Counting", 0, true, [&log](Scene&) { return CreateScope<CountingSystem>(log); } });
		}

		~ScopedCountingSystem() { SceneSystemRegistry::Unregister("Counting"); }
	};

}

TEST_SUITE("SceneEdgeCases")
{
	TEST_CASE("Relationship cannot be patched through remote control")
	{
		Scene scene;
		Entity entity = scene.CreateEntity("E");
		const ComponentInfo& relationship = *ComponentRegistry::Find("Relationship");
		const std::string self = std::to_string(static_cast<uint64_t>(entity.GetUUID()));
		CHECK(SceneSerializer::ApplyComponentJson(entity, relationship, nlohmann::json{ { "Children", nlohmann::json::array({ self }) } }).IsError());
		CHECK(SceneSerializer::ApplyComponentJson(entity, relationship, nlohmann::json{ { "Parent", self } }).IsError());
		CHECK(entity.GetChildren().empty());
	}

	TEST_CASE("Stepping advances exactly one fixed step whatever the time scale")
	{
		std::vector<std::string> log;
		ScopedCountingSystem system(log);
		Scene scene;
		scene.SetFixedTimestep(0.02f);
		scene.SetTimeScale(0.5f);
		scene.OnRuntimeStart();
		scene.SetPaused(true);
		scene.Step(1);
		scene.OnUpdateRuntime(1.0f);
		CHECK(std::count(log.begin(), log.end(), "fixed") == 1);
		CHECK(scene.GetTime() == doctest::Approx(0.02));

		scene.SetTimeScale(0.0f);
		scene.Step(1);
		scene.OnUpdateRuntime(1.0f);
		CHECK(std::count(log.begin(), log.end(), "fixed") == 2);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Entities destroyed while paused disappear without unpausing")
	{
		Scene scene;
		Entity entity = scene.CreateEntity("Doomed");
		scene.OnRuntimeStart();
		scene.SetPaused(true);
		scene.DestroyEntity(entity);
		scene.OnUpdateRuntime(0.016f);
		CHECK_FALSE(entity.IsValid());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Running systems hear about created and copied entities in hierarchy order")
	{
		std::vector<std::string> log;
		ScopedCountingSystem system(log);
		Scene scene;
		Entity parent = scene.CreateEntity("Parent");
		parent.AddComponent<LightComponent>();
		scene.CreateEntity("Child", parent);
		scene.OnRuntimeStart();

		scene.CreateEntity("Fresh");
		CHECK(log == std::vector<std::string>{ "created Fresh" });

		log.clear();
		scene.DuplicateEntity(parent);
		const std::vector<std::string> expected = { "created Parent", "added Light Parent", "created Child" };
		CHECK(log == expected);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Entity references in script properties survive saving and are remapped on instantiation")
	{
		Scene source;
		Entity root = source.CreateEntity("Root");
		Entity child = source.CreateEntity("Child", root);
		ScriptEntry script;
		script.Properties.Set("target", Value::Entity(child.GetUUID()));
		root.AddComponent<ScriptComponent>().Scripts.push_back(script);

		Ref<Prefab> prefab = Prefab::CreateFromEntity(root);
		Result<Ref<Prefab>> loaded = SceneSerializer::DeserializePrefab(SceneSerializer::SerializePrefab(*prefab));
		REQUIRE(loaded.IsOk());

		Scene scene;
		Entity instance = scene.Instantiate(**loaded);
		REQUIRE(instance);
		REQUIRE(instance.GetChildren().size() == 1);
		const Value* target = instance.GetComponent<ScriptComponent>().Scripts[0].Properties.Find("target");
		REQUIRE(target);
		REQUIRE(target->GetType() == ValueType::Entity);
		CHECK(target->GetEntity() == instance.GetChildren()[0].GetUUID());
	}

	TEST_CASE("Rotation edits made directly to the quaternion are never hidden by the Euler hint")
	{
		TransformComponent transform;
		transform.SetRotationEuler({ 0.0f, 10.0f, 0.0f });
		transform.Rotation = Math::EulerDegreesToQuat({ 0.0f, 10.05f, 0.0f });
		CHECK(transform.GetRotationEuler().y == doctest::Approx(10.05f).epsilon(1e-4));
	}

	TEST_CASE("Projection helpers repair invalid camera values instead of producing NaN")
	{
		const glm::mat4 perspective = Projection::PerspectiveReversedZ(glm::radians(60.0f), 0.0f, 5.0f, 1.0f);
		CHECK(Math::IsFinite(perspective));
		const glm::mat4 orthographic = Projection::OrthographicReversedZ(1, 1, 0, 0, 2, 2);
		CHECK(Math::IsFinite(orthographic));
	}

	TEST_CASE("Injected gamepads start at rest with released triggers")
	{
		InputState input;
		input.InjectGamepadButton(0, GamepadButton::A, true);
		input.BeginFrame();
		CHECK(input.GetGamepadAxis(0, GamepadAxis::LeftTrigger) == -1.0f);
		CHECK(input.GetGamepadAxis(0, GamepadAxis::RightTrigger) == -1.0f);
		CHECK(input.GetGamepadAxis(0, GamepadAxis::LeftX) == 0.0f);
		input.EndFrame();
	}
}
