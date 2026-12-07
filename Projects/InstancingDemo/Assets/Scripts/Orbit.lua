-- Orbit.lua: flies the camera around the field, low enough that the nearest trees show their detailed level
-- and the far ones their coarsest. Space pauses it; A and D turn it by hand.
local Orbit = {}

Orbit.Properties = {
	radius = 45.0, -- metres from the centre
	height = 9.0,
	speed = 4.0, -- degrees per second
	angle = 200.0, -- the starting angle in degrees
	lookAhead = 25.0, -- the camera looks at a point this far towards the centre
	lookHeight = 3.5, -- and this high
}

function Orbit:OnStart()
	self.paused = self.speed == 0
	self:Place()
end

function Orbit:SetPaused(paused)
	self.paused = paused
end

function Orbit:Place()
	local radians = math.rad(self.angle)
	local position = Vec3(math.cos(radians) * self.radius, self.height, math.sin(radians) * self.radius)
	local inward = Vec3(-math.cos(radians), 0, -math.sin(radians))
	local target = position + inward * self.lookAhead
	target = Vec3(target.x, self.lookHeight, target.z)
	self.transform.position = position
	self.transform.rotation = Quat.LookRotation((target - position).normalized, Vec3(0, 1, 0))
end

function Orbit:OnUpdate(dt)
	if Input.GetKeyDown(Key.Space) then
		self.paused = not self.paused
	end
	local turn = 0
	if Input.GetKey(Key.A) then
		turn = turn - 30
	end
	if Input.GetKey(Key.D) then
		turn = turn + 30
	end
	if not self.paused then
		turn = turn + self.speed
	end
	if turn ~= 0 then
		self.angle = (self.angle + turn * dt) % 360
		self:Place()
	end
end

return Orbit
