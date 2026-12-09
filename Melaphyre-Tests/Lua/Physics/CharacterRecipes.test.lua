-- The two player recipes of Docs/ScriptingAPI.md ("Gravity, floors and jumping") on a platform, driven by
-- injected keys: they land, walk, turn, jump to their height, bump their head and fall off the edge.

local function Release()
	for _, key in ipairs({ Key.W, Key.A, Key.S, Key.D, Key.Space }) do
		Test.InjectKey(key, false)
	end
end

local function MakePlatform(name, center)
	-- A 10 x 10 metre platform whose top is at y = 0, and a low ceiling over its far (-Z) end.
	local platform = Scene.CreateEntity(name)
	platform.transform.position = center + Vec3(0, -0.5, 0)
	platform:AddComponent("BoxCollider").size = Vec3(10, 1, 10)
	local ceiling = Scene.CreateEntity(name .. " Ceiling")
	ceiling.transform.position = center + Vec3(0, 2.75, -4)
	ceiling:AddComponent("BoxCollider").size = Vec3(10, 0.5, 2)
	return platform
end

local function Hold(key, frames)
	Test.InjectKey(key, true)
	Test.StepFrames(frames)
	Test.InjectKey(key, false)
	Test.StepFrames(1)
end

-- The highest the entity's feet get in the frames after a tap of Jump.
local function JumpPeak(entity, frames)
	Test.InjectKey(Key.Space, true)
	Test.StepFrames(1)
	Test.InjectKey(Key.Space, false)
	local peak = entity.transform.position.y
	for _ = 1, frames do
		Test.StepFrames(1)
		peak = math.max(peak, entity.transform.position.y)
	end
	return peak
end

describe("The CharacterController player recipe", function()
	local origin = Vec3(0, 0, 0)
	local player, script, controller

	beforeEach(function()
		MakePlatform("Controller Platform", origin)
		player = Scene.CreateEntity("Controller Player")
		player.transform.position = origin + Vec3(0, 1.8, 0)
		controller = player:AddComponent("CharacterController")
		controller.height = 1.8
		controller.radius = 0.3
		controller.center = Vec3(0, 0.9, 0)                          -- the entity's origin is at the feet
		script = player:AddScript("Assets/Scripts/Recipes/ControllerPlayer.lua")
	end)
	afterEach(function()
		Release()
		player:Destroy()
		Test.StepFrames(1)
	end)

	it("falls onto the platform and stands on it", function()
		expect(controller:IsGrounded()):toBe(false)
		Test.StepFrames(20)
		expect(player.transform.position.y < 1.8):toBe(true)
		expect(player.transform.position.y > 0.2):toBe(true)
		Test.StepFrames(70)
		expect(controller:IsGrounded()):toBe(true)
		expect(player.transform.position):toBeNear(origin, 0.01)
		expect(script.verticalSpeed):toBe(-2)
	end)

	it("walks at its speed along the world's axes and turns to face where it goes", function()
		Test.StepFrames(90)
		Hold(Key.D, 30)                                              -- half a second to the right
		expect(player.transform.position.x):toBeNear(2.5, 0.2)
		expect(player.transform.position.z):toBeNear(0, 0.01)
		expect(player.transform.position.y):toBeNear(0, 0.01)
		expect(Quat.Angle(player.transform.rotation, Quat.LookRotation(Vec3.right)) < 0.1):toBe(true)
		Hold(Key.W, 30)                                              -- then away from the camera, along -Z
		expect(player.transform.position.z):toBeNear(-2.5, 0.2)
		expect(player.transform.position.x):toBeNear(2.5, 0.2)
		expect(Quat.Angle(player.transform.rotation, Quat.LookRotation(Vec3.forward)) < 0.1):toBe(true)
		-- Without input it stands still and keeps facing the same way.
		local before = player.transform.position
		Test.StepFrames(30)
		expect(player.transform.position):toBeNear(before, 1e-4)
		expect(Quat.Angle(player.transform.rotation, Quat.LookRotation(Vec3.forward)) < 0.1):toBe(true)
		expect(controller:IsGrounded()):toBe(true)
	end)

	it("jumps to its jump height, only from the ground, and lands again", function()
		Test.StepFrames(90)
		local peak = JumpPeak(player, 80)
		expect(peak):toBeNear(script.jumpHeight, 0.1)
		expect(controller:IsGrounded()):toBe(true)
		expect(player.transform.position.y):toBeNear(0, 0.01)
		-- A second press in the air does nothing.
		Test.InjectKey(Key.Space, true)
		Test.StepFrames(10)
		Test.InjectKey(Key.Space, false)
		Test.StepFrames(1)
		expect(controller:IsGrounded()):toBe(false)
		local rising = script.verticalSpeed
		Test.InjectKey(Key.Space, true)
		Test.StepFrames(1)
		Test.InjectKey(Key.Space, false)
		expect(script.verticalSpeed < rising):toBe(true)
	end)

	it("stops rising when it bumps its head, and falls when it walks off the edge", function()
		Test.StepFrames(90)
		Hold(Key.W, 45)                                              -- under the ceiling (its underside is at 2.5)
		expect(player.transform.position.z):toBeNear(-3.75, 0.3)
		local peak = JumpPeak(player, 80)
		expect(peak < 0.75):toBe(true)                               -- the head (1.8 high) stops at 2.5
		expect(peak > 0.5):toBe(true)
		expect(controller:IsGrounded()):toBe(true)
		Hold(Key.D, 90)                                              -- off the right edge
		expect(player.transform.position.x > 5):toBe(true)
		expect(player.transform.position.y < -1):toBe(true)
		expect(controller:IsGrounded()):toBe(false)
	end)
end)

describe("The Rigidbody player recipe", function()
	local origin = Vec3(100, 0, 0)
	local player, script, body

	beforeEach(function()
		MakePlatform("Rigidbody Platform", origin)
		player = Scene.CreateEntity("Rigidbody Player")
		player.transform.position = origin + Vec3(0, 1.8, 0)
		local capsule = player:AddComponent("CapsuleCollider")
		capsule.height = 1.8
		capsule.radius = 0.3
		capsule.center = Vec3(0, 0.9, 0)
		capsule.friction = 0                                         -- or it clings to walls it is pushed against
		body = player:AddComponent("Rigidbody")
		body.freezeRotation = { true, true, true }                   -- or the capsule falls over
		script = player:AddScript("Assets/Scripts/Recipes/RigidbodyPlayer.lua")
	end)
	afterEach(function()
		Release()
		player:Destroy()
		Test.StepFrames(1)
	end)

	it("falls onto the platform and stays upright", function()
		Test.StepFrames(90)
		expect(player.transform.position):toBeNear(origin, 0.05)
		expect(script:IsOnGround()):toBe(true)
		expect(Quat.Angle(player.transform.rotation, Quat.identity) < 0.1):toBe(true)
	end)

	it("walks at its speed, turns to face where it goes and stays upright at the edge", function()
		Test.StepFrames(90)
		Hold(Key.D, 30)
		expect(player.transform.position.x):toBeNear(origin.x + 2.5, 0.3)
		expect(player.transform.position.z):toBeNear(0, 0.01)
		expect(Quat.Angle(player.transform.rotation, Quat.LookRotation(Vec3.right)) < 1):toBe(true)
		Hold(Key.W, 30)
		expect(player.transform.position.z):toBeNear(-2.5, 0.3)
		expect(Quat.Angle(player.transform.rotation, Quat.LookRotation(Vec3.forward)) < 1):toBe(true)
		-- It stops when the keys are released.
		Test.StepFrames(10)
		local before = player.transform.position
		Test.StepFrames(30)
		expect(player.transform.position):toBeNear(before, 0.01)
		-- Over the edge it falls without tipping over.
		Hold(Key.D, 60)
		Test.StepFrames(30)
		expect(player.transform.position.y < -1):toBe(true)
		expect(Quat.Angle(player.transform.rotation, Quat.LookRotation(Vec3.right)) < 1):toBe(true)
	end)

	it("jumps to its jump height, only from the ground", function()
		Test.StepFrames(90)
		local peak = JumpPeak(player, 80)
		expect(peak):toBeNear(script.jumpHeight, 0.15)
		expect(script:IsOnGround()):toBe(true)
		-- In the air a press is forgotten: no second jump when it lands.
		Test.InjectKey(Key.Space, true)
		Test.StepFrames(10)
		Test.InjectKey(Key.Space, false)
		Test.StepFrames(1)
		expect(script:IsOnGround()):toBe(false)
		Test.InjectKey(Key.Space, true)
		Test.StepFrames(1)
		Test.InjectKey(Key.Space, false)
		Test.StepFrames(80)
		expect(script:IsOnGround()):toBe(true)
		expect(player.transform.position.y):toBeNear(0, 0.05)
	end)
end)
