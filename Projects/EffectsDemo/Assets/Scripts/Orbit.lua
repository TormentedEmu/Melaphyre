-- Orbit.lua: moves its entity on a circle around where it starts, bobbing up and down (the magic orb,
-- whose world-space particle system emits by distance: a trail).
local Orbit = {}
Orbit.Properties = { radius = 2.0, speed = 120.0, bob = 0.35 }

function Orbit:OnStart()
	self.center = self.transform.position
	self.angle = 0
end

function Orbit:OnUpdate(dt)
	self.angle = (self.angle + self.speed * dt) % 360
	local radians = math.rad(self.angle)
	self.transform.position = self.center + Vec3(math.cos(radians) * self.radius, math.sin(radians * 2) * self.bob, math.sin(radians) * self.radius)
end

return Orbit
