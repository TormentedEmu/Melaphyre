-- Notes in Prefs that the first scene's behaviours were destroyed when Scene.Load switched scenes
-- (the second scene's SceneLoad suite checks it).
local SceneExit = {}

function SceneExit:OnDestroy()
	Prefs.SetString("FeatureTest.ExitedScene", Scene.name)
	Prefs.Save()
end

return SceneExit
