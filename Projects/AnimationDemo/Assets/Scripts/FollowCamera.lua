-- FollowCamera.lua: a third-person camera that trails the target from behind and above, smoothed.
-- Q / E or the right stick orbit around the target.
local FollowCamera = {
	Properties = {
		target = { type = "Entity" },
		distance = { default = 5.0 },
		height = { default = 2.6 },
		lookHeight = { default = 1.1, tooltip = "The point of the target the camera looks at" },
		smoothing = { default = 6, tooltip = "Higher follows more tightly" },
		orbitSpeed = { default = 100, tooltip = "Degrees per second" },
	},
}

function FollowCamera:OnStart()
	self.yaw = 0
	if self.target and self.target.isValid then
		self.transform.position = self:Desired()
		self.transform:LookAt(self:Focus())
	end
end

function FollowCamera:Focus()
	return self.target.transform.position + Vec3(0, self.lookHeight, 0)
end

-- Behind the target (+Z of the world at yaw 0), raised by `height`.
function FollowCamera:Desired()
	local offset = Quat.Euler(0, self.yaw, 0) * Vec3(0, 0, self.distance)
	return self.target.transform.position + offset + Vec3(0, self.height, 0)
end

function FollowCamera:OnLateUpdate(dt)
	if not (self.target and self.target.isValid) then
		return
	end
	local orbit = 0
	if Input.GetKey(Key.Q) then orbit = orbit - 1 end
	if Input.GetKey(Key.E) then orbit = orbit + 1 end
	local stick = Input.GetGamepadAxis(0, GamepadAxis.RightX)
	if math.abs(stick) > 0.2 then
		orbit = stick
	end
	self.yaw = self.yaw + orbit * self.orbitSpeed * dt
	local blend = 1 - math.exp(-self.smoothing * dt)
	self.transform.position = Vec3.Lerp(self.transform.position, self:Desired(), blend)
	self.transform:LookAt(self:Focus())
end

return FollowCamera
