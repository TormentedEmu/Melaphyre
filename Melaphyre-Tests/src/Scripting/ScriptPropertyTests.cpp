#include <doctest/doctest.h>

#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Scripting/ScriptDefinitionCache.h"
#include "Melaphyre/Scripting/ScriptPropertySchema.h"

#include <tuple>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	// Evaluates a script through the edit-mode definition cache and returns its class info.
	const ScriptClassInfo& Define(ScriptingFixture& fixture, std::string_view name, std::string_view source)
	{
		const AssetHandle handle = fixture.AddScript(name, source);
		const ScriptClassInfo* info = ScriptEngine::GetDefinitions().GetClass(handle);
		REQUIRE(info);
		return *info;
	}

	std::string LoadError(ScriptingFixture& fixture, std::string_view source)
	{
		const ScriptClassInfo& info = Define(fixture, "Invalid", source);
		REQUIRE(info.LoadError.has_value());
		return info.LoadError->ToString();
	}

	ScriptPropertyInfo Property(ValueType type)
	{
		ScriptPropertyInfo property;
		property.Name = "value";
		property.Type = type;
		return property;
	}

}

TEST_SUITE("Scripting")
{
	TEST_CASE("Scripting: Properties declare a typed, ordered schema")
	{
		ScriptingFixture fixture;
		const ScriptClassInfo& info = Define(fixture, "Player", R"(
			local Player = {}
			Player.Properties = {
				speed = 5,
				jumpImpulse = { default = 6.5, min = 0, max = 20, step = 0.5, tooltip = "Upward impulse" },
				lives = { type = "Int", default = 3, min = 0, max = 9, order = -1 },
				target = { type = "Entity" },
				tint = Color(1, 0.5, 0, 1),
				glow = { type = "Color3", default = Color(1, 1, 1) },
				state = { type = "Enum", values = { "Idle", "Patrol" }, default = "Patrol" },
				waypoints = { type = "Array", elementType = "Vec3" },
				bullet = { type = "Prefab" },
				texture = { type = "Asset", assetType = "Texture2D" },
				label = { default = "Hero", displayName = "Display Name", category = "UI", hidden = true, readOnly = true },
			}
			function Player:OnUpdate(dt) end
			function Player:OnStart() end
			return Player)");
		REQUIRE_FALSE(info.LoadError.has_value());
		CHECK(info.ClassName == "Player");
		CHECK(info.Methods == std::vector<std::string>{ "OnStart", "OnUpdate" });

		const auto& properties = info.Schema.Properties;
		REQUIRE(properties.size() == 11);
		// Explicit order first, then alphabetical.
		CHECK(properties[0].Name == "lives");
		std::vector<std::string> rest;
		for (size_t i = 1; i < properties.size(); i++)
			rest.push_back(properties[i].Name);
		CHECK(rest == std::vector<std::string>{ "bullet", "glow", "jumpImpulse", "label", "speed", "state", "target", "texture", "tint", "waypoints" });

		const ScriptPropertyInfo* speed = info.Schema.Find("speed");
		REQUIRE(speed);
		CHECK(speed->Type == ValueType::Float);
		CHECK(speed->Default == Value::Float(5.0));
		CHECK(speed->DisplayName == "Speed");

		const ScriptPropertyInfo* jump = info.Schema.Find("jumpImpulse");
		CHECK(jump->DisplayName == "Jump Impulse");
		CHECK(jump->Min == 0.0);
		CHECK(jump->Max == 20.0);
		CHECK(jump->Step == 0.5);
		CHECK(jump->Tooltip == "Upward impulse");

		CHECK(info.Schema.Find("lives")->Type == ValueType::Int);
		CHECK(info.Schema.Find("lives")->Default == Value::Int(3));
		CHECK(info.Schema.Find("target")->Type == ValueType::Entity);
		CHECK(info.Schema.Find("tint")->Type == ValueType::Color4);
		CHECK(info.Schema.Find("glow")->Type == ValueType::Color3);
		CHECK(info.Schema.Find("state")->Default == Value::Enum(1));
		CHECK(info.Schema.Find("state")->EnumNames == std::vector<std::string>{ "Idle", "Patrol" });
		CHECK(info.Schema.Find("waypoints")->ElementType == ValueType::Vec3);
		CHECK(info.Schema.Find("bullet")->AssetFilter == AssetType::Prefab);
		CHECK(info.Schema.Find("texture")->AssetFilter == AssetType::Texture2D);
		const ScriptPropertyInfo* label = info.Schema.Find("label");
		CHECK(label->DisplayName == "Display Name");
		CHECK(label->Category == "UI");
		CHECK(label->Hidden);
		CHECK(label->ReadOnly);

		// The inspector draws properties with the generic field drawers.
		const FieldInfo field = jump->ToFieldInfo();
		CHECK(field.Name == "jumpImpulse");
		CHECK(field.Max == 20.0);
		CHECK(label->ToFieldInfo().HasFlag(FieldFlags::Hidden));
		CHECK(label->ToFieldInfo().HasFlag(FieldFlags::ReadOnly));
	}

	TEST_CASE("Scripting: definitions tell behaviours from modules")
	{
		ScriptingFixture fixture;
		const ScriptClassInfo& behaviour = Define(fixture, "Spinner", "local S = {}\nfunction S:OnUpdate(dt) end\nreturn S");
		CHECK(behaviour.Kind == ScriptKind::Behaviour);
		CHECK(behaviour.ReturnedType == "table");
		CHECK_FALSE(behaviour.LoadError.has_value());
		CHECK(Define(fixture, "Tuned", "return { Properties = { speed = 2 } }").Kind == ScriptKind::Behaviour);

		// A table of functions is a module (attaching it would make a behaviour that does nothing).
		const ScriptClassInfo& utilities = Define(fixture, "Utils", "local U = {}\nfunction U.Add(a, b) return a + b end\nreturn U");
		CHECK(utilities.Kind == ScriptKind::Module);
		CHECK(utilities.ReturnedType == "table");
		CHECK_FALSE(utilities.LoadError.has_value());
		CHECK_FALSE(utilities.IsValueModule());

		// Modules that return a function or another value load for require; they are no behaviours.
		for (const auto& [name, source, type] : { std::tuple{ "Lerp", "return function(a, b, t) return a + (b - a) * t end", "function" }, std::tuple{ "Answer", "return 42", "number" },
				 std::tuple{ "Nothing", "local unused = 1", "nil" } })
		{
			INFO(name);
			const ScriptClassInfo& module = Define(fixture, name, source);
			CHECK(module.Kind == ScriptKind::Module);
			CHECK(module.ReturnedType == type);
			CHECK(module.IsValueModule());
			REQUIRE(module.LoadError.has_value());
			CHECK(module.LoadError->Message.find("modules for require") != std::string::npos);
		}

		// An error at the top level is neither: the script does not load.
		const ScriptClassInfo& broken = Define(fixture, "Broken", "error('boom')");
		CHECK(broken.LoadError.has_value());
		CHECK(broken.ReturnedType.empty());
		CHECK_FALSE(broken.IsValueModule());

		// Changing a module that returns a function logs no error; one that returns nothing warns.
		ScriptLogCapture log;
		const AssetHandle lerp = fixture.AddScript("Mix", "return function(a, b, t) return a end");
		REQUIRE(ScriptEngine::GetDefinitions().GetClass(lerp));
		fixture.GetAssets().SetScript(lerp, "Assets/Scripts/Mix.lua", "return function(a, b, t) return b end");
		CHECK(log.Count("must return a behaviour table") == 0);
		fixture.GetAssets().SetScript(lerp, "Assets/Scripts/Mix.lua", "local Mix = {}");
		CHECK(log.Contains({ "Mix.lua returns nothing" }));
	}

	TEST_CASE("Scripting: invalid Properties and classes fail with clear messages")
	{
		ScriptingFixture fixture;
		CHECK(LoadError(fixture, "return 5").find("must return a behaviour table (got number)") != std::string::npos);
		CHECK(LoadError(fixture, "return nil").find("must return a behaviour table (got nil)") != std::string::npos);
		CHECK(LoadError(fixture, "local B = {} B.OnUpdate = 5 return B").find("Invalid.OnUpdate must be a function (got number)") != std::string::npos);
		CHECK(LoadError(fixture, "local B = {} function B:StartCoroutine() end return B").find("engine method of behaviours") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = 5 }").find("Properties must be a table") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { lives = { type = 'Int', min = 5, max = 3 } } }").find("property 'lives': min (5) is greater than max (3)") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { lives = { type = 'Int', default = 12, max = 9 } } }").find("outside") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { x = { type = 'Banana' } } }").find("unknown type 'Banana'") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { x = {} } }").find("needs a type or a default") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { x = { type = 'Enum', values = { 'A' }, default = 'B' } } }").find("'B' is not one of A") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { x = { type = 'Enum' } } }").find("need values") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { x = { type = 'Array' } } }").find("need elementType") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { x = { type = 'Array', elementType = 'Array' } } }").find("arrays of Array are not supported") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { x = { type = 'Int', default = 'five' } } }").find("property 'x': default: expected integer") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { entity = 1 } }").find("reserved") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { OnUpdate = 1 } }").find("reserved") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { [1] = 2 } }").find("keys must be names") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { x = function() end } }").find("not a property") != std::string::npos);
		CHECK(LoadError(fixture, "return { Properties = { target = { type = 'Entity', default = 5 } } }").find("Entity properties have no default") != std::string::npos);
		// Syntax errors carry the line.
		const std::string syntax = LoadError(fixture, "local x = 1\nlocal = 2");
		CHECK(syntax.find("Assets/Scripts/Invalid.lua:2:") != std::string::npos);
		// Scene functions are unavailable while the file's top level runs.
		CHECK(LoadError(fixture, "Scene.CreateEntity('x') return {}").find("cannot be called while Assets/Scripts/Invalid.lua is being loaded") != std::string::npos);
		// Endless top levels hit the definition budget.
		CHECK(LoadError(fixture, "while true do end return {}").find("instruction budget") != std::string::npos);

		// Unknown long-form keys are warnings, not errors.
		const ScriptClassInfo& warned = Define(fixture, "Warned", "return { Properties = { x = { default = 1, colour = 'red' } } }");
		CHECK_FALSE(warned.LoadError.has_value());
		REQUIRE(warned.Warnings.size() == 1);
		CHECK(warned.Warnings[0].find("unknown key 'colour'") != std::string::npos);
	}

	TEST_CASE("Scripting: stored overrides are coerced to the declared types")
	{
		ScriptPropertyInfo integer = Property(ValueType::Int);
		integer.Max = 9.0;
		CHECK(*ScriptPropertySchema::CoerceOverride(integer, Value::Float(4.0)) == Value::Int(4));
		CHECK(*ScriptPropertySchema::CoerceOverride(integer, Value::Int(12)) == Value::Int(9));
		CHECK(ScriptPropertySchema::CoerceOverride(integer, Value::Float(4.5)).IsError());
		CHECK(*ScriptPropertySchema::CoerceOverride(Property(ValueType::Float), Value::Int(3)) == Value::Float(3.0));

		CHECK(*ScriptPropertySchema::CoerceOverride(Property(ValueType::Color3), Value::Color4(glm::vec4(1, 0, 0, 0.5f))) == Value::Color3(glm::vec3(1, 0, 0)));
		CHECK(*ScriptPropertySchema::CoerceOverride(Property(ValueType::Color4), Value::Color3(glm::vec3(0, 1, 0))) == Value::Color4(glm::vec4(0, 1, 0, 1)));
		CHECK(*ScriptPropertySchema::CoerceOverride(Property(ValueType::Vec3), Value::Array({ Value::Int(1), Value::Int(2), Value::Int(3) })) == Value::Vec3(glm::vec3(1, 2, 3)));

		ScriptPropertyInfo enumeration = Property(ValueType::Enum);
		enumeration.EnumNames = { "Idle", "Patrol", "Chase" };
		CHECK(*ScriptPropertySchema::CoerceOverride(enumeration, Value::String("Chase")) == Value::Enum(2));
		CHECK(*ScriptPropertySchema::CoerceOverride(enumeration, Value::Int(1)) == Value::Enum(1));
		CHECK(ScriptPropertySchema::CoerceOverride(enumeration, Value::Int(3)).IsError());
		CHECK(ScriptPropertySchema::CoerceOverride(enumeration, Value::String("Sleep")).IsError());

		// Entity references may arrive as Entity, Int or numeric String values.
		const ScriptPropertyInfo entity = Property(ValueType::Entity);
		CHECK(*ScriptPropertySchema::CoerceOverride(entity, Value::Entity(42)) == Value::Entity(42));
		CHECK(*ScriptPropertySchema::CoerceOverride(entity, Value::Int(42)) == Value::Entity(42));
		CHECK(*ScriptPropertySchema::CoerceOverride(entity, Value::String("18446744073709551615")) == Value::Entity(18446744073709551615ull));
		CHECK(*ScriptPropertySchema::CoerceOverride(entity, Value()) == Value::Entity(0));
		CHECK(ScriptPropertySchema::CoerceOverride(entity, Value::String("hero")).IsError());
		CHECK(ScriptPropertySchema::CoerceOverride(entity, Value::Int(-1)).IsError());

		ScriptPropertyInfo prefab = Property(ValueType::Asset);
		prefab.AssetFilter = AssetType::Prefab;
		CHECK(*ScriptPropertySchema::CoerceOverride(prefab, Value::Int(77)) == Value::Asset(77, AssetType::Prefab));
		CHECK(ScriptPropertySchema::CoerceOverride(prefab, Value::Asset(77, AssetType::Material)).IsError());

		ScriptPropertyInfo array = Property(ValueType::Array);
		array.ElementType = ValueType::Entity;
		CHECK(*ScriptPropertySchema::CoerceOverride(array, Value::Array({ Value::Int(1), Value::String("2") })) == Value::Array({ Value::Entity(1), Value::Entity(2) }));
		const Result<Value> mismatch = ScriptPropertySchema::CoerceOverride(Property(ValueType::Float), Value::String("fast"));
		REQUIRE(mismatch.IsError());
		CHECK(mismatch.GetError() == "property 'value' is a String in the scene but Float in the script");

		ScriptPropertySchema schema;
		schema.Properties.push_back(integer);
		Value overrides = Value::Map();
		CHECK(schema.ApplyOverride(overrides, "value", Value::Float(2.0)).IsOk());
		CHECK(*overrides.Find("value") == Value::Int(2));
		CHECK(schema.ApplyOverride(overrides, "missing", Value::Int(1)).IsError());
		CHECK(ScriptPropertyDisplayName("jumpImpulse") == "Jump Impulse");
		CHECK(ScriptPropertyDisplayName("max_speed") == "Max Speed");
		CHECK(ScriptPropertyDisplayName("hp2Max") == "Hp2 Max");
	}

	TEST_CASE("Scripting: scene overrides reach instances, mismatches use the default")
	{
		ScriptingFixture fixture;
		const AssetHandle props = fixture.AddScript("Props", R"(
			return { Properties = {
				speed = 5,
				lives = { type = "Int", default = 3 },
				target = { type = "Entity" },
				state = { type = "Enum", values = { "Idle", "Run" } },
			} })");
		Entity target = fixture.GetScene().CreateEntity("Target");
		Entity hero = fixture.CreateEntityWithScripts("Hero", { props });
		ScriptEntry& entry = hero.GetComponent<ScriptComponent>().Scripts[0];
		entry.Properties.Set("speed", Value::Int(7));
		entry.Properties.Set("lives", Value::String("many"));
		entry.Properties.Set("target", Value::String(fmt::format("{}", static_cast<uint64_t>(target.GetUUID()))));
		entry.Properties.Set("state", Value::String("Run"));
		entry.Properties.Set("stale", Value::Int(1));

		ScriptLogCapture log;
		fixture.Start();
		CHECK(fixture.Run("return Scene.FindEntityByName('Hero'):GetScript('Props').speed") == "7.0");
		CHECK(fixture.Run("return Scene.FindEntityByName('Hero'):GetScript('Props').lives") == "3");
		CHECK(fixture.Run("return Scene.FindEntityByName('Hero'):GetScript('Props').target.name") == "Target");
		CHECK(fixture.Run("return Scene.FindEntityByName('Hero'):GetScript('Props').state") == "Run");
		CHECK(log.Contains({ "Props:properties on entity 'Hero'", "property 'lives' is a String in the scene but Int in the script; using the default" }));
		CHECK(log.Contains({ "property 'stale' is not declared by the script; ignored" }));
		// Stored data is never deleted automatically.
		CHECK(hero.GetComponent<ScriptComponent>().Scripts[0].Properties.Find("stale") != nullptr);

		// Live values for the inspector during Play.
		ScriptSystem& system = fixture.GetSystem();
		CHECK(system.GetInstanceProperty(hero, 0, "speed") == Value::Float(7.0));
		CHECK(system.GetInstanceProperty(hero, 0, "state") == Value::Enum(1));
		REQUIRE(system.SetInstanceProperty(hero, 0, "lives", Value::Float(5.0)).IsOk());
		CHECK(system.GetInstanceProperty(hero, 0, "lives") == Value::Int(5));
		CHECK(system.SetInstanceProperty(hero, 0, "nope", Value::Int(1)).IsError());
		CHECK(system.SetInstanceProperty(hero, 3, "lives", Value::Int(1)).IsError());
		CHECK_FALSE(system.GetInstanceProperty(hero, 3, "lives").has_value());
	}
}
