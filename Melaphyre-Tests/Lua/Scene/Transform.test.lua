describe("Transform", function()
	local parent, child

	beforeEach(function()
		parent = Scene.CreateEntity("Parent")
		child = Scene.CreateEntity("Child", parent)
		parent.transform.localPosition = Vec3(10, 0, 0)
		parent.transform.localEulerAngles = Vec3(0, 90, 0)
		parent.transform.localScale = Vec3(2, 2, 2)
	end)

	it("reads and writes local values", function()
		local transform = child.transform
		transform.localPosition = Vec3(1, 0, 0)
		expect(transform.localPosition):toEqual(Vec3(1, 0, 0))
		transform.localRotation = Quat.Euler(0, 0, 90)
		expect(transform.localRotation):toBeNear(Quat.Euler(0, 0, 90))
		transform.localEulerAngles = Vec3(10, 20, 30)
		expect(transform.localEulerAngles):toBeNear(Vec3(10, 20, 30), 1e-4)
		transform.localScale = Vec3(3)
		expect(transform.localScale):toEqual(Vec3(3))
		expect(transform.entity):toBe(child)
		expect(tostring(transform)):toBe("Transform('Child')")
	end)

	it("computes world values through the hierarchy", function()
		local transform = child.transform
		transform.localPosition = Vec3(0, 0, -1)
		-- The parent turns -Z (forward) into -X and scales by 2.
		expect(transform.position):toBeNear(Vec3(8, 0, 0), 1e-4)
		expect(transform.rotation):toBeNear(Quat.Euler(0, 90, 0), 1e-5)
		expect(Quat.Angle(Quat.Euler(transform.eulerAngles), transform.rotation) < 0.01):toBe(true)
		expect(transform.lossyScale):toBeNear(Vec3(2), 1e-5)
		expect(transform.forward):toBeNear(Vec3(-1, 0, 0), 1e-5)
		expect(transform.right):toBeNear(Vec3(0, 0, -1), 1e-5)
		expect(transform.up):toBeNear(Vec3(0, 1, 0), 1e-5)
	end)

	it("sets world values by changing local ones", function()
		local transform = child.transform
		transform.position = Vec3(10, 4, 0)
		expect(transform.localPosition):toBeNear(Vec3(0, 2, 0), 1e-4)
		transform.rotation = Quat.identity
		expect(transform.localRotation):toBeNear(Quat.Euler(0, -90, 0), 1e-5)
		transform.eulerAngles = Vec3(0, 180, 0)
		expect(Quat.Angle(transform.localRotation, Quat.Euler(0, 90, 0)) < 0.01):toBe(true)
	end)

	it("moves, turns and looks at targets", function()
		local transform = parent.transform
		transform.localEulerAngles = Vec3(0, 0, 0)
		transform.localScale = Vec3(1)
		transform:Translate(Vec3(0, 0, -1))
		expect(transform.position):toBeNear(Vec3(10, 0, -1))
		transform:Rotate(Vec3(0, 90, 0))
		transform:Translate(Vec3(0, 0, -1))
		expect(transform.position):toBeNear(Vec3(9, 0, -1), 1e-4)
		transform:Translate(Vec3(1, 0, 0), "World")
		expect(transform.position):toBeNear(Vec3(10, 0, -1), 1e-4)
		transform:Rotate(Vec3(0, 90, 0), "World")
		expect(transform.forward):toBeNear(Vec3(0, 0, 1), 1e-5)
		transform:LookAt(Vec3(10, 0, -11))
		expect(transform.forward):toBeNear(Vec3(0, 0, -1), 1e-5)
		local target = Scene.CreateEntity("Target")
		target.transform.position = Vec3(20, 0, -1)
		transform:LookAt(target)
		expect(transform.forward):toBeNear(Vec3(1, 0, 0), 1e-5)
		transform:LookAt(target.transform, Vec3.up)
		expect(transform.forward):toBeNear(Vec3(1, 0, 0), 1e-5)
		expect(function() transform:Translate(Vec3(1), "Sideways") end):toFail("space must be")
		expect(function() transform:LookAt(5) end):toFail("expects a Vec3, Entity or Transform")
	end)

	it("orbits a point about an axis, turning with it", function()
		local orbiter = Scene.CreateEntity("Orbiter")
		local transform = orbiter.transform
		transform.position = Vec3(2, 1, 0)
		transform.rotation = Quat.identity
		-- A quarter turn about the vertical line through (1, 0, 0): one metre east of it becomes one metre north.
		transform:RotateAround(Vec3(1, 0, 0), Vec3.up, 90)
		expect(transform.position):toBeNear(Vec3(1, 1, -1), 1e-5)
		expect(transform.forward):toBeNear(Vec3(-1, 0, 0), 1e-5)
		-- The axis's length does not matter; four quarter turns come back.
		for _ = 1, 3 do
			transform:RotateAround(Vec3(1, 0, 0), Vec3(0, 5, 0), 90)
		end
		expect(transform.position):toBeNear(Vec3(2, 1, 0), 1e-4)
		expect(Quat.Angle(transform.rotation, Quat.identity) < 0.01):toBe(true)
		-- Under a parent the orbit is still about a point of the world.
		orbiter:SetParent(parent)
		transform.position = Vec3(2, 1, 0)
		transform.rotation = Quat.identity
		transform:RotateAround(Vec3(1, 0, 0), Vec3.up, 90)
		expect(transform.position):toBeNear(Vec3(1, 1, -1), 1e-4)
		expect(transform.forward):toBeNear(Vec3(-1, 0, 0), 1e-4)
		-- A zero axis turns nothing; values that are not finite are refused.
		transform:RotateAround(Vec3(1, 0, 0), Vec3(), 90)
		expect(transform.position):toBeNear(Vec3(1, 1, -1), 1e-4)
		expect(function() transform:RotateAround(Vec3(0 / 0, 0, 0), Vec3.up, 90) end):toFail("not finite")
		expect(function() transform:RotateAround(Vec3(), Vec3.up, 1 / 0) end):toFail("not finite")
		orbiter:Destroy()
	end)

	it("converts points and directions between spaces", function()
		local transform = parent.transform
		expect(transform:TransformPoint(Vec3(0, 0, -1))):toBeNear(Vec3(8, 0, 0), 1e-4)
		expect(transform:InverseTransformPoint(Vec3(8, 0, 0))):toBeNear(Vec3(0, 0, -1), 1e-4)
		expect(transform:TransformDirection(Vec3.forward)):toBeNear(Vec3(-1, 0, 0), 1e-5)
		expect(transform:InverseTransformDirection(Vec3(-1, 0, 0))):toBeNear(Vec3.forward, 1e-5)
	end)

	it("returns copies and rejects invalid values", function()
		local transform = child.transform
		transform.localPosition.x = 99
		expect(transform.localPosition.x):toBe(0)
		expect(function() transform.position = Vec3(0 / 0) end):toFail("not finite")
		expect(function() transform.rotation = Quat(0, 0, 0, 0) end):toFail("non-zero")
		expect(function() transform.forward = Vec3.up end):toFail()
		expect(child.transform == child.transform):toBe(true)
		expect(child.transform == parent.transform):toBe(false)
	end)
end)
