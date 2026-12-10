-- SelfTestLauncher: the only script of Assets/Scenes/SelfTest.scene.
-- It asks for a test run and switches to the level; Tests/SelfTest.lua (on the level's "Self Test"
-- entity) sees the request and plays. Prefs carries the request across the scene switch: every scene
-- has its own fresh Lua state, so script variables do not survive Scene.Load. In a --test run Prefs is a
-- temporary file, so the request never leaks into a player's saved data.
local SelfTestLauncher = {}

SelfTestLauncher.Properties = {
	level = { default = "Level1", tooltip = "Scene to test" },
}

function SelfTestLauncher:OnStart()
	Prefs.SetBool("selfTest", true)
	Scene.Load(self.level)
end

return SelfTestLauncher
