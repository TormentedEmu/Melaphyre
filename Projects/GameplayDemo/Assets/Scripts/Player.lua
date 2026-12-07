-- Player.lua: walks with the "Move" input action (WASD or the left stick) and jumps with "Jump" (Space or
-- the A button; rebindable in the pause menu) through a CharacterController, so walls and the door stop it.
local Player = {}

Player.Properties = {
	speed = { default = 6.0, min = 0, tooltip = "Metres per second" },
	jumpSpeed = { default = 7.0, min = 0, tooltip = "Upward speed of a jump" },
	gravity = { default = 20.0, min = 0, tooltip = "Metres per second squared while airborne" },
}

function Player:OnCreate()
	self.controller = self.entity:GetComponent("CharacterController")
	self.verticalSpeed = 0
	self.jumps = 0
end

-- Drives the player instead of the input actions (the self-test; nil gives control back).
function Player:Drive(x, y, jump)
	self.driven = x ~= nil and { move = Vec2(x, y), jump = jump } or nil
end

function Player:OnUpdate(dt)
	if dt <= 0 then
		return
	end
	local move = self.driven and self.driven.move or InputActions.ReadVector2("Move")
	if move.magnitude > 1 then
		move = move.normalized
	end
	-- The camera looks along -Z: up on the stick walks away from it.
	local direction = Vec3(move.x, 0, -move.y)
	if self.controller:IsGrounded() then
		self.verticalSpeed = -1
		local jump = InputActions.WasPressedThisFrame("Jump")
		if self.driven then
			jump = self.driven.jump
			self.driven.jump = false
		end
		if jump then
			self.verticalSpeed = self.jumpSpeed
			self.jumps = self.jumps + 1
			Audio.PlayOneShot("Assets/Audio/Click.wav", 0.4, "Effects")
		end
	else
		self.verticalSpeed = self.verticalSpeed - self.gravity * dt
	end
	local horizontal = direction * self.speed
	self.controller:Move(Vec3(horizontal.x, self.verticalSpeed, horizontal.z) * dt, dt)
	if direction.magnitude > 0.1 then
		self.transform.rotation = Quat.LookRotation(direction)
	end
end

return Player
