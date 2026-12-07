-- Application, Time, Debug, print and require, Prefs, Input (no input is injected), Screen and Profiler.
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect, afterEach = T.describe, T.it, T.expect, T.afterEach

describe("Application", function()
	it("describes the player", function()
		expect(Application.isEditor):toBe(false)
		local platform = Application.platform
		expect(platform == "Windows" or platform == "Linux" or platform == "macOS"):toBe(true)
		expect(Application.isPlaying):toBe(true)
		-- Project.Version in FeatureTest.mproj; the engine's own version separately.
		expect(Application.version):toBe("1.2.3")
		expect(string.match(Application.engineVersion, "^%d+%.%d+%.%d+$")):toBeTruthy()
		expect(function() Application.version = "9.9.9" end):toFail("read-only")
		expect(function() Application.engineVersion = "9.9.9" end):toFail("read-only")
	end)

	it("records the target frame rate for the player", function()
		local before = Application.targetFrameRate
		Application.targetFrameRate = 500
		expect(Application.targetFrameRate):toBe(500)
		expect(function() Application.targetFrameRate = 0 end):toFail("between 1 and 1000")
		expect(function() Application.Quit(256) end):toFail("between 0 and 255")
		Application.targetFrameRate = before
		expect(Application.targetFrameRate):toBe(before)
	end)
end)

describe("Time", function()
	afterEach(function()
		Time.timeScale = 1
	end)

	it("advances with the frames", function()
		local frame, time = Time.frameCount, Time.time
		Coroutine.WaitForFrames(3)
		expect(Time.frameCount - frame):toBe(3)
		expect(Time.time > time):toBe(true)
		expect(Time.deltaTime > 0):toBe(true)
		expect(Time.unscaledDeltaTime):toBeNear(Time.deltaTime, 1e-6)
		expect(Time.unscaledTime >= Time.time - 1e-6):toBe(true)
		expect(Time.fixedDeltaTime):toBeNear(1 / 60, 1e-6)
	end)

	it("scales game time and keeps unscaled time running", function()
		expect(Time.timeScale):toBe(1)
		Time.timeScale = 0.5
		Coroutine.WaitForFrames(1)
		expect(Time.deltaTime):toBeNear(Time.unscaledDeltaTime * 0.5, 1e-6)
		local scaled, unscaled = Time.time, Time.unscaledTime
		Time.timeScale = 0
		Coroutine.WaitForFrames(2)
		expect(Time.time):toBeNear(scaled, 1e-9)
		expect(Time.unscaledTime > unscaled):toBe(true)
		expect(function() Time.timeScale = -1 end):toFail("between 0 and 100")
	end)
end)

describe("Debug and print", function()
	it("logs at every level", function()
		Debug.Log("FeatureTest info message", 1)
		Debug.LogWarning("FeatureTest warning message")
		-- Debug.LogError is the game's own output: it does not fail a test run (engine errors do).
		Debug.LogError("FeatureTest expected error message (not a failure)")
		print("FeatureTest print", 42, true)
	end)

	it("runs on past Debug.Break without a debugger", function()
		local reached = false
		Debug.Break()
		reached = true
		expect(reached):toBe(true)
	end)

	it("draws debug lines for the renderer", function()
		Debug.DrawLine(Vec3(0, 3, 0), Vec3(1, 3, 0))
		Debug.DrawRay(Vec3(0, 3, 0), Vec3.up, Color.red, 0.1)
		Debug.DrawWireBox(Vec3(0, 3, 0), Vec3(1), Quat.Euler(0, 45, 0), Color.green)
		Debug.DrawWireSphere(Vec3(0, 3, 0), 2, Color.blue, 0.05)
		Coroutine.WaitForFrames(1)
		expect(function() Debug.DrawWireSphere(Vec3(0), -1) end):toFail("radius")
	end)
end)

describe("require", function()
	it("loads modules once and caches them", function()
		local Shared = require("Scripts.FeatureTest.Shared")
		expect(require("Scripts.FeatureTest.Shared")):toBe(Shared)
		expect(function() require("Scripts.FeatureTest.Missing") end):toFail("not found")
	end)
end)

describe("Prefs", function()
	afterEach(function()
		Prefs.DeleteKey("FeatureTest.Name")
		Prefs.DeleteKey("FeatureTest.Score")
		Prefs.DeleteKey("FeatureTest.Muted")
	end)

	it("stores strings, numbers and booleans and returns defaults", function()
		Prefs.SetString("FeatureTest.Name", "Ada")
		Prefs.SetNumber("FeatureTest.Score", 12.5)
		Prefs.SetBool("FeatureTest.Muted", true)
		expect(Prefs.GetString("FeatureTest.Name")):toBe("Ada")
		expect(Prefs.GetNumber("FeatureTest.Score")):toBe(12.5)
		expect(Prefs.GetBool("FeatureTest.Muted")):toBe(true)
		expect(Prefs.HasKey("FeatureTest.Name")):toBe(true)
		expect(Prefs.GetString("FeatureTest.Missing", "fallback")):toBe("fallback")
		expect(Prefs.GetNumber("FeatureTest.Missing", 7)):toBe(7)
		expect(Prefs.GetBool("FeatureTest.Missing", false)):toBe(false)
		Prefs.Save()
		Prefs.DeleteKey("FeatureTest.Name")
		expect(Prefs.HasKey("FeatureTest.Name")):toBe(false)
	end)

	it("deletes everything", function()
		Prefs.SetString("FeatureTest.Name", "Grace")
		Prefs.DeleteAll()
		expect(Prefs.HasKey("FeatureTest.Name")):toBe(false)
		expect(function() Prefs.SetString("", "x") end):toFail("must not be empty")
	end)
end)

describe("Input without input", function()
	it("reports nothing pressed, moved or connected", function()
		local probeEntity = Scene.CreateEntity("Input Probe")
		local probe = probeEntity:AddScript("Assets/Scripts/FeatureTest/Behaviours/InputProbe.lua")
		Coroutine.WaitForFrames(2)
		expect(probe.samples >= 1):toBe(true)
		expect(probe.key):toBe(false)
		expect(probe.keyDown):toBe(false)
		expect(probe.keyUp):toBe(false)
		expect(probe.mouseDown):toBe(false)
		expect(probe.mouseUp):toBe(false)
		expect(probe.connected):toBe(false)
		expect(probe.padButton):toBe(false)
		expect(probe.padButtonDown):toBe(false)
		expect(probe.padButtonUp):toBe(false)
		expect(probe.padAxis):toBe(0)
		expect(probe.horizontal):toBe(0)
		expect(probe.vertical):toBe(0)
		expect(probe.scroll):toEqual(Vec2(0, 0))
		expect(probe.mouseDelta):toHaveType("Vec2")
		expect(Input.mousePosition):toHaveType("Vec2")
		expect(Input.GetMouseButton(MouseButton.Right)):toBe(false)
		probeEntity:Destroy()
	end)

	it("names keys, buttons and axes", function()
		expect(Key.Space):toBe(32)
		expect(Key.Escape):toBe(256)
		expect(MouseButton.Left):toBe(0)
		expect(GamepadButton.A):toBe(0)
		expect(GamepadAxis.RightTrigger):toBe(5)
		expect(function() Input.GetKey("NoSuchKey") end):toFail("unknown key")
		expect(function() Input.GetAxis("Jump") end):toFail("unknown axis")
	end)
end)

describe("Screen", function()
	it("reports the view size and forwards cursor requests", function()
		expect(Screen.width > 0):toBe(true)
		expect(Screen.height > 0):toBe(true)
		expect(Screen.cursorVisible):toBe(true)
		expect(Screen.cursorLockMode):toBe("None")
		Screen.cursorLockMode = "Confined"
		Screen.cursorVisible = false
		expect(Screen.cursorLockMode):toBe("Confined")
		expect(Screen.cursorVisible):toBe(false)
		Screen.cursorVisible = true
		Screen.cursorLockMode = "None"
		expect(function() Screen.cursorLockMode = "Hidden" end):toFail("not one of")
	end)
end)

describe("Profiler", function()
	it("records markers and frame times in the player", function()
		local was = Profiler.enabled
		Profiler.enabled = true
		expect(Profiler.enabled):toBe(true)
		Profiler.BeginSample("FeatureTest Outer")
		local doubled = Profiler.Sample("FeatureTest Inner", function(value) return value * 2 end, 21)
		expect(doubled):toBe(42)
		expect(function() Profiler.EndSample("FeatureTest Inner") end):toFail("innermost open sample is 'FeatureTest Outer'")
		Profiler.EndSample("FeatureTest Outer")
		expect(function() Profiler.EndSample() end):toFail("no sample is open")
		-- The player records frames while it is on: the last one's time is known a frame later.
		Coroutine.WaitForFrames(2)
		expect(Profiler.lastCpuFrameTime >= 0):toBe(true)
		local gpu = Profiler.lastGpuFrameTime
		expect(gpu == nil or gpu >= 0):toBe(true)
		Profiler.enabled = was
	end)
end)
