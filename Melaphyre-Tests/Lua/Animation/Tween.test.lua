-- Tween.To / Tween.Value and Tweener (Docs/Design/Animation.md §10.2). Tweens update after OnUpdate and
-- the coroutines: a tween started in a test has advanced n frames (1/60 s each) after Test.StepFrames(n).

local made = {}

local function Make(name)
	local entity = Scene.CreateEntity(name)
	made[#made + 1] = entity
	return entity
end

describe("Tween", function()
	afterEach(function()
		Tween.StopAll()
		for _, entity in ipairs(made) do
			if entity.isValid then
				entity:Destroy()
			end
		end
		made = {}
		Test.StepFrames(1)
	end)

	it("animates a table field linearly and calls onComplete", function()
		local data = { value = 0 }
		local completed = 0
		local tween = Tween.To(data, "value", 60, 1, { ease = "Linear", onComplete = function() completed = completed + 1 end })
		expect(tween.isPlaying):toBe(true)
		expect(tostring(tween)):toHaveType("string")
		Test.StepFrames(30)
		expect(data.value):toBeNear(30, 1e-3)
		expect(tween.progress):toBeNear(0.5, 1e-3)
		Test.StepFrames(31)
		expect(data.value):toBe(60)
		expect(completed):toBe(1)
		expect(tween.isPlaying):toBe(false)
		expect(tween.progress):toBe(1)
	end)

	it("animates component fields: positions, rotations and colours", function()
		local entity = Make("Tweened")
		Tween.To(entity.transform, "position", Vec3(6, 0, 0), 0.5, "Linear")
		Tween.To(entity.transform, "rotation", Quat.Euler(0, 90, 0), 0.5, "Linear")
		local light = entity:AddComponent("Light")
		light.color = Color(1, 0, 0, 1)
		Tween.To(light, "color", Color(0, 0, 1, 1), 0.5, "Linear")
		Tween.To(light, "intensity", 3, 0.5, "Linear")
		Test.StepFrames(15)
		expect(entity.transform.position):toBeNear(Vec3(3, 0, 0), 1e-3)
		expect(Quat.Angle(entity.transform.rotation, Quat.Euler(0, 45, 0))):toBeNear(0, 0.01)
		expect(light.intensity):toBeNear(2, 1e-3)
		expect(light.color):toBeNear(Color(0.5, 0, 0.5, 1), 1e-3)
	end)

	it("calls onUpdate with values from Tween.Value", function()
		local seen = nil
		Tween.Value(Vec2(0, 0), Vec2(10, 20), 1, function(v) seen = v end, "Linear")
		Test.StepFrames(6)
		expect(seen):toBeNear(Vec2(1, 2), 1e-3)
		expect(Tween.Ease("InQuad", 0.5)):toBeNear(0.25, 1e-6)
	end)

	it("waits for its delay, repeats and plays back and forth", function()
		local data = { x = 0 }
		Tween.To(data, "x", 1, 0.5, { ease = "Linear", delay = 0.5, loops = 1, yoyo = true })
		Test.StepFrames(15)
		expect(data.x):toBe(0)
		Test.StepFrames(30) -- 0.25 s of delay left, then 0.25 s into the first play
		expect(data.x):toBeNear(0.5, 1e-3)
		Test.StepFrames(30) -- 0.25 s into the second play, backwards
		expect(data.x):toBeNear(0.5, 1e-3)
		Test.StepFrames(20)
		expect(data.x):toBe(0)
	end)

	it("runs on unscaled time when asked", function()
		local scaled = { x = 0 }
		local unscaled = { x = 0 }
		Time.timeScale = 0
		Tween.To(scaled, "x", 1, 1, "Linear")
		Tween.To(unscaled, "x", 1, 1, { ease = "Linear", unscaled = true })
		Test.StepFrames(30)
		Time.timeScale = 1
		expect(scaled.x):toBe(0)
		expect(unscaled.x):toBeNear(0.5, 1e-3)
	end)

	it("pauses, resumes, completes and stops", function()
		local data = { a = 0, b = 0 }
		local completed = false
		local first = Tween.To(data, "a", 10, 1, { ease = "Linear", onComplete = function() completed = true end })
		local second = Tween.To(data, "b", 10, 1, "Linear")
		first:Pause()
		expect(first.isPlaying):toBe(false)
		Test.StepFrames(30)
		expect(data.a):toBe(0)
		first:Resume()
		first:Complete()
		expect(data.a):toBe(10)
		expect(completed):toBe(true)
		Test.StepFrames(6)
		second:Stop()
		local stopped = data.b
		Test.StepFrames(6)
		expect(data.b):toBe(stopped)
		expect(second.isPlaying):toBe(false)
	end)

	it("survives callbacks that stop or complete tweens while one completes", function()
		-- b:Complete() runs b's onUpdate, which stops a (a different index of the runner's list).
		local data = { x = 0 }
		local completedB = 0
		local a = Tween.To(data, "x", 1, 1)
		local b = Tween.Value(0, 1, 1, function() a:Stop() end, { onComplete = function() completedB = completedB + 1 end })
		b:Complete()
		expect(a.isPlaying):toBe(false)
		expect(b.isPlaying):toBe(false)
		expect(completedB):toBe(1)

		-- Tween.StopAll() from an onUpdate while its tween completes.
		local completedC = 0
		local c = Tween.Value(0, 1, 1, function() Tween.StopAll() end, { onComplete = function() completedC = completedC + 1 end })
		local d = Tween.Value(0, 1, 1, function() end)
		c:Complete()
		expect(c.isPlaying):toBe(false)
		expect(d.isPlaying):toBe(false)
		expect(completedC):toBe(0) -- StopAll stopped it before Complete could finish it

		-- A tween that completes itself from its own onUpdate (during an update) finishes once.
		local selfCompleted = 0
		local e
		e = Tween.Value(0, 1, 1, function() e:Complete() end, { onComplete = function() selfCompleted = selfCompleted + 1 end })
		Test.StepFrames(1)
		expect(selfCompleted):toBe(1)
		expect(e.isPlaying):toBe(false)

		-- Every reference was released once: new tweens reach their own targets and callbacks.
		local seen = {}
		Tween.Value(0, 10, 0.5, function(v) seen.first = v end, "Linear")
		Tween.Value(0, 20, 0.5, function(v) seen.second = v end, "Linear")
		local other = { y = 0 }
		Tween.To(other, "y", 30, 0.5, "Linear")
		Test.StepFrames(15)
		expect(seen.first):toBeNear(5, 1e-3)
		expect(seen.second):toBeNear(10, 1e-3)
		expect(other.y):toBeNear(15, 1e-3)
		expect(data.x):toBe(0)
	end)

	it("stops the tweens of one target, or all", function()
		local a = { v = 0 }
		local b = { v = 0 }
		Tween.To(a, "v", 1, 1)
		Tween.To(b, "v", 1, 1)
		Tween.To(b, "v", 2, 1)
		expect(Tween.StopAll(b)):toBe(2)
		expect(Tween.StopAll()):toBe(1)
	end)

	it("reports bad input and stops when its entity is destroyed", function()
		local data = { v = 0, name = "x" }
		expect(function() Tween.To(data, "v", 1, 1, "Wobbly") end):toFail("unknown ease 'Wobbly'")
		expect(function() Tween.To(data, "missing", 1, 1) end):toFail("has no value 'missing'")
		expect(function() Tween.To(data, "name", 1, 1) end):toFail("must be a number, Vec2")
		expect(function() Tween.To(data, "v", Vec3(1, 1, 1), 1) end):toFail("is a number, the target value a Vec3")
		expect(function() Tween.To(data, "v", 1, -1) end):toFail("duration")
		expect(function() Tween.To(data, "v", 1, 1, { loops = -2 }) end):toFail("loops")
		expect(function() Tween.Value(0, 1, 1, "not a function") end):toFail("onUpdate must be a function")
		expect(function() Tween.Ease("Nope", 0.5) end):toFail("unknown ease")

		local doomed = Make("Doomed")
		Tween.To(doomed.transform, "position", Vec3(5, 5, 5), 1)
		Test.StepFrames(2)
		doomed:Destroy()
		Test.StepFrames(3)
		expect(Test.LogContains("Tween of 'position' stopped")):toBe(true)
	end)
end)
