local Shared = require("Scripts.Shared")

describe("Coroutines", function()
	beforeEach(function()
		Shared.Clear()
	end)

	it("wait for seconds, frames and conditions", function()
		local waiter = Scene.CreateEntity("Waiter"):AddScript("Assets/Scripts/Waiter.lua")
		Test.StepFrames(1)
		expect(Shared.Joined("W:")):toBe("W:begin@1")
		Test.StepFrames(3)
		expect(Shared.Joined("W:")):toBe("W:begin@1 W:seconds@4")
		Test.StepFrames(2)
		expect(Shared.Joined("W:")):toBe("W:begin@1 W:seconds@4 W:frames@6")
		Test.StepFrames(3)
		expect(Shared.Joined("W:until")):toBe("")
		waiter.ready = true
		Test.StepFrames(1)
		expect(Shared.Joined("W:until")):toBe("W:until@10")
		Test.StepFrames(1)
		expect(Shared.Joined("W:done")):toBe("W:done@11")
	end)

	it("run immediately until the first wait and can be stopped", function()
		local behaviour = Scene.CreateEntity("Runner"):AddScript("Assets/Scripts/Recorder.lua", { label = "Q" })
		local steps = 0
		local id = behaviour:StartCoroutine(function(increment)
			while true do
				steps = steps + increment
				coroutine.yield()
			end
		end, 2)
		expect(math.type(id)):toBe("integer")
		expect(steps):toBe(2)
		Test.StepFrames(2)
		expect(steps):toBe(6)
		behaviour:StopCoroutine(id)
		Test.StepFrames(2)
		expect(steps):toBe(6)
		behaviour:StartCoroutine(function()
			while true do
				steps = steps + 1
				Coroutine.WaitForFrames(1)
			end
		end)
		behaviour:StopAllCoroutines()
		Test.StepFrames(2)
		expect(steps):toBe(7)
		behaviour:StopCoroutine(9999)
		expect(function() behaviour:StopCoroutine("x") end):toFail("expects the id")
		expect(function() behaviour:StartCoroutine(5) end):toFail("expects a function")
	end)

	it("stop with their entity and report errors", function()
		local entity = Scene.CreateEntity("Doomed")
		local behaviour = entity:AddScript("Assets/Scripts/Recorder.lua")
		local ticks = 0
		behaviour:StartCoroutine(function()
			while true do
				ticks = ticks + 1
				coroutine.yield()
			end
		end)
		entity.active = false
		Test.StepFrames(2)
		expect(ticks):toBe(1)
		entity.active = true
		local failing = Scene.CreateEntity("Failing"):AddScript("Assets/Scripts/Recorder.lua")
		failing:StartCoroutine(function()
			coroutine.yield()
			error("coroutine failure")
		end)
		Test.StepFrames(2)
		expect(Test.Fault(failing.entity, 1)):toBeTruthy()
		expect(string.find(Test.Fault(failing.entity, 1), "coroutine failure", 1, true) ~= nil):toBe(true)
	end)

	it("can only wait inside coroutines", function()
		-- Test bodies are coroutines themselves; a message handler is not.
		local entity = Scene.CreateEntity("Misuse")
		local misuse = entity:AddScript("Assets/Scripts/WaitMisuse.lua")
		entity:SendMessage("TryWait")
		expect(string.find(misuse.message, "inside a coroutine started with self:StartCoroutine", 1, true) ~= nil):toBe(true)
		expect(function() Coroutine.WaitForFrames(-1) end):toFail("frame count")
		expect(function() Coroutine.WaitUntil(5) end):toFail("expects a function")
		expect(function() Coroutine.WaitForSeconds("soon") end):toFail("number of seconds")
	end)
end)
