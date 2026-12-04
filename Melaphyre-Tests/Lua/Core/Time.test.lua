describe("Time", function()
	it("advances with the frames", function()
		expect(Time.frameCount):toBe(0)
		Test.StepFrames(3)
		expect(Time.frameCount):toBe(3)
		expect(Time.deltaTime):toBeNear(1 / 60)
		expect(Time.fixedDeltaTime):toBeNear(1 / 60)
		expect(Time.time):toBeNear(3 / 60)
		expect(Time.unscaledDeltaTime):toBeNear(1 / 60)
		expect(Time.unscaledTime):toBeNear(3 / 60)
	end)

	it("scales game time", function()
		expect(Time.timeScale):toBe(1)
		Time.timeScale = 0.5
		local before = Time.time
		Test.StepFrames(2)
		expect(Time.deltaTime):toBeNear(1 / 120)
		expect(Time.unscaledDeltaTime):toBeNear(1 / 60)
		expect(Time.time - before):toBeNear(1 / 60)
		Time.timeScale = 1
	end)

	it("keeps unscaled time running while the time scale is 0", function()
		local scaled, unscaled = Time.time, Time.unscaledTime
		Time.timeScale = 0
		Test.StepFrames(6)
		expect(Time.time):toBeNear(scaled, 1e-9)
		expect(Time.deltaTime):toBe(0)
		expect(Time.unscaledDeltaTime):toBeNear(1 / 60)
		expect(Time.unscaledTime - unscaled):toBeNear(6 / 60, 1e-6)
		Time.timeScale = 1
	end)

	it("rejects invalid time scales and writes to read-only values", function()
		expect(function() Time.timeScale = -1 end):toFail("between 0 and 100")
		expect(function() Time.timeScale = "fast" end):toFail()
		expect(function() Time.deltaTime = 1 end):toFail("read-only")
		expect(function() Time.speed = 1 end):toFail("read-only")
	end)

	it("reports the fixed step inside OnFixedUpdate", function()
		local entity = Scene.CreateEntity("Timed")
		local recorder = entity:AddScript("Assets/Scripts/Recorder.lua")
		Time.timeScale = 2
		Test.StepFrames(2)
		Time.timeScale = 1
		expect(recorder.fixedDelta):toBeNear(1 / 60)
		expect(recorder.updateDelta):toBeNear(2 / 60)
	end)
end)
