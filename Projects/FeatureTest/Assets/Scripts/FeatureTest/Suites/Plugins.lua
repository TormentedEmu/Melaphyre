-- The C# plugin (Plugins/FeatureTestPlugin) through Plugins.Call: arguments and results cross as JSON,
-- and the plugin works on the playing scene through the managed API. A run without .NET (or with
-- --no-plugins) has no plugin functions; the engine reports a plugin that fails to build or load as an
-- error, which fails the run, so a missing plugin here only skips these checks.
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect = T.describe, T.it, T.expect

local available = Plugins.Has("FeatureTest.Add")

describe("Plugins", function()
	it("know which functions exist and reject unknown ones", function()
		expect(Plugins.Has("FeatureTest.NoSuchFunction")):toBe(false)
		expect(function() Plugins.Call("FeatureTest.NoSuchFunction", 1) end):toFail("no plugin function is named 'FeatureTest.NoSuchFunction'")
		if not available then
			Debug.LogWarning("FeatureTest: the C# plugin is not loaded (no .NET, or --no-plugins); its checks are skipped")
		end
	end)

	if not available then
		return
	end

	it("call plugin functions with Lua values", function()
		expect(Plugins.Call("FeatureTest.Add", 2, 3.5)):toBe(5.5)
		local echoed = Plugins.Call("FeatureTest.Echo", "text", 42, true, { a = 1, list = { 1, 2 } }, Vec3(1, 2, 3))
		expect(echoed[1]):toBe("text")
		expect(echoed[2]):toBe(42)
		expect(echoed[3]):toBe(true)
		expect(echoed[4]):toEqual({ a = 1, list = { 1, 2 } })
		expect(echoed[5]):toBeNear({ 1, 2, 3 }, 1e-6)
	end)

	it("follow the scene's lifecycle", function()
		local before = Plugins.Call("FeatureTest.Stats")
		Coroutine.WaitForFrames(2)
		local after = Plugins.Call("FeatureTest.Stats")
		expect(after.SceneStarts >= 1):toBe(true)
		expect(after.Updates - before.Updates):toBe(2)
		expect(after.FixedUpdates > before.FixedUpdates):toBe(true)
		expect(after.LastDeltaTime > 0):toBe(true)
		expect(after.FixedDeltaTime):toBeNear(Time.fixedDeltaTime, 1e-6)
		expect(after.SpaceHeld):toBe(false)
	end)

	it("create and read entities and components", function()
		local id = Plugins.Call("FeatureTest.SpawnLight", "Plugin Light", Vec3(0, 6, 0))
		local entity = Scene.GetEntityByID(id)
		expect(entity.name):toBe("Plugin Light")
		expect(entity.transform.position):toBeNear(Vec3(0, 6, 0), 1e-5)
		local light = entity:GetComponent("Light")
		expect(light.type):toBe("Point")
		expect(light.intensity):toBe(2.5)
		light.intensity = 4
		local read = Plugins.Call("FeatureTest.ReadLight", entity.id)
		expect(read.Intensity):toBe(4)
		expect(read.Type):toBe("Point")
		expect(read.Name):toBe("Plugin Light")
		expect(Plugins.Call("FeatureTest.Find", "Plugin Light")):toBe(entity.id)
		expect(Plugins.Call("FeatureTest.Find", "Nobody Has This Name")):toBeNil()
		entity:Destroy()
		Coroutine.WaitForFrames(1)
	end)

	it("use physics and component methods", function()
		local target = Scene.CreateEntity("Plugin Target")
		target.transform.position = Vec3(500, 0, -5)
		target:AddComponent("BoxCollider")
		local body = target:AddComponent("Rigidbody")
		body.useGravity = false
		body.interpolate = false
		Coroutine.WaitForFrames(1)
		local hit = Plugins.Call("FeatureTest.Raycast", Vec3(500, 0, 0), Vec3(0, 0, -1), 100)
		expect(hit.Entity):toBe(target.id)
		expect(hit.Distance):toBeNear(4.5, 1e-3)
		expect(Plugins.Call("FeatureTest.Raycast", Vec3(500, 0, 0), Vec3(0, 1, 0), 100)):toBeNil()
		expect(Plugins.Call("FeatureTest.Push", target.id, Vec3(0, 3, 0))):toBe(true)
		Coroutine.WaitForFrames(1)
		expect(body:GetVelocity()):toBeNear(Vec3(0, 3, 0), 0.05)
		target:Destroy()
		Coroutine.WaitForFrames(1)

		-- Surface shader parameters from C#: the renderer's own material instance changes.
		local glowing = Scene.CreateEntity("Plugin Glow")
		local renderer = glowing:AddComponent("MeshRenderer")
		renderer:SetMaterial(1, Assets.Load("Assets/Materials/Pulse.mat"))
		expect(Plugins.Call("FeatureTest.Glow", glowing.id, 7)):toBeNear(7, 1e-5)
		expect(renderer:GetMaterialFloat("Speed")):toBeNear(7, 1e-5)
		expect(Assets.Load("Assets/Materials/Pulse.mat"):GetParameter("Speed")):toBeNear(4, 1e-6)
		glowing:Destroy()
		Coroutine.WaitForFrames(1)
	end)
end)
