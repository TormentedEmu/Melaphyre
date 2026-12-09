-- The CharacterController recipe of Docs/ScriptingAPI.md ("Gravity, floors and jumping"), kept word for
-- word with the document: walks with the Move action, falls, jumps and turns to face where it goes.
local Player = {}

Player.Properties = {
	speed = 5.0,          -- metres a second
	turnSpeed = 720.0,    -- degrees a second
	jumpHeight = 1.5,     -- metres
}

function Player:OnCreate()
	self.controller = self.entity:GetComponent("CharacterController")
	self.animator = self.entity:GetComponentInChildren("Animator")   -- the model's, when the model is a child
	self.verticalSpeed = 0
end

function Player:OnUpdate(dt)
	local move = InputActions.ReadVector2("Move")
	local direction = Vec3(move.x, 0, -move.y)
	local gravity = Physics.gravity.y                                -- -9.81

	if self.controller:IsGrounded() then
		self.verticalSpeed = -2                                      -- a small push keeps the feet on the ground
		if InputActions.WasPressedThisFrame("Jump") then
			self.verticalSpeed = Mathf.Sqrt(2 * -gravity * self.jumpHeight)
		end
	else
		self.verticalSpeed = self.verticalSpeed + gravity * dt
	end

	-- One Move a frame, walking and falling together: it stops at walls and floors and climbs steps.
	local flags = self.controller:Move((direction * self.speed + Vec3(0, self.verticalSpeed, 0)) * dt, dt)
	if flags & 2 ~= 0 and self.verticalSpeed > 0 then
		self.verticalSpeed = 0                                       -- bumped its head (Above)
	end

	if direction.sqrMagnitude > 0.0001 then
		local target = Quat.LookRotation(direction)
		self.transform.rotation = Quat.RotateTowards(self.transform.rotation, target, self.turnSpeed * dt)
	end
	if self.animator then
		self.animator:SetFloat("Speed", direction.magnitude * self.speed)
	end
end

return Player
