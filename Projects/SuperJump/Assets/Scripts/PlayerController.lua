-- PlayerController: runs, turns and jumps the heroine.
--
-- Entity layout (see Assets/Prefabs/Player.prefab):
--   Player            CharacterController + this script   <- the entity that moves
--   └─ Model          the imported heroine.glb (Animator, skinned mesh, bones), turned 180 degrees
--                     because glTF models face +Z and the engine's forward is -Z
--
-- A script file returns a table (the "class"); the engine makes one instance per entity it is attached to.
local PlayerController = {}

-- Properties show up in the Inspector and are saved per entity. Inside the script they are fields of self.
PlayerController.Properties = {
	speed = { default = 6.0, min = 0, max = 20, tooltip = "Run speed in metres per second" },
	turnSpeed = { default = 900.0, tooltip = "How fast she turns to face her direction, degrees per second" },
	jumpHeight = { default = 1.8, min = 0, max = 10, tooltip = "Height of a full jump in metres" },
	gravityScale = { default = 2.2, tooltip = "Multiplies the project's gravity: above 1 makes jumps snappier" },
	coyoteTime = { default = 0.12, tooltip = "Seconds after walking off an edge in which a jump still works" },
	jumpBuffer = { default = 0.12, tooltip = "Seconds a jump pressed just before landing is remembered" },
	jumpSound = { type = "AudioClip" },
	landSound = { type = "AudioClip" },
}

-- OnCreate runs once, as soon as the entity exists: the place to find your own components.
function PlayerController:OnCreate()
	self.controller = self.entity:GetComponent("CharacterController")
	self.animator = self.entity:GetComponentInChildren("Animator")   -- on the Model child
	self.verticalSpeed = 0            -- metres per second, up is positive
	self.airTime = 0                  -- seconds since the feet last touched ground
	self.jumpPressedAgo = math.huge   -- seconds since Jump was pressed (huge = "not pressed")
	self.canCutJump = false           -- true during a jump she started herself (not a bounce pad's)
	self.frozen = false               -- true while a menu is up: input is ignored
	self.invulnerableFor = 0          -- seconds of safety left after a respawn
	self.lastGroundY = self.transform.position.y
end

-- OnUpdate runs every frame; dt is the frame's length in seconds.
function PlayerController:OnUpdate(dt)
	if dt <= 0 then
		return                                      -- paused (Time.timeScale = 0): nothing moves, no input counts
	end
	local grounded = self.controller:IsGrounded()   -- result of the previous frame's Move

	-- 1. Input -> a direction in the world, relative to where the camera looks.
	local direction = Vec3.zero
	local jumpReleased = false
	if not self.frozen then
		local stick, jumpPressed
		stick, jumpPressed, jumpReleased = self:ReadInput()
		direction = self:CameraRelative(stick)
		if jumpPressed then
			self.jumpPressedAgo = 0
		end
	end
	self.jumpPressedAgo = self.jumpPressedAgo + dt

	-- 2. Gravity. The CharacterController does not fall by itself: the script keeps the vertical speed.
	local gravity = Physics.gravity.y * self.gravityScale
	if grounded and self.verticalSpeed <= 0 then
		if self.airTime > 0.15 and self.landSound then
			Audio.PlayOneShot(self.landSound, 0.6, "Effects")
		end
		self.verticalSpeed = -2          -- a small push down keeps the feet on slopes and steps
		self.airTime = 0
		self.canCutJump = false
		self.lastGroundY = self.transform.position.y
	else
		self.verticalSpeed = self.verticalSpeed + gravity * dt
		self.airTime = self.airTime + dt
	end

	-- 3. Jump. Two small kindnesses make it feel fair:
	--    coyote time (jump shortly after leaving an edge) and a buffer (press shortly before landing).
	if self.jumpPressedAgo <= self.jumpBuffer and self.airTime <= self.coyoteTime then
		self.verticalSpeed = Mathf.Sqrt(2 * -gravity * self.jumpHeight)   -- the speed that reaches jumpHeight
		self.jumpPressedAgo = math.huge
		self.airTime = self.coyoteTime + 1                                -- no second jump in the air
		self.canCutJump = true
		if self.jumpSound then
			Audio.PlayOneShot(self.jumpSound, 0.7, "Effects")
		end
	end
	-- Letting go of the button early makes a shorter hop.
	if self.canCutJump and self.verticalSpeed > 0 and jumpReleased then
		self.verticalSpeed = self.verticalSpeed * 0.45
		self.canCutJump = false
	end

	-- 4. Move once per frame: walking and falling together.
	--    Move takes a distance (metres this frame), stops at walls and floors and climbs small steps. It also
	--    carries her along with a platform under her feet (the Character Controller's Ride Moving Ground).
	local motion = direction * (self.speed * dt) + Vec3(0, self.verticalSpeed * dt, 0)
	local flags = self.controller:Move(motion, dt)
	if flags & 2 ~= 0 and self.verticalSpeed > 0 then
		self.verticalSpeed = 0           -- bit 2 = touched something above: she bumped her head
	end

	-- 5. Face the way she runs. LookRotation of a zero vector is "no rotation", so skip it without input.
	if direction.sqrMagnitude > 0.0001 then
		local target = Quat.LookRotation(direction)
		self.transform.rotation = Quat.RotateTowards(self.transform.rotation, target, self.turnSpeed * dt)
	end

	-- 6. Tell the Animator what happened; its controller (Assets/Animations/Heroine.controller)
	--    picks the clip: Idle <-> Run by Speed, and Jump while Grounded is false.
	if self.animator then
		self.animator:SetFloat("Speed", direction.magnitude * self.speed)
		self.animator:SetBool("Grounded", self.airTime < 0.1 and not self.canCutJump)
	end

	self.invulnerableFor = math.max(0, self.invulnerableFor - dt)
end

-- This frame's input: the stick, "jump was pressed" and "jump was released".
-- Named input actions (Project Settings > Input) work with the keyboard and gamepads alike.
function PlayerController:ReadInput()
	if self.inputOverride then
		return self.inputOverride()                -- a function set by the self-test's bot (or a cutscene)
	end
	return InputActions.ReadVector2("Move"),       -- WASD, arrow keys or the left stick; +Y is up
		InputActions.WasPressedThisFrame("Jump"),
		InputActions.WasReleasedThisFrame("Jump")
end

-- Turns the stick into a world direction: "up" on the stick walks away from the camera.
function PlayerController:CameraRelative(stick)
	local camera = Camera.main                     -- the entity of the camera that draws the game
	if not camera then
		return Vec3(stick.x, 0, -stick.y)
	end
	local forward = Vec3.ProjectOnPlane(camera.transform.forward, Vec3.up).normalized
	local right = Vec3.ProjectOnPlane(camera.transform.right, Vec3.up).normalized
	local direction = right * stick.x + forward * stick.y
	if direction.sqrMagnitude > 1 then
		direction = direction.normalized           -- diagonals must not be faster
	end
	return direction
end

-- ---------------------------------------------------------------------------- called by other scripts

-- Bounce pads call this: launch upwards to a height, whatever she was doing.
function PlayerController:Bounce(height)
	local gravity = Physics.gravity.y * self.gravityScale
	self.verticalSpeed = Mathf.Sqrt(2 * -gravity * height)
	self.airTime = self.coyoteTime + 1
	self.canCutJump = false
end

-- Hazards call this. The GameManager decides what a hit costs.
function PlayerController:Hurt()
	if self.invulnerableFor > 0 or self.frozen then
		return
	end
	local game = Scene.FindEntityByName("Game")
	if game then
		game:SendMessage("OnPlayerHurt")           -- calls OnPlayerHurt on every script of the Game entity
	end
end

-- The GameManager calls this to put her back at a checkpoint.
function PlayerController:Respawn(position, rotation)
	self.transform.position = position             -- writing the transform teleports the controller
	self.transform.rotation = rotation
	self.verticalSpeed = 0
	self.airTime = 0
	self.lastGroundY = position.y
	self.invulnerableFor = 1.5
end

function PlayerController:SetFrozen(frozen)
	self.frozen = frozen
end

return PlayerController
