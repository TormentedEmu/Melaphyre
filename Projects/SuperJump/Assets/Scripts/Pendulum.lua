-- Pendulum: swings an entity about its own Z axis, like the spiked ball on its chain.
-- Put it on the pivot (the top of the chain); the chain and the ball are children hanging below it.
local Pendulum = {}

Pendulum.Properties = {
	angle = { default = 55.0, min = 0, max = 180, tooltip = "How far it swings to each side, in degrees" },
	period = { default = 3.0, min = 0.1, tooltip = "Seconds for one full swing there and back" },
	phase = { default = 0.0, min = 0, max = 1, tooltip = "Start this far into the swing (0 to 1)" },
}

function Pendulum:OnCreate()
	self.time = self.phase * self.period
	self.rest = self.transform.localRotation       -- the rotation it hangs at
end

function Pendulum:OnUpdate(dt)
	self.time = self.time + dt
	-- A sine wave is a good pendulum: slow at the ends, fast through the middle.
	local swing = self.angle * Mathf.Sin(2 * Mathf.pi * self.time / self.period)
	self.transform.localRotation = self.rest * Quat.Euler(0, 0, swing)
end

return Pendulum
