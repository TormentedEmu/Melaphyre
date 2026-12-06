-- Beacon.lua: a floating crystal that bobs and pulses forever with yoyo tweens.
local Beacon = {
	Properties = {
		height = { default = 0.35 },
		period = { default = 1.6, tooltip = "Seconds up and down" },
	},
}

function Beacon:OnStart()
	local start = self.transform.position
	self.bob = Tween.To(self.transform, "position", start + Vec3(0, self.height, 0), self.period / 2, { ease = "InOutSine", loops = -1, yoyo = true })
	self.spin = Tween.To(self.transform, "rotation", Quat.Euler(0, 180, 0), self.period, { ease = "Linear", loops = -1 })
	local light = self.entity:GetComponent("Light")
	if light then
		self.pulse = Tween.To(light, "intensity", light.intensity * 2, self.period / 2, { ease = "InOutSine", loops = -1, yoyo = true })
	end
end

return Beacon
