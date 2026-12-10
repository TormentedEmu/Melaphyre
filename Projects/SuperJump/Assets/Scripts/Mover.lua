-- Mover: slides an entity back and forth between where it starts and start + offset.
-- Used by the moving platforms, the sliding saw blades and the patrolling spike blobs.
--
-- A platform the player stands on also needs a collider and a Rigidbody with "Is Kinematic" ticked:
-- kinematic bodies follow their transform and push what they meet, but forces never move them.
local Mover = {}

Mover.Properties = {
	offset = { type = "Vec3", default = Vec3(4, 0, 0), tooltip = "Where the far end is, relative to the start" },
	duration = { default = 2.5, min = 0.1, tooltip = "Seconds for one way" },
	pause = { default = 0.4, min = 0, tooltip = "Seconds to rest at each end" },
	phase = { default = 0.0, min = 0, max = 1, tooltip = "Start this far into the cycle (0 to 1), so movers differ" },
	faceTravel = { default = false, tooltip = "Turn to face the direction of travel (enemies)" },
}

function Mover:OnCreate()
	self.start = self.transform.position
	self.velocity = Vec3.zero                      -- metres per second, for scripts that want to know
	local cycle = 2 * (self.duration + self.pause)
	self.time = self.phase * cycle
end

-- Where the mover is at a time: rest, travel out, rest, travel back.
function Mover:PositionAt(time)
	local leg = self.duration + self.pause
	local t = Mathf.PingPong(time, leg)            -- 0 -> leg -> 0 -> leg ...
	local progress = Mathf.Clamp01((t - self.pause * 0.5) / self.duration)
	progress = Mathf.SmoothStep(0, 1, progress)    -- ease in and out instead of bumping at the ends
	return self.start + self.offset * progress
end

function Mover:OnUpdate(dt)
	if dt <= 0 then
		return                                     -- the game is paused (Time.timeScale = 0)
	end
	self.time = self.time + dt
	local before = self.transform.position
	local after = self:PositionAt(self.time)
	self.transform.position = after                -- vectors are copies: always assign the whole position
	self.velocity = (after - before) / dt

	if self.faceTravel and self.velocity.sqrMagnitude > 0.01 then
		local target = Quat.LookRotation(self.velocity.normalized)
		self.transform.rotation = Quat.Slerp(self.transform.rotation, target, math.min(1, 10 * dt))
	end
end

return Mover
