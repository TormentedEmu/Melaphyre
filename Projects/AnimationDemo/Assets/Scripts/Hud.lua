-- Hud.lua: shows the player's animator state on screen and fades the title in with a tween.
local Hud = {
	Properties = {
		player = { type = "Entity" },
		title = { type = "Entity", tooltip = "A TextRenderer faded in when the game starts" },
	},
}

function Hud:OnStart()
	self.text = self.entity:GetComponent("TextRenderer")
	if self.title and self.title.isValid then
		local text = self.title:GetComponent("TextRenderer")
		local color = text.color
		text.color = Color(color.r, color.g, color.b, 0)
		Tween.To(text, "color", Color(color.r, color.g, color.b, 1), 1.2, { ease = "OutCubic", delay = 0.3 })
	end
end

function Hud:OnUpdate()
	if not (self.player and self.player.isValid) then
		return
	end
	local animator = self.player:GetComponent("Animator")
	local state = animator:GetCurrentState()
	if animator:IsInTransition() then
		state = state .. " -> " .. animator:GetNextState()
	end
	local speed = animator:GetFloat("Speed")
	local rootSpeed = animator:GetDeltaPosition().magnitude / math.max(Time.deltaTime, 1e-6)
	self.text.text = string.format("State: %s\nSpeed: %.2f\nRoot motion: %.2f m/s", state, speed, rootSpeed)
end

return Hud
