describe("Quat", function()
	it("takes components in x, y, z, w order", function()
		local q = Quat(1, 2, 3, 4)
		expect(q.x):toBe(1)
		expect(q.y):toBe(2)
		expect(q.z):toBe(3)
		expect(q.w):toBe(4)
		expect(Quat()):toEqual(Quat.identity)
		expect(Quat.identity):toEqual(Quat(0, 0, 0, 1))
	end)

	it("has writable components", function()
		local q = Quat()
		q.x = 0
		q.y = 0
		q.z = 1
		q.w = 0
		expect(q):toEqual(Quat(0, 0, 1, 0))
		expect(Quat(0, 0, 0, 2).normalized):toEqual(Quat.identity)
	end)

	it("converts Euler angles in degrees", function()
		expect(Quat.Euler(Vec3(10, 20, 30)).eulerAngles):toBeNear(Vec3(10, 20, 30), 1e-3)
		local q = Quat.Euler(Vec3(0, 90, 0))
		expect(Quat.Euler(0, 90, 0)):toBeNear(q)
		expect(q * Vec3.forward):toBeNear(Vec3(-1, 0, 0), 1e-5)
		-- 90 degrees about Y is the singular case: any equivalent angles describe the same rotation.
		expect(Quat.Angle(Quat.Euler(q.eulerAngles), q) < 0.01):toBe(true)
	end)

	it("rotates about axes and towards directions", function()
		local q = Quat.AngleAxis(90, Vec3.up)
		expect(q):toBeNear(Quat.Euler(0, 90, 0))
		expect(Quat.AngleAxis(45, Vec3())):toEqual(Quat.identity)
		expect(Quat.LookRotation(Vec3.right) * Vec3.forward):toBeNear(Vec3.right, 1e-5)
		expect(Quat.LookRotation(Vec3.right, Vec3.up) * Vec3.up):toBeNear(Vec3.up, 1e-5)
	end)

	it("interpolates and compares rotations", function()
		local a, b = Quat.identity, Quat.Euler(0, 90, 0)
		expect(Quat.Slerp(a, b, 0.5)):toBeNear(Quat.Euler(0, 45, 0), 1e-5)
		expect(Quat.Lerp(a, b, 0.5)):toBeNear(Quat.Euler(0, 45, 0), 1e-5)
		expect(Quat.Angle(a, b)):toBeNear(90, 1e-3)
		expect(Quat.Dot(a, a)):toBeNear(1)
		expect(Quat.Inverse(b) * b):toBeNear(Quat.identity, 1e-6)
		expect(b * Quat.Inverse(b)):toBeNear(a, 1e-6)
		expect(a == Quat(0, 0, 0, 1)):toBe(true)
		expect(tostring(Quat.identity)):toBe("Quat(0, 0, 0, 1)")
	end)

	it("turns towards a rotation by a limited angle", function()
		local a, b = Quat.identity, Quat.Euler(0, 90, 0)
		expect(Quat.RotateTowards(a, b, 30)):toBeNear(Quat.Euler(0, 30, 0), 1e-5)
		expect(Quat.Angle(Quat.RotateTowards(a, b, 500), b) < 0.01):toBe(true)
		expect(Quat.RotateTowards(a, b, 0)):toBeNear(a, 1e-6)
		-- The shortest way around: towards 350 degrees is a turn of -10.
		expect(Quat.RotateTowards(a, Quat.Euler(0, 350, 0), 4)):toBeNear(Quat.Euler(0, -4, 0), 1e-5)
		-- A character turning 180 degrees a second arrives after half a second of frames and stays.
		local rotation = a
		for _ = 1, 30 do
			rotation = Quat.RotateTowards(rotation, b, 180 / 60)
		end
		expect(Quat.Angle(rotation, b) < 0.01):toBe(true)
		expect(Quat.Angle(Quat.RotateTowards(rotation, b, 3), b) < 0.01):toBe(true)
	end)

	it("makes the rotation from one direction to another", function()
		local turn = Quat.FromToRotation(Vec3.forward, Vec3.right)
		expect(turn * Vec3.forward):toBeNear(Vec3.right, 1e-5)
		expect(turn):toBeNear(Quat.Euler(0, -90, 0), 1e-5)
		expect(Quat.FromToRotation(Vec3(0, 0, -3), Vec3(0, 2, 0)) * Vec3.forward):toBeNear(Vec3.up, 1e-5)
		expect(Quat.FromToRotation(Vec3.up, Vec3.down) * Vec3.up):toBeNear(Vec3.down, 1e-5)
		expect(Quat.FromToRotation(Vec3(), Vec3.right)):toEqual(Quat.identity)
	end)
end)
