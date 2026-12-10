-- PlatformerCharacter: runs, turns and jumps a character with a CharacterController. Put it on your own
-- character: an entity with a CharacterController, its model as a child looking along -Z.
--
-- It reads the input actions Move and Jump (Project Settings > Input), and moves relative to the camera.
-- An Animator on the entity or its model plays along: give its controller any of the parameters
--   Speed (Float, metres per second), Grounded (Bool), VerticalSpeed (Float).
-- Other scripts of the entity hear OnJump() and OnLand(speed).
local PlatformerCharacter = {}

PlatformerCharacter.Properties = {
	speed = { default = 6.0, min = 0, max = 30, tooltip = "Run speed in metres per second" },
	acceleration = { default = 60.0, min = 0, tooltip = "How fast the speed changes, metres per second per second" },
	airControl = { default = 0.5, min = 0, max = 1, tooltip = "How much of the acceleration works in the air" },
	turnSpeed = { default = 800.0, min = 0, tooltip = "Degrees per second" },
	jumpHeight = { default = 1.8, min = 0, max = 20, tooltip = "Height of a full jump in metres" },
	extraJumps = { type = "Int", default = 0, min = 0, max = 5, tooltip = "Jumps in the air: 1 for a double jump" },
	shortHop = { default = 0.45, min = 0, max = 1, tooltip = "Upward speed kept when Jump is let go early; 1: every jump is a full one" },
	gravityScale = { default = 2.2, min = 0, tooltip = "Multiplies the project's gravity: above 1 makes jumps snappier" },
	coyoteTime = { default = 0.12, min = 0, tooltip = "Seconds after walking off an edge in which a jump still works" },
	jumpBuffer = { default = 0.12, min = 0, tooltip = "Seconds a jump pressed just before landing is remembered" },
	moveAction = { default = "Move", tooltip = "The input action to run with" },
	jumpAction = { default = "Jump", tooltip = "The input action to jump with" },
}

function PlatformerCharacter:OnCreate()
	self.controller = self.entity:GetComponent("CharacterController")
	if not self.controller then
		Debug.LogError("PlatformerCharacter needs a CharacterController on '" .. self.entity.name .. "'")
		self:SetEnabled(false)
		return
	end
	self.velocity = Vec3.zero          -- along the ground, metres per second
	self.verticalSpeed = 0             -- up is positive
	self.airTime = 0                   -- seconds since the feet last touched the ground
	self.jumpPressedAgo = math.huge    -- seconds since Jump was pressed
	self.jumpsLeft = self.extraJumps
	self.rising = false                -- in a jump that letting go of the button can still cut short
	self.hasControl = true
	self.groundHeight = self.transform.position.y   -- of the ground last stood on (cameras like it)
end

function PlatformerCharacter:OnStart()
	-- The Animator's parameters that its controller has: setting one it does not have is an error.
	self.animated = {}
	local animator = self.entity:GetComponentInChildren("Animator")
	for name, get in pairs({ Speed = "GetFloat", VerticalSpeed = "GetFloat", Grounded = "GetBool" }) do
		self.animated[name] = animator ~= nil and pcall(function() return animator[get](animator, name) end)
	end
	self.animator = animator
end

function PlatformerCharacter:OnUpdate(dt)
	if dt <= 0 then
		return                         -- paused (Time.timeScale = 0)
	end
	local grounded = self.controller:IsGrounded() and self.verticalSpeed <= 0
	local stick, jumpPressed, jumpReleased = self:ReadInput()
	local gravity = Physics.gravity.y * self.gravityScale

	-- Gravity: the script keeps the vertical speed, the CharacterController does not fall by itself.
	if grounded then
		if self.airTime > 0.1 then
			self.entity:SendMessage("OnLand", -self.verticalSpeed)
		end
		self.verticalSpeed = -2        -- a small push down keeps the feet on slopes and steps
		self.airTime = 0
		self.jumpsLeft = self.extraJumps
		self.rising = false
		self.groundHeight = self.transform.position.y
	else
		self.verticalSpeed = self.verticalSpeed + gravity * dt
		self.airTime = self.airTime + dt
	end

	-- Jump, from the ground, shortly after leaving it, or in the air.
	self.jumpPressedAgo = jumpPressed and 0 or self.jumpPressedAgo + dt
	if self.jumpPressedAgo <= self.jumpBuffer then
		if self.airTime <= self.coyoteTime then
			self:Jump()
		elseif jumpPressed and self.jumpsLeft > 0 then
			self.jumpsLeft = self.jumpsLeft - 1
			self:Jump()
		end
	end
	if jumpReleased and self.rising and self.verticalSpeed > 0 then
		self.verticalSpeed = self.verticalSpeed * self.shortHop
		self.rising = false
	end

	-- Run: the speed moves towards what the stick asks for.
	local direction = self:CameraRelative(stick)
	local change = self.acceleration * (grounded and 1 or self.airControl) * dt
	self.velocity = Vec3.MoveTowards(self.velocity, direction * self.speed, change)

	-- Move once a frame: running and falling together. Move stops at walls, climbs small steps and rides
	-- along with moving platforms.
	local flags = self.controller:Move((self.velocity + Vec3(0, self.verticalSpeed, 0)) * dt, dt)
	if flags & 2 ~= 0 and self.verticalSpeed > 0 then
		self.verticalSpeed = 0         -- bumped into something above
	end

	if direction.sqrMagnitude > 0.0001 then
		self.transform.rotation = Quat.RotateTowards(self.transform.rotation, Quat.LookRotation(direction), self.turnSpeed * dt)
	end
	self:Animate()
end

-- This frame's stick, "Jump was pressed" and "Jump was let go". Set self.input to a function that returns
-- the three to drive the character yourself (a cutscene, a test).
function PlatformerCharacter:ReadInput()
	if not self.hasControl then
		return Vec2.zero, false, false
	end
	if self.input then
		return self.input(self)
	end
	return InputActions.ReadVector2(self.moveAction),
		InputActions.WasPressedThisFrame(self.jumpAction),
		InputActions.WasReleasedThisFrame(self.jumpAction)
end

-- The stick as a direction in the world: up on the stick walks away from the camera.
function PlatformerCharacter:CameraRelative(stick)
	local forward, right = Vec3.forward, Vec3.right
	local camera = Camera.main
	if camera then
		forward = Vec3.ProjectOnPlane(camera.transform.forward, Vec3.up).normalized
		right = Vec3.ProjectOnPlane(camera.transform.right, Vec3.up).normalized
	end
	local direction = right * stick.x + forward * stick.y
	return direction.sqrMagnitude > 1 and direction.normalized or direction
end

function PlatformerCharacter:Animate()
	if self.animated.Speed then
		self.animator:SetFloat("Speed", self.velocity.magnitude)
	end
	if self.animated.VerticalSpeed then
		self.animator:SetFloat("VerticalSpeed", self.airTime > 0 and self.verticalSpeed or 0)
	end
	if self.animated.Grounded then
		self.animator:SetBool("Grounded", self.airTime < 0.1 and not self.rising)
	end
end

-- The upward speed that reaches a height.
function PlatformerCharacter:SpeedForHeight(height)
	return Mathf.Sqrt(math.max(0, -2 * Physics.gravity.y * self.gravityScale * height))
end

function PlatformerCharacter:Jump()
	self:Launch(self.jumpHeight)
	self.rising = true
	self.entity:SendMessage("OnJump")
end

-- For other scripts: throws the character up, whatever it is doing (bounce pads).
function PlatformerCharacter:Launch(height)
	self.verticalSpeed = self:SpeedForHeight(height)
	self.airTime = self.coyoteTime + 0.001     -- in the air: no jump from the ground any more
	self.jumpPressedAgo = math.huge
	self.rising = false
end

-- For other scripts: puts the character somewhere else, standing still.
function PlatformerCharacter:Teleport(position, rotation)
	self.transform.position = position
	if rotation then
		self.transform.rotation = rotation
	end
	self.velocity = Vec3.zero
	self.verticalSpeed = 0
	self.groundHeight = position.y
end

-- For other scripts: whether the player steers (false: the character stands, and falls, without input).
function PlatformerCharacter:SetControl(hasControl)
	self.hasControl = hasControl
end

return PlatformerCharacter
