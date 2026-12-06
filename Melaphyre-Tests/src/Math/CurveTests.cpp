#include <doctest/doctest.h>

#include "Melaphyre/Math/Curve.h"
#include "Melaphyre/Math/Gradient.h"
#include "Melaphyre/Math/Random.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

using namespace Melaphyre;

TEST_SUITE("Math")
{
	TEST_CASE("Random: PCG32 matches the reference sequence and repeats for a seed")
	{
		// pcg32-demo: pcg32_srandom_r(&rng, 42, 54) prints these first values.
		Random random(42, 54);
		const uint32_t expected[] = { 0xa15c02b7u, 0x7b47f409u, 0xba1d3330u, 0x83d2f293u, 0xbfa4784bu, 0xcbed606eu };
		for (uint32_t value : expected)
			CHECK(random.NextUInt() == value);

		Random a(7);
		Random b(7);
		Random c(8);
		bool differs = false;
		for (int i = 0; i < 100; i++)
		{
			const uint32_t first = a.NextUInt();
			CHECK(first == b.NextUInt());
			differs = differs || first != c.NextUInt();
		}
		CHECK(differs);
	}

	TEST_CASE("Random: floats stay from 0 up to (not including) 1, and ranges between their ends")
	{
		Random random(3);
		float lowest = 1.0f;
		float highest = 0.0f;
		for (int i = 0; i < 10000; i++)
		{
			const float value = random.NextFloat();
			REQUIRE(value >= 0.0f);
			REQUIRE(value < 1.0f);
			lowest = std::min(lowest, value);
			highest = std::max(highest, value);
			const float ranged = random.Range(4.0f, 2.0f);
			REQUIRE(ranged <= 4.0f);
			REQUIRE(ranged > 2.0f);
		}
		CHECK(lowest < 0.01f);
		CHECK(highest > 0.99f);
		CHECK(random.Range(5.0f, 5.0f) == 5.0f);
	}

	TEST_CASE("Curve: linear between keys, held outside them, 1 when empty")
	{
		const Curve empty;
		CHECK(empty.Evaluate(0.3f) == 1.0f);

		const Curve curve = { { 0.25f, 2.0f }, { 0.75f, 4.0f } };
		CHECK(curve.Evaluate(0.0f) == 2.0f);
		CHECK(curve.Evaluate(0.25f) == 2.0f);
		CHECK(curve.Evaluate(0.5f) == doctest::Approx(3.0f));
		CHECK(curve.Evaluate(0.75f) == 4.0f);
		CHECK(curve.Evaluate(1.0f) == 4.0f);
		CHECK(curve.Evaluate(std::numeric_limits<float>::quiet_NaN()) == 2.0f);

		// Two keys at one time make a step: the later key wins from that time on.
		const Curve step = { { 0.0f, 0.0f }, { 0.5f, 0.0f }, { 0.5f, 1.0f }, { 1.0f, 1.0f } };
		CHECK(step.Evaluate(0.49f) == 0.0f);
		CHECK(step.Evaluate(0.5f) == 1.0f);

		// Finite keys give finite values between them, even at the float limits with opposite signs
		// (a + (b - a) t overflowed to infinity there, and to NaN at t = 0).
		const Curve extreme = { { 0.0f, -3.0e38f }, { 1.0f, 3.0e38f } };
		for (int i = 0; i <= 8; i++)
		{
			const float value = extreme.Evaluate(static_cast<float>(i) / 8.0f);
			CHECK(std::isfinite(value));
			CHECK(std::abs(value) <= 3.0e38f);
		}
		CHECK(extreme.Evaluate(0.0f) == -3.0e38f);
		CHECK(extreme.Evaluate(0.5f) == doctest::Approx(0.0f));
	}

	TEST_CASE("Curve: keys are sorted and clamped; too many or non-finite keys are refused")
	{
		Curve curve;
		REQUIRE(curve.SetKeys({ { 2.0f, 5.0f }, { -1.0f, 1.0f }, { 0.5f, 3.0f } }).IsOk());
		REQUIRE(curve.GetKeys().size() == 3);
		CHECK(curve.GetKeys()[0] == CurveKey{ 0.0f, 1.0f });
		CHECK(curve.GetKeys()[1] == CurveKey{ 0.5f, 3.0f });
		CHECK(curve.GetKeys()[2] == CurveKey{ 1.0f, 5.0f });

		const Curve before = curve;
		CHECK(curve.SetKeys(std::vector<CurveKey>(Curve::MaxKeys + 1)).IsError());
		CHECK(curve.SetKeys({ { 0.5f, std::numeric_limits<float>::infinity() } }).IsError());
		CHECK(curve.SetKeys({ { std::numeric_limits<float>::quiet_NaN(), 1.0f } }).IsError());
		CHECK(curve == before);
		CHECK(curve.SetKeys(std::vector<CurveKey>(Curve::MaxKeys)).IsOk());
	}

	TEST_CASE("Curve: baking samples from 0 to 1 inclusive")
	{
		const Curve curve = { { 0.0f, 0.0f }, { 1.0f, 10.0f } };
		std::array<float, 11> table = {};
		curve.Bake(table);
		for (size_t i = 0; i < table.size(); i++)
			CHECK(table[i] == doctest::Approx(static_cast<float>(i)));
	}

	TEST_CASE("Gradient: blends keys, holds the ends, is white when empty")
	{
		const Gradient empty;
		CHECK(empty.Evaluate(0.5f) == glm::vec4(1.0f));

		const Gradient gradient = { { 0.0f, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f) }, { 1.0f, glm::vec4(0.0f, 0.0f, 1.0f, 0.0f) } };
		const glm::vec4 middle = gradient.Evaluate(0.5f);
		CHECK(middle.r == doctest::Approx(0.5f));
		CHECK(middle.b == doctest::Approx(0.5f));
		CHECK(middle.a == doctest::Approx(0.5f));
		CHECK(gradient.Evaluate(-3.0f) == glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
		CHECK(gradient.Evaluate(4.0f) == glm::vec4(0.0f, 0.0f, 1.0f, 0.0f));

		std::array<glm::vec4, 3> table = {};
		gradient.Bake(table);
		CHECK(table[0] == glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
		CHECK(table[1].r == doctest::Approx(0.5f));
		CHECK(table[2] == glm::vec4(0.0f, 0.0f, 1.0f, 0.0f));
	}

	TEST_CASE("Gradient: keys are sorted, channels clamped; invalid keys leave it unchanged")
	{
		Gradient gradient;
		REQUIRE(gradient.SetKeys({ { 0.9f, glm::vec4(2.0f, -1.0f, 0.5f, 1.0f) }, { 0.1f, glm::vec4(0.0f) } }).IsOk());
		REQUIRE(gradient.GetKeys().size() == 2);
		CHECK(gradient.GetKeys()[0].Time == 0.1f);
		CHECK(gradient.GetKeys()[1].Color == glm::vec4(1.0f, 0.0f, 0.5f, 1.0f));

		const Gradient before = gradient;
		CHECK(gradient.SetKeys(std::vector<GradientKey>(Gradient::MaxKeys + 1)).IsError());
		CHECK(gradient.SetKeys({ { 0.5f, glm::vec4(std::numeric_limits<float>::quiet_NaN()) } }).IsError());
		CHECK(gradient == before);
	}
}
