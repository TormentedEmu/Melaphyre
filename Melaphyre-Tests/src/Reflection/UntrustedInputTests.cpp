#include <doctest/doctest.h>

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Scene/Components.h"

#include <nlohmann/json.hpp>
#include <yaml-cpp/yaml.h>

#include <random>

// Regression tests for untrusted input: every malformed value must produce an error, never a
// crash, undefined behaviour or a silently wrong value.

using namespace Melaphyre;

TEST_SUITE("UntrustedInput")
{
	TEST_CASE("YAML: self-referencing aliases are rejected instead of recursing forever")
	{
		CHECK(ReadValue(YAML::Load("&a [*a]")).IsError());
		CHECK(ReadValue(YAML::Load("&p { x: *p }")).IsError());
	}

	TEST_CASE("YAML: alias bombs stop at the element budget")
	{
		std::string yaml = "a0: &a0 [x, x, x, x, x, x, x, x, x, x]\n";
		for (int level = 1; level <= 8; level++)
			yaml += fmt::format("a{0}: &a{0} [*a{1}, *a{1}, *a{1}, *a{1}, *a{1}, *a{1}, *a{1}, *a{1}, *a{1}, *a{1}]\n", level, level - 1);
		Result<Value> result = ReadValue(YAML::Load(yaml));
		REQUIRE(result.IsError());
		CHECK(result.GetError().find("elements") != std::string::npos);
	}

	TEST_CASE("JSON: deep nesting is rejected")
	{
		std::string json(200, '[');
		json += std::string(200, ']');
		CHECK(ValueFromJson(nlohmann::json::parse(json)).IsError());

		nlohmann::json shallow = nlohmann::json::parse("[[[1]]]");
		CHECK(ValueFromJson(shallow).IsOk());
		CHECK(ValueFromJson(nlohmann::json::binary({ 1, 2, 3 })).IsError());
	}

	TEST_CASE("Integers out of range are errors, not undefined behaviour")
	{
		ValueReadContext context;
		context.ExpectedType = ValueType::Int;
		CHECK(ReadValue(YAML::Load("1e19"), context).IsError());
		CHECK(ReadValue(YAML::Load("9223372036854775808"), context).IsError());
		CHECK(ReadValue(YAML::Load("-9223372036854775809"), context).IsError());
		CHECK(ReadValue(YAML::Load("2.5"), context).IsError());
		CHECK(ReadValue(YAML::Load("4.0"), context)->GetInt() == 4);

		CHECK(ValueFromJson(nlohmann::json::parse("18446744073709551615"), context).IsError());
		CHECK(ValueFromJson(nlohmann::json::parse("1e300"), context).IsError());
		CHECK(ValueFromJson(nlohmann::json::parse("7"), context)->GetInt() == 7);
	}

	TEST_CASE("Vectors reject NaN, infinity and values beyond float range")
	{
		ValueReadContext context;
		context.ExpectedType = ValueType::Vec3;
		CHECK(ReadValue(YAML::Load("[.nan, 0, 0]"), context).IsError());
		CHECK(ReadValue(YAML::Load("[1, .inf, 0]"), context).IsError());
		CHECK(ReadValue(YAML::Load("[1e300, 0, 0]"), context).IsError());
		CHECK(ValueFromJson(nlohmann::json::parse("[1e300, 0, 0]"), context).IsError());

		TransformComponent transform;
		const FieldInfo* translation = ComponentRegistry::Find("Transform")->FindField("Translation");
		CHECK(translation->Set(&transform, Value::Vec3({ std::numeric_limits<float>::quiet_NaN(), 0, 0 })).IsError());
		CHECK(translation->Set(&transform, Value::Array({ Value::Float(1e300), Value::Int(0), Value::Int(0) })).IsError());
		CHECK(transform.Translation == glm::vec3(0.0f));

		// Out-of-range floats are clamped to a field's declared range; without one they must not reach
		// a float conversion.
		CHECK(Reflection::FieldTraits<float>::FromValue(Value::Float(1e300)).IsError());
	}

	TEST_CASE("Enum indices that do not parse are errors")
	{
		const std::vector<std::string> names = { "A", "B", "C" };
		ValueReadContext context;
		context.ExpectedType = ValueType::Enum;
		context.EnumNames = &names;
		CHECK(ReadValue(YAML::Load("99999999999999999999"), context).IsError());
		CHECK(ReadValue(YAML::Load("C"), context)->GetEnum() == 2);
	}

	TEST_CASE("Schema-less values keep their types through YAML (entity, asset, float)")
	{
		Value properties = Value::Map();
		properties.Set("target", Value::Entity(UUID(12345)));
		properties.Set("big", Value::Entity(UUID(0xFFFFFFFFFFFFFFF0ull)));
		properties.Set("sound", Value::Asset(UUID(777)));
		properties.Set("speed", Value::Float(1.0));
		properties.Set("count", Value::Int(3));
		properties.Set("list", Value::Array({ Value::Entity(UUID(5)), Value::Float(2.0) }));

		YAML::Emitter out;
		WriteValue(out, properties);
		Result<Value> read = ReadValue(YAML::Load(out.c_str()));
		REQUIRE(read.IsOk());
		CHECK(read->Find("target")->GetType() == ValueType::Entity);
		CHECK(read->Find("target")->GetEntity() == UUID(12345));
		CHECK(read->Find("big")->GetEntity() == UUID(0xFFFFFFFFFFFFFFF0ull));
		CHECK(read->Find("sound")->GetType() == ValueType::Asset);
		CHECK(read->Find("speed")->GetType() == ValueType::Float);
		CHECK(read->Find("count")->GetType() == ValueType::Int);
		CHECK(read->Find("list")->GetArray()[0].GetType() == ValueType::Entity);
		CHECK(read->Find("list")->GetArray()[1].GetType() == ValueType::Float);
	}

	TEST_CASE("Math: Euler extraction round-trips near gimbal lock")
	{
		std::mt19937 random(1234);
		std::uniform_real_distribution<float> angle(-179.0f, 179.0f);
		std::uniform_real_distribution<float> nearLock(-0.001f, 0.001f);
		for (int i = 0; i < 2000; i++)
		{
			const float yaw = (i % 2 == 0 ? 90.0f : -90.0f) + nearLock(random);
			const glm::quat rotation = Math::EulerDegreesToQuat({ angle(random), yaw, angle(random) });
			const glm::quat back = Math::EulerDegreesToQuat(Math::QuatToEulerDegrees(rotation));
			const float difference = std::abs(std::abs(glm::dot(rotation, back)) - 1.0f);
			REQUIRE_MESSAGE(difference < 1e-4f, "rotation " << i);
		}
	}

	TEST_CASE("Math: collinear or coplanar axes cannot be decomposed")
	{
		glm::mat4 collinear(1.0f);
		collinear[1] = collinear[0];
		glm::vec3 t(0.0f), s(1.0f);
		glm::quat r(1, 0, 0, 0);
		CHECK_FALSE(Math::DecomposeTransform(collinear, t, r, s));
		CHECK(Math::IsFinite(r));

		glm::mat4 coplanar(1.0f);
		coplanar[2] = glm::vec4(1.0f, 1.0f, 0.0f, 0.0f);
		CHECK_FALSE(Math::DecomposeTransform(coplanar, t, r, s));
	}
}
