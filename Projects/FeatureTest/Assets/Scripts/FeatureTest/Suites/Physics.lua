-- Physics: rigidbody and collider fields and methods, the character controller, queries, layers and
-- settings, and contacts and triggers reaching behaviours from the real simulation. Colliders made
-- while the scene runs join the simulation at the next fixed step; every test builds far from the
-- authored scene (x >= 100) so the tests never touch each other's bodies.
local T = require("Scripts.FeatureTest.Harness")
local Shared = require("Scripts.FeatureTest.Shared")
local describe, it, expect, afterEach = T.describe, T.it, T.expect, T.afterEach

local Forward = Vec3(0, 0, -1)
local made = {}

local function Make(name, position, parent)
	local entity = Scene.CreateEntity(name, parent)
	if position then
		entity.transform.position = position
	end
	made[#made + 1] = entity
	return entity
end

local function DestroyMade()
	for _, entity in ipairs(made) do
		if entity.isValid then
			entity:Destroy()
		end
	end
	made = {}
	Coroutine.WaitForFrames(1)
end

local function MakeBox(name, position, layer)
	local entity = Make(name, position)
	entity:AddComponent("BoxCollider")
	if layer then
		entity.layer = layer
	end
	return entity
end

local function MakeBody(name, position, kinematic)
	local entity = MakeBox(name, position)
	local body = entity:AddComponent("Rigidbody")
	body.useGravity = false
	body.isKinematic = kinematic or false
	body.interpolate = false -- transforms show the latest physics step
	Coroutine.WaitForFrames(1)
	return entity, body
end

local function Contains(list, value)
	for _, element in ipairs(list) do
		if element == value then
			return true
		end
	end
	return false
end

-- Waits until `condition` holds, at most `frames` frames; returns whether it did.
local function WaitFor(condition, frames)
	for _ = 1, frames do
		if condition() then
			return true
		end
		Coroutine.WaitForFrames(1)
	end
	return condition()
end

describe("Rigidbody", function()
	afterEach(DestroyMade)

	it("reads and writes every field", function()
		local entity = MakeBox("Fields", Vec3(100, 50, 0))
		local body = entity:AddComponent("Rigidbody")
		body.mass = 4
		body.linearDamping = 0.2
		body.angularDamping = 0.3
		body.useGravity = false
		body.isKinematic = false
		body.interpolate = false
		body.continuousCollision = true
		body.freezePosition = { false, true, false }
		body.freezeRotation = { true, false, true }
		expect(body.mass):toBe(4)
		expect(body.linearDamping):toBeNear(0.2, 1e-6)
		expect(body.angularDamping):toBeNear(0.3, 1e-6)
		expect(body.useGravity):toBe(false)
		expect(body.isKinematic):toBe(false)
		expect(body.interpolate):toBe(false)
		expect(body.continuousCollision):toBe(true)
		expect(body.freezePosition):toEqual({ false, true, false })
		expect(body.freezeRotation):toEqual({ true, false, true })
	end)

	it("sets velocities and applies forces and torques", function()
		local entity, body = MakeBody("Mover", Vec3(110, 10, 0))
		body:SetVelocity(Vec3(1, 0, 0))
		expect(body:GetVelocity()):toBeNear(Vec3(1, 0, 0), 1e-4)
		body:SetAngularVelocity(Vec3(0, 2, 0))
		expect(body:GetAngularVelocity()):toBeNear(Vec3(0, 2, 0), 1e-3)
		Coroutine.WaitForFrames(1)
		expect(entity.transform.position.x > 110):toBe(true)

		local _, pushed = MakeBody("Pushed", Vec3(115, 10, 0))
		pushed:AddForce(Vec3(0, 0, 5), "VelocityChange")
		Coroutine.WaitForFrames(1)
		expect(pushed:GetVelocity()):toBeNear(Vec3(0, 0, 5), 0.1)
		pushed:AddTorque(Vec3(0, 1, 0), "VelocityChange")
		Coroutine.WaitForFrames(1)
		expect(pushed:GetAngularVelocity().y):toBeNear(1, 0.1)

		local _, spun = MakeBody("Spun", Vec3(120, 10, 0))
		spun:AddForceAtPosition(Vec3(0, 0, 10), Vec3(120.5, 10, 0), "Impulse")
		Coroutine.WaitForFrames(1)
		expect(spun:GetAngularVelocity().magnitude > 0):toBe(true)
		expect(spun:GetVelocity().z > 0):toBe(true)
		expect(function() pushed:AddForce(Vec3(1, 0, 0), "Sideways") end):toFail("force mode")

		-- Without a mode the force is a Force: one fixed step of 60 N on 1 kg adds 1 m/s.
		local _, forced = MakeBody("Forced", Vec3(130, 10, 0))
		forced:AddForce(Vec3(0, 0, 60))
		Coroutine.WaitForFrames(1)
		expect(forced:GetVelocity()):toBeNear(Vec3(0, 0, 60 * Time.fixedDeltaTime), 0.05)
	end)

	it("moves kinematic bodies and sleeps", function()
		local entity, body = MakeBody("Platform", Vec3(125, 20, 0), true)
		body:MovePosition(Vec3(128, 20, 0))
		body:MoveRotation(Quat.Euler(0, 90, 0))
		Coroutine.WaitForFrames(2)
		expect(entity.transform.position):toBeNear(Vec3(128, 20, 0), 1e-3)
		expect(entity.transform.eulerAngles.y):toBeNear(90, 0.1)
		local _, sleeper = MakeBody("Sleeper", Vec3(130, 30, 0))
		sleeper:Sleep()
		expect(sleeper:IsSleeping()):toBe(true)
		sleeper:WakeUp()
		expect(sleeper:IsSleeping()):toBe(false)
	end)
end)

describe("Colliders", function()
	afterEach(DestroyMade)

	it("read and write their fields", function()
		local box = Make("Box", Vec3(140, 0, 0)):AddComponent("BoxCollider")
		box.size = Vec3(2, 3, 4)
		box.center = Vec3(0, 1, 0)
		box.isTrigger = true
		box.friction = 0.25
		box.restitution = 0.75
		expect(box.size):toEqual(Vec3(2, 3, 4))
		expect(box.center):toEqual(Vec3(0, 1, 0))
		expect(box.isTrigger):toBe(true)
		expect(box.friction):toBeNear(0.25, 1e-6)
		expect(box.restitution):toBeNear(0.75, 1e-6)

		local sphere = Make("Sphere", Vec3(142, 0, 0)):AddComponent("SphereCollider")
		sphere.radius = 0.75
		sphere.center = Vec3(0, 0.5, 0)
		sphere.isTrigger = false
		sphere.friction = 0.1
		sphere.restitution = 0.9
		expect(sphere.radius):toBe(0.75)
		expect(sphere.center):toEqual(Vec3(0, 0.5, 0))
		expect(sphere.isTrigger):toBe(false)
		expect(sphere.friction):toBeNear(0.1, 1e-6)
		expect(sphere.restitution):toBeNear(0.9, 1e-6)

		local capsule = Make("Capsule", Vec3(144, 0, 0)):AddComponent("CapsuleCollider")
		capsule.radius = 0.3
		capsule.height = 1.8
		capsule.center = Vec3(0, 0.9, 0)
		capsule.isTrigger = false
		capsule.friction = 0.5
		capsule.restitution = 0.2
		expect(capsule.radius):toBeNear(0.3, 1e-6)
		expect(capsule.height):toBeNear(1.8, 1e-6)
		expect(capsule.center):toBeNear(Vec3(0, 0.9, 0), 1e-6)
		expect(capsule.isTrigger):toBe(false)
		expect(capsule.friction):toBe(0.5)
		expect(capsule.restitution):toBeNear(0.2, 1e-6)

		local mesh = Make("Mesh", Vec3(146, 0, 0)):AddComponent("MeshCollider")
		mesh.mesh = Assets.Find("Builtin/Cylinder")
		mesh.convex = true
		mesh.isTrigger = false
		mesh.friction = 0.7
		mesh.restitution = 0.1
		expect(mesh.mesh.path):toBe("Builtin/Cylinder")
		expect(mesh.convex):toBe(true)
		expect(mesh.isTrigger):toBe(false)
		expect(mesh.friction):toBeNear(0.7, 1e-6)
		expect(mesh.restitution):toBeNear(0.1, 1e-6)
	end)

	it("collide with mesh shapes", function()
		local wall = Make("Mesh Wall", Vec3(150, 0, -6))
		wall:AddComponent("MeshCollider").mesh = Assets.Find("Builtin/Cube")
		Coroutine.WaitForFrames(1)
		local hit = Physics.Raycast(Vec3(150, 0, 0), Forward)
		expect(hit):toBeTruthy()
		expect(hit.entity):toBe(wall)
		expect(hit.distance):toBeNear(5.5, 1e-3)
	end)
end)

describe("CharacterController", function()
	afterEach(DestroyMade)

	it("reads and writes its fields", function()
		local controller = Make("Fields Walker", Vec3(160, 50, 0)):AddComponent("CharacterController")
		controller.height = 1.8
		controller.radius = 0.35
		controller.stepHeight = 0.4
		controller.slopeLimit = 50
		controller.center = Vec3(0, 0.9, 0)
		expect(controller.rideMovingGround):toBe(true)
		controller.rideMovingGround = false
		expect(controller.rideMovingGround):toBe(false)
		expect(controller.height):toBeNear(1.8, 1e-6)
		expect(controller.radius):toBeNear(0.35, 1e-6)
		expect(controller.stepHeight):toBeNear(0.4, 1e-6)
		expect(controller.slopeLimit):toBe(50)
		expect(controller.center):toBeNear(Vec3(0, 0.9, 0), 1e-6)
	end)

	it("moves onto the ground and reports grounded state and velocity", function()
		local ground = Make("Walker Ground", Vec3(170, -0.5, 0))
		ground:AddComponent("BoxCollider").size = Vec3(20, 1, 20)
		local controller = Make("Walker", Vec3(170, 2, 0)):AddComponent("CharacterController")
		Coroutine.WaitForFrames(1)
		local grounded = false
		for _ = 1, 120 do
			controller:Move(Vec3(0, -0.2, 0), Time.fixedDeltaTime)
			if controller:IsGrounded() then
				grounded = true
				break
			end
		end
		expect(grounded):toBe(true)
		controller:Move(Vec3(0.1, 0, 0), Time.fixedDeltaTime)
		expect(controller:GetVelocity().x > 0):toBe(true)
		-- Without a deltaTime, outside OnFixedUpdate, the move covers the frame.
		expect(Time.inFixedTimeStep):toBe(false)
		controller:Move(Vec3(0.1, 0, 0))
		expect(controller:GetVelocity().x):toBeNear(0.1 / Time.deltaTime, 1e-3)
		-- The ground it rides stands still.
		expect(controller:GetGroundVelocity()):toBeNear(Vec3.zero, 1e-6)
	end)
end)

describe("Physics queries", function()
	afterEach(DestroyMade)

	it("raycast to the closest collider and to every collider", function()
		local near = MakeBox("Near", Vec3(200, 0, -5))
		local far = MakeBox("Far", Vec3(200, 0, -10))
		Coroutine.WaitForFrames(1)
		local hit = Physics.Raycast(Vec3(200, 0, 0), Forward)
		expect(hit.entity):toBe(near)
		expect(hit.body):toBe(near)
		expect(hit.point):toBeNear(Vec3(200, 0, -4.5), 1e-3)
		expect(hit.normal):toBeNear(Vec3(0, 0, 1), 1e-3)
		expect(hit.distance):toBeNear(4.5, 1e-3)
		expect(Physics.Raycast(Vec3(200, 0, 0), Forward, 4)):toBeNil()
		local all = Physics.RaycastAll(Vec3(200, 0, 0), Forward)
		expect(#all):toBe(2)
		expect(all[2].entity):toBe(far)
	end)

	it("filter by layers and know the project's layer names", function()
		local water = MakeBox("Water Box", Vec3(210, 0, -5), 4)
		local plain = MakeBox("Plain Box", Vec3(210, 0, -10))
		Coroutine.WaitForFrames(1)
		local origin = Vec3(210, 0, 0)
		expect(Physics.Raycast(origin, Forward, nil, "Water").entity):toBe(water)
		expect(Physics.Raycast(origin, Forward, nil, "Default").entity):toBe(plain)
		expect(Physics.Raycast(origin, Forward, nil, { "Default", "Water" }).entity):toBe(water)
		expect(Physics.Raycast(origin, Forward, nil, 0)):toBeNil()
		expect(Physics.GetLayerMask("Default", "Water")):toBe(17)
		expect(Physics.NameToLayer("Pickups")):toBe(8)
		expect(Physics.LayerToName(8)):toBe("Pickups")
		expect(Physics.LayerToName(3)):toBeNil()
		expect(function() Physics.Raycast(origin, Forward, nil, "Watr") end):toFail("did you mean 'Water'")
	end)

	it("sweep spheres, collect overlaps and intersect planes", function()
		local wall = MakeBox("Sweep Wall", Vec3(220, 0, -10))
		local crate = MakeBox("Sweep Crate", Vec3(223, 0, 0))
		Coroutine.WaitForFrames(1)
		local hit = Physics.SphereCast(Vec3(220, 0, 0), 0.5, Forward)
		expect(hit.entity):toBe(wall)
		expect(hit.distance):toBeNear(9, 1e-2)
		local around = Physics.OverlapSphere(Vec3(223, 0, 0), 1)
		expect(#around):toBe(1)
		expect(around[1]):toBe(crate)
		local boxed = Physics.OverlapBox(Vec3(221.5, 0, -5), Vec3(2, 1, 6))
		expect(Contains(boxed, wall)):toBe(true)
		expect(Contains(boxed, crate)):toBe(true)
		local point, distance = Physics.RaycastPlane(Vec3(1, 10, 2), Vec3(0, -2, 0))
		expect(point):toBeNear(Vec3(1, 0, 2), 1e-5)
		expect(distance):toBeNear(10, 1e-5)
		expect(Physics.RaycastPlane(Vec3(0, 10, 0), Vec3(1, 0, 0))):toBeNil()
	end)

	it("hit triggers unless queriesHitTriggers is off", function()
		local zone = MakeBox("Query Zone", Vec3(230, 0, -5))
		zone:GetComponent("BoxCollider").isTrigger = true
		Coroutine.WaitForFrames(1)
		expect(Physics.queriesHitTriggers):toBe(true)
		expect(Physics.Raycast(Vec3(230, 0, 0), Forward).entity):toBe(zone)
		Physics.queriesHitTriggers = false
		expect(Physics.Raycast(Vec3(230, 0, 0), Forward)):toBeNil()
		Physics.queriesHitTriggers = true
	end)

	it("read and change gravity", function()
		expect(Physics.gravity):toBeNear(Vec3(0, -9.81, 0), 1e-4)
		Physics.gravity = Vec3(0, -1, 0)
		expect(Physics.gravity):toBeNear(Vec3(0, -1, 0), 1e-6)
		Physics.gravity = Vec3(0, -9.81, 0)
		expect(function() Physics.gravity = Vec3(0, 0 / 0, 0) end):toFail("must be finite")
	end)
end)

describe("Contacts", function()
	afterEach(DestroyMade)

	it("reach both behaviours when a ball lands on the ground and leaves it", function()
		Shared.Clear()
		local ground = Make("Contact Ground", Vec3(250, -0.5, 0))
		ground:AddComponent("BoxCollider").size = Vec3(10, 1, 10)
		ground:AddScript("Assets/Scripts/FeatureTest/Behaviours/Recorder.lua", { label = "Ground" })
		local ball = Make("Contact Ball", Vec3(250, 1.5, 0))
		ball:AddComponent("SphereCollider").radius = 0.5
		local body = ball:AddComponent("Rigidbody")
		body.interpolate = false
		local recorder = ball:AddScript("Assets/Scripts/FeatureTest/Behaviours/Recorder.lua", { label = "Ball" })

		expect(WaitFor(function() return Shared.Count("Ball:OnCollisionEnter") > 0 end, 180)):toBe(true)
		expect(recorder.collision.entity):toBe(ground)
		expect(recorder.collision.normal.y > 0.5):toBe(true)
		expect(recorder.collision.point.y):toBeNear(0, 0.1)
		expect(recorder.collision.relativeVelocity):toHaveType("Vec3")
		expect(recorder.collision.impulse):toHaveType("Vec3")
		expect(Shared.Count("Ground:OnCollisionEnter")):toBe(1)
		expect(WaitFor(function() return Shared.Count("Ball:OnCollisionStay") > 0 end, 30)):toBe(true)

		body:SetVelocity(Vec3(0, 12, 0))
		expect(WaitFor(function() return Shared.Count("Ball:OnCollisionExit") > 0 end, 60)):toBe(true)
		expect(Shared.Count("Ground:OnCollisionExit")):toBe(1)
	end)

	it("report a body passing through a trigger", function()
		Shared.Clear()
		local zone = Make("Trigger Area", Vec3(270, 0, 0))
		local box = zone:AddComponent("BoxCollider")
		box.size = Vec3(2, 2, 2)
		box.isTrigger = true
		local mover = Make("Trigger Mover", Vec3(270, 0, 4))
		mover:AddComponent("SphereCollider").radius = 0.25
		local body = mover:AddComponent("Rigidbody")
		body.useGravity = false
		body.interpolate = false
		local recorder = mover:AddScript("Assets/Scripts/FeatureTest/Behaviours/Recorder.lua", { label = "Mover" })
		Coroutine.WaitForFrames(1)
		body:SetVelocity(Vec3(0, 0, -6))
		expect(WaitFor(function() return Shared.Count("Mover:OnTriggerEnter") > 0 end, 120)):toBe(true)
		expect(recorder.other):toBe(zone)
		expect(WaitFor(function() return Shared.Count("Mover:OnTriggerExit") > 0 end, 120)):toBe(true)
		expect(Shared.Count("Mover:OnTriggerStay") > 0):toBe(true)
	end)
end)
