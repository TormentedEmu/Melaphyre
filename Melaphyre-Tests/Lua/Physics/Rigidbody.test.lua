-- Rigidbody and CharacterController methods (registered by the Physics module as component methods)
-- called from Lua. Bodies added while the scene runs are created at the next fixed step.

local FixedStep = 1 / 60

local function MakeBody(name, position, kinematic)
	local entity = Scene.CreateEntity(name)
	entity.transform.position = position
	entity:AddComponent("BoxCollider")
	local body = entity:AddComponent("Rigidbody")
	body.useGravity = false
	body.isKinematic = kinematic or false
	body.interpolate = false -- transforms show the latest physics step
	Test.StepFrames(1)
	return entity, body
end

describe("Rigidbody methods", function()
	it("set and read linear and angular velocity", function()
		local entity, body = MakeBody("Mover", Vec3(0, 10, 0))
		body:SetVelocity(Vec3(1, 0, 0))
		expect(body:GetVelocity()):toBeNear(Vec3(1, 0, 0), 1e-4)
		body:SetAngularVelocity(Vec3(0, 2, 0))
		expect(body:GetAngularVelocity()):toBeNear(Vec3(0, 2, 0), 1e-3)
		Test.StepFrames(1)
		expect(entity.transform.position.x > 0):toBe(true)
	end)

	it("apply forces and torques with Unity force modes", function()
		local _, body = MakeBody("Pushed", Vec3(5, 10, 0))
		body:AddForce(Vec3(0, 0, 5), "VelocityChange")
		Test.StepFrames(1)
		expect(body:GetVelocity()):toBeNear(Vec3(0, 0, 5), 0.1)

		body:AddTorque(Vec3(0, 1, 0), "VelocityChange")
		Test.StepFrames(1)
		expect(body:GetAngularVelocity().y):toBeNear(1, 0.1)

		local _, spun = MakeBody("Spun", Vec3(-5, 10, 0))
		spun:AddForceAtPosition(Vec3(0, 0, 10), Vec3(-4.5, 10, 0), "Impulse")
		Test.StepFrames(1)
		expect(spun:GetAngularVelocity().magnitude > 0):toBe(true)
		expect(spun:GetVelocity().z > 0):toBe(true)

		expect(function() body:AddForce(Vec3(1, 0, 0), "Sideways") end):toFail("force mode")
	end)

	it("use the Force mode when the mode is omitted (regression)", function()
		-- Omitted trailing arguments arrive as nil values: they used to fail "the force mode must be...".
		local _, body = MakeBody("DefaultMode", Vec3(10, 10, 0))
		body:AddForce(Vec3(0, 0, 60))
		body:AddTorque(Vec3(0, 0, 0))
		body:AddForceAtPosition(Vec3(0, 0, 0), Vec3(10, 10, 0))
		Test.StepFrames(1)
		-- One fixed step of 60 N on 1 kg.
		expect(body:GetVelocity()):toBeNear(Vec3(0, 0, 1), 0.05)
	end)

	it("move kinematic bodies to a pose at the next step", function()
		local entity, body = MakeBody("Platform", Vec3(0, 20, 0), true)
		body:MovePosition(Vec3(3, 20, 0))
		body:MoveRotation(Quat.Euler(0, 90, 0))
		Test.StepFrames(2)
		expect(entity.transform.position):toBeNear(Vec3(3, 20, 0), 1e-3)
		expect(entity.transform.eulerAngles.y):toBeNear(90, 0.1)
	end)

	it("sleep and wake up", function()
		local _, body = MakeBody("Sleeper", Vec3(0, 30, 0))
		body:Sleep()
		expect(body:IsSleeping()):toBe(true)
		body:WakeUp()
		expect(body:IsSleeping()):toBe(false)
	end)
end)

describe("CharacterController methods", function()
	it("move onto the ground and report grounded state and velocity", function()
		local ground = Scene.CreateEntity("CharacterGround")
		ground.transform.position = Vec3(100, -0.5, 0)
		ground:AddComponent("BoxCollider").size = Vec3(20, 1, 20)

		local character = Scene.CreateEntity("Walker")
		character.transform.position = Vec3(100, 2, 0)
		local controller = character:AddComponent("CharacterController")
		Test.StepFrames(1)

		local grounded = false
		for _ = 1, 120 do
			controller:Move(Vec3(0, -0.2, 0), FixedStep)
			if controller:IsGrounded() then
				grounded = true
				break
			end
		end
		expect(grounded):toBe(true)

		controller:Move(Vec3(0.1, 0, 0), FixedStep)
		expect(controller:GetVelocity().x > 0):toBe(true)
	end)

	it("ride the platform they stand on, and tell its velocity", function()
		local platform = Scene.CreateEntity("RiddenPlatform")
		platform.transform.position = Vec3(300, -0.5, 0)
		platform:AddComponent("BoxCollider").size = Vec3(10, 1, 10)
		local body = platform:AddComponent("Rigidbody")
		body.isKinematic = true
		local character = Scene.CreateEntity("Rider")
		character.transform.position = Vec3(300, 1.05, 0)
		local controller = character:AddComponent("CharacterController")
		expect(controller.rideMovingGround):toBe(true)

		local x = 300
		local function frames(count, speed)
			for _ = 1, count do
				x = x + speed * FixedStep
				body:MovePosition(Vec3(x, -0.5, 0))
				Test.StepFrames(1)
				controller:Move(Vec3(0, -1, 0) * FixedStep, FixedStep)
			end
		end
		frames(30, 0)
		expect(controller:IsGrounded()):toBe(true)
		expect(controller:GetGroundVelocity()):toBeNear(Vec3.zero, 1e-3)
		frames(60, 2)
		expect(controller:GetGroundVelocity()):toBeNear(Vec3(2, 0, 0), 0.05)
		expect(controller:GetVelocity().x):toBeNear(0, 0.05)
		expect(character.transform.position.x - platform.transform.position.x):toBeNear(0, 0.05)

		controller.rideMovingGround = false
		local left = character.transform.position.x
		frames(30, 2)
		expect(character.transform.position.x):toBeNear(left, 0.01)
		expect(controller:GetGroundVelocity()):toBeNear(Vec3(2, 0, 0), 0.05)
	end)

	it("cover the fixed step when Move is called from OnFixedUpdate without a deltaTime (regression)", function()
		local character = Scene.CreateEntity("FixedWalker")
		character.transform.position = Vec3(200, 50, 0)
		character:AddComponent("CharacterController")
		local mover = character:AddScript("Assets/Scripts/FixedMover.lua")
		Test.StepFrames(1)
		-- Two fixed steps per frame: the frame's deltaTime is twice the fixed step.
		Time.timeScale = 2
		Test.StepFrames(1)
		Time.timeScale = 1
		expect(mover.inFixedStep):toBe(true)
		expect(mover.inFixedStepDuringUpdate):toBe(false)
		expect(mover.velocity):toBeNear(Vec3(0.05 / FixedStep, 0, 0), 1e-3)

		-- Outside OnFixedUpdate the move covers the frame.
		expect(Time.inFixedTimeStep):toBe(false)
		local controller = character:GetComponent("CharacterController")
		controller:Move(Vec3(0.05, 0, 0))
		expect(controller:GetVelocity()):toBeNear(Vec3(0.05 / Time.deltaTime, 0, 0), 1e-3)
		character:Destroy()
	end)
end)
