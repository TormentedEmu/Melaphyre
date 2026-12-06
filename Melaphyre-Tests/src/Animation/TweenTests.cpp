#include <doctest/doctest.h>

#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Math/Easing.h"
#include "Melaphyre/Scripting/ScriptSystem.h"
#include "Melaphyre/Scripting/TweenRunner.h"

#include <glm/gtc/constants.hpp>

#include <string>

using namespace Melaphyre;

TEST_SUITE("Animation")
{
	TEST_CASE("Easing: every function starts at 0, ends at 1 and has its documented shape")
	{
		for (std::string_view name : Easing::GetNames())
		{
			const std::optional<Ease> ease = Easing::FromName(name);
			REQUIRE(ease);
			CHECK(Easing::GetName(*ease) == name);
			CHECK(Easing::Evaluate(*ease, 0.0f) == 0.0f);
			CHECK(Easing::Evaluate(*ease, 1.0f) == 1.0f);
			// Clamped outside [0, 1]; NaN counts as 0.
			CHECK(Easing::Evaluate(*ease, -3.0f) == 0.0f);
			CHECK(Easing::Evaluate(*ease, 7.0f) == 1.0f);
			CHECK(Easing::Evaluate(*ease, std::numeric_limits<float>::quiet_NaN()) == 0.0f);
			// Every curve is continuous at both ends (Circ is steepest: sqrt(2e-4) away at 1e-4).
			CHECK(std::abs(Easing::Evaluate(*ease, 1e-4f)) < 0.02f);
			CHECK(std::abs(Easing::Evaluate(*ease, 1.0f - 1e-4f) - 1.0f) < 0.02f);
		}
		CHECK(Easing::GetNames().size() == 31);
		CHECK_FALSE(Easing::FromName("Wobbly"));
		CHECK_FALSE(Easing::FromName("linear")); // case-sensitive

		CHECK(Easing::Evaluate(Ease::Linear, 0.3f) == doctest::Approx(0.3f));
		CHECK(Easing::Evaluate(Ease::InQuad, 0.5f) == doctest::Approx(0.25f));
		CHECK(Easing::Evaluate(Ease::OutQuad, 0.5f) == doctest::Approx(0.75f));
		CHECK(Easing::Evaluate(Ease::InOutQuad, 0.25f) == doctest::Approx(0.125f));
		CHECK(Easing::Evaluate(Ease::InOutQuad, 0.75f) == doctest::Approx(0.875f));
		CHECK(Easing::Evaluate(Ease::InCubic, 0.5f) == doctest::Approx(0.125f));
		CHECK(Easing::Evaluate(Ease::InOutSine, 0.5f) == doctest::Approx(0.5f));
		CHECK(Easing::Evaluate(Ease::OutSine, 0.5f) == doctest::Approx(std::sin(glm::quarter_pi<float>())));
		CHECK(Easing::Evaluate(Ease::InExpo, 0.5f) == doctest::Approx(1.0f / 32.0f));
		CHECK(Easing::Evaluate(Ease::OutBounce, 0.5f) == doctest::Approx(0.765625f));
		// Back undershoots at the start, Elastic overshoots after the start.
		CHECK(Easing::Evaluate(Ease::InBack, 0.2f) < 0.0f);
		CHECK(Easing::Evaluate(Ease::OutBack, 0.8f) > 1.0f);
		CHECK(Easing::Evaluate(Ease::OutElastic, 0.1f) > 1.0f);
	}

	TEST_CASE("TweenRunner: interpolation of every tweenable type")
	{
		CHECK(TweenRunner::Interpolate(Value::Float(2.0), Value::Float(6.0), 0.25f).GetFloat() == doctest::Approx(3.0));
		CHECK(TweenRunner::Interpolate(Value::Vec2(glm::vec2(0)), Value::Vec2(glm::vec2(4, 8)), 0.5f).GetVec2() == glm::vec2(2, 4));
		CHECK(TweenRunner::Interpolate(Value::Vec3(glm::vec3(0)), Value::Vec3(glm::vec3(2)), 0.5f).GetVec3() == glm::vec3(1));
		CHECK(TweenRunner::Interpolate(Value::Vec4(glm::vec4(0)), Value::Vec4(glm::vec4(2)), 1.5f).GetVec4() == glm::vec4(3)); // overshoot
		const Value color = TweenRunner::Interpolate(Value::Color4(glm::vec4(1, 0, 0, 1)), Value::Color4(glm::vec4(0, 0, 1, 1)), 0.5f);
		CHECK(color.GetType() == ValueType::Color4);
		CHECK(color.GetVec4() == glm::vec4(0.5f, 0, 0.5f, 1));
		CHECK(TweenRunner::Interpolate(Value::Color3(glm::vec3(0)), Value::Color3(glm::vec3(1)), 0.5f).GetType() == ValueType::Color3);

		// Rotations take the shorter arc, also when the target has the opposite sign.
		const glm::quat from(1, 0, 0, 0);
		const glm::quat to = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0, 1, 0));
		const glm::quat half = TweenRunner::Interpolate(Value::Quat(from), Value::Quat(-to), 0.5f).GetQuat();
		CHECK(std::abs(std::abs(glm::dot(half, glm::angleAxis(glm::quarter_pi<float>(), glm::vec3(0, 1, 0)))) - 1.0f) < 1e-5f);
		const glm::quat beyond = TweenRunner::Interpolate(Value::Quat(from), Value::Quat(to), 1.2f).GetQuat();
		CHECK(std::abs(glm::length(beyond) - 1.0f) < 1e-5f);

		CHECK(TweenRunner::ToTweenable(Value::Int(3))->GetType() == ValueType::Float);
		CHECK(TweenRunner::ToTweenable(Value::Vec3(glm::vec3(1)))->GetType() == ValueType::Vec3);
		CHECK_FALSE(TweenRunner::ToTweenable(Value::String("x")));
		CHECK_FALSE(TweenRunner::ToTweenable(Value::Bool(true)));
	}

	TEST_CASE("TweenRunner: ended tweens are still removed after a Lua error unwound through Tween.StopAll (regression)")
	{
		Tests::ScriptingFixture fixture;
		fixture.Start();
		// StopAll compares targets with lua_compare, which runs __eq; a failing __eq raises a Lua error, a
		// C++ exception here, through StopAll. Its running-member count used to stay raised, so no ended
		// tween was ever removed again.
		const std::string error = fixture.RunExpectingError(R"(
			local failing = { __eq = function() error("eq failed") end }
			Tween.To(setmetatable({ x = 0 }, failing), "x", 1, 0.05)
			Tween.StopAll(setmetatable({ x = 0 }, failing)))");
		CHECK(error.find("eq failed") != std::string::npos);

		TweenRunner& tweens = fixture.GetSystem().GetTweens();
		CHECK(tweens.GetActiveCount() == 1);
		fixture.Step(30); // half a second: the tween ends
		CHECK(tweens.GetActiveCount() == 0);
		CHECK(tweens.GetStoredCount() == 0);
	}
}
