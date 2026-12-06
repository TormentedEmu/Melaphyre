-- Spin.lua: turns a sprite about its Z axis and bobs it (the coins).
local Spin = {}

Spin.Properties = {
	degreesPerSecond = 90.0,
	bobHeight = { default = 0.08, min = 0 },
}

function Spin:OnUpdate(dt)
	self.transform:Rotate(Vec3(0, 0, self.degreesPerSecond * dt))
	local scale = 1 + self.bobHeight * math.sin(Time.time * 4)
	self.transform.localScale = Vec3(scale, scale, 1)
end

return Spin
