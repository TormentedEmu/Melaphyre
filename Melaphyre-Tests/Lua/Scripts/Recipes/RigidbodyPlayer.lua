-- The Rigidbody recipe of Docs/ScriptingAPI.md ("Gravity, floors and jumping"), kept word for word with
-- the document: a dynamic body with a Capsule Collider and Freeze Rotation X, Y and Z, driven by its velocity.
local Player = {}

Player.Properties = {
	speed = 5.0,
	turnSpeed = 720.0,
	jumpHeight = 1.5,
}

function Player:OnCreate()
	self.body = self.entity:GetComponent("Rigidbody")
	self.direction = Vec3.zero
	self.facing = self.transform.rotation
	self.jump = false
end

function Player:OnUpdate(dt)
	-- Input is read every frame: a press lasts one frame, and a frame may have no physics step.
	local move = InputActions.ReadVector2("Move")
	self.direction = Vec3(move.x, 0, -move.y)
	if InputActions.WasPressedThisFrame("Jump") then
		self.jump = true
	end
end

function Player:OnFixedUpdate()
	-- The body is driven with the physics, in the fixed step: keep its fall, replace its walk.
	local up = self.body:GetVelocity().y
	if self.jump and self:IsOnGround() then
		up = Mathf.Sqrt(2 * -Physics.gravity.y * self.jumpHeight)
	end
	self.jump = false
	self.body:SetVelocity(Vec3(self.direction.x * self.speed, up, self.direction.z * self.speed))

	if self.direction.sqrMagnitude > 0.0001 then
		local target = Quat.LookRotation(self.direction)
		self.facing = Quat.RotateTowards(self.facing, target, self.turnSpeed * Time.fixedDeltaTime)
		self.body:MoveRotation(self.facing)
	end
end

function Player:IsOnGround()
	-- A short ray down from just above the feet (a ray does not hit the collider it starts in).
	return Physics.Raycast(self.transform.position + Vec3(0, 0.1, 0), Vec3.down, 0.25) ~= nil
end

return Player
