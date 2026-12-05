-- Behaviour lifecycle, enabling, properties, messages and coroutines.
local T = require("Scripts.FeatureTest.Harness")
local Shared = require("Scripts.FeatureTest.Shared")
local describe, it, expect, beforeEach, afterEach = T.describe, T.it, T.expect, T.beforeEach, T.afterEach

local RecorderPath = "Assets/Scripts/FeatureTest/Behaviours/Recorder.lua"
local PropsPath = "Assets/Scripts/FeatureTest/Behaviours/Props.lua"

local made = {}

local function Make(name, parent)
	local entity = Scene.CreateEntity(name, parent)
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

describe("Behaviour lifecycle", function()
	beforeEach(Shared.Clear)
	afterEach(DestroyMade)

	it("runs OnCreate and OnEnable at once, OnStart before the first update, and the updates in order", function()
		local entity = Make("Life")
		local recorder = entity:AddScript(RecorderPath, { label = "L" })
		expect(Shared.Joined("L:")):toBe("L:OnCreate L:OnEnable")
		Coroutine.WaitForFrames(1)
		-- Coroutines resume after the frame's OnUpdate calls and before its OnLateUpdate calls.
		expect(Shared.Count("L:OnStart")):toBe(1)
		expect(Shared.Count("L:OnUpdate")):toBe(1)
		expect(Shared.Count("L:OnLateUpdate")):toBe(0)
		expect(recorder.updateDelta > 0):toBe(true)
		-- A frame shorter than the fixed step runs no fixed update (only in runs with a variable frame time).
		Coroutine.WaitUntil(function()
			return Shared.Count("L:OnFixedUpdate") > 0
		end)
		expect(recorder.fixedDelta):toBeNear(Time.fixedDeltaTime, 1e-6)
		expect(recorder.fixedInStep):toBe(true)
		expect(recorder.updateInStep):toBe(false)
		expect(Shared.Count("L:OnLateUpdate") >= 1):toBe(true)
		expect(recorder.lateDelta > 0):toBe(true)
		Shared.Clear()
		entity:Destroy()
		Coroutine.WaitForFrames(1)
		expect(Shared.Joined("L:")):toBe("L:OnDisable L:OnDestroy")
	end)

	it("follows the active state of the entity and its enabled flag", function()
		local parent = Make("Inactive Parent")
		parent.active = false
		local entity = Make("Child", parent)
		local recorder = entity:AddScript(RecorderPath, { label = "C" })
		expect(Shared.Joined("C:")):toBe("")
		parent.active = true
		expect(Shared.Joined("C:")):toBe("C:OnCreate C:OnEnable")
		expect(recorder:IsEnabled()):toBe(true)
		recorder:SetEnabled(false)
		expect(recorder:IsEnabled()):toBe(false)
		expect(Shared.Joined("C:OnDisable")):toBe("C:OnDisable")
		recorder:SetEnabled(true)
		Coroutine.WaitForFrames(1)
		expect(Shared.Count("C:OnStart")):toBe(1)
		expect(function() recorder:SetEnabled("yes") end):toFail("expects a boolean")
	end)

	it("finds behaviours and sends them messages", function()
		local entity = Make("Receiver")
		local first = entity:AddScript(RecorderPath, { label = "A" })
		entity:AddScript(PropsPath)
		entity:AddScript(RecorderPath, { label = "B" })
		expect(entity:GetScript("Recorder")):toBe(first)
		expect(entity:GetScript(RecorderPath)):toBe(first)
		expect(entity:GetScript("Spinner")):toBeNil()
		expect(first.entity):toBe(entity)
		expect(first.transform):toBe(entity.transform)
		entity:SendMessage("Ping", 7)
		expect(Shared.Joined("A:Ping")):toBe("A:Ping:7")
		expect(Shared.Joined("B:Ping")):toBe("B:Ping:7")
		local scripts = entity:GetComponent("Script").scripts
		expect(#scripts):toBe(3)
		expect(function() entity:AddScript(RecorderPath, { nope = 1 }) end):toFail("declares no property 'nope'")
	end)
end)

describe("Behaviour properties", function()
	afterEach(DestroyMade)

	it("start from the declared defaults", function()
		local props = Make("Defaults"):AddScript(PropsPath)
		expect(props.created):toBe(true)
		expect(props.flag):toBe(true)
		expect(props.speed):toBe(5)
		expect(props.label):toBe("Hero")
		expect(props.offset):toEqual(Vec2(1, 2))
		expect(props.direction):toEqual(Vec3(0, 1, 0))
		expect(props.plane):toEqual(Vec4(1, 2, 3, 4))
		expect(props.facing):toEqual(Quat.identity)
		expect(props.tint):toEqual(Color(1, 0.5, 0, 1))
		expect(math.type(props.lives)):toBe("integer")
		expect(props.glow):toEqual(Color.white)
		expect(props.state):toBe("Patrol")
		expect(props.target):toBeNil()
		expect(props.waypoints[2]):toEqual(Vec3(2, 0, 0))
		expect(props.bullet):toBeNil()
		expect(props.secret):toBe(1)
	end)

	it("take overrides converted to the declared types", function()
		local target = Make("Target")
		local crate = Assets.Find("Assets/Prefabs/Crate.prefab")
		local props = Make("Overrides"):AddScript(PropsPath, {
			lives = 12.0,
			state = "Chase",
			target = target,
			bullet = crate,
			clip = Assets.Find("Assets/Audio/Blip.wav"),
			waypoints = { Vec3(9, 9, 9) },
		})
		expect(props.lives):toBe(9)
		expect(props.state):toBe("Chase")
		expect(props.target):toBe(target)
		expect(props.bullet):toEqual(crate)
		expect(props.clip.path):toBe("Assets/Audio/Blip.wav")
		expect(props.waypoints[1]):toEqual(Vec3(9, 9, 9))
		expect(function() Make("Bad"):AddScript(PropsPath, { state = "Sleep" }) end):toFail("'Sleep' is not one of")
	end)
end)

describe("Coroutines", function()
	afterEach(DestroyMade)

	it("wait for seconds, frames and conditions", function()
		local behaviour = Make("Waiter"):AddScript(RecorderPath, { label = "W" })
		local stages = {}
		local ready = false
		behaviour:StartCoroutine(function(label)
			stages[#stages + 1] = label .. ":begin"
			Coroutine.WaitForSeconds(0.05)
			stages[#stages + 1] = label .. ":seconds"
			Coroutine.WaitForFrames(2)
			stages[#stages + 1] = label .. ":frames"
			Coroutine.WaitUntil(function()
				return ready
			end)
			stages[#stages + 1] = label .. ":until"
		end, "W")
		expect(table.concat(stages, " ")):toBe("W:begin")
		Coroutine.WaitForSeconds(0.2)
		expect(table.concat(stages, " ")):toBe("W:begin W:seconds W:frames")
		ready = true
		Coroutine.WaitForFrames(2)
		expect(table.concat(stages, " ")):toBe("W:begin W:seconds W:frames W:until")
	end)

	it("run until the first wait and can be stopped", function()
		local behaviour = Make("Stopper"):AddScript(RecorderPath, { label = "S" })
		local steps = 0
		local id = behaviour:StartCoroutine(function(increment)
			while true do
				steps = steps + increment
				coroutine.yield()
			end
		end, 2)
		expect(math.type(id)):toBe("integer")
		expect(steps):toBe(2)
		Coroutine.WaitForFrames(2)
		local afterTwo = steps
		expect(afterTwo > 2):toBe(true)
		behaviour:StopCoroutine(id)
		Coroutine.WaitForFrames(2)
		expect(steps):toBe(afterTwo)
		behaviour:StartCoroutine(function()
			while true do
				steps = steps + 1
				Coroutine.WaitForFrames(1)
			end
		end)
		behaviour:StopAllCoroutines()
		Coroutine.WaitForFrames(2)
		expect(steps):toBe(afterTwo + 1)
		expect(function() behaviour:StartCoroutine(5) end):toFail("expects a function")
	end)
end)
