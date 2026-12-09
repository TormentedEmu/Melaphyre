describe("Mathf", function()
	it("has constants", function()
		expect(Mathf.pi):toBeNear(math.pi)
		expect(Mathf.infinity):toBe(math.huge)
		expect(Mathf.negativeInfinity):toBe(-math.huge)
		expect(Mathf.epsilon > 0):toBe(true)
		expect(Mathf.deg2Rad * 180):toBeNear(math.pi)
		expect(Mathf.rad2Deg * math.pi):toBeNear(180)
	end)

	it("clamps and interpolates", function()
		expect(Mathf.Abs(-3)):toBe(3)
		expect(Mathf.Sign(-2)):toBe(-1)
		expect(Mathf.Sign(0)):toBe(1)
		expect(Mathf.Clamp(5, 0, 3)):toBe(3)
		expect(Mathf.Clamp01(-1)):toBe(0)
		expect(Mathf.Lerp(0, 10, 0.3)):toBeNear(3)
		expect(Mathf.Lerp(0, 10, 2)):toBe(10)
		expect(Mathf.LerpUnclamped(0, 10, 2)):toBe(20)
		expect(Mathf.InverseLerp(10, 20, 15)):toBeNear(0.5)
		expect(Mathf.InverseLerp(5, 5, 1)):toBe(0)
		expect(Mathf.LerpAngle(350, 10, 0.5)):toBeNear(360)
		expect(Mathf.DeltaAngle(350, 10)):toBeNear(20)
		expect(Mathf.MoveTowards(0, 10, 3)):toBe(3)
		expect(Mathf.MoveTowards(9, 10, 3)):toBe(10)
		expect(Mathf.MoveTowardsAngle(350, 10, 5)):toBeNear(355)
		expect(Mathf.MoveTowardsAngle(10, 350, 5)):toBeNear(5)
		expect(Mathf.MoveTowardsAngle(350, 10, 30)):toBe(10)
		expect(Mathf.MoveTowardsAngle(0, 90, 30)):toBe(30)
		expect(Mathf.SmoothStep(0, 1, 0.5)):toBeNear(0.5)
		expect(Mathf.Approximately(1, 1 + 1e-9)):toBe(true)
		expect(Mathf.Approximately(1, 1.1)):toBe(false)
		expect(Mathf.Repeat(7, 5)):toBeNear(2)
		expect(Mathf.PingPong(7, 5)):toBeNear(3)
	end)

	it("rounds and compares", function()
		expect(Mathf.Floor(1.7)):toBe(1)
		expect(Mathf.Ceil(1.2)):toBe(2)
		expect(Mathf.Round(2.5)):toBe(2)
		expect(Mathf.Round(3.5)):toBe(4)
		expect(Mathf.Min(1, 2)):toBe(1)
		expect(Mathf.Max(1, 2)):toBe(2)
	end)

	it("damps a value towards a target and hands the velocity back", function()
		-- One step of the spring from rest: the new value and the new velocity.
		local value, velocity = Mathf.SmoothDamp(0, 10, 0, 1, nil, 0.1)
		expect(value):toBeNear(0.1726340616503439, 1e-9)
		expect(velocity):toBeNear(3.275788646116552, 1e-9)
		-- A largest speed holds it back.
		local slow, slowVelocity = Mathf.SmoothDamp(0, 10, 0, 1, 2, 0.1)
		expect(slow):toBeNear(0.03452681233006882, 1e-9)
		expect(slowVelocity):toBeNear(0.6551577292233105, 1e-9)
		-- Over frames with the velocity passed back in: closer every frame, never past, then there.
		value, velocity = 0, 0
		for _ = 1, 300 do
			local next
			next, velocity = Mathf.SmoothDamp(value, 10, velocity, 0.5, nil, 1 / 60)
			expect(next >= value and next <= 10):toBe(true)
			value = next
		end
		expect(value):toBeNear(10, 1e-5)
		-- Without a time step it is the frame's.
		Test.StepFrames(1)
		expect(Time.deltaTime > 0):toBe(true)
		local framed, framedVelocity = Mathf.SmoothDamp(0, 10, 0, 1)
		local explicit, explicitVelocity = Mathf.SmoothDamp(0, 10, 0, 1, nil, Time.deltaTime)
		expect(framed):toBe(explicit)
		expect(framedVelocity):toBe(explicitVelocity)
		expect(framed > 0):toBe(true)
		-- No time, no change.
		value, velocity = Mathf.SmoothDamp(1, 10, 3, 0.5, nil, 0)
		expect(value):toBe(1)
		expect(velocity):toBe(3)
		expect(function() return Mathf.SmoothDamp(0, 10, "fast", 1) end):toFail()
	end)

	it("damps angles the shortest way around", function()
		-- From 350 towards 10 degrees is 20 degrees forwards, not 340 back.
		local angle, velocity = Mathf.SmoothDampAngle(350, 10, 0, 1, nil, 0.1)
		expect(angle):toBeNear(350.3452681233007, 1e-9)
		expect(velocity):toBeNear(6.551577292233104, 1e-9)
		-- A largest speed of 2 degrees a second holds it back.
		expect((Mathf.SmoothDampAngle(350, 10, 0, 1, 2, 0.1))):toBeNear(350.03452681233007, 1e-9)
		angle, velocity = 350, 0
		for _ = 1, 300 do
			angle, velocity = Mathf.SmoothDampAngle(angle, 10, velocity, 0.3, nil, 1 / 60)
		end
		expect(Mathf.DeltaAngle(angle, 10)):toBeNear(0, 1e-4)
		expect(angle > 350):toBe(true)
		local framed = Mathf.SmoothDampAngle(350, 10, 0, 1)
		expect(framed):toBe((Mathf.SmoothDampAngle(350, 10, 0, 1, nil, Time.deltaTime)))
	end)

	it("has powers, logarithms and trigonometry", function()
		expect(Mathf.Sqrt(9)):toBe(3)
		expect(Mathf.Pow(2, 10)):toBe(1024)
		expect(Mathf.Exp(0)):toBe(1)
		expect(Mathf.Log(math.exp(2))):toBeNear(2)
		expect(Mathf.Log(8, 2)):toBeNear(3)
		expect(Mathf.Sin(Mathf.pi / 2)):toBeNear(1)
		expect(Mathf.Cos(0)):toBe(1)
		expect(Mathf.Tan(0)):toBe(0)
		expect(Mathf.Asin(1)):toBeNear(Mathf.pi / 2)
		expect(Mathf.Acos(1)):toBe(0)
		expect(Mathf.Atan(1)):toBeNear(Mathf.pi / 4)
		expect(Mathf.Atan2(1, 0)):toBeNear(Mathf.pi / 2)
	end)

	it("is a read-only namespace", function()
		expect(function() Mathf.pi = 3 end):toFail("read-only")
		expect(function() Mathf.Tau = 6.28 end):toFail("read-only")
		expect(function() return Mathf.Clmap end):toFail("did you mean 'Clamp'")
		expect(tostring(Mathf)):toBe("Mathf")
		local count = 0
		for name, value in pairs(Mathf) do
			count = count + 1
		end
		expect(count > 30):toBe(true)
	end)
end)
