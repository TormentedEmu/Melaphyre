-- FollowCamera: keeps the camera behind and above the player, gliding after her.
-- It runs in OnLateUpdate, after every OnUpdate, so it sees where the player ended up this frame.
local FollowCamera = {}

FollowCamera.Properties = {
	target = { type = "Entity", tooltip = "Who to follow (the Player)" },
	offset = { type = "Vec3", default = Vec3(0, 4.5, 8.5), tooltip = "Camera position relative to the target" },
	lookHeight = { default = 1.4, tooltip = "Aim this far above the target's feet" },
	smoothTime = { default = 0.16, tooltip = "Seconds the camera takes to catch up; 0 is rigid" },
}

function FollowCamera:OnStart()
	if not self.target then
		self.target = Scene.FindEntitiesWithTag("Player")[1]
	end
	self.velocity = Vec3.zero         -- SmoothDamp's memory between frames
	self:Snap()
end

-- Where the camera wants to be. The height follows the last ground she stood on while she jumps,
-- so the picture does not bob up and down with every hop.
function FollowCamera:Goal()
	local position = self.target.transform.position
	local player = self.target:GetScript("PlayerController")
	local groundY = player and player.lastGroundY or position.y
	-- ...but never lose her: when she is far above or below that ground, follow her directly.
	local y = Mathf.Clamp(groundY, position.y - 2.5, position.y + 4)
	return Vec3(position.x, y, position.z)
end

function FollowCamera:OnLateUpdate(dt)
	if not self.target or not self.target.isValid then
		return
	end
	local focus = self:Goal()
	-- SmoothDamp returns the new value and the new velocity: keep the velocity for the next frame.
	self.transform.position, self.velocity = Vec3.SmoothDamp(self.transform.position, focus + self.offset,
		self.velocity, self.smoothTime)
	self.transform:LookAt(self.transform.position - self.offset + Vec3(0, self.lookHeight, 0))
end

-- Jump straight to the goal (after a respawn).
function FollowCamera:Snap()
	if not self.target then
		return
	end
	self.velocity = Vec3.zero
	self.transform.position = self:Goal() + self.offset
	self.transform:LookAt(self.transform.position - self.offset + Vec3(0, self.lookHeight, 0))
end

return FollowCamera
