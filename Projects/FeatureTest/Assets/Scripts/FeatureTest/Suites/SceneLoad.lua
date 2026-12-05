-- Runs in the second scene, which the first one switched to with Scene.Load after its suites: the
-- switch happened after the frame, the first scene's behaviours were destroyed, host requests survived
-- it, and loading reports errors to the calling script.
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect = T.describe, T.it, T.expect

describe("Scene.Load", function()
	it("switched to this scene and stopped the previous one", function()
		expect(Scene.name):toBe("FeatureTestLoaded")
		expect(Prefs.GetString("FeatureTest.ExitedScene")):toBe("FeatureTest")
		-- The first scene's runner kept running after its Scene.Load call: the switch came after the frame.
		expect(Prefs.GetString("FeatureTest.SceneAfterLoadCall")):toBe("FeatureTest")
		Prefs.DeleteKey("FeatureTest.ExitedScene")
		Prefs.DeleteKey("FeatureTest.SceneAfterLoadCall")
		expect(Scene.FindEntityByName("Crate")):toBeNil()
		expect(Scene.FindEntityByName("Loaded Sign")):toBeTruthy()
		expect(Camera.main.name):toBe("Main Camera")
		-- A new scene starts its own clock.
		expect(Time.frameCount < 10):toBe(true)
	end)

	it("reports scenes that cannot be loaded to the script", function()
		expect(function() Scene.Load("Assets/Scenes/Missing.scene") end):toFail("there is no scene 'Assets/Scenes/Missing.scene'")
		expect(function() Scene.Load("Builtin/Cube") end):toFail("expects a Scene (got a StaticMesh)")
		expect(function() Scene.Load(5) end):toFail("expects an asset path")
	end)
end)
