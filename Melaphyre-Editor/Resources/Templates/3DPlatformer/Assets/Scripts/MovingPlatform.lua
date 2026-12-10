-- MovingPlatform: slides an entity back and forth. Give it a collider and a Rigidbody with Is Kinematic, so
-- characters stand on it and ride along.
local MovingPlatform = {}

MovingPlatform.Properties = {
	travel = { type = "Vec3", default = Vec3(5, 0, 0), tooltip = "From where it starts to the far end" },
	duration = { default = 3.0, min = 0.1, tooltip = "Seconds for one way" },
	pause = { default = 0.5, min = 0, tooltip = "Seconds of rest at each end" },
}

function MovingPlatform:OnCreate()
	self.start = self.transform.position
	self.time = 0
end

-- Physics moves in fixed steps: a platform that moves with them carries its passengers evenly.
function MovingPlatform:OnFixedUpdate(dt)
	self.time = self.time + dt
	local way = Mathf.PingPong(self.time, self.duration + self.pause)
	local progress = Mathf.Clamp01((way - self.pause * 0.5) / self.duration)
	self.transform.position = self.start + self.travel * Mathf.SmoothStep(0, 1, progress)
end

return MovingPlatform
