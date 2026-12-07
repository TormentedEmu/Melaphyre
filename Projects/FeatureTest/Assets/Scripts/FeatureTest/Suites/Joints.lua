-- Physics joints: the authored joints near x = -20 (a door, a slider, a rope, a socket, an arm and a glued
-- box hanging from the kinematic "Joint Frame"), every field read and written back, the joint methods and a
-- joint that breaks at run time (OnJointBreak, the component removed).
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect = T.describe, T.it, T.expect

local CommonFields = { "connectedBody", "anchor", "autoConfigureConnectedAnchor", "connectedAnchor", "breakForce", "breakTorque", "enableCollision" }

local Fields = {
	FixedJoint = {},
	HingeJoint = { "axis", "useLimits", "minAngle", "maxAngle", "useMotor", "motorTargetVelocity", "motorMaxTorque", "useSpring", "springTargetAngle", "springFrequency", "springDamping", "frictionTorque" },
	SliderJoint = { "axis", "useLimits", "minDistance", "maxDistance", "useMotor", "motorTargetVelocity", "motorMaxForce", "frictionForce" },
	DistanceJoint = { "minDistance", "maxDistance", "springFrequency", "springDamping" },
	PointJoint = {},
	SwingTwistJoint = { "twistAxis", "swingAxis", "normalConeAngle", "planeConeAngle", "twistMinAngle", "twistMaxAngle", "frictionTorque" },
}

local Owners = {
	FixedJoint = "Glued Box",
	HingeJoint = "Hinge Door",
	SliderJoint = "Slider Block",
	DistanceJoint = "Rope Ball",
	PointJoint = "Socket Ball",
	SwingTwistJoint = "Ragdoll Arm",
}

local function Joint(name)
	return Scene.FindEntityByName(Owners[name]):GetComponent(name)
end

describe("Joints", function()
	it("keeps every field through a read and a write", function()
		for name, fields in pairs(Fields) do
			local joint = Joint(name)
			expect(joint ~= nil):toBe(true)
			for _, list in ipairs({ CommonFields, fields }) do
				for _, field in ipairs(list) do
					local value = joint[field]
					joint[field] = value
					expect(joint[field]):toEqual(value)
				end
			end
		end
		expect(Joint("HingeJoint").connectedBody.name):toBe("Joint Frame")
		expect(Joint("SliderJoint").connectedBody):toBeNil()
		-- Out-of-range values are clamped to the field's range.
		local hinge = Joint("HingeJoint")
		hinge.maxAngle = 200
		expect(hinge.maxAngle):toBe(180)
		hinge.maxAngle = 60
		expect(function() hinge.axis = "up" end):toFail()
	end)

	it("simulates the authored joints and reports their state", function()
		Coroutine.WaitForFrames(90)
		for name in pairs(Fields) do
			local joint = Joint(name)
			expect(joint:IsConnected()):toBe(true)
			-- Every authored joint carries its body's weight.
			expect(joint:GetForce() > 1):toBe(true)
			expect(joint:GetTorque() >= 0):toBe(true)
		end
		-- The door's motor pushes it against its limit.
		expect(Joint("HingeJoint"):GetTorque() > 0):toBe(true)
		expect(Joint("HingeJoint"):GetAngle()):toBeNear(60, 2)
		expect(Joint("SliderJoint"):GetPosition()):toBeNear(0.5, 0.05)
		expect(Joint("DistanceJoint"):GetDistance()):toBeNear(1.5, 0.05)
		-- Held by the frame: the glued box stays where it was.
		expect(Scene.FindEntityByName("Glued Box").transform.position):toBeNear(Vec3(-20, 5, 0), 0.05)
		expect(function() Joint("HingeJoint"):GetAngle(1) end):toFail("argument")
	end)

	it("breaks a joint past its break force", function()
		local weight = Scene.CreateEntity("Breaking Weight")
		weight.transform.position = Vec3(-30, 5, 0)
		weight:AddComponent("BoxCollider")
		local body = weight:AddComponent("Rigidbody")
		body.mass = 10
		local probe = weight:AddScript("Assets/Scripts/FeatureTest/Behaviours/JointBreakProbe.lua")
		weight:AddComponent("PointJoint").breakForce = 20
		Coroutine.WaitForFrames(3)
		expect(#probe.breaks):toBe(1)
		expect(probe.breaks[1].joint):toBe("PointJoint")
		expect(probe.breaks[1].force > 20):toBe(true)
		expect(weight:GetComponent("PointJoint")):toBeNil()
		weight:Destroy()
	end)
end)
