#include <doctest/doctest.h>

#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Reflection/ValueSerialization.h"

#include <nlohmann/json.hpp>
#include <yaml-cpp/yaml.h>

#include <limits>
#include <string>

using namespace Melaphyre;

// Inspector metadata (groups, presentations, record elements), vector ranges and the curve, gradient and
// record readers (Docs/Design/Particles.md §3, §7.1), exercised through the ParticleSystem registration.

namespace {

	const FieldInfo& ParticleField(std::string_view name)
	{
		const ComponentInfo* info = ComponentRegistry::Find("ParticleSystem");
		REQUIRE(info);
		const FieldInfo* field = info->FindField(name);
		REQUIRE_MESSAGE(field, std::string(name));
		return *field;
	}

	Value Key(double time, double value)
	{
		return Value::Map({ { "Time", Value::Float(time) }, { "Value", Value::Float(value) } });
	}

	Value ColorKey(double time, const glm::vec4& color)
	{
		return Value::Map({ { "Time", Value::Float(time) }, { "Color", Value::Color4(color) } });
	}

}

TEST_SUITE("Reflection")
{
	TEST_CASE("FieldInfo: vector fields with a range clamp every component and refuse non-finite ones")
	{
		ParticleSystemComponent particles;
		const FieldInfo& lifetime = ParticleField("StartLifetime");
		REQUIRE(lifetime.Set(&particles, Value::Vec2(glm::vec2(-5.0f, 2.0e6f))).IsOk());
		CHECK(particles.StartLifetime == glm::vec2(0.0f, 100000.0f));
		CHECK(lifetime.Set(&particles, Value::Array({ Value::Float(1.0), Value::Float(3.0) })).IsOk());
		CHECK(particles.StartLifetime == glm::vec2(1.0f, 3.0f));
		const Result<void> infinite = lifetime.Set(&particles, Value::Vec2(glm::vec2(1.0f, std::numeric_limits<float>::infinity())));
		REQUIRE(infinite.IsError());
		CHECK(infinite.GetError().find("StartLifetime") != std::string::npos);
		CHECK(particles.StartLifetime == glm::vec2(1.0f, 3.0f));

		const FieldInfo& box = ParticleField("ShapeBoxSize");
		REQUIRE(box.Set(&particles, Value::Vec3(glm::vec3(-1.0f, 2.0f, 3.0f))).IsOk());
		CHECK(particles.ShapeBoxSize == glm::vec3(0.0f, 2.0f, 3.0f));
	}

	TEST_CASE("FieldInfo: groups, toggles, ranges and record elements describe the inspector")
	{
		CHECK(ParticleField("Duration").Group.empty());
		CHECK(ParticleField("RateOverTime").Group == "Emission");
		CHECK(ParticleField("ShapeRadius").DisplayName == "Radius");
		const FieldInfo& toggle = ParticleField("ColorOverLifetimeEnabled");
		CHECK(toggle.Presentation == FieldPresentation::GroupToggle);
		CHECK(toggle.Group == "Color over Lifetime");
		CHECK(ParticleField("StartSize").Presentation == FieldPresentation::RandomRange);
		CHECK(FieldPresentationToString(FieldPresentation::Gradient) == "Gradient");

		const FieldInfo& curve = ParticleField("SizeOverLifetime");
		CHECK(curve.Type == ValueType::Array);
		CHECK(curve.ElementType == ValueType::Map);
		REQUIRE(curve.ElementFields.size() == 2);
		CHECK(curve.ElementFields[0].Name == "Time");
		CHECK(curve.ElementFields[0].Max == 1.0);
		CHECK(curve.ElementFields[1].Type == ValueType::Float);
		const FieldInfo& gradient = ParticleField("ColorOverLifetime");
		REQUIRE(gradient.ElementFields.size() == 2);
		CHECK(gradient.ElementFields[1].Type == ValueType::Color4);

		const FieldInfo& bursts = ParticleField("Bursts");
		CHECK(bursts.ElementType == ValueType::Map);
		REQUIRE(bursts.ElementFields.size() == 5);
		CHECK(bursts.ElementFields[1].Name == "Count");
		CHECK(bursts.ElementFields[1].Type == ValueType::Int);
		CHECK(bursts.ElementFields[4].Max == 1.0);
	}

	TEST_CASE("FieldTraits: curves are arrays of { Time, Value } records")
	{
		ParticleSystemComponent particles;
		const FieldInfo& field = ParticleField("SizeOverLifetime");
		const Value defaults = field.Get(&particles);
		REQUIRE(defaults.GetType() == ValueType::Array);
		REQUIRE(defaults.GetArray().size() == 2);
		CHECK(defaults.GetArray()[0] == Key(0.0, 1.0));

		REQUIRE(field.Set(&particles, Value::Array({ Key(1.0, 0.5), Key(0.0, 2.0), Key(0.5, 1.0) })).IsOk());
		REQUIRE(particles.SizeOverLifetime.GetKeys().size() == 3);
		CHECK(particles.SizeOverLifetime.Evaluate(0.25f) == doctest::Approx(1.5f));

		const Curve before = particles.SizeOverLifetime;
		const Result<void> unknown = field.Set(&particles, Value::Array({ Value::Map({ { "Time", Value::Float(0.0) }, { "Vlaue", Value::Float(1.0) } }) }));
		REQUIRE(unknown.IsError());
		CHECK(unknown.GetError().find("Vlaue") != std::string::npos);
		const Result<void> missing = field.Set(&particles, Value::Array({ Value::Map({ { "Time", Value::Float(0.0) } }) }));
		REQUIRE(missing.IsError());
		CHECK(missing.GetError().find("Value") != std::string::npos);
		CHECK(field.Set(&particles, Value::Array(ValueArray(Curve::MaxKeys + 1, Key(0.0, 1.0)))).IsError());
		CHECK(field.Set(&particles, Value::Array({ Key(0.0, std::numeric_limits<double>::infinity()) })).IsError());
		CHECK(field.Set(&particles, Value::Float(1.0)).IsError());
		CHECK(particles.SizeOverLifetime == before);
	}

	TEST_CASE("FieldTraits: gradients are arrays of { Time, Color } records; colours may be numbers")
	{
		ParticleSystemComponent particles;
		const FieldInfo& field = ParticleField("ColorOverLifetime");
		const ValueArray keys = {
			ColorKey(0.0, glm::vec4(1.0f, 0.5f, 0.0f, 1.0f)),
			Value::Map({ { "Time", Value::Float(1.0) }, { "Color", Value::Array({ Value::Float(0.0), Value::Float(0.0), Value::Float(1.0) }) } }),
		};
		REQUIRE(field.Set(&particles, Value::Array(keys)).IsOk());
		REQUIRE(particles.ColorOverLifetime.GetKeys().size() == 2);
		CHECK(particles.ColorOverLifetime.GetKeys()[1].Color == glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
		const Value stored = field.Get(&particles);
		CHECK(stored.GetArray()[0].Find("Color")->GetType() == ValueType::Color4);

		CHECK(field.Set(&particles, Value::Array({ Value::Map({ { "Time", Value::Float(0.0) }, { "Color", Value::String("red") } }) })).IsError());
		CHECK(field.Set(&particles, Value::Array({ Value::Map({ { "Time", Value::Float(0.0) } }) })).IsError());
	}

	TEST_CASE("FieldTraits: curves, gradients and bursts round-trip through YAML and JSON")
	{
		ParticleSystemComponent particles;
		particles.SizeOverLifetime = { { 0.0f, 0.25f }, { 0.4f, 1.5f }, { 1.0f, 0.0f } };
		particles.ColorOverLifetime = { { 0.0f, glm::vec4(1.0f, 0.75f, 0.25f, 1.0f) }, { 0.6f, glm::vec4(0.5f, 0.125f, 0.0f, 0.5f) } };
		particles.Bursts = { { 0.5f, 12, 3, 0.25f, 0.75f }, { 1.0f, 40, 0, 0.5f, 1.0f } };
		for (const char* name : { "SizeOverLifetime", "ColorOverLifetime", "Bursts" })
		{
			CAPTURE(name);
			const FieldInfo& field = ParticleField(name);
			const Value stored = field.Get(&particles);
			YAML::Emitter out;
			WriteValue(out, stored, ValueWriteContext::ForField(field));
			const Result<Value> fromYaml = ReadValue(YAML::Load(out.c_str()), ValueReadContext::ForField(field, nullptr, nullptr));
			REQUIRE(fromYaml.IsOk());
			ParticleSystemComponent copy;
			REQUIRE(field.Set(&copy, *fromYaml).IsOk());
			CHECK(field.Get(&copy) == stored);

			const Result<Value> fromJson = ValueFromJson(ValueToJson(stored, ValueWriteContext::ForField(field)), ValueReadContext::ForField(field, nullptr, nullptr));
			REQUIRE(fromJson.IsOk());
			ParticleSystemComponent other;
			REQUIRE(field.Set(&other, *fromJson).IsOk());
			CHECK(field.Get(&other) == stored);
		}
	}

	TEST_CASE("Bursts: missing keys take defaults, values are clamped, bad records name the burst")
	{
		ParticleSystemComponent particles;
		const FieldInfo& field = ParticleField("Bursts");
		REQUIRE(field.Set(&particles, Value::Array({ Value::Map({ { "Count", Value::Int(500000) }, { "Interval", Value::Float(0.0) }, { "Probability", Value::Float(4.0) } }) })).IsOk());
		REQUIRE(particles.Bursts.size() == 1);
		CHECK(particles.Bursts[0].Time == 0.0f);
		CHECK(particles.Bursts[0].Count == ParticleSystemComponent::MaxBurstCount);
		CHECK(particles.Bursts[0].Cycles == 1);
		CHECK(particles.Bursts[0].Interval == ParticleSystemComponent::MinBurstInterval);
		CHECK(particles.Bursts[0].Probability == 1.0f);

		const Result<void> typo = field.Set(&particles, Value::Array({ Value::Map(), Value::Map({ { "Cout", Value::Int(3) } }) }));
		REQUIRE(typo.IsError());
		CHECK(typo.GetError().find("burst 1") != std::string::npos);
		CHECK(typo.GetError().find("Cout") != std::string::npos);
		CHECK(field.Set(&particles, Value::Array(ValueArray(ParticleSystemComponent::MaxBursts + 1, Value::Map()))).IsError());
		CHECK(field.Set(&particles, Value::Array({ Value::Map({ { "Time", Value::Float(std::numeric_limits<double>::quiet_NaN()) } }) })).IsError());
		CHECK(particles.Bursts.size() == 1);
	}
}
