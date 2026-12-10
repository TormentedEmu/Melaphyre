-- Checkpoint: a flag with a trigger. Touching it makes this the place the player respawns at.
local Checkpoint = {}

Checkpoint.Properties = {
	flag = { type = "Entity", tooltip = "The flag model: it hops when the checkpoint is taken" },
	effect = { type = "Entity", tooltip = "A ParticleSystem that bursts once" },
}

function Checkpoint:OnTriggerEnter(other)
	if other.tag ~= "Player" or self.taken then
		return
	end
	local game = Scene.FindEntityByName("Game")
	local manager = game and game:GetScript("GameManager")
	-- Respawn on the checkpoint's own spot, facing the way the checkpoint faces.
	if manager and manager:SetCheckpoint(self.transform.position, self.transform.rotation) then
		self.taken = true
		if self.flag then
			-- A little hop: up with one tween, back down with a second one when the first has finished.
			local rest = self.flag.transform.localPosition
			Tween.To(self.flag.transform, "localPosition", rest + Vec3(0, 0.6, 0), 0.18, {
				ease = "OutQuad",
				onComplete = function()
					Tween.To(self.flag.transform, "localPosition", rest, 0.35, "OutBounce")
				end,
			})
		end
		if self.effect then
			self.effect:GetComponent("ParticleSystem"):Restart()
		end
	end
end

return Checkpoint
