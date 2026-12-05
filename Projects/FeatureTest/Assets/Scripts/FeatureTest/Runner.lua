-- Runs the FeatureTest suites of a scene (Projects/FeatureTest, Docs/Architecture.md §6): requires every
-- module in `suites` (each registers tests with the harness), runs them in a coroutine, then either loads
-- `nextScene` (the counts travel in Prefs) or reports the totals and quits with the number of failures,
-- which is the exit code of `Melaphyre-Runtime --test`.
local Harness = require("Scripts.FeatureTest.Harness")

local Runner = {}

Runner.Properties = {
	suites = { type = "Array", elementType = "String", default = {}, tooltip = "Lua modules that register tests" },
	nextScene = { default = "", tooltip = "Scene loaded after the suites; empty: quit with the failure count" },
}

local PassedKey = "FeatureTest.Passed"
local FailedKey = "FeatureTest.Failed"

function Runner:OnStart()
	for _, suite in ipairs(self.suites) do
		require(suite)
	end
	Debug.Log(string.format("FeatureTest: %d test(s) in scene '%s'", Harness.Count(), Scene.name))
	self:StartCoroutine(function()
		self:RunSuites()
	end)
end

function Runner:RunSuites()
	local passed, failed = Harness.Run()
	-- The suites may change Prefs: read the earlier scenes' counts only now.
	local totalPassed = Prefs.GetNumber(PassedKey, 0) + passed
	local totalFailed = Prefs.GetNumber(FailedKey, 0) + failed
	if self.nextScene ~= "" then
		Prefs.SetNumber(PassedKey, totalPassed)
		Prefs.SetNumber(FailedKey, totalFailed)
		Scene.Load(self.nextScene)
		-- Still this scene: the switch happens after the frame (the next scene's SceneLoad suite checks it).
		Prefs.SetString("FeatureTest.SceneAfterLoadCall", Scene.name)
		Prefs.Save()
		return
	end

	Prefs.DeleteKey(PassedKey)
	Prefs.DeleteKey(FailedKey)
	Prefs.Save()
	local message = string.format("FeatureTest finished: %d passed, %d failed", totalPassed, totalFailed)
	if totalFailed > 0 then
		Debug.LogError(message)
	else
		Debug.Log(message)
	end
	Application.Quit(math.min(math.tointeger(totalFailed) or 255, 255))
end

return Runner
