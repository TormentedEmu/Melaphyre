-- Player.lua: a third-person character driven by the keyboard or a gamepad. The Animator's controller
-- (Assets/Animation/Player.controller) crossfades Idle, Walk and Run by the Speed parameter and plays
-- the jump and the sword attack from triggers. Its root motion (RootMotion "Manual") moves the
-- CharacterController here, together with gravity, so the feet never slide. The sword prefab is
-- attached to the right hand bone when the game starts.
--
--   Move: WASD / arrow keys / left stick (relative to the camera)    Run: hold Shift / right bumper
--   Jump: Space / A button                                           Attack: F / left mouse / X button
local Player = {
	Properties = {
		camera = { type = "Entity", tooltip = "Movement is relative to this camera" },
		sword = { type = "Prefab", tooltip = "Attached to the right hand when the game starts" },
		walkSpeed = { default = 0.45, tooltip = "Speed parameter while walking (Run starts above 0.6)" },
		turnRate = { default = 540, tooltip = "Degrees per second the character turns towards the input" },
		jumpHeight = { default = 1.0 },
		jumpDelay = { default = 0.08, tooltip = "Seconds from the jump press to the take-off" },
		gravity = { default = 18 },
	},
}

local DeadZone = 0.2
local Gamepad = 0

function Player:OnStart()
	self.animator = self.entity:GetComponent("Animator")
	self.controller = self.entity:GetComponent("CharacterController")
	self.verticalSpeed = 0
	self.takeOff = nil
	self.groundVelocity = Vec3(0, 0, 0)
	self.airVelocity = Vec3(0, 0, 0)
	-- Drive(...) replaces the devices (the self test uses it); nil reads them.
	self.driven = nil
	if self.sword then
		-- Bones are entities: the prefab's own transform is its grip in the hand.
		self.swordEntity = Scene.Instantiate(self.sword)
		self.animator:Attach(self.swordEntity, "hand_r")
	end
end

-- Movement (x right, z forward, length up to 1), running, and this frame's jump and attack presses.
function Player:ReadInput()
	if self.driven then
		local input = self.driven
		local jump, attack = input.jump, input.attack
		input.jump, input.attack = false, false
		return input.x, input.z, input.run, jump, attack
	end
	local x, z = 0, 0
	if Input.GetKey(Key.A) or Input.GetKey(Key.Left) then x = x - 1 end
	if Input.GetKey(Key.D) or Input.GetKey(Key.Right) then x = x + 1 end
	if Input.GetKey(Key.W) or Input.GetKey(Key.Up) then z = z + 1 end
	if Input.GetKey(Key.S) or Input.GetKey(Key.Down) then z = z - 1 end
	local stickX = Input.GetGamepadAxis(Gamepad, GamepadAxis.LeftX)
	local stickY = -Input.GetGamepadAxis(Gamepad, GamepadAxis.LeftY) -- +Y is down
	if math.abs(stickX) > DeadZone or math.abs(stickY) > DeadZone then
		x, z = stickX, stickY
	end
	local run = Input.GetKey(Key.LeftShift) or Input.GetKey(Key.RightShift) or Input.GetGamepadButton(Gamepad, GamepadButton.RightBumper)
	local jump = Input.GetKeyDown(Key.Space) or Input.GetGamepadButtonDown(Gamepad, GamepadButton.A)
	local attack = Input.GetKeyDown(Key.F) or Input.GetMouseButtonDown(MouseButton.Left) or Input.GetGamepadButtonDown(Gamepad, GamepadButton.X)
	return x, z, run, jump, attack
end

-- The self test's stand-in for the devices: Drive(x, z, run) holds a direction; Drive(nil) releases it.
function Player:Drive(x, z, run)
	if x == nil then
		self.driven = nil
		return
	end
	self.driven = { x = x, z = z, run = run or false, jump = false, attack = false }
end

function Player:PressJump()
	self.driven = self.driven or { x = 0, z = 0, run = false }
	self.driven.jump = true
end

function Player:PressAttack()
	self.driven = self.driven or { x = 0, z = 0, run = false }
	self.driven.attack = true
end

-- The input direction on the ground, relative to the camera.
function Player:WorldDirection(x, z)
	local forward, right = Vec3(0, 0, -1), Vec3(1, 0, 0)
	if self.camera and self.camera.isValid then
		local view = self.camera.transform
		local flatForward = Vec3(view.forward.x, 0, view.forward.z)
		if flatForward.magnitude > 1e-3 then
			forward = flatForward.normalized
			right = Vec3(-forward.z, 0, forward.x)
		end
	end
	local direction = right * x + forward * z
	if direction.magnitude > 1 then
		direction = direction.normalized
	end
	return direction
end

function Player:IsAirborne()
	return self.takeOff ~= nil or self.verticalSpeed > 0 or not self.controller:IsGrounded()
end

function Player:OnUpdate(dt)
	local x, z, run, jump, attack = self:ReadInput()
	local direction = self:WorldDirection(x, z)
	local amount = direction.magnitude
	local airborne = self:IsAirborne()

	-- The model faces +Z: turn it towards the input (not in the air).
	if amount > 0.05 and not airborne then
		local target = Quat.Euler(0, math.deg(math.atan(direction.x, direction.z)), 0)
		local angle = Quat.Angle(self.transform.rotation, target)
		local step = angle > 0 and math.min(1, self.turnRate * dt / angle) or 1
		self.transform.rotation = Quat.Slerp(self.transform.rotation, target, step)
	end
	local speed = 0
	if amount > 0.05 then
		speed = run and 1 or self.walkSpeed
	end
	self.animator:SetFloat("Speed", speed)

	if self.takeOff then
		self.takeOff = self.takeOff - dt
		if self.takeOff <= 0 then
			self.takeOff = nil
			self.verticalSpeed = math.sqrt(2 * self.gravity * self.jumpHeight)
		end
	elseif not airborne then
		self.verticalSpeed = -1 -- keeps the controller on slopes and steps
		if jump then
			self.animator:SetTrigger("Jump")
			self.takeOff = self.jumpDelay
			self.airVelocity = self.groundVelocity -- a running jump keeps its speed
		elseif attack then
			self.animator:SetTrigger("Attack")
		end
	else
		self.verticalSpeed = self.verticalSpeed - self.gravity * dt
	end
	self.animator:SetBool("Grounded", not self:IsAirborne())
end

-- The Animator ran after OnUpdate: this frame's root motion, plus gravity (and in the air the speed of
-- the take-off), moves the controller.
function Player:OnLateUpdate(dt)
	local rootMotion = self.animator:GetDeltaPosition()
	local motion = rootMotion + Vec3(0, self.verticalSpeed * dt, 0)
	if self:IsAirborne() then
		motion = motion + self.airVelocity * dt
	elseif dt > 0 then
		self.groundVelocity = Vec3(rootMotion.x, 0, rootMotion.z) / dt
	end
	local flags = self.controller:Move(motion, dt)
	if flags & 2 ~= 0 and self.verticalSpeed > 0 then
		self.verticalSpeed = 0 -- hit a ceiling
	end
end

return Player
