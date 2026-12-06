-- Spin: turns the entity about its up axis.
local Spin = {}

Spin.Properties = {
	speed = 30.0, -- degrees per second
}

function Spin:OnUpdate(dt)
	self.transform:Rotate(Vec3(0, self.speed * dt, 0))
end

return Spin
