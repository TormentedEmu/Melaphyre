-- Joint components from Lua: fields through reflection, the joint methods, and OnJointBreak. Joints added
-- while the scene runs are made at the next fixed step.

local function MakeBody(name, position, size)
	local entity = Scene.CreateEntity(name)
	entity.transform.position = position
	entity:AddComponent("BoxCollider").size = size or Vec3(0.5, 0.5, 0.5)
	entity:AddComponent("Rigidbody").interpolate = false
	return entity
end

describe("Joints", function()
	it("swing a hinge to its limit and report angle, force and torque", function()
		local door = MakeBody("Door", Vec3(100.5, 1, 0), Vec3(1, 2, 0.1))
		local hinge = door:AddComponent("HingeJoint")
		hinge.anchor = Vec3(-0.5, 0, 0)
		hinge.axis = Vec3(0, 1, 0)
		hinge.useLimits = true
		hinge.minAngle = 0
		hinge.maxAngle = 45
		hinge.useMotor = true
		hinge.motorTargetVelocity = 90
		hinge.motorMaxTorque = 500
		expect(hinge:IsConnected()):toBe(false)
		Test.StepFrames(90)
		expect(hinge:IsConnected()):toBe(true)
		expect(hinge:GetAngle()):toBeNear(45, 1.5)
		expect(hinge:GetTorque() > 0):toBe(true)
		expect(hinge:GetForce() >= 0):toBe(true)
		expect(function() hinge:GetAngle(1) end):toFail("takes 0 argument(s)")
		door:Destroy()
	end)

	it("slide, keep distances and hold every other joint type", function()
		local drawer = MakeBody("Drawer", Vec3(110, 5, 0))
		drawer:GetComponent("Rigidbody").useGravity = false
		local slider = drawer:AddComponent("SliderJoint")
		slider.useMotor = true
		slider.motorTargetVelocity = 1
		slider.useLimits = true
		slider.maxDistance = 0.5

		local ball = MakeBody("Ball", Vec3(115, 4, 0))
		local rope = ball:AddComponent("DistanceJoint")
		rope.connectedAnchor = Vec3(115, 5, 0)
		rope.minDistance = 0
		rope.maxDistance = 1

		local base = MakeBody("Base", Vec3(120, 5, 0))
		base:GetComponent("Rigidbody").isKinematic = true
		local glued = MakeBody("Glued", Vec3(120, 4, 0))
		glued:AddComponent("FixedJoint").connectedBody = base
		local socket = MakeBody("Socket", Vec3(121, 4, 0))
		local point = socket:AddComponent("PointJoint")
		point.connectedBody = base
		point.anchor = Vec3(-1, 1, 0)
		local limb = MakeBody("Limb", Vec3(122, 4, 0))
		local shoulder = limb:AddComponent("SwingTwistJoint")
		shoulder.connectedBody = base
		shoulder.normalConeAngle = 20
		shoulder.planeConeAngle = 20

		Test.StepFrames(60)
		expect(slider:IsConnected()):toBe(true)
		expect(slider:GetPosition()):toBeNear(0.5, 0.02)
		-- The slider carries the drawer's weight (1 kg: about 9.8 N).
		expect(slider:GetForce() > 5):toBe(true)
		expect(slider:GetTorque() >= 0):toBe(true)
		expect(rope:GetDistance()):toBeNear(1, 0.02)
		expect(rope:IsConnected()):toBe(true)
		expect(rope:GetForce() > 0):toBe(true)
		expect(rope:GetTorque()):toBe(0)
		local fixed = glued:GetComponent("FixedJoint")
		expect(fixed:IsConnected()):toBe(true)
		expect(fixed:GetForce() > 5):toBe(true)
		expect(fixed:GetTorque() >= 0):toBe(true)
		expect(glued.transform.position):toBeNear(Vec3(120, 4, 0), 0.01)
		expect(point:IsConnected()):toBe(true)
		expect(point:GetForce() > 0):toBe(true)
		expect(point:GetTorque()):toBe(0)
		expect(shoulder:IsConnected()):toBe(true)
		expect(shoulder:GetForce() > 0):toBe(true)
		expect(shoulder:GetTorque() >= 0):toBe(true)
		for _, entity in ipairs({ drawer, ball, base, glued, socket, limb }) do
			entity:Destroy()
		end
	end)

	it("break past their break force, call OnJointBreak and remove the joint", function()
		local weight = MakeBody("Weight", Vec3(130, 5, 0))
		weight:GetComponent("Rigidbody").mass = 10
		local probe = weight:AddScript("Assets/Scripts/JointBreakProbe.lua")
		local joint = weight:AddComponent("PointJoint")
		joint.breakForce = 20
		Test.StepFrames(3)
		expect(#probe.breaks):toBe(1)
		expect(probe.breaks[1].joint):toBe("PointJoint")
		expect(probe.breaks[1].connectedBody):toBeNil()
		expect(probe.breaks[1].force > 20):toBe(true)
		expect(probe.breaks[1].torque >= 0):toBe(true)
		expect(weight:GetComponent("PointJoint")):toBeNil()
		weight:Destroy()
	end)
end)
