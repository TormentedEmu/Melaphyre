#include <doctest/doctest.h>

#include "Melaphyre/Animation/AnimationSampler.h"
#include "Melaphyre/Animation/AnimatorStateMachine.h"
#include "Melaphyre/Asset/AnimatorController.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/epsilon.hpp>
#include <spdlog/fmt/fmt.h>

#include <string>
#include <vector>

using namespace Melaphyre;

namespace {

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-5f)
	{
		return glm::all(glm::epsilonEqual(a, b, tolerance));
	}

	// Rotations are equal up to sign.
	bool SameRotation(const glm::quat& a, const glm::quat& b, float tolerance = 1e-5f)
	{
		return std::abs(std::abs(glm::dot(a, b)) - 1.0f) < tolerance;
	}

	AnimationChannel MakeChannel(AnimationProperty property, AnimationInterpolation interpolation, std::vector<float> times, std::vector<glm::vec4> values)
	{
		AnimationChannel channel;
		channel.Property = property;
		channel.Interpolation = interpolation;
		channel.Times = std::move(times);
		channel.Values = std::move(values);
		return channel;
	}

	glm::vec4 Q(const glm::quat& rotation)
	{
		return glm::vec4(rotation.x, rotation.y, rotation.z, rotation.w);
	}

	// Idle (2 s clip) -> Walk (1 s) when Speed > 0.5; Walk -> Idle when Speed < 0.1; any state -> Jump
	// on the Jump trigger; Jump (0.5 s, one-shot) -> Idle at its end.
	AnimatorControllerData MakeLocomotion()
	{
		AnimatorControllerData data;
		data.Parameters = { { "Speed", AnimatorParameterType::Float, 0.0 }, { "Jump", AnimatorParameterType::Trigger, 0.0 }, { "Grounded", AnimatorParameterType::Bool, 1.0 }, { "Combo", AnimatorParameterType::Int, 2.0 } };
		data.States = { { "Idle", 0, 1.0f, true, "" }, { "Walk", 0, 1.0f, true, "" }, { "Jump", 0, 1.0f, false, "" } };
		data.DefaultState = "Idle";
		AnimatorTransition toWalk;
		toWalk.From = "Idle";
		toWalk.To = "Walk";
		toWalk.Duration = 0.5f;
		toWalk.Conditions = { { "Speed", AnimatorConditionMode::Greater, 0.5 } };
		AnimatorTransition toIdle;
		toIdle.From = "Walk";
		toIdle.To = "Idle";
		toIdle.Duration = 0.0f;
		toIdle.Conditions = { { "Speed", AnimatorConditionMode::Less, 0.1 } };
		AnimatorTransition jump;
		jump.AnyState = true;
		jump.To = "Jump";
		jump.Duration = 0.1f;
		jump.Conditions = { { "Jump", AnimatorConditionMode::If, 0.0 } };
		AnimatorTransition land;
		land.From = "Jump";
		land.To = "Idle";
		land.Duration = 0.0f;
		land.HasExitTime = true;
		land.ExitTime = 1.0f;
		data.Transitions = { toWalk, toIdle, jump, land };
		return data;
	}

	const std::vector<float> LocomotionDurations = { 2.0f, 1.0f, 0.5f };

}

TEST_SUITE("Animation")
{
	TEST_CASE("AnimationSampler: step, linear and cubic-spline channels, before and after the keys")
	{
		const AnimationChannel linear = MakeChannel(AnimationProperty::Translation, AnimationInterpolation::Linear, { 0.5f, 1.5f }, { glm::vec4(0, 0, 0, 0), glm::vec4(2, 4, 0, 0) });
		CHECK(Near(AnimationSampler::SampleVector(linear, 0.0f), glm::vec3(0)));  // before the first key
		CHECK(Near(AnimationSampler::SampleVector(linear, 1.0f), glm::vec3(1, 2, 0)));
		CHECK(Near(AnimationSampler::SampleVector(linear, 9.0f), glm::vec3(2, 4, 0))); // after the last key
		CHECK(Near(AnimationSampler::SampleVector(linear, std::numeric_limits<float>::quiet_NaN()), glm::vec3(0)));

		const AnimationChannel step = MakeChannel(AnimationProperty::Scale, AnimationInterpolation::Step, { 0.0f, 0.5f }, { glm::vec4(1, 1, 1, 0), glm::vec4(2, 2, 2, 0) });
		CHECK(Near(AnimationSampler::SampleVector(step, 0.49f), glm::vec3(1)));
		CHECK(Near(AnimationSampler::SampleVector(step, 0.5f), glm::vec3(2)));

		// p0 = 0, out-tangent (1, 0, 0), p1 = (2, 0, 0), in-tangent 0, over 2 s: x(1) = 0.125 * 2 + 0.5 * 2.
		const AnimationChannel cubic = MakeChannel(AnimationProperty::Translation, AnimationInterpolation::CubicSpline, { 0.0f, 2.0f },
			{ glm::vec4(0), glm::vec4(0), glm::vec4(1, 0, 0, 0), glm::vec4(0), glm::vec4(2, 0, 0, 0), glm::vec4(0) });
		CHECK(AnimationSampler::SampleVector(cubic, 1.0f).x == doctest::Approx(1.25f));
		CHECK(AnimationSampler::SampleVector(cubic, 2.0f).x == doctest::Approx(2.0f));

		// Cubic-spline rotations are renormalized: zero tangents give the normalized average halfway.
		const glm::quat quarter = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0, 0, 1));
		const AnimationChannel cubicRotation = MakeChannel(AnimationProperty::Rotation, AnimationInterpolation::CubicSpline, { 0.0f, 2.0f },
			{ glm::vec4(0), glm::vec4(0, 0, 0, 1), glm::vec4(0), glm::vec4(0), Q(quarter), glm::vec4(0) });
		CHECK(SameRotation(AnimationSampler::SampleRotation(cubicRotation, 1.0f), glm::angleAxis(glm::quarter_pi<float>(), glm::vec3(0, 0, 1))));

		// A malformed channel samples its property's default instead of reading out of bounds.
		const AnimationChannel broken = MakeChannel(AnimationProperty::Rotation, AnimationInterpolation::CubicSpline, { 0.0f, 1.0f }, { glm::vec4(0, 0, 0, 1) });
		CHECK(SameRotation(AnimationSampler::SampleRotation(broken, 0.5f), glm::quat(1, 0, 0, 0)));

		TransformPose pose;
		AnimationSampler::Apply(linear, 1.0f, pose);
		CHECK(Near(pose.Translation, glm::vec3(1, 2, 0)));
		CHECK(pose.Scale == glm::vec3(1));
	}

	TEST_CASE("AnimationSampler: linear rotations slerp along the shorter arc at constant speed")
	{
		const glm::quat a = glm::angleAxis(glm::radians(10.0f), glm::vec3(0, 1, 0));
		const glm::quat b = glm::angleAxis(glm::radians(100.0f), glm::vec3(0, 1, 0));
		// b stored with the opposite sign: the shorter arc is still 90 degrees.
		const AnimationChannel channel = MakeChannel(AnimationProperty::Rotation, AnimationInterpolation::Linear, { 0.0f, 1.0f }, { Q(a), -Q(b) });
		CHECK(SameRotation(AnimationSampler::SampleRotation(channel, 0.5f), glm::angleAxis(glm::radians(55.0f), glm::vec3(0, 1, 0))));
		CHECK(SameRotation(AnimationSampler::SampleRotation(channel, 0.25f), glm::angleAxis(glm::radians(32.5f), glm::vec3(0, 1, 0))));
		// Nearly equal rotations fall back to a normalized lerp.
		CHECK(SameRotation(AnimationMath::Slerp(a, a, 0.3f), a));
	}

	TEST_CASE("AnimationMath: pose blending, twist and yaw")
	{
		TransformPose from;
		TransformPose to;
		to.Translation = glm::vec3(4, 0, 0);
		to.Rotation = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0, 1, 0));
		to.Scale = glm::vec3(3);
		const TransformPose half = AnimationMath::Blend(from, to, 0.5f);
		CHECK(Near(half.Translation, glm::vec3(2, 0, 0)));
		CHECK(Near(half.Scale, glm::vec3(2)));
		CHECK(SameRotation(half.Rotation, glm::angleAxis(glm::quarter_pi<float>(), glm::vec3(0, 1, 0)), 1e-4f));
		CHECK(SameRotation(AnimationMath::Blend(from, to, 1.0f).Rotation, to.Rotation));
		// Opposite signs blend along the shorter arc too.
		CHECK(SameRotation(AnimationMath::Nlerp(from.Rotation, -to.Rotation, 0.5f), half.Rotation, 1e-4f));

		// Yaw of a rotation that also pitches: the twist about +Y.
		const glm::quat yawed = glm::angleAxis(glm::radians(30.0f), glm::vec3(0, 1, 0)) * glm::angleAxis(glm::radians(-90.0f), glm::vec3(1, 0, 0));
		CHECK(AnimationMath::YawAngle(yawed) == doctest::Approx(glm::radians(30.0f)).epsilon(1e-4));
		CHECK(AnimationMath::YawAngle(glm::angleAxis(glm::radians(-170.0f), glm::vec3(0, 1, 0))) == doctest::Approx(glm::radians(-170.0f)).epsilon(1e-4));
		// A half turn about a horizontal axis has no defined twist.
		CHECK(SameRotation(AnimationMath::Twist(glm::angleAxis(glm::pi<float>(), glm::vec3(1, 0, 0)), glm::vec3(0, 1, 0)), glm::quat(1, 0, 0, 0)));

		CHECK(AnimationSampler::ClipTime(2.5f, 1.0f, true) == doctest::Approx(0.5f));
		CHECK(AnimationSampler::ClipTime(2.5f, 1.0f, false) == doctest::Approx(1.0f));
		CHECK(AnimationSampler::ClipTime(-0.25f, 1.0f, true) == doctest::Approx(0.75f));
		CHECK(AnimationSampler::ClipTime(3.0f, 0.0f, true) == 0.0f);
	}

	TEST_CASE("AnimatorController: YAML round trip with handles and text references")
	{
		AnimatorControllerData data = MakeLocomotion();
		data.States[0].Clip = AssetHandle(123456789);
		data.States[1].SpeedParameter = "Speed";
		REQUIRE(data.Normalize(nullptr).IsOk());
		const std::string yaml = AnimatorControllerSerializer::Serialize(data);
		std::vector<std::string> warnings;
		Result<AnimatorControllerData> loaded = AnimatorControllerSerializer::Deserialize(yaml, nullptr, &warnings);
		REQUIRE_MESSAGE(loaded.IsOk(), (loaded.IsOk() ? "" : loaded.GetError()));
		CHECK(warnings.empty());
		CHECK(*loaded == data);
		CHECK(AnimatorControllerSerializer::Serialize(*loaded) == yaml);
		CHECK(yaml.find("AnyState: true") != std::string::npos);
	}

	TEST_CASE("AnimatorController: normalization repairs references and numbers")
	{
		AnimatorControllerData data = MakeLocomotion();
		data.DefaultState = "Nowhere";
		data.States[1].Speed = 500.0f;
		data.States[2].SpeedParameter = "Jump"; // a trigger, not a Float
		AnimatorTransition broken;
		broken.From = "Ghost";
		broken.To = "Idle";
		broken.HasExitTime = true;
		data.Transitions.push_back(broken);
		AnimatorTransition badCondition;
		badCondition.From = "Idle";
		badCondition.To = "Jump";
		badCondition.Conditions = { { "Grounded", AnimatorConditionMode::Greater, 0.0 }, { "Missing", AnimatorConditionMode::If, 0.0 } };
		data.Transitions.push_back(badCondition);
		AnimatorTransition clamped;
		clamped.From = "Walk";
		clamped.To = "Jump";
		clamped.Duration = -2.0f;
		clamped.Offset = 3.0f;
		clamped.Conditions = { { "Combo", AnimatorConditionMode::Equals, 3.0 } };
		data.Transitions.push_back(clamped);

		std::vector<std::string> warnings;
		REQUIRE(data.Normalize(&warnings).IsOk());
		CHECK(data.DefaultState == "Idle");
		CHECK(data.States[1].Speed == 100.0f);
		CHECK(data.States[2].SpeedParameter.empty());
		REQUIRE(data.Transitions.size() == 5); // "broken" and "badCondition" (no conditions left) were removed
		CHECK(data.Transitions[4].Duration == 0.0f);
		CHECK(data.Transitions[4].Offset == 1.0f);
		CHECK(warnings.size() >= 6);

		AnimatorControllerData duplicate = MakeLocomotion();
		duplicate.States.push_back({ "Walk", 0, 1.0f, true, "" });
		CHECK(duplicate.Normalize(nullptr).IsError());
		AnimatorControllerData unnamed = MakeLocomotion();
		unnamed.Parameters.push_back({ "", AnimatorParameterType::Float, 0.0 });
		CHECK(unnamed.Normalize(nullptr).IsError());
	}

	TEST_CASE("AnimatorController: malformed files fail cleanly")
	{
		CHECK(AnimatorControllerSerializer::Deserialize("{ States: [").IsError());
		CHECK(AnimatorControllerSerializer::Deserialize("FileVersion: 1\n").IsError()); // no States
		CHECK(AnimatorControllerSerializer::Deserialize("FileVersion: 99\nStates: []\n").IsError());
		CHECK(AnimatorControllerSerializer::Deserialize("FileVersion: 1\nStates: 5\n").IsError());
		CHECK(AnimatorControllerSerializer::Deserialize("FileVersion: 1\nStates:\n  - Clip: 5\n").IsError()); // no name
		CHECK(AnimatorControllerSerializer::Deserialize("FileVersion: 1\nStates: [{Name: A}, {Name: A}]\n").IsError());
		std::string many = "FileVersion: 1\nStates:\n";
		for (size_t i = 0; i <= AnimatorControllerSerializer::MaxStates; i++)
			many += fmt::format("  - {{Name: S{}}}\n", i);
		Result<AnimatorControllerData> tooMany = AnimatorControllerSerializer::Deserialize(many);
		REQUIRE(tooMany.IsError());
		CHECK(tooMany.GetError().find("limit") != std::string::npos);

		// Unknown keys, bad enum names and bad numbers are warnings with defaults.
		std::vector<std::string> warnings;
		Result<AnimatorControllerData> lenient = AnimatorControllerSerializer::Deserialize(
			"FileVersion: 1\nColour: red\nParameters: [{Name: P, Type: Vector}]\nStates: [{Name: A, Speed: fast}]\nTransitions: [{From: A, To: A, HasExitTime: true, Conditions: [{Parameter: P, Mode: Sideways}]}]\n", nullptr, &warnings);
		REQUIRE(lenient.IsOk());
		CHECK(lenient->Parameters[0].Type == AnimatorParameterType::Float);
		CHECK(lenient->States[0].Speed == 1.0f);
		CHECK(lenient->Transitions.size() == 1);
		CHECK(lenient->Transitions[0].Conditions.empty()); // "If" cannot test a Float
		CHECK(warnings.size() >= 4);
	}

	TEST_CASE("AnimatorStateMachine: entry state, parameters and conditions")
	{
		AnimatorStateMachine machine;
		machine.Reset(MakeLocomotion(), LocomotionDurations);
		CHECK(machine.GetStateName(machine.GetCurrentState()) == "Idle");
		CHECK(*machine.GetBool("Grounded"));
		CHECK(*machine.GetInteger("Combo") == 2);

		machine.Update(0.5f);
		CHECK(machine.GetNormalizedTime() == doctest::Approx(0.25f)); // 0.5 s of a 2 s clip
		CHECK_FALSE(machine.IsInTransition());

		REQUIRE(machine.SetFloat("Speed", 1.0).IsOk());
		machine.Update(0.1f);
		CHECK(machine.IsInTransition());
		CHECK(machine.GetStateName(machine.GetNextState()) == "Walk");
		CHECK(machine.GetStateName(machine.GetCurrentState()) == "Idle");

		// Errors name the parameter and the problem.
		Result<void> wrongType = machine.SetBool("Speed", true);
		REQUIRE(wrongType.IsError());
		CHECK(wrongType.GetError().find("is a Float, not a Bool") != std::string::npos);
		CHECK(machine.SetFloat("Nope", 1.0).IsError());
		CHECK(machine.SetFloat("Speed", std::numeric_limits<double>::infinity()).IsError());
		CHECK(machine.SetInteger("Combo", int64_t(1) << 60).IsError());
		CHECK(machine.GetFloat("Jump").IsError());
	}

	TEST_CASE("AnimatorStateMachine: crossfade weights, triggers and any-state transitions")
	{
		AnimatorStateMachine machine;
		machine.Reset(MakeLocomotion(), LocomotionDurations);
		REQUIRE(machine.SetFloat("Speed", 1.0).IsOk());
		machine.Update(0.0f); // fires Idle -> Walk (0.5 s)
		REQUIRE(machine.IsInTransition());
		machine.Update(0.25f);
		std::span<const AnimatorActiveState> active = machine.GetActiveStates();
		REQUIRE(active.size() == 2);
		CHECK(active[0].State == machine.FindState("Idle"));
		CHECK(active[0].Weight == doctest::Approx(0.5f));
		CHECK(active[1].Weight == doctest::Approx(0.5f));
		CHECK(active[1].Time == doctest::Approx(0.25f));
		machine.Update(0.25f);
		CHECK_FALSE(machine.IsInTransition());
		CHECK(machine.GetStateName(machine.GetCurrentState()) == "Walk");
		CHECK(machine.GetActiveStates().size() == 1);

		// The trigger fires the any-state transition once and is consumed.
		REQUIRE(machine.SetTrigger("Jump").IsOk());
		machine.Update(0.01f);
		CHECK(machine.GetStateName(machine.GetNextState()) == "Jump");
		machine.Update(0.1f); // crossfade done
		CHECK(machine.GetStateName(machine.GetCurrentState()) == "Jump");
		// Jump is a 0.5 s one-shot: at its end the exit-time transition returns to Idle.
		machine.Update(0.3f);
		CHECK(machine.GetStateName(machine.GetCurrentState()) == "Jump");
		machine.Update(0.2f);
		CHECK(machine.GetStateName(machine.GetCurrentState()) == "Idle");

		// A trigger nobody consumes can be reset (Speed 0: Idle stays).
		REQUIRE(machine.SetFloat("Speed", 0.0).IsOk());
		REQUIRE(machine.SetTrigger("Jump").IsOk());
		REQUIRE(machine.ResetTrigger("Jump").IsOk());
		machine.Update(0.01f);
		CHECK_FALSE(machine.IsInTransition());
	}

	TEST_CASE("AnimatorStateMachine: exit time crossings on looping states")
	{
		AnimatorControllerData data;
		data.States = { { "Loop", 0, 1.0f, true, "" }, { "Next", 0, 1.0f, true, "" } };
		data.Parameters = { { "Go", AnimatorParameterType::Bool, 0.0 } };
		AnimatorTransition transition;
		transition.From = "Loop";
		transition.To = "Next";
		transition.Duration = 0.0f;
		transition.HasExitTime = true;
		transition.ExitTime = 0.75f;
		transition.Conditions = { { "Go", AnimatorConditionMode::If, 0.0 } };
		data.Transitions = { transition };
		const std::vector<float> durations = { 1.0f, 1.0f };

		AnimatorStateMachine machine;
		machine.Reset(data, durations);
		machine.Update(0.8f); // crosses 0.75 with Go false: no transition
		CHECK(machine.GetStateName(machine.GetCurrentState()) == "Loop");
		REQUIRE(machine.SetBool("Go", true).IsOk());
		machine.Update(0.5f); // 0.8 -> 1.3: no crossing of 0.75 + k
		CHECK(machine.GetStateName(machine.GetCurrentState()) == "Loop");
		machine.Update(0.5f); // 1.3 -> 1.8 crosses 1.75
		CHECK(machine.GetStateName(machine.GetCurrentState()) == "Next");
	}

	TEST_CASE("AnimatorStateMachine: interruptions start from a snapshot, Play and CrossFade validate")
	{
		AnimatorStateMachine machine;
		machine.Reset(MakeLocomotion(), LocomotionDurations);
		REQUIRE(machine.CrossFade("Walk", 1.0f).IsOk());
		CHECK_FALSE(machine.ConsumeSnapshotRequest()); // from the playing state, no snapshot
		machine.Update(0.5f);
		REQUIRE(machine.CrossFade("Jump", 0.5f).IsOk());
		CHECK(machine.ConsumeSnapshotRequest());
		CHECK_FALSE(machine.ConsumeSnapshotRequest()); // once
		std::span<const AnimatorActiveState> active = machine.GetActiveStates();
		REQUIRE(active.size() == 2);
		CHECK(active[0].State == AnimatorActiveState::Snapshot);
		CHECK(machine.GetStateName(machine.GetCurrentState()) == "Jump");

		REQUIRE(machine.Play("Walk", 0.5f).IsOk());
		CHECK_FALSE(machine.IsInTransition());
		CHECK(machine.GetNormalizedTime() == doctest::Approx(0.5f));
		CHECK(machine.Play("Fly").IsError());
		CHECK(machine.Play("Walk", -1.0f).IsError());
		CHECK(machine.CrossFade("Walk", std::numeric_limits<float>::quiet_NaN()).IsError());
		// A zero-length crossfade plays at once.
		REQUIRE(machine.CrossFade("Idle", 0.0f).IsOk());
		CHECK_FALSE(machine.IsInTransition());
		// Crossfading into the playing state restarts it from a snapshot.
		REQUIRE(machine.CrossFade("Idle", 0.2f).IsOk());
		CHECK(machine.ConsumeSnapshotRequest());
	}

	TEST_CASE("AnimatorStateMachine: rebuild keeps parameter values and the current state")
	{
		AnimatorStateMachine machine;
		machine.Reset(MakeLocomotion(), LocomotionDurations);
		REQUIRE(machine.SetFloat("Speed", 0.3).IsOk());
		REQUIRE(machine.Play("Walk", 0.5f).IsOk());

		AnimatorControllerData changed = MakeLocomotion();
		changed.Parameters[0].Default = 9.0; // the value set at run time wins
		changed.Parameters[3].Type = AnimatorParameterType::Float; // a changed type takes the new default
		changed.States.insert(changed.States.begin(), { "Crouch", 0, 1.0f, true, "" });
		machine.Rebuild(changed, std::vector<float>{ 1.0f, 2.0f, 1.0f, 0.5f });
		CHECK(*machine.GetFloat("Speed") == doctest::Approx(0.3));
		CHECK(*machine.GetFloat("Combo") == doctest::Approx(2.0));
		CHECK(machine.GetStateName(machine.GetCurrentState()) == "Walk");
		CHECK(machine.GetNormalizedTime() == doctest::Approx(0.5f));

		// A state without a clip lasts one second.
		AnimatorStateMachine empty;
		AnimatorControllerData single;
		single.States = { { "Only", 0, 2.0f, true, "" } };
		empty.Reset(single, std::vector<float>{ 0.0f });
		empty.Update(0.25f);
		CHECK(empty.GetNormalizedTime() == doctest::Approx(0.5f)); // speed 2
	}

	TEST_CASE("AnimatorStateMachine: speed multipliers are clamped, times stay exact for days, tiny clips are poses")
	{
		AnimatorControllerData data;
		data.Parameters = { { "Mul", AnimatorParameterType::Float, 1.0 } };
		data.States = { { "Run", 0, 1.0f, true, "Mul" }, { "Blink", 0, 1.0f, true, "" } };
		REQUIRE(data.Normalize(nullptr).IsOk());

		// A huge multiplier is clamped (a float cast of 1e300 is undefined, and the time would become inf).
		AnimatorStateMachine machine;
		machine.Reset(data, std::vector<float>{ 1.0f, 1.0f });
		REQUIRE(machine.SetFloat("Mul", 1e300).IsOk());
		machine.Update(0.01f);
		CHECK(machine.GetNormalizedTime() == doctest::Approx(0.01 * AnimatorStateMachine::MaxSpeedMultiplier));
		REQUIRE(machine.SetFloat("Mul", -5.0).IsOk());
		machine.Update(0.5f);
		CHECK(machine.GetNormalizedTime() == doctest::Approx(1.0)); // negative speeds stop the state

		// About six days at 60 fps: a float time would no longer advance by a frame.
		REQUIRE(machine.SetFloat("Mul", 1.0).IsOk());
		REQUIRE(machine.Play("Run", 524288.0f).IsOk());
		machine.Update(1.0f / 60.0f);
		CHECK(machine.GetNormalizedTime() - 524288.0 == doctest::Approx(1.0 / 60.0).epsilon(1e-6));

		// A clip shorter than AnimationClip::MinDuration plays as a pose: its state lasts one second.
		AnimatorStateMachine tiny;
		tiny.Reset(data, std::vector<float>{ 1e-4f, 1.0f });
		tiny.Update(0.5f);
		CHECK(tiny.GetNormalizedTime() == doctest::Approx(0.5));
		CHECK(AnimationSampler::ClipTime(0.5, 1e-4f, true) == 0.0f);
		CHECK(AnimationSampler::ClipTime(524288.0 + 0.25, 1.0f, true) == doctest::Approx(0.25f));
	}

	TEST_CASE("AnimatorController: out-of-range numbers in files are clamped without undefined casts")
	{
		const std::string yaml = "FileVersion: 1\nStates:\n  - Name: Fast\n    Speed: 1e300\nTransitions:\n  - From: Fast\n    To: Fast\n    Duration: -1e300\n"
								 "    HasExitTime: true\n    ExitTime: 1e300\n    Offset: 1e300\n";
		std::vector<std::string> warnings;
		Result<AnimatorControllerData> loaded = AnimatorControllerSerializer::Deserialize(yaml, nullptr, &warnings);
		REQUIRE_MESSAGE(loaded.IsOk(), (loaded.IsOk() ? "" : loaded.GetError()));
		REQUIRE(loaded->States.size() == 1);
		CHECK(loaded->States[0].Speed == 100.0f);
		REQUIRE(loaded->Transitions.size() == 1);
		CHECK(loaded->Transitions[0].Duration == 0.0f);
		CHECK(loaded->Transitions[0].ExitTime == 1.0e6f);
		CHECK(loaded->Transitions[0].Offset == 1.0f);
		CHECK(warnings.size() >= 4);
	}
}
