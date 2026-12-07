-- Swing.lua: on the last link of the chain. Every few seconds it gives the link a sideways push, so the
-- chain of PointJoints keeps swinging.
local Swing = {}

Swing.Properties = {
	interval = { default = 3.0, min = 0.1, tooltip = "Seconds between pushes" },
	impulse = { type = "Vec3", default = Vec3(1.5, 0, 0.5), tooltip = "The push (newton seconds)" },
}

function Swing:OnCreate()
	self.body = self.entity:GetComponent("Rigidbody")
	self.timer = 0
	self.pushes = 0
end

function Swing:OnFixedUpdate(dt)
	self.timer = self.timer - dt
	if self.timer > 0 then
		return
	end
	self.timer = self.interval
	self.pushes = self.pushes + 1
	-- Alternate sides, so the chain swings back and forth.
	local sign = self.pushes % 2 == 0 and -1 or 1
	self.body:AddForce(self.impulse * sign, "Impulse")
end

return Swing
