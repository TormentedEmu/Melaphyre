-- Moves its entity along +X at `speed` units per second.
local Mover = {}

Mover.Properties = {
	speed = 2.0,
}

function Mover:OnUpdate(dt)
	local position = self.transform.position
	self.transform.position = position + Vec3(self.speed * dt, 0, 0)
end

return Mover
