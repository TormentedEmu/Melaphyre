#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Physics/JointComponents.h"
#include "Melaphyre/Scene/Scene.h"

#include <string>

// joints.create and joints.list (Docs/Design/Joints.md §6): joints placed from world positions, undo, and the
// play scene's joint state.

using namespace Melaphyre;

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: joints.create places joints from world positions and joints.list reports them")
	{
		Tests::EditorFixture fixture;
		fixture.CreateEntity(Json{ { "name", "Frame" }, { "preset", "Cube" }, { "position", Json::array({ 0, 2, 0 }) } });
		fixture.CreateEntity(Json{ { "name", "Door" }, { "preset", "Cube" }, { "position", Json::array({ 1, 2, 0 }) } });
		fixture.Call("component.add", Json{ { "entities", Json::array({ "Frame", "Door" }) }, { "component", "Rigidbody" } });
		fixture.Call("component.set", Json{ { "entities", Json::array({ "Frame" }) }, { "component", "Rigidbody" }, { "values", Json{ { "IsKinematic", true } } } });
		// Without a Rigidbody: refused with a hint.
		fixture.CreateEntity(Json{ { "name", "Loose" }, { "preset", "Cube" } });
		fixture.Fail("joints.create", Json{ { "entity", "Loose" }, { "type", "Hinge" } }, ErrorCode::ComponentMissing);
		fixture.Fail("joints.create", Json{ { "entity", "Door" }, { "type", "Hinge" }, { "connectedBody", "Door" } }, ErrorCode::InvalidValue);
		fixture.Fail("joints.create", Json{ { "entity", "Door" }, { "type", "Hinge" }, { "axis", Json::array({ 0, 0, 0 }) } }, ErrorCode::InvalidValue);
		// Past the float range: refused, not cast.
		fixture.Fail("joints.create", Json{ { "entity", "Door" }, { "type", "Hinge" }, { "anchor", Json::array({ 1e300, 0, 0 }) } }, ErrorCode::InvalidValue);
		fixture.Fail("joints.create", Json{ { "entity", "Door" }, { "type", "Hinge" }, { "values", Json{ { "Spin", 1 } } } }, ErrorCode::FieldNotFound);

		const size_t history = fixture.GetEditor().GetUndo().GetHistory().size();
		Json joint = fixture.Call("joints.create", Json{ { "entity", "Door" }, { "type", "Hinge" }, { "connectedBody", "Frame" }, { "anchor", Json::array({ 0.5, 2, 0 }) }, { "axis", Json::array({ 0, 1, 0 }) }, { "values", Json{ { "UseLimits", true }, { "MaxAngle", 80 } } } });
		CHECK(joint["type"] == "HingeJoint");
		CHECK(joint["connectedBody"]["name"] == "Frame");
		CHECK(joint["anchor"] == Json::parse("[0.5, 2.0, 0.0]"));
		const Json hinge = fixture.Component("Door", "HingeJoint");
		CHECK(hinge["Anchor"] == Json::parse("[-0.5, 0.0, 0.0]"));
		CHECK(hinge["Axis"] == Json::parse("[0.0, 1.0, 0.0]"));
		CHECK(hinge["UseLimits"] == true);
		CHECK(hinge["MaxAngle"].get<double>() == doctest::Approx(80.0));
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == history + 1);

		// Distance joints get an explicit connected anchor (the connected entity's origin by default).
		joint = fixture.Call("joints.create", Json{ { "entity", "Door" }, { "type", "Distance" }, { "connectedBody", "Frame" } });
		CHECK(joint["connectedAnchor"] == Json::parse("[0.0, 2.0, 0.0]"));
		CHECK(fixture.Component("Door", "DistanceJoint")["AutoConfigureConnectedAnchor"] == false);

		Json list = fixture.Call("joints.list");
		REQUIRE(list["joints"].size() == 2);
		CHECK(list["joints"][0]["type"] == "HingeJoint");
		CHECK_FALSE(list["joints"][0].contains("connected"));
		CHECK(fixture.Call("joints.list", Json{ { "entities", Json::array({ "Frame" }) } })["joints"].empty());

		fixture.Call("editor.undo");
		CHECK(fixture.Call("joints.list")["joints"].size() == 1);

		// In play mode the list says what the simulation does.
		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Call("play.step", Json{ { "frames", 30 } });
		list = fixture.Call("joints.list");
		REQUIRE(list["joints"].size() == 1);
		CHECK(list["joints"][0]["connected"] == true);
		CHECK(list["joints"][0].contains("angle"));
		CHECK(list["joints"][0]["force"].get<double>() >= 0.0);
		fixture.Call("play.stop");
	}
}
