-- The Physics namespace: queries, layer masks and world settings. Colliders created while the scene
-- runs join the simulation at the next fixed step, so tests step once before querying. Every test
-- builds its colliders at its own x offset: the tests of a file share one scene.

local Forward = Vec3(0, 0, -1)

local function MakeBox(name, position, layer)
	local entity = Scene.CreateEntity(name)
	entity.transform.position = position
	entity:AddComponent("BoxCollider")
	if layer then
		entity.layer = layer
	end
	return entity
end

local function Contains(list, value)
	for _, element in ipairs(list) do
		if element == value then
			return true
		end
	end
	return false
end

describe("Physics queries", function()
	it("raycast to the closest collider and to every collider", function()
		local near = MakeBox("Near", Vec3(0, 0, -5))
		local far = MakeBox("Far", Vec3(0, 0, -10))
		Test.StepFrames(1)

		local hit = Physics.Raycast(Vec3(0, 0, 0), Forward)
		expect(hit):toBeTruthy()
		expect(hit.entity):toBe(near)
		expect(hit.body):toBe(near)
		expect(hit.point):toBeNear(Vec3(0, 0, -4.5), 1e-3)
		expect(hit.normal):toBeNear(Vec3(0, 0, 1), 1e-3)
		expect(hit.distance):toBeNear(4.5, 1e-3)
		expect(Physics.Raycast(Vec3(0, 0, 0), Forward, 4)):toBeNil()
		expect(Physics.Raycast(Vec3(0, 0, 0), Vec3(0, 1, 0))):toBeNil()

		local all = Physics.RaycastAll(Vec3(0, 0, 0), Forward)
		expect(#all):toBe(2)
		expect(all[1].entity):toBe(near)
		expect(all[2].entity):toBe(far)
		expect(all[2].distance):toBeNear(9.5, 1e-3)
		expect(#Physics.RaycastAll(Vec3(0, 0, 0), Forward, 7)):toBe(1)
		expect(#Physics.RaycastAll(Vec3(0, 0, 0), Vec3(0, -1, 0))):toBe(0)
	end)

	it("filter by layer masks given as numbers, names or arrays of names", function()
		local water = MakeBox("WaterBox", Vec3(100, 0, -5), 4) -- the default project's "Water" layer
		local plain = MakeBox("PlainBox", Vec3(100, 0, -10))
		Test.StepFrames(1)

		local origin = Vec3(100, 0, 0)
		expect(Physics.Raycast(origin, Forward, nil, "Water").entity):toBe(water)
		expect(Physics.Raycast(origin, Forward, nil, "Default").entity):toBe(plain)
		expect(Physics.Raycast(origin, Forward, nil, 1).entity):toBe(plain)
		expect(Physics.Raycast(origin, Forward, nil, 16).entity):toBe(water)
		expect(Physics.Raycast(origin, Forward, nil, { "Default", "Water" }).entity):toBe(water)
		expect(Physics.Raycast(origin, Forward, nil, -1).entity):toBe(water)
		expect(Physics.Raycast(origin, Forward, nil, 0)):toBeNil()
		expect(Physics.Raycast(origin, Forward, nil, "UI")):toBeNil()
		expect(#Physics.RaycastAll(origin, Forward, nil, "Default")):toBe(1)

		expect(Physics.GetLayerMask("Default", "Water")):toBe(17)
		expect(Physics.GetLayerMask()):toBe(0)
		expect(Physics.NameToLayer("Water")):toBe(4)
		expect(Physics.NameToLayer("Lava")):toBeNil()
		expect(Physics.LayerToName(4)):toBe("Water")
		expect(Physics.LayerToName(3)):toBeNil()
	end)

	it("reject invalid layer masks", function()
		local origin = Vec3(100, 0, 0)
		expect(function() Physics.Raycast(origin, Forward, nil, "Watr") end):toFail("did you mean 'Water'")
		expect(function() Physics.Raycast(origin, Forward, nil, 1.5) end):toFail("must be an integer")
		expect(function() Physics.Raycast(origin, Forward, nil, { 3 }) end):toFail("hold layer names")
		expect(function() Physics.Raycast(origin, Forward, nil, true) end):toFail("the layer mask must be")
		expect(function() Physics.Raycast(origin, Forward, nil, 1 << 40) end):toFail("does not fit 32 bits")
		expect(function() Physics.GetLayerMask(5) end):toFail("expects layer names")
		expect(function() Physics.GetLayerMask("Nope") end):toFail("no layer named 'Nope'")
		expect(function() Physics.LayerToName(32) end):toFail("between 0 and 31")
	end)

	it("sweep spheres and collect overlaps", function()
		local wall = MakeBox("Wall", Vec3(200, 0, -10))
		local crate = MakeBox("Crate", Vec3(203, 0, 0))
		Test.StepFrames(1)

		local hit = Physics.SphereCast(Vec3(200, 0, 0), 0.5, Forward)
		expect(hit.entity):toBe(wall)
		expect(hit.distance):toBeNear(9, 1e-2)
		expect(hit.normal):toBeNear(Vec3(0, 0, 1), 1e-2)
		expect(Physics.SphereCast(Vec3(200, 0, 0), 0.5, Forward, 5)):toBeNil()

		local around = Physics.OverlapSphere(Vec3(203, 0, 0), 1)
		expect(#around):toBe(1)
		expect(around[1]):toBe(crate)
		expect(#Physics.OverlapSphere(Vec3(203, 0, 0), 1, "Water")):toBe(0)
		expect(#Physics.OverlapSphere(Vec3(203, 5, 0), 1)):toBe(0)

		local boxed = Physics.OverlapBox(Vec3(201.5, 0, -5), Vec3(2, 1, 6))
		expect(#boxed):toBe(2)
		expect(Contains(boxed, wall)):toBe(true)
		expect(Contains(boxed, crate)):toBe(true)
		expect(#Physics.OverlapBox(Vec3(203, 0, 0), Vec3(0.1, 0.1, 0.1), Quat.Euler(0, 45, 0), "Default")):toBe(1)
		expect(#Physics.OverlapBox(Vec3(203, 0, 3), Vec3(0.4, 0.4, 0.4), Quat.Euler(0, 45, 0))):toBe(0)
	end)

	it("find nothing for degenerate queries", function()
		local origin = Vec3(200, 0, 0)
		expect(Physics.Raycast(origin, Vec3(0, 0, 0))):toBeNil()
		expect(Physics.Raycast(origin, Forward, -1)):toBeNil()
		expect(#Physics.RaycastAll(origin, Vec3(0, 0, 0))):toBe(0)
		expect(Physics.SphereCast(origin, -1, Forward)):toBeNil()
		expect(#Physics.OverlapSphere(origin, 0)):toBe(0)
		expect(#Physics.OverlapBox(origin, Vec3(-1, 1, 1))):toBe(0)
		expect(function() Physics.Raycast(origin, Forward, 0 / 0) end):toFail("not a number")
		expect(function() Physics.Raycast(origin, "down") end):toFail()
	end)

	it("report triggers unless queriesHitTriggers is off", function()
		local zone = MakeBox("Zone", Vec3(300, 0, -5))
		zone:GetComponent("BoxCollider").isTrigger = true
		Test.StepFrames(1)
		expect(Physics.queriesHitTriggers):toBe(true)
		expect(Physics.Raycast(Vec3(300, 0, 0), Forward).entity):toBe(zone)
		Physics.queriesHitTriggers = false
		expect(Physics.queriesHitTriggers):toBe(false)
		expect(Physics.Raycast(Vec3(300, 0, 0), Forward)):toBeNil()
		Physics.queriesHitTriggers = true
	end)

	it("see collider edits made from Lua at the next step", function()
		local box = MakeBox("Growing", Vec3(400, 0, -10))
		Test.StepFrames(1)
		expect(Physics.Raycast(Vec3(400, 0, 0), Forward).distance):toBeNear(9.5, 1e-3)
		box:GetComponent("BoxCollider").size = Vec3(1, 1, 5)
		Test.StepFrames(1)
		expect(Physics.Raycast(Vec3(400, 0, 0), Forward).distance):toBeNear(7.5, 1e-3)
		box.layer = 4
		Test.StepFrames(1)
		expect(Physics.Raycast(Vec3(400, 0, 0), Forward, nil, "Default")):toBeNil()
	end)

	it("name the rigidbody that owns a child's collider", function()
		local body = Scene.CreateEntity("Body")
		body.transform.position = Vec3(500, 0, -10)
		local rigidbody = body:AddComponent("Rigidbody")
		rigidbody.isKinematic = true
		local part = Scene.CreateEntity("Part", body)
		part:AddComponent("BoxCollider")
		Test.StepFrames(1)
		local hit = Physics.Raycast(Vec3(500, 0, 0), Forward)
		expect(hit.entity):toBe(part)
		expect(hit.body):toBe(body)
	end)

	it("read and change gravity", function()
		expect(Physics.gravity):toBeNear(Vec3(0, -9.81, 0), 1e-4)
		Physics.gravity = Vec3(0, -1, 0)
		expect(Physics.gravity):toBeNear(Vec3(0, -1, 0), 1e-6)
		expect(function() Physics.gravity = Vec3(0, 0 / 0, 0) end):toFail("must be finite")
		expect(function() Physics.gravity = Vec3(0, -1e7, 0) end):toFail("at most")
		expect(function() Physics.gravity = 5 end):toFail()
		Physics.gravity = Vec3(0, -9.81, 0)
	end)
end)

describe("Physics.RaycastPlane", function()
	it("intersects rays with planes", function()
		local point, distance = Physics.RaycastPlane(Vec3(1, 10, 2), Vec3(0, -2, 0))
		expect(point):toBeNear(Vec3(1, 0, 2), 1e-5)
		expect(distance):toBeNear(10, 1e-5)
		point = Physics.RaycastPlane(Vec3(0, 0, 0), Vec3(0, 0, -2), Vec3(0, 0, 1), Vec3(0, 0, -5))
		expect(point):toBeNear(Vec3(0, 0, -5), 1e-5)
		-- A ray starting on the plane hits at once.
		point, distance = Physics.RaycastPlane(Vec3(3, 0, 0), Vec3(0, -1, 1))
		expect(point):toBeNear(Vec3(3, 0, 0), 1e-6)
		expect(distance):toBe(0)
	end)

	it("misses parallel planes, planes behind the ray and degenerate input", function()
		expect(Physics.RaycastPlane(Vec3(0, 10, 0), Vec3(1, 0, 0))):toBeNil()
		expect(Physics.RaycastPlane(Vec3(0, 0, 0), Vec3(1, 0, 0))):toBeNil()
		expect(Physics.RaycastPlane(Vec3(0, 10, 0), Vec3(0, 1, 0))):toBeNil()
		expect(Physics.RaycastPlane(Vec3(0, 10, 0), Vec3(0, 0, 0))):toBeNil()
		expect(Physics.RaycastPlane(Vec3(0, 10, 0), Vec3(0, -1, 0), Vec3(0, 0, 0))):toBeNil()
		expect(Physics.RaycastPlane(Vec3(0, 0 / 0, 0), Vec3(0, -1, 0))):toBeNil()
	end)
end)
