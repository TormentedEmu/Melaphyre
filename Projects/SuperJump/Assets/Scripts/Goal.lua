-- Goal: the golden ring at the end of the level. Running through its trigger wins the level.
local Goal = {}

Goal.Properties = {
	ring = { type = "Entity", tooltip = "The ring model: it turns slowly and pulses when reached" },
	effect = { type = "Entity", tooltip = "A ParticleSystem that bursts when the level is won" },
}

function Goal:OnUpdate(dt)
	if self.ring and not self.reached then
		self.ring.transform:Rotate(Vec3(0, 40 * dt, 0))
	end
end

function Goal:OnTriggerEnter(other)
	if other.tag ~= "Player" or self.reached then
		return
	end
	self.reached = true
	if self.ring then
		-- yoyo + loops: grow and shrink three times.
		local scale = self.ring.transform.localScale
		Tween.To(self.ring.transform, "localScale", scale * 1.25, 0.25, { ease = "InOutSine", loops = 6, yoyo = true })
	end
	if self.effect then
		self.effect:GetComponent("ParticleSystem"):Restart()
	end
	local game = Scene.FindEntityByName("Game")
	if game then
		game:SendMessage("OnGoalReached")          -- GameManager:OnGoalReached
	end
end

return Goal
