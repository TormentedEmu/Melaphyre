-- FollowCamera: keeps the camera at an offset from a target and looks at it, gliding along.
-- It moves in OnLateUpdate, after every OnUpdate, so it sees where the target ended up this frame.
local FollowCamera = {}

FollowCamera.Properties = {
	target = { type = "Entity", tooltip = "Who to follow; none: the entity with the tag Player" },
	offset = { type = "Vec3", default = Vec3(0, 4.5, 9), tooltip = "The camera's place relative to the target" },
	lookHeight = { default = 1.2, tooltip = "Looks this far above the target" },
	smoothTime = { default = 0.15, min = 0, tooltip = "Seconds to catch up; 0 is rigid" },
}

function FollowCamera:OnStart()
	if not self.target then
		self.target = Scene.FindEntitiesWithTag("Player")[1]
	end
	self:Snap()
end

-- What to keep in view: a jumping character's ground, so the picture does not bob with every hop, unless
-- it gets far above or below it.
function FollowCamera:Focus()
	local position = self.target.transform.position
	local character = self.target:GetScript("PlatformerCharacter")
	local ground = character and character.groundHeight or position.y
	return Vec3(position.x, Mathf.Clamp(ground, position.y - 2.5, position.y + 3), position.z)
end

function FollowCamera:OnLateUpdate(dt)
	if dt <= 0 or not self.target or not self.target.isValid then
		return
	end
	self.focus, self.speed = Vec3.SmoothDamp(self.focus, self:Focus(), self.speed, self.smoothTime)
	self:Place()
end

-- Goes straight to the target (after a teleport).
function FollowCamera:Snap()
	if self.target then
		self.focus = self:Focus()
		self.speed = Vec3.zero
		self:Place()
	end
end

function FollowCamera:Place()
	self.transform.position = self.focus + self.offset
	self.transform:LookAt(self.focus + Vec3(0, self.lookHeight, 0))
end

return FollowCamera
