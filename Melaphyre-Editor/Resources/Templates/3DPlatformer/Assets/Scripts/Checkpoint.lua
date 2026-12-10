-- Checkpoint: the player comes back here after a fall. With `goal` it ends the level instead.
local Checkpoint = {}

Checkpoint.Properties = {
	goal = { default = false, tooltip = "Reaching this one wins" },
}

function Checkpoint:OnTriggerEnter(other)
	if other.tag ~= "Player" then
		return
	end
	local game = Scene.FindEntityByName("Game")
	local script = game and game:GetScript("PlatformerGame")
	if not script then
		return
	end
	if self.goal then
		script:Win()
	else
		script:SetCheckpoint(self.transform.position)
	end
end

return Checkpoint
