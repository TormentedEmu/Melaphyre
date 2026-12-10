# Lua scripting API

Games are scripted in Lua 5.4 (Docs/Architecture.md §4.11). This page explains how scripts work and
lists the complete API. The reference at the end is **generated** from the engine's API registry,
together with the LuaLS annotations in `Melaphyre/Resources/Scripting/melaphyre.d.lua` (editor
autocompletion); a test fails when either is out of date, and another fails when a bound function or
property is not exercised by a Lua test (`Melaphyre-Tests/Lua/`). How to extend the API: the
`lua-api` skill. How to write game scripts: the `write-lua-scripts` skill.

## Behaviours

A script file returns a class table; every entry in an entity's `Script` component creates one
instance of it (Unity's MonoBehaviour). The class name is the file stem (`Player` for
`Assets/Scripts/Player.lua`).

```lua
local Player = {}

Player.Properties = {                    -- shown and edited in the Inspector, saved in the scene
	speed = 5.0,                                         -- Float (plain numbers are always Float)
	lives = { type = "Int", default = 3, min = 0, max = 9 },
	jumpImpulse = { default = 6.5, min = 0, max = 20, step = 0.5, tooltip = "Upward impulse" },
	target = { type = "Entity" },                        -- nil by default
	tint = Color(1, 0.5, 0, 1),                          -- Color (RGBA)
	glow = { type = "Color3", default = Color(1, 1, 1) },
	state = { type = "Enum", values = { "Idle", "Patrol", "Chase" }, default = "Idle" },
	waypoints = { type = "Array", elementType = "Vec3" },
	bullet = { type = "Prefab" },                        -- an asset reference (any asset type name)
	label = { default = "Hero", displayName = "Display Name", category = "UI", order = 1 },
}

function Player:OnCreate() end                      -- Awake: once, when the entity is first active
function Player:OnStart() end                       -- before the first update
function Player:OnUpdate(dt) end                    -- every frame, scaled time
function Player:OnFixedUpdate(dt) end               -- every fixed step, before physics
function Player:OnLateUpdate(dt) end                -- after every OnUpdate
function Player:OnEnable() end
function Player:OnDisable() end
function Player:OnDestroy() end
function Player:OnCollisionEnter(collision) end     -- collision.entity, .point, .normal, .impulse, .relativeVelocity
function Player:OnCollisionStay(collision) end
function Player:OnCollisionExit(collision) end
function Player:OnTriggerEnter(other) end           -- the other Entity
function Player:OnTriggerStay(other) end
function Player:OnTriggerExit(other) end
function Player:OnClick() end                       -- UI events of the entity's element (see Game UI)
function Player:OnPeerConnected(peer) end           -- network events (see Multiplayer)
function Player:OnPeerDisconnected(peer, reason) end
function Player:OnNetworkMessage(peer, name, data) end        -- scene-wide: from any peer
function Player:OnNetworkEntityMessage(peer, name, data) end  -- for this entity: on the server, only from its owner

return Player
```

- `self.entity` and `self.transform` are set before `OnCreate`; every property is a field of `self`.
- Long-form property keys: `type`, `default`, `min`, `max`, `step`, `tooltip`, `displayName`,
  `category`, `order`, `hidden`, `readOnly`, `values` (Enum), `elementType` (Array), `assetType`
  (Asset). Types: `Bool Int Float String Vec2 Vec3 Vec4 Quat Color Color3 Color4 Entity Enum Array
  Asset` or an asset type name (`Prefab`, `Material`, `Texture2D`, `AudioClip`, ...). Without `type`
  the type comes from `default`. Invalid declarations stop the class from loading with a message
  naming the file and the property; unknown long-form keys are warnings.
- The Inspector lists properties by `order`, then alphabetically (Lua tables keep no declaration
  order).
- Values saved in the scene override the defaults and are converted to the declared type (Int and
  Float, Color3 and Color4, enum names or indices, entity IDs given as numbers or decimal strings).
  A value that cannot be converted is reported and the default is used; values of properties the
  script no longer declares are kept in the scene and reported.
- `self:IsEnabled()` / `self:SetEnabled(enabled)` instead of an `enabled` field. Names reserved for
  the engine: `entity`, `transform`, `Properties`, the lifecycle names and `StartCoroutine`,
  `StopCoroutine`, `StopAllCoroutines`, `IsEnabled`, `SetEnabled`.
- Top-level `local`s of a script are shared by all its instances ("statics").
- Lifecycle methods are looked up once when the class loads: replacing `Player.OnUpdate` at runtime
  does not change what the engine calls.

### Order of callbacks

Instances are created when the scene starts, in hierarchy order and then in component order;
`OnCreate` and `OnEnable` run at once. Per frame: pending `OnStart` calls, then the fixed steps
(`OnFixedUpdate`, physics, collision callbacks), `OnUpdate`, coroutines, `OnLateUpdate`, and the
destruction of entities destroyed during the frame (`OnDisable`, `OnDestroy`). Instances created
during a frame start at the next frame. A destroyed entity's behaviours stop receiving callbacks at
once. Instances on inactive entities are created when the entity first becomes active;
deactivating an entity calls `OnDisable` and stops its coroutines. When Play stops, `OnDisable` and
`OnDestroy` run in reverse creation order, then the scene's Lua state is closed: every Play starts
fresh.

### Errors

An error in any code running for a behaviour (callbacks, coroutines, `WaitUntil` predicates,
messages) stops that behaviour only: it gets no further callbacks, its coroutines stop, and one log
line names the class, callback, entity, file and line, followed by a traceback with full paths. The
engine never stops because of a script. Endless loops are stopped by an instruction budget per call
(project setting; 250 million instructions by default), runaway memory by a cap per scene
(512 MiB by default).

## Coroutines

```lua
function Player:OnStart()
	self.blink = self:StartCoroutine(function(times)
		for i = 1, times do
			Coroutine.WaitForSeconds(0.25)     -- scaled game time
		end
		Coroutine.WaitUntil(function() return self.ready end)
		Coroutine.WaitForFrames(2)
		coroutine.yield()                    -- one frame
	end, 3)
end
```

`StartCoroutine` runs the function right away until its first wait and returns an id for
`StopCoroutine(id)`. Coroutines resume after `OnUpdate`, in start order, never in the frame they
waited in. They stop when the behaviour fails or is destroyed and when its entity is deactivated
(`SetEnabled(false)` does not stop them). Waits work only inside coroutines started with
`StartCoroutine`; inside a coroutine created with Lua's `coroutine.create` they yield to its
resumer.

## The sandbox

Scripts see the standard functions `assert error getmetatable ipairs next pairs pcall rawequal
rawget rawlen rawset select setmetatable tonumber tostring type xpcall warn _VERSION`, the libraries
`coroutine string table math utf8`, `os.time`, `os.clock` and `os.date` (C89 conversions on every
platform), plus the engine API. There is no `io`, `debug`, `package`, `dofile`, `loadfile` or
`string.dump`; `load` accepts text only and gives chunks a fresh environment; `collectgarbage`
accepts `"collect"`, `"count"`, `"step"` and `"isrunning"`; `setmetatable` refuses metatables with
`__gc` (finalizers would run outside the instruction budget; use `OnDestroy` or `<close>` variables). Each script and module has its own
global table: assigning a global in one script never changes another. Engine namespaces and types
are read-only (`Vec3.zero = 1` is an error) and their metatables are locked.

`require("Scripts.Utils")` loads `Assets/Scripts/Utils.lua` or `Assets/Scripts/Utils/init.lua` once
per scene; names are case-exact on every platform, and a wrong case gets a "did you mean" message.

## Things to know

- **IDs are strings.** Entity and asset IDs are 64-bit and do not fit Lua numbers exactly:
  `entity.id` is a decimal string, and `Scene.GetEntityByID` takes one.
- **Values are copies.** `transform.position.x = 5` changes a temporary copy; assign the whole
  vector: `transform.position = Vec3(5, p.y, p.z)`.
- **Floats.** Vector components are 32-bit floats: `Vec3(0.1, 0, 0).x` is `0.10000000149012`.
  Compare with `Mathf.Approximately` or a tolerance.
- **Angles are degrees** in the API (Euler angles, `Quat.AngleAxis`, `Quat.RotateTowards`); `Mathf`
  trigonometry and `Vec3.RotateTowards` (as in Unity) use radians. Forward is -Z (`Vec3.forward`).
- **One Entity value per entity**: `==`, `rawequal` and table keys work. Using a destroyed entity
  raises "attempt to use a destroyed entity"; `entity.isValid` tells first.
- **Components** are reached by name: `entity:GetComponent("Light")` gives a proxy with the
  component's fields in camelCase (`intensity`, `fieldOfView`, `ssaoEnabled`) and its methods
  (`source:Play()`). Enums read and write as names. `component.entity` is the entity it belongs to
  (`light.entity.transform`). `entity.transform` is the Unity-style
  `Transform` (world and local values); `entity:GetComponent("Transform")` is the raw component
  (`translation`, `rotation` as Euler degrees, `scale`), documented as `TransformComponent`.
  `Script` component data is read-only from scripts: use `entity:AddScript` and `SetEnabled`.
- **Namespaces** (`Time`, `Input`, `Scene`, ...) are called with a dot: `Scene.CreateEntity()`.
- **Determinism.** Time comes from the engine's timestep, the order of every callback is defined,
  `pairs` over string keys has the same order on every run, and `math.random` is seeded per scene
  (the seed is logged). Not reproducible: `os.time/os.clock/os.date`, `pairs` over tables keyed by
  tables, functions or entities, `tostring` of tables, and finalizer timing.
- **Hot reload** (editor): saving a script re-checks it at once (errors with file and line go to the
  console) and updates its properties in the Inspector, together with every script that requires
  it. A scene that is playing keeps the version it started with; the change applies at the next
  Play.
- **Time.** `Time.deltaTime` and `Time.time` follow `Time.timeScale`; `Time.unscaledDeltaTime` and
  `Time.unscaledTime` keep running while it is 0 (pause menus, UI animation).

## Moving and turning

A character that walks where the player steers and turns to face where it walks:

```lua
local Player = {}

Player.Properties = {
	speed = 5.0,        -- metres a second
	turnSpeed = 720.0,  -- degrees a second
}

function Player:OnUpdate(dt)
	local move = InputActions.ReadVector2("Move")          -- WASD, arrows or the left stick; +Y is up
	local direction = Vec3(move.x, 0, -move.y)             -- in the world: +X is right, -Z is forward
	if direction.sqrMagnitude < 0.0001 then
		return                                             -- no input: keep facing the same way
	end
	self.transform:Translate(direction * self.speed * dt, "World")
	local target = Quat.LookRotation(direction)
	self.transform.rotation = Quat.RotateTowards(self.transform.rotation, target, self.turnSpeed * dt)
end

return Player
```

- **Move along the world's axes.** `Translate` moves along the entity's own axes unless it is given
  `"World"`, and those axes turn with the entity: a character that turns while it moves with the default
  walks in circles. (A character with a CharacterController moves with
  `controller:Move(direction * speed * dt, dt)` instead.)
- **A direction is not a point.** `transform:LookAt(target)` looks at a point of the world (a position, an
  entity); `LookAt(Vec3(1, 0, 0))` looks at the point one metre east of the origin, wherever the entity is.
  For a direction, set `transform.rotation = Quat.LookRotation(direction)` (or look at
  `transform.position + direction`). `LookRotation` of a zero vector is no rotation, so skip the turn
  while there is no input.
- **Ways to turn towards `target = Quat.LookRotation(direction)`:**

  | Turn | Code |
  |------|------|
  | at once | `transform.rotation = target` |
  | at a constant speed | `Quat.RotateTowards(transform.rotation, target, degreesPerSecond * dt)` |
  | fast at first, then slower | `Quat.Slerp(transform.rotation, target, math.min(1, sharpness * dt))` (a sharpness of 10 to 15) |
  | easing in and out, about the vertical only | `yaw, yawVelocity = Mathf.SmoothDampAngle(yaw, targetYaw, yawVelocity, 0.1)`, then `transform.rotation = Quat.Euler(0, yaw, 0)` |
  | a yaw number at a constant speed | `yaw = Mathf.MoveTowardsAngle(yaw, targetYaw, degreesPerSecond * dt)` |
  | a direction vector | `Vec3.RotateTowards(transform.forward, direction, radiansPerSecond * dt, 0)`, then `Quat.LookRotation` of it |

  The yaw (degrees about +Y) whose forward points along a direction is
  `Mathf.Atan2(-direction.x, -direction.z) * Mathf.rad2Deg`. The `SmoothDamp` functions return two values,
  the new value and the new velocity: keep the velocity in the behaviour (`self.yawVelocity`, starting at
  0) and pass it in again next frame. `Vec3.SignedAngle(transform.forward, direction, Vec3.up)` tells how
  far, and which way, the character still has to turn (for a turning animation, say).
- **Relative to the camera** (W walks away from the camera, wherever it looks):

  ```lua
  local camera = Camera.main.transform
  local forward = Vec3.ProjectOnPlane(camera.forward, Vec3.up).normalized
  local right = Vec3.ProjectOnPlane(camera.right, Vec3.up).normalized
  local direction = right * move.x + forward * move.y
  ```

- **A camera that follows** moves in `OnLateUpdate`, after everything else has moved:

  ```lua
  local goal = self.target.transform.position + self.offset
  self.transform.position, self.velocity = Vec3.SmoothDamp(self.transform.position, goal, self.velocity, 0.2)
  self.transform:LookAt(self.target.transform.position + Vec3(0, 1, 0))
  ```

  `transform:RotateAround(point, Vec3.up, degrees)` orbits it about a point instead.
- **A model that walks backwards.** Forward is -Z. Many character models (glTF files by their standard, and FBX
  files made for Unity) have their front on +Z, so `Quat.LookRotation(direction)` shows their back. Tick **Flip Facing** in
  the model's import settings (select the model in the Project browser) and drag the model into the scene
  again: instances placed before keep the pose they were made with until they are animated. Or keep the
  model as a child of the entity that the script moves, turned 180 degrees about Y.

## Gravity, floors and jumping

Moving a transform, as above, goes through walls and floors and knows no gravity. Which component gives a
moving thing those depends on what the thing is:

| The thing | Components on the entity that moves | The script |
|-----------|-------------------------------------|------------|
| A character the player or the game steers: it walks, jumps, stops at walls, climbs steps and never falls over | **Character Controller** | calls `controller:Move` once a frame and adds gravity itself |
| A thing the physics should throw about: a crate, a ball, a barrel, debris | **Rigidbody** and a collider (Box, Sphere, Capsule, Mesh) | pushes with `AddForce` or sets the velocity, in `OnFixedUpdate` |
| A thing that moves on rails and pushes what it meets: a lift, a door, a moving platform | **Rigidbody** with **Is Kinematic**, and a collider | `body:MovePosition` / `body:MoveRotation` in `OnFixedUpdate`, or a `Tween` of the transform |
| A thing nothing needs to stop: a camera, an effect, a coin that spins (with a trigger collider when scripts should hear who touches it) | none | the transform, as in "Moving and turning" |

A collider alone (no Rigidbody) is scenery: floors, walls, platforms. A Rigidbody alone is a body nothing can
touch: gravity pulls it through every floor. The Inspector says so on the Rigidbody, and the Scene view
outlines the colliders of whatever is selected, so the shape can be sized against the model.

### A character: the Character Controller

Set the entity up like this (Unity's layout): the entity that moves holds the **Character Controller** and
the script; the model is a child of it, so it can be turned or offset on its own.

```text
Player                 Character Controller, Script (Player.lua)
└─ Model               the imported model: Animator, skinned meshes, bones
```

A Character Controller is a capsule that stands upright. Give it the model's size: **Height** the
character's height, **Radius** about its shoulders' half width, and **Center** Y half the height when the
model's origin is at its feet (1.8, 0.3 and 0.9 for a person). It is its own collider: the entity needs no
Rigidbody and no Capsule Collider (the Inspector notes them as ignored).

```lua
-- Player: walks with the Move action, falls, jumps and turns to face where it goes.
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
```

- `Move` takes a distance for this frame (metres, not a speed) and moves at once; it applies no gravity.
  `IsGrounded()` tells whether the last `Move` ended on ground it can stand on, so call `Move` every frame,
  also while standing still. Its result has the bits 1 (touched at the sides), 2 (above) and 4 (below).
- The speed that reaches `jumpHeight` is `sqrt(2 * g * height)`. For a snappier jump raise the gravity the
  script uses (`gravity * 2`) rather than the height.
- Turning the entity turns the model; the capsule itself never rotates. The rotation is set on the
  transform, as in "Moving and turning", and everything said there about turning and about a model that
  walks backwards applies.
- `entity:GetComponentInChildren("Animator")` finds the model's Animator from the entity that moves it;
  `entity:FindChild("Model")` and `entity:FindDescendant("Hand.R")` find entities below it by name. Set the
  controller's parameters from the script (`SetFloat("Speed", ...)`, `SetBool("Grounded", ...)`) and let
  its transitions pick the clips; a transition that should react at once has **Has Exit Time** off.
- Step Height is how high a ledge the character walks up without a jump, Slope Limit how steep a slope
  still counts as ground.
- The character rides what it stands on: on a moving platform, a lift or a turntable, `Move` first carries it
  along (and turns it), then does what the script asked. The script needs no line for it, and one that adds
  the platform's velocity itself moves twice as far: untick **Ride Moving Ground** to leave it to the script,
  which can read `controller:GetGroundVelocity()`. `GetVelocity()` is relative to the ground, so a character
  that stands still on a platform plays its idle animation.
- In the air nothing carries it: a jump straight up lets the platform slide away below. To keep its speed
  instead, remember it while on the ground and add it to the moves until landing:

  ```lua
  if self.controller:IsGrounded() then
  	self.carried = self.controller:GetGroundVelocity()
  	self.carried.y = 0
  else
  	motion = motion + self.carried * dt
  end
  ```

### A physics body: the Rigidbody

A character can be a Rigidbody too: it is then pushed by crates, lifts and explosions like everything else,
and in exchange it can be knocked about, slides on slopes and needs more care. The entity that moves gets a
**Rigidbody**, a **Capsule Collider** sized like the Character Controller above (its Friction 0, or the
character clings to walls it is pushed against) and, on the Rigidbody, **Freeze Rotation** X, Y and Z, or
the capsule falls over.

```lua
-- Player: a dynamic Rigidbody driven by its velocity.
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
```

- **Do not move a dynamic body by its transform.** `transform:Translate` and `transform.position = ...`
  teleport it: it lands inside walls and is pushed out again, and its fall starts anew. Set its velocity or
  add forces, and do it in `OnFixedUpdate`, which runs once per physics step.
- The body's own gravity does the falling (Use Gravity); the script only keeps the vertical speed it reads.
- With **Interpolate** on (the default) the transform shows the body up to a step behind, smoothly; in
  `OnFixedUpdate` it shows where the body is, so `body:MovePosition(self.transform.position + velocity * dt)`
  goes at that velocity. Keep what the script steers (here `self.facing`) in the script instead of reading it
  back from the transform.
- Freeze Position and Freeze Rotation lock world axes: a 2D game freezes Position Z and Rotation X and Y.

## Input actions

Read named actions instead of keys, so players can rebind controls and gamepads work without extra code.
The project's Input settings (Project Settings ▸ Input, `inputActions.*` commands) define action maps;
a project without them gets a "Player" map with `Move`, `Look` (Vector2), `Jump`, `Fire` (Button) and
`Horizontal`, `Vertical` (Value, what `Input.GetAxis` reads).

```lua
function Player:OnUpdate(dt)
	local move = InputActions.ReadVector2("Move")          -- WASD, arrows or the left stick; +Y is up
	self.transform:Translate(Vec3(move.x, 0, -move.y) * self.speed * dt)
	if InputActions.WasPressedThisFrame("Jump") then self:Jump() end
	if InputActions.IsPressed("Player/Fire") then self:Fire() end   -- "Map/Action" when names repeat
end

-- A settings menu: show the controls, rebind one, reset all.
for _, binding in ipairs(InputActions.GetBindings("Jump")) do
	print(binding.slot, binding.part, binding.displayName, binding.overridden)
end
InputActions.StartRebind("Jump", 1, { devices = { "Keyboard", "Mouse" } })   -- Escape cancels
-- ...each frame: InputActions.rebindStatus is "Waiting", then "Completed" (or "Cancelled")
InputActions.ResetBindingOverrides()
```

- **Types.** Button actions are pressed or not (`ReadValue` gives how far: triggers are analog);
  Value actions are one signed axis; Vector2 actions are sticks and composites. When several bindings
  act, the one with the largest magnitude wins. `IsPressed` means at least halfway (0.5).
- **Frames.** Every running scene evaluates its actions at the start of each frame, before scripts:
  answers are the same for the whole frame, also in `OnFixedUpdate`. A press and release between two
  frames reports both `WasPressedThisFrame` and `WasReleasedThisFrame`.
- **Control paths**: `Keyboard/W`, `Keyboard/Shift` (either side), `Mouse/Left`, `Mouse/Delta`,
  `Mouse/ScrollY`, `Gamepad/A`, `Gamepad/LeftStick`, `Gamepad/LeftX`, `Gamepad/RightTrigger` (0 to 1).
  Sticks and mouse Y read +Y up (raw `Input.GetGamepadAxis` keeps GLFW's +Y down). Gamepad controls
  read every connected pad.
- **Maps.** `InputActions.DisableMap("Player")` while a menu is open; maps start enabled as the project
  says, per scene (`Scene.Load` starts the next scene with the project's flags).
- **Rebinding.** Slots count the bindings' parts from 1 (a WASD composite has four slots). Overrides are
  the player's: saved at once in the user data directory (`<project>.input.yaml` next to the Prefs),
  shared by every scene and loaded at the next start. The rebound action reads nothing while it waits and
  until the new control is released, so the press that chose it does not act.

## Physics queries

```lua
local hit = Physics.Raycast(origin, direction, 100, "Enemies")   -- RaycastHit or nil
if hit then
	print(hit.entity.name, hit.point, hit.normal, hit.distance, hit.body.name)
end
for _, h in ipairs(Physics.RaycastAll(origin, direction)) do end  -- nearest first
local near = Physics.OverlapSphere(position, 3, { "Default", "Enemies" })   -- Entity[]
local ground = Physics.RaycastPlane(ray.origin, ray.direction)   -- Vec3 on y = 0, or nil
```

- `RaycastHit` is a new table per hit: `entity` (whose collider was hit), `body` (the entity of
  its Rigidbody, or `entity` for static colliders), `point`, `normal`, `distance`.
- Layer masks: an integer bit mask (bit i = layer i, `-1` = all), a layer name from the project's
  physics settings, or an array of names; default all layers. `Physics.GetLayerMask("A", "B")`,
  `Physics.NameToLayer(name)`, `Physics.LayerToName(index)`; `entity.layer` is the index.
- Colliders created or moved this frame are found from the next fixed step (like Unity without
  `autoSyncTransforms`). Rays that start inside a collider do not hit it. Degenerate queries (zero
  direction, non-positive distance or radius) find nothing. Triggers count unless
  `Physics.queriesHitTriggers` is false.
- `Physics.RaycastPlane` is plain geometry (no colliders): useful for "the point on the ground under
  the mouse".

## Joints

Joints are components on the entity with the `Rigidbody` (Docs/Design/Joints.md): `HingeJoint` (doors,
wheels), `SliderJoint` (drawers, elevators), `DistanceJoint` (ropes, springs), `PointJoint` (chains),
`FixedJoint` (glue that can break) and `SwingTwistJoint` (ragdoll limbs). `connectedBody` is another
entity with a Rigidbody, or nil for the world.

```lua
local door = self.entity:AddComponent("HingeJoint")
door.anchor = Vec3(-0.5, 0, 0)          -- local space: the door's left edge
door.axis = Vec3(0, 1, 0)
door.useLimits, door.minAngle, door.maxAngle = true, 0, 100
door.useMotor, door.motorTargetVelocity, door.motorMaxTorque = true, 90, 50
print(door:GetAngle(), door:IsConnected(), door:GetForce())

function Bridge:OnJointBreak(info)       -- BreakForce or BreakTorque exceeded
	print(info.joint, info.force, info.connectedBody)   -- the component is removed right after
end
```

- Angles and positions are the joint entity's relative to what it is connected to, from the pose the
  joint started in; editing `anchor`, `axis` or `connectedBody` re-anchors it where the bodies are.
- Limits, motors and springs change at once; joints act from the next physics step.

## Navigation

A `NavMeshSurface` (usually on the level's root) bakes where agents can walk: Bake in the Inspector or
`navigation.bake`, after the static level changed. `NavMeshAgent`s walk on it.

```lua
function Enemy:OnUpdate(dt)
	local agent = self.entity:GetComponent("NavMeshAgent")
	agent:SetDestination(self.player.transform.position)   -- false when no navmesh point is near it
	if not agent.hasPath then self:Attack() end           -- arrived (within stoppingDistance)
end

local path, complete = NavMesh.FindPath(from, to)          -- corners (Vec3[]), or nil off the navmesh
local hit = NavMesh.Raycast(from, to)                      -- {hit, position, normal, distance}: line of sight on the ground
local spot = NavMesh.SamplePosition(point, 2)              -- the nearest walkable point within 2 m, or nil
```

- `agent.isStopped = true` pauses and keeps the path; `agent:Stop()` drops it; `agent:Warp(point)` jumps.
  `hasPath`, `remainingDistance`, `velocity` and `destination` are read-only and update every frame.
- The agent moves its entity. With a CharacterController set `updatePosition = false` and move the controller
  yourself: `controller:Move(agent.velocity * dt)`.

## Audio mixer

Sounds play on buses (Project Settings ▸ Audio): Master with Music, Effects, Voice and UI under it by
default. An AudioSource picks one with `outputBus`; one-shots take a bus as their last argument. Volumes
are decibels: 0 is unchanged, -6 about half, -80 silent.

```lua
-- A settings menu's sliders (0 to 1).
UI.AddListener(musicSlider, "ValueChanged", function(_, value) AudioMixer.SetVolume("Music", AudioMixer.LinearToDecibels(value)) end)
AudioMixer.SetVolume("Music", -80, 2.0)                  -- fade out over 2 s (unscaled time)
AudioMixer.SetMuted("Effects", true)
AudioMixer.SetEffectParameter("Effects", 1, "Enabled", 1)  -- the first effect: a low-pass while underwater
Audio.PlayOneShot("Assets/Audio/Click.wav", 1, "UI")
```

- Mixer changes belong to the running game: they survive `Scene.Load` (set them once) and the editor
  resets them when play stops. Keep the player's choices in `Prefs` and set them at start.
- Effects (low-pass, high-pass, delay) are set up in the project settings; scripts switch them and change
  their parameters. There is no reverb yet.

## Camera and screen

Screen points are **pixels from the top-left corner** of the view the game draws into (the window, or
the editor's Game view), y pointing down: the same pixels as `Input.mousePosition`. Depth is the
distance in front of the camera along its forward axis (-Z).

```lua
local ray = Camera.ScreenToWorldRay(Input.mousePosition)          -- { origin, direction } or nil
local hit = ray and Physics.Raycast(ray.origin, ray.direction)
local screen = Camera.WorldToScreenPoint(enemy.transform.position) -- Vec3(x, y, depth) or nil
local world = Camera.ScreenToWorldPoint(Vec3(Screen.width / 2, Screen.height / 2, 10))
```

- `Camera.main` is the **entity** of the active primary camera with the highest depth (nil if none);
  its settings are `Camera.main:GetComponent("Camera")` (documented as `CameraComponent`).
- The conversions take an optional camera entity and return nil without a camera or while the view
  has no area (a minimized window). Cameras ignore their scale.
- `Screen.width`/`Screen.height` come from the host: the runtime player's window size (in the same
  units as `Input.mousePosition`), the render size in headless runs, the project's player resolution
  in tests. `Screen.cursorVisible` and `Screen.cursorLockMode` (`"None"`, `"Locked"` for mouse
  look, `"Confined"`) are requests to the host; they last across scene switches. So does
  `Screen.fullScreen`: an exported game switches its window, the editor's Game view and headless runs
  only record the request.

## Screen text (TextRenderer)

A `TextRenderer` with `space = "Screen"` lays its text out as one **block** (as wide as its longest
line, one line height per line) and places that block with three fields:

- `anchor` picks a point of the screen **and the same point of the block**, and puts the two on top of
  each other: `"BottomRight"` puts the block's bottom-right corner on the screen's bottom-right corner.
  The anchor is the block's pivot; there is no separate pivot.
- `offset` then moves the block by screen pixels, **+x right and +y down, whatever the anchor**. From
  a right or bottom anchor, positive values push the text off the screen; move inward with negative
  values. Offsets are multiplied by the window's content scale (1 headless).
- `alignment` (`"Left"`, `"Center"`, `"Right"`) only aligns the lines inside the block, against the
  longest line. It never moves the block: a single line looks the same with every alignment.

| Corner | anchor | offset for a 20 px margin | alignment that reads well |
|--------|--------|---------------------------|---------------------------|
| top left | `"TopLeft"` | `Vec2(20, 20)` | `"Left"` |
| top right | `"TopRight"` | `Vec2(-20, 20)` | `"Right"` |
| bottom left | `"BottomLeft"` | `Vec2(20, -20)` | `"Left"` |
| bottom right | `"BottomRight"` | `Vec2(-20, -20)` | `"Right"` |
| centered title | `"TopCenter"` | `Vec2(0, 40)` | `"Center"` |

```lua
-- A two-line score panel 20 px from the bottom-right corner, its lines aligned on the right.
local text = self.entity:GetComponent("TextRenderer")
text.space = "Screen"
text.anchor = "BottomRight"
text.offset = Vec2(-20, -20)   -- inward: up and to the left
text.alignment = "Right"
text.text = "Score 1200\nLines 8"
```

With `space = "World"` the block hangs at the entity's position with the anchor as its pivot
(`"Center"` centers it on the entity), `fontSize` is in hundredths of a world unit and `offset` is not
used.

A `TextRenderer` on an entity with a `RectTransform` is UI text instead: it lays out inside its rect
on a canvas (next section) and ignores `space`, `anchor` and `offset`.

## Game UI

Menus and HUDs are **canvases** (Docs/Design/UI.md): an entity with a `Canvas` and a `RectTransform`
lays out its children (each with a `RectTransform`: anchors, pivot, position, size) at the screen's
size, scaled from a reference resolution, and draws them over the 3D scene in `sortOrder`. Elements:
`Image` (a sprite or texture; simple, sliced or filled), `TextRenderer` (text in its rect: `alignment`,
`verticalAlignment`, `wrap`), `Button`, `Toggle`, `Slider`, `ScrollRect`, `RectMask`, the layout groups
and `LayoutElement`. Build them in the editor or from scripts:

```lua
local canvas = UI.CreateCanvas()                    -- fills the screen; 1920 x 1080 reference
local menu = UI.CreatePanel(canvas)
local play = UI.CreateButton(menu, "Play")
play:GetComponent("RectTransform").anchoredPosition = Vec2(0, -60)
local volume = UI.CreateSlider(menu, 0, 1, Audio.masterVolume)
volume:GetComponent("RectTransform").anchoredPosition = Vec2(0, 60)
UI.AddListener(play, "Click", function() Scene.Load("Level1") end)
UI.AddListener(volume, "ValueChanged", function(_, value) Audio.masterVolume = value end)
UI.focused = play                                   -- keyboard and gamepad navigation start here
```

- **Events.** Elements send `PointerEnter`, `PointerExit`, `PointerDown`, `PointerUp`, `Click`,
  `Select`, `Deselect`, `Submit`, `Cancel` and `ValueChanged` (a slider's number, a toggle's boolean, a
  scroll view's Vec2) to their own behaviours as methods (`function Menu:OnClick() end`,
  `OnValueChanged(value)`) and to listeners added with `UI.AddListener(entity, event, fn)`
  (`fn(entity, value)`, removed with `UI.RemoveListener(id)` or with the entity). `OnCancel` also
  reaches the ancestors, so a panel's script can close the panel on Escape or B. UI callbacks run
  before `OnUpdate` in the same frame and keep working while `Time.timeScale` is 0.
- **Input.** The mouse hovers, presses, clicks and drags (sliders, scroll views; the wheel scrolls).
  The arrow keys, the D-pad and the left stick move the focus between buttons, toggles and sliders (by
  position, or `navigation = "Explicit"` with `selectOnUp` and friends); Enter, Space or gamepad A
  submit, Escape or B cancel. `canvas.firstSelected` is focused when navigation starts with nothing
  focused. `UI.IsPointerOverUI()` tells gameplay code to ignore a click that landed on the UI.
- Setting `slider.value` or `toggle.isOn` sends `ValueChanged` like a player's change;
  `slider:SetValueWithoutNotify(v)` and `toggle:SetIsOnWithoutNotify(b)` do not.
- `rect:GetScreenRect()` and `rect:ContainsScreenPoint(Input.mousePosition)` answer in screen pixels;
  `canvas:GetScaleFactor()` and `canvas:GetSize()` give the canvas's scale and size right now.
- Anchors keep elements in place at every resolution and aspect ratio: a health bar anchored to the
  top-left corner stays there, a menu anchored to the centre stays centred.

## Materials

Every material reference reaches Lua as a `Material` with all PBR properties (`baseColor`,
`metallic`, `roughness`, texture slots and their UV sets, `normalScale`, `occlusionStrength`,
`emissive`, `emissiveIntensity`, `alphaMode`, `alphaCutoff`, `doubleSided`, `tiling`, `offset`,
`uvRotation`): `MeshRenderer.materials`, script properties of type `Material`, `Assets.Load`.

```lua
local renderer = self.entity:GetComponent("MeshRenderer")
renderer:GetMaterialInstance().baseColor = Color(1, 0, 0)      -- this renderer only
local shared = renderer:GetMaterial(1)                         -- what slot 1 shows (maybe nil)
local glow = Assets.CreateMaterial({ emissive = Color(0, 1, 1), emissiveIntensity = 5 })
renderer:SetMaterial(1, glow)                                  -- or a path: "Assets/Materials/Red.mat"
```

- **Project and built-in materials are read-only from scripts**, so Play mode never changes the
  project's files. Change a copy: `renderer:GetMaterialInstance(slot)` (Unity's `renderer.material`:
  made once per renderer slot from what the slot shows, the default material for an empty slot, and
  assigned to it) or `Assets.CreateMaterial(material or table)`.
- Copies belong to the playing scene and are removed when it stops. Every change is visible to the
  renderer at once (the asset's version is bumped). Slots are 1-based, one per submesh.
- Invalid values (out-of-range numbers, a mesh where a texture belongs, unknown alpha modes) raise
  errors naming the property and leave the material unchanged.

## Switching scenes

`Scene.Load("Assets/Scenes/Level2.scene")` (or a scene name such as `"Level2"`, an id or an Asset)
asks the host to switch scenes at the end of the frame: the current scene stops (`OnDisable`,
`OnDestroy`) and the new one starts. The runtime player and the editor's Play mode provide the host;
elsewhere (tests, tools) the call raises "no scene host is installed". The runtime player reads the
scene file inside the call, so a broken scene raises an error in the calling script and the current
scene keeps running. `Audio.masterVolume`, the cursor requests and `Application.targetFrameRate`
survive scene switches.

## Animators and tweens

`entity:GetComponent("Animator")` drives an animated model (`Docs/Design/Animation.md`): `Play(state)`,
`CrossFade(state, seconds)`, `SetFloat/SetInteger/SetBool/SetTrigger` for the controller's parameters,
`GetCurrentState()` and `GetNormalizedTime()`, `GetBone(name)` and `Attach(entity, bone)` for objects
held by a bone, `GetDeltaPosition()`/`GetDeltaRotation()` for root motion. The Animator updates after
every script's `OnUpdate` (and the coroutines), before `OnLateUpdate`. The methods fail while the scene
is not playing (except `GetBone`) and for unknown states or parameters.

`Tween.To(target, key, to, seconds, options)` animates `target[key]` (a component field, a behaviour
property, a table field) from its current value; `Tween.Value(from, to, seconds, onUpdate, options)`
calls a function instead. Values are numbers, `Vec2`, `Vec3`, `Vec4`, `Color` and `Quat`; options are
an easing name or `{ ease, delay, loops, yoyo, unscaled, onComplete }`. Tweens update after `OnUpdate`
and the coroutines and end with the scene.

## Particle systems

`entity:GetComponent("ParticleSystem")` controls an effect (`Docs/Design/Particles.md`): `Play()`, `Pause()`,
`Stop(clear?)`, `Restart()` (the same seed replays the same effect), `Emit(count)`, `Clear()`,
`Simulate(seconds)`, and `IsPlaying()`, `IsPaused()`, `IsEmitting()`, `IsAlive()`; `particleCount` is
read-only. Every field is a property (`ps.rateOverTime = 40`, `ps.startSize = Vec2(0.5, 1)` for a random
range); curves, gradients and bursts are lists of tables (`{ { Time = 0, Value = 1 }, { Time = 1, Value = 0 } }`,
`{ { Time = 0, Color = Color(1, 1, 1, 1) } }`, `{ { Time = 0, Count = 30 } }`). Systems simulate after every
script's `OnLateUpdate` and the frame's last transform update (so they use where scripts moved them), which
makes a count read in `OnUpdate` or a coroutine the previous frame's. The methods fail while the scene is not
playing.

## Multiplayer

The `Network` namespace runs a session for the scene: `Network.StartServer(port, maxClients, address)`
(a dedicated server: `Melaphyre-Runtime --no-graphics --server`), `Network.StartHost(...)` (a server
with a local client: a player hosts) or `Network.Connect(address, port)`; defaults come from the
project's `Network` settings, and `"127.0.0.1"` keeps a session to this machine. The server is in
charge (`Docs/Design/Networking.md`): it spawns networked prefabs with `Network.Spawn(prefab, position,
rotation, owner)` (their root needs a `NetworkIdentity`; a `NetworkTransform` replicates the transform
to the clients, which show it interpolated about 0.1 s behind), moves them, and destroys them to
despawn them. Clients send inputs and requests as messages.

```lua
function Game:OnPeerConnected(peer)              -- servers: a client joined (on a host also peer 0, itself)
	if Network.isServer then
		self.players[peer] = Network.Spawn(self.playerPrefab, Vec3(0, 1, 0), nil, peer)
	end
end

function Player:OnFixedUpdate(dt)                -- the local player sends its input
	local identity = self.entity:GetComponent("NetworkIdentity")
	if Network.isClient and identity:IsOwner() then
		identity:SendToServer("Input", { x = Input.GetAxis("Horizontal"), y = Input.GetAxis("Vertical") }, false)
	end
end

function Player:OnNetworkEntityMessage(peer, name, data) -- on the server: only from the entity's owner
	-- Still check what it sent: a client may send anything.
	if name == "Input" and type(data) == "table" and type(data.x) == "number" and type(data.y) == "number" then
		self.input = Vec2(Mathf.Clamp(data.x, -1, 1), Mathf.Clamp(data.y, -1, 1))
	end
end
```

- Callbacks: `OnPeerConnected(peer)` and `OnPeerDisconnected(peer, reason)` reach every behaviour that
  implements them (clients hear about peer 0, the server: connected once the server sent its world, or
  the reason a connection ended, such as `"ServerShutdown"`, `"Timeout"`, `"ConnectFailed"`,
  `"GameMismatch"`). `OnNetworkMessage(peer, name, data)` reaches every behaviour for `Network.Send` and
  `Network.Broadcast`: any client may send those, so check `peer` before acting on one. `NetworkIdentity`
  messages reach only the entity's behaviours, as `OnNetworkEntityMessage(peer, name, data)`; on the
  server only its owner's get there (others are dropped and counted as `rejected`), so a scene-wide
  message can never pass for an owner's. Check the data either way: a client may send anything.
- Messages carry `nil`, booleans, numbers, strings, vectors, colors, assets, networked entities (they
  arrive as the receiver's own copy) and tables of them, at most `Network.MaxMessageSize` bytes; a
  value that cannot be sent raises at the call. Send at most once per fixed step: more than
  `MaxMessagesPerSecond` (240) from one client disconnects it.
- A spawned entity's `NetworkIdentity.networkId` and `owner` are set right after it is instantiated:
  read them in `OnStart`, not `OnCreate`. A session ends with its scene (`Scene.Load`, leaving Play).

## Quitting and test runs

`Application.Quit(exitCode)` ends an exported game after the current frame with that process exit
code (0 to 255, default 0); the editor leaves Play mode. Automated runs use it to report:
`Melaphyre-Runtime --test` gives every frame the fixed timestep, seeds `math.random` and returns the
code the game passes plus every script fault and engine error (and one failure when the game never
quits). Messages a script writes with `Debug.LogError` are the game's own output and fail nothing;
count failures yourself and pass them to `Application.Quit`. `Projects/FeatureTest` is the example.

## API reference

<!-- BEGIN GENERATED API -->

Generated from the engine's API registry (do not edit this section by hand; see the `lua-api` skill).

### Vec2 (class)

A 2D vector of floats (screen positions, UV offsets).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `__call` | constructor | `Vec2(): Vec2`<br>`Vec2(s: number): Vec2`<br>`Vec2(x: number, y: number): Vec2` | Vec2() is (0, 0); Vec2(s) sets both components; Vec2(x, y). |
| `x` | property | `number` | X component. |
| `y` | property | `number` | Y component. |
| `magnitude` | property (read-only) | `number` | Length of the vector. |
| `sqrMagnitude` | property (read-only) | `number` | Squared length (cheaper than magnitude for comparisons). |
| `normalized` | property (read-only) | `Vec2` | The vector scaled to length 1 (zero stays zero). |
| `Dot` | function | `Vec2.Dot(a: Vec2, b: Vec2): number` | Dot product. |
| `Lerp` | function | `Vec2.Lerp(a: Vec2, b: Vec2, t: number): Vec2` | Linear interpolation from a to b; t is clamped to [0, 1]. |
| `Min` | function | `Vec2.Min(a: Vec2, b: Vec2): Vec2` | Component-wise minimum. |
| `Max` | function | `Vec2.Max(a: Vec2, b: Vec2): Vec2` | Component-wise maximum. |
| `__add` | operator | `__add(other: Vec2): Vec2` | Component-wise sum. |
| `__sub` | operator | `__sub(other: Vec2): Vec2` | Component-wise difference. |
| `__mul` | operator | `__mul(other: number): Vec2`<br>`__mul(other: Vec2): Vec2` | Scales by a number (on either side) or multiplies component-wise. |
| `__div` | operator | `__div(other: number): Vec2`<br>`__div(other: Vec2): Vec2` | Divides by a number or component-wise. |
| `__unm` | operator | `__unm(): Vec2` | Negation. |
| `__eq` | operator | `__eq(other: Vec2): boolean` | Exact component-wise equality. |
| `__tostring` | operator | `__tostring(): string` | Text such as "Vec2(1, 1)". |
| `zero` | constant | `Vec2` | (0, 0). |
| `one` | constant | `Vec2` | (1, 1). |
| `up` | constant | `Vec2` | (0, 1). |
| `down` | constant | `Vec2` | (0, -1). |
| `left` | constant | `Vec2` | (-1, 0). |
| `right` | constant | `Vec2` | (1, 0). |
| `Distance` | function | `Vec2.Distance(a: Vec2, b: Vec2): number` | Distance between two points. |
| `Angle` | function | `Vec2.Angle(from: Vec2, to: Vec2): number` | Unsigned angle between two vectors in degrees (0 if either is zero). |

### Vec3 (class)

A 3D vector of floats: positions, directions, scales, Euler angles in degrees.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `__call` | constructor | `Vec3(): Vec3`<br>`Vec3(s: number): Vec3`<br>`Vec3(x: number, y: number, z: number): Vec3` | Vec3() is (0, 0, 0); Vec3(s) sets all components; Vec3(x, y, z). |
| `x` | property | `number` | X component. |
| `y` | property | `number` | Y component. |
| `z` | property | `number` | Z component. |
| `magnitude` | property (read-only) | `number` | Length of the vector. |
| `sqrMagnitude` | property (read-only) | `number` | Squared length (cheaper than magnitude for comparisons). |
| `normalized` | property (read-only) | `Vec3` | The vector scaled to length 1 (zero stays zero). |
| `Dot` | function | `Vec3.Dot(a: Vec3, b: Vec3): number` | Dot product. |
| `Lerp` | function | `Vec3.Lerp(a: Vec3, b: Vec3, t: number): Vec3` | Linear interpolation from a to b; t is clamped to [0, 1]. |
| `Min` | function | `Vec3.Min(a: Vec3, b: Vec3): Vec3` | Component-wise minimum. |
| `Max` | function | `Vec3.Max(a: Vec3, b: Vec3): Vec3` | Component-wise maximum. |
| `__add` | operator | `__add(other: Vec3): Vec3` | Component-wise sum. |
| `__sub` | operator | `__sub(other: Vec3): Vec3` | Component-wise difference. |
| `__mul` | operator | `__mul(other: number): Vec3`<br>`__mul(other: Vec3): Vec3` | Scales by a number (on either side) or multiplies component-wise. |
| `__div` | operator | `__div(other: number): Vec3`<br>`__div(other: Vec3): Vec3` | Divides by a number or component-wise. |
| `__unm` | operator | `__unm(): Vec3` | Negation. |
| `__eq` | operator | `__eq(other: Vec3): boolean` | Exact component-wise equality. |
| `__tostring` | operator | `__tostring(): string` | Text such as "Vec3(1, 1, 1)". |
| `zero` | constant | `Vec3` | (0, 0, 0). |
| `one` | constant | `Vec3` | (1, 1, 1). |
| `up` | constant | `Vec3` | (0, 1, 0). |
| `down` | constant | `Vec3` | (0, -1, 0). |
| `left` | constant | `Vec3` | (-1, 0, 0). |
| `right` | constant | `Vec3` | (1, 0, 0). |
| `forward` | constant | `Vec3` | (0, 0, -1): the engine's forward direction. |
| `back` | constant | `Vec3` | (0, 0, 1). |
| `Cross` | function | `Vec3.Cross(a: Vec3, b: Vec3): Vec3` | Cross product (right-handed). |
| `Distance` | function | `Vec3.Distance(a: Vec3, b: Vec3): number` | Distance between two points. |
| `Angle` | function | `Vec3.Angle(from: Vec3, to: Vec3): number` | Unsigned angle between two vectors in degrees (0 if either is zero). |
| `Project` | function | `Vec3.Project(vector: Vec3, onNormal: Vec3): Vec3` | Projection of vector onto onNormal (zero for a zero normal). |
| `Reflect` | function | `Vec3.Reflect(direction: Vec3, normal: Vec3): Vec3` | Reflects a direction off the plane with the given (unit) normal. |
| `MoveTowards` | function | `Vec3.MoveTowards(current: Vec3, target: Vec3, maxDistanceDelta: number): Vec3` | Moves current towards target by at most maxDistanceDelta. |
| `RotateTowards` | function | `Vec3.RotateTowards(current: Vec3, target: Vec3, maxRadiansDelta: number, maxMagnitudeDelta: number): Vec3` | Turns the direction of current towards target's by at most maxRadiansDelta (radians, as in Unity; never past it) and moves its length towards target's by at most maxMagnitudeDelta. |
| `SignedAngle` | function | `Vec3.SignedAngle(from: Vec3, to: Vec3, axis: Vec3): number` | Angle from one vector to another in degrees, in [-180, 180]: positive when the turn is counter-clockwise seen from the tip of axis (the right-hand rule). |
| `ProjectOnPlane` | function | `Vec3.ProjectOnPlane(vector: Vec3, planeNormal: Vec3): Vec3` | The part of vector that lies in the plane with the given normal (vector itself for a zero normal). |
| `ClampMagnitude` | function | `Vec3.ClampMagnitude(vector: Vec3, maxLength: number): Vec3` | vector, shortened to maxLength when it is longer. |
| `SmoothDamp` | function | `Vec3.SmoothDamp(current: Vec3, target: Vec3, currentVelocity: Vec3, smoothTime: number, maxSpeed?: number, deltaTime?: number): Vec3, Vec3` | Moves current towards target like a damped spring that arrives in about smoothTime seconds without overshooting. Returns the new value and the new velocity: keep the velocity and pass it in again next frame. deltaTime defaults to Time.deltaTime. |

### Vec4 (class)

A 4D vector of floats.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `__call` | constructor | `Vec4(): Vec4`<br>`Vec4(s: number): Vec4`<br>`Vec4(x: number, y: number, z: number, w: number): Vec4` | Vec4() is (0, 0, 0, 0); Vec4(s) sets all components; Vec4(x, y, z, w). |
| `x` | property | `number` | X component. |
| `y` | property | `number` | Y component. |
| `z` | property | `number` | Z component. |
| `w` | property | `number` | W component. |
| `magnitude` | property (read-only) | `number` | Length of the vector. |
| `sqrMagnitude` | property (read-only) | `number` | Squared length (cheaper than magnitude for comparisons). |
| `normalized` | property (read-only) | `Vec4` | The vector scaled to length 1 (zero stays zero). |
| `Dot` | function | `Vec4.Dot(a: Vec4, b: Vec4): number` | Dot product. |
| `Lerp` | function | `Vec4.Lerp(a: Vec4, b: Vec4, t: number): Vec4` | Linear interpolation from a to b; t is clamped to [0, 1]. |
| `Min` | function | `Vec4.Min(a: Vec4, b: Vec4): Vec4` | Component-wise minimum. |
| `Max` | function | `Vec4.Max(a: Vec4, b: Vec4): Vec4` | Component-wise maximum. |
| `__add` | operator | `__add(other: Vec4): Vec4` | Component-wise sum. |
| `__sub` | operator | `__sub(other: Vec4): Vec4` | Component-wise difference. |
| `__mul` | operator | `__mul(other: number): Vec4`<br>`__mul(other: Vec4): Vec4` | Scales by a number (on either side) or multiplies component-wise. |
| `__div` | operator | `__div(other: number): Vec4`<br>`__div(other: Vec4): Vec4` | Divides by a number or component-wise. |
| `__unm` | operator | `__unm(): Vec4` | Negation. |
| `__eq` | operator | `__eq(other: Vec4): boolean` | Exact component-wise equality. |
| `__tostring` | operator | `__tostring(): string` | Text such as "Vec4(1, 1, 1, 1)". |
| `zero` | constant | `Vec4` | (0, 0, 0, 0). |
| `one` | constant | `Vec4` | (1, 1, 1, 1). |

### Quat (class)

A rotation (unit quaternion). Components are x, y, z, w.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `__call` | constructor | `Quat(): Quat`<br>`Quat(x: number, y: number, z: number, w: number): Quat` | Quat() is the identity; Quat(x, y, z, w) takes the components in that order. |
| `x` | property | `number` | X component. |
| `y` | property | `number` | Y component. |
| `z` | property | `number` | Z component. |
| `w` | property | `number` | W (scalar) component. |
| `eulerAngles` | property (read-only) | `Vec3` | The rotation as Euler angles in degrees (X, then Y, then Z about the fixed axes). |
| `normalized` | property (read-only) | `Quat` | The quaternion scaled to length 1 (identity for zero). |
| `identity` | constant | `Quat` | No rotation. |
| `Euler` | function | `Quat.Euler(degrees: Vec3): Quat`<br>`Quat.Euler(x: number, y: number, z: number): Quat` | The rotation from Euler angles in degrees (X, then Y, then Z about the fixed axes). |
| `AngleAxis` | function | `Quat.AngleAxis(degrees: number, axis: Vec3): Quat` | Rotation by an angle in degrees about an axis (identity for a zero axis). |
| `LookRotation` | function | `Quat.LookRotation(forward: Vec3, up?: Vec3): Quat` | Rotation whose forward (-Z) points along forward with up as close as possible to the given up (default +Y). |
| `Slerp` | function | `Quat.Slerp(a: Quat, b: Quat, t: number): Quat` | Spherical interpolation; t is clamped to [0, 1]. |
| `Lerp` | function | `Quat.Lerp(a: Quat, b: Quat, t: number): Quat` | Normalized linear interpolation along the shorter arc; t is clamped to [0, 1]. |
| `RotateTowards` | function | `Quat.RotateTowards(from: Quat, to: Quat, maxDegreesDelta: number): Quat` | Turns from towards to by at most maxDegreesDelta degrees, never past it: a constant turning speed with maxDegreesDelta = degreesPerSecond * dt. |
| `FromToRotation` | function | `Quat.FromToRotation(fromDirection: Vec3, toDirection: Vec3): Quat` | The rotation that turns one direction into another along the shortest arc (identity when either is zero). |
| `Inverse` | function | `Quat.Inverse(rotation: Quat): Quat` | The inverse rotation. |
| `Angle` | function | `Quat.Angle(a: Quat, b: Quat): number` | Angle between two rotations in degrees. |
| `Dot` | function | `Quat.Dot(a: Quat, b: Quat): number` | Dot product of the components. |
| `__mul` | operator | `__mul(other: Quat): Quat`<br>`__mul(other: Vec3): Vec3` | Combines rotations (the right one first) or rotates a vector. |
| `__eq` | operator | `__eq(other: Quat): boolean` | Exact component-wise equality. |
| `__tostring` | operator | `__tostring(): string` | Text such as "Quat(0, 0, 0, 1)". |

### Color (class)

A linear RGBA color with float channels.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `__call` | constructor | `Color(): Color`<br>`Color(r: number, g: number, b: number): Color`<br>`Color(r: number, g: number, b: number, a: number): Color` | Color() is opaque black; alpha defaults to 1. |
| `r` | property | `number` | Red channel. |
| `g` | property | `number` | Green channel. |
| `b` | property | `number` | Blue channel. |
| `a` | property | `number` | Alpha (1 = opaque). |
| `white` | constant | `Color` | (1, 1, 1, 1). |
| `black` | constant | `Color` | (0, 0, 0, 1). |
| `red` | constant | `Color` | (1, 0, 0, 1). |
| `green` | constant | `Color` | (0, 1, 0, 1). |
| `blue` | constant | `Color` | (0, 0, 1, 1). |
| `yellow` | constant | `Color` | (1, 1, 0, 1). |
| `cyan` | constant | `Color` | (0, 1, 1, 1). |
| `magenta` | constant | `Color` | (1, 0, 1, 1). |
| `gray` | constant | `Color` | (0.5, 0.5, 0.5, 1). |
| `clear` | constant | `Color` | (0, 0, 0, 0). |
| `Lerp` | function | `Color.Lerp(a: Color, b: Color, t: number): Color` | Linear interpolation of every channel; t is clamped to [0, 1]. |
| `__add` | operator | `__add(other: Color): Color` | Channel-wise sum. |
| `__sub` | operator | `__sub(other: Color): Color` | Channel-wise difference. |
| `__mul` | operator | `__mul(other: number): Color`<br>`__mul(other: Color): Color` | Scales every channel by a number (on either side) or multiplies channel-wise. |
| `__eq` | operator | `__eq(other: Color): boolean` | Exact channel-wise equality. |
| `__tostring` | operator | `__tostring(): string` | Text such as "Color(1, 0.5, 0, 1)". |

### Mathf (namespace)

Scalar math helpers (Unity's Mathf). Trigonometry uses radians; angle helpers use degrees.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `pi` | constant | `number` | π. |
| `infinity` | constant | `number` | Positive infinity. |
| `negativeInfinity` | constant | `number` | Negative infinity. |
| `epsilon` | constant | `number` | The smallest float step above zero (1.4e-45, Unity's Mathf.Epsilon). |
| `deg2Rad` | constant | `number` | Degrees to radians factor (π / 180). |
| `rad2Deg` | constant | `number` | Radians to degrees factor (180 / π). |
| `Abs` | function | `Mathf.Abs(value: number): number` | Absolute value. |
| `Sign` | function | `Mathf.Sign(value: number): number` | 1 for values >= 0, else -1. |
| `Clamp` | function | `Mathf.Clamp(value: number, min: number, max: number): number` | value limited to [min, max]. |
| `Clamp01` | function | `Mathf.Clamp01(value: number): number` | value limited to [0, 1]. |
| `Lerp` | function | `Mathf.Lerp(a: number, b: number, t: number): number` | Linear interpolation; t is clamped to [0, 1]. |
| `LerpUnclamped` | function | `Mathf.LerpUnclamped(a: number, b: number, t: number): number` | Linear interpolation without clamping t. |
| `InverseLerp` | function | `Mathf.InverseLerp(a: number, b: number, value: number): number` | Where value lies between a and b, clamped to [0, 1] (0 when a == b). |
| `LerpAngle` | function | `Mathf.LerpAngle(a: number, b: number, t: number): number` | Interpolates angles in degrees along the shortest way around. |
| `DeltaAngle` | function | `Mathf.DeltaAngle(current: number, target: number): number` | Shortest difference between two angles in degrees, in (-180, 180]. |
| `MoveTowards` | function | `Mathf.MoveTowards(current: number, target: number, maxDelta: number): number` | Moves current towards target by at most maxDelta. |
| `MoveTowardsAngle` | function | `Mathf.MoveTowardsAngle(current: number, target: number, maxDelta: number): number` | Moves an angle in degrees towards another by at most maxDelta, the shortest way around. |
| `SmoothDamp` | function | `Mathf.SmoothDamp(current: number, target: number, currentVelocity: number, smoothTime: number, maxSpeed?: number, deltaTime?: number): number, number` | Moves current towards target like a damped spring that arrives in about smoothTime seconds without overshooting. Returns the new value and the new velocity: keep the velocity and pass it in again next frame. deltaTime defaults to Time.deltaTime. |
| `SmoothDampAngle` | function | `Mathf.SmoothDampAngle(current: number, target: number, currentVelocity: number, smoothTime: number, maxSpeed?: number, deltaTime?: number): number, number` | SmoothDamp for angles in degrees: towards the target the shortest way around. Returns the new angle and the new velocity. |
| `SmoothStep` | function | `Mathf.SmoothStep(from: number, to: number, t: number): number` | Interpolation with smooth ease-in and ease-out; t is clamped to [0, 1]. |
| `Approximately` | function | `Mathf.Approximately(a: number, b: number): boolean` | True when a and b are equal within float precision. |
| `Repeat` | function | `Mathf.Repeat(t: number, length: number): number` | Wraps t into [0, length). |
| `PingPong` | function | `Mathf.PingPong(t: number, length: number): number` | Moves back and forth between 0 and length as t grows. |
| `Floor` | function | `Mathf.Floor(value: number): number` | Largest whole number <= value. |
| `Ceil` | function | `Mathf.Ceil(value: number): number` | Smallest whole number >= value. |
| `Round` | function | `Mathf.Round(value: number): number` | Nearest whole number; halves round to the even neighbour. |
| `Min` | function | `Mathf.Min(a: number, b: number): number` | The smaller value. |
| `Max` | function | `Mathf.Max(a: number, b: number): number` | The larger value. |
| `Sqrt` | function | `Mathf.Sqrt(value: number): number` | Square root. |
| `Pow` | function | `Mathf.Pow(value: number, exponent: number): number` | value raised to exponent. |
| `Exp` | function | `Mathf.Exp(value: number): number` | e raised to value. |
| `Log` | function | `Mathf.Log(value: number, base?: number): number` | Natural logarithm, or the logarithm in the given base. |
| `Sin` | function | `Mathf.Sin(radians: number): number` | Sine. |
| `Cos` | function | `Mathf.Cos(radians: number): number` | Cosine. |
| `Tan` | function | `Mathf.Tan(radians: number): number` | Tangent. |
| `Asin` | function | `Mathf.Asin(value: number): number` | Arc sine in radians. |
| `Acos` | function | `Mathf.Acos(value: number): number` | Arc cosine in radians. |
| `Atan` | function | `Mathf.Atan(value: number): number` | Arc tangent in radians. |
| `Atan2` | function | `Mathf.Atan2(y: number, x: number): number` | Angle in radians of the point (x, y). |

### Globals (globals)

Global functions.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `print` | function | `print(...: any)` | Logs the values (converted with tostring, separated by tabs) at Info level with the caller's file and line, like Debug.Log. |
| `require` | function | `require(name: string): any` | Loads the module `name` (dotted, e.g. "Scripts.Utils" for Assets/Scripts/Utils.lua or Assets/Scripts/Utils/init.lua) once per scene and returns what it returned. Paths are case-exact on every platform. |

### Time (namespace)

Frame timing of the running scene (seconds).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `deltaTime` | property (read-only) | `number` | Scaled seconds since the last frame; the fixed step inside OnFixedUpdate. |
| `fixedDeltaTime` | property (read-only) | `number` | The fixed timestep of OnFixedUpdate and physics. |
| `inFixedTimeStep` | property (read-only) | `boolean` | True while OnFixedUpdate callbacks run (CharacterController:Move without deltaTime then covers one fixed step). |
| `time` | property (read-only) | `number` | Scaled seconds since the scene started playing. |
| `unscaledTime` | property (read-only) | `number` | Seconds since the scene started, ignoring timeScale (keeps running while timeScale is 0, for pause menus). |
| `unscaledDeltaTime` | property (read-only) | `number` | This frame's seconds ignoring timeScale (also while timeScale is 0). |
| `frameCount` | property (read-only) | `integer` | Frames run since the scene started (the first frame is 1). |
| `timeScale` | property | `number` | Multiplier of game time: 0 pauses gameplay, 0.5 is slow motion (0 to 100). |

### Input (namespace)

Keyboard, mouse and gamepad state of the current frame. Keys and buttons accept enum values (Key.Space) or names ("Space").

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `GetKey` | function | `Input.GetKey(key: integer\|string): boolean` | True while the key is held down. |
| `GetKeyDown` | function | `Input.GetKeyDown(key: integer\|string): boolean` | True in the frame the key was pressed. |
| `GetKeyUp` | function | `Input.GetKeyUp(key: integer\|string): boolean` | True in the frame the key was released. |
| `GetMouseButton` | function | `Input.GetMouseButton(button: integer\|string): boolean` | True while the mouse button is held down (MouseButton.Left, ...). |
| `GetMouseButtonDown` | function | `Input.GetMouseButtonDown(button: integer\|string): boolean` | True in the frame the mouse button was pressed. |
| `GetMouseButtonUp` | function | `Input.GetMouseButtonUp(button: integer\|string): boolean` | True in the frame the mouse button was released. |
| `mousePosition` | property (read-only) | `Vec2` | Cursor position in window pixels from the top-left corner. |
| `mouseDelta` | property (read-only) | `Vec2` | Cursor movement since the last frame. |
| `mouseScrollDelta` | property (read-only) | `Vec2` | Scrolling since the last frame (positive Y scrolls up). |
| `GetAxis` | function | `Input.GetAxis(name: string): number` | The value of the Value input action called name: "Horizontal" and "Vertical" read -1 to 1 from WASD, the arrow keys and the left stick by default (up and right are positive). See InputActions. |
| `IsGamepadConnected` | function | `Input.IsGamepadConnected(index: integer): boolean` | True when gamepad index (0 to 15) is connected. |
| `GetGamepadButton` | function | `Input.GetGamepadButton(index: integer, button: integer\|string): boolean` | True while the gamepad button is held down. |
| `GetGamepadButtonDown` | function | `Input.GetGamepadButtonDown(index: integer, button: integer\|string): boolean` | True in the frame the gamepad button was pressed. |
| `GetGamepadButtonUp` | function | `Input.GetGamepadButtonUp(index: integer, button: integer\|string): boolean` | True in the frame the gamepad button was released. |
| `GetGamepadAxis` | function | `Input.GetGamepadAxis(index: integer, axis: integer\|string): number` | Stick axes -1 to 1 (+Y is down); triggers -1 (released) to 1. |

### Key (enum)

Keyboard keys (values are GLFW key codes).

`Space` = 32, `Apostrophe` = 39, `Comma` = 44, `Minus` = 45, `Period` = 46, `Slash` = 47, `D0` = 48, `D1` = 49, `D2` = 50, `D3` = 51, `D4` = 52, `D5` = 53, `D6` = 54, `D7` = 55, `D8` = 56, `D9` = 57, `Semicolon` = 59, `Equal` = 61, `A` = 65, `B` = 66, `C` = 67, `D` = 68, `E` = 69, `F` = 70, `G` = 71, `H` = 72, `I` = 73, `J` = 74, `K` = 75, `L` = 76, `M` = 77, `N` = 78, `O` = 79, `P` = 80, `Q` = 81, `R` = 82, `S` = 83, `T` = 84, `U` = 85, `V` = 86, `W` = 87, `X` = 88, `Y` = 89, `Z` = 90, `LeftBracket` = 91, `Backslash` = 92, `RightBracket` = 93, `GraveAccent` = 96, `World1` = 161, `World2` = 162, `Escape` = 256, `Enter` = 257, `Tab` = 258, `Backspace` = 259, `Insert` = 260, `Delete` = 261, `Right` = 262, `Left` = 263, `Down` = 264, `Up` = 265, `PageUp` = 266, `PageDown` = 267, `Home` = 268, `End` = 269, `CapsLock` = 280, `ScrollLock` = 281, `NumLock` = 282, `PrintScreen` = 283, `Pause` = 284, `F1` = 290, `F2` = 291, `F3` = 292, `F4` = 293, `F5` = 294, `F6` = 295, `F7` = 296, `F8` = 297, `F9` = 298, `F10` = 299, `F11` = 300, `F12` = 301, `F13` = 302, `F14` = 303, `F15` = 304, `F16` = 305, `F17` = 306, `F18` = 307, `F19` = 308, `F20` = 309, `F21` = 310, `F22` = 311, `F23` = 312, `F24` = 313, `F25` = 314, `KP0` = 320, `KP1` = 321, `KP2` = 322, `KP3` = 323, `KP4` = 324, `KP5` = 325, `KP6` = 326, `KP7` = 327, `KP8` = 328, `KP9` = 329, `KPDecimal` = 330, `KPDivide` = 331, `KPMultiply` = 332, `KPSubtract` = 333, `KPAdd` = 334, `KPEnter` = 335, `KPEqual` = 336, `LeftShift` = 340, `LeftControl` = 341, `LeftAlt` = 342, `LeftSuper` = 343, `RightShift` = 344, `RightControl` = 345, `RightAlt` = 346, `RightSuper` = 347, `Menu` = 348

### MouseButton (enum)

Mouse buttons: Left, Right, Middle, Button3 to Button7.

`Left` = 0, `Right` = 1, `Middle` = 2, `Button3` = 3, `Button4` = 4, `Button5` = 5, `Button6` = 6, `Button7` = 7

### GamepadButton (enum)

Gamepad buttons in the standard (Xbox-style) layout.

`A` = 0, `B` = 1, `X` = 2, `Y` = 3, `LeftBumper` = 4, `RightBumper` = 5, `Back` = 6, `Start` = 7, `Guide` = 8, `LeftThumb` = 9, `RightThumb` = 10, `DpadUp` = 11, `DpadRight` = 12, `DpadDown` = 13, `DpadLeft` = 14

### GamepadAxis (enum)

Gamepad axes: the sticks and the triggers.

`LeftX` = 0, `LeftY` = 1, `RightX` = 2, `RightY` = 3, `LeftTrigger` = 4, `RightTrigger` = 5

### InputBinding (table)

One rebindable control of an input action (a new table per call).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `slot` | field | `integer` | The slot (1 = the first): the bindings' parts in order; pass it to SetBindingOverride and StartRebind. |
| `binding` | field | `integer` | The binding the slot belongs to (1 = the first). |
| `composite` | field | `"None"\|"Axis"\|"Vector2"` | The binding's kind: one control, or a composite of buttons. |
| `part` | field | `string` | The composite part ("Negative", "Positive", "Up", "Down", "Left", "Right"), or "". |
| `path` | field | `string` | The control the slot reads: the player's override when there is one ("Keyboard/Space"). |
| `defaultPath` | field | `string` | The control the project's settings give the slot. |
| `overridden` | field | `boolean` | True when the player rebound the slot. |
| `displayName` | field | `string` | A label for menus ("Space", "Mouse Left", "Gamepad A"). |
| `modifier` | field | `string` | A button that must be held for the binding to act, or "". |

### InputActions (namespace)

Named input actions from the project's Input settings, read by name ("Map/Action", or "Action" for the first map that has it). Values are the same for the whole frame; actions of disabled maps read nothing.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `IsPressed` | function | `InputActions.IsPressed(action: string): boolean` | True while the action is held: a button, or an axis or stick moved at least halfway. |
| `WasPressedThisFrame` | function | `InputActions.WasPressedThisFrame(action: string): boolean` | True in the frame the action became pressed (also for a tap between two frames). |
| `WasReleasedThisFrame` | function | `InputActions.WasReleasedThisFrame(action: string): boolean` | True in the frame the action stopped being pressed. |
| `ReadValue` | function | `InputActions.ReadValue(action: string): number` | Button actions: how far the strongest control is pressed (0 to 1); Value actions: the axis; Vector2 actions: the vector's length. |
| `ReadVector2` | function | `InputActions.ReadVector2(action: string): Vec2` | Vector2 actions: the vector (+Y up, at most length 1 for composites); other actions: (ReadValue, 0). |
| `EnableMap` | function | `InputActions.EnableMap(map: string)` | Enables an action map; its actions read input from the next frame. |
| `DisableMap` | function | `InputActions.DisableMap(map: string)` | Disables an action map: its actions read nothing at once (no release events). |
| `IsMapEnabled` | function | `InputActions.IsMapEnabled(map: string): boolean` | True when the action map is enabled (maps start as the project's settings say). |
| `GetMaps` | function | `InputActions.GetMaps(): string[]` | The names of the action maps, in the settings' order. |
| `GetActions` | function | `InputActions.GetActions(map?: string): string[]` | The actions as "Map/Action" names, of one map or of every map. |
| `GetActionType` | function | `InputActions.GetActionType(action: string): "Button"\|"Value"\|"Vector2"` | What the action reports. |
| `GetBindings` | function | `InputActions.GetBindings(action: string): InputBinding[]` | The action's rebindable slots with their current and default controls. |
| `SetBindingOverride` | function | `InputActions.SetBindingOverride(action: string, slot: integer, path: string)` | Rebinds a slot to a control path ("Keyboard/J", "Gamepad/X"), saved for the player; the project's own path removes the override. |
| `RemoveBindingOverride` | function | `InputActions.RemoveBindingOverride(action: string, slot: integer)` | Gives a slot its project control back. |
| `ResetBindingOverrides` | function | `InputActions.ResetBindingOverrides(action?: string)` | Removes the player's overrides of one action, or of every action. |
| `StartRebind` | function | `InputActions.StartRebind(action: string, slot: integer, options?: { cancel?: string\|false, devices?: string[] })` | Waits for the next button (or axis or stick, as the slot takes) the player presses and makes it the slot's override. options.cancel: the control that cancels (default "Keyboard/Escape"; false = none); options.devices: accepted devices ("Keyboard", "Mouse", "Gamepad"). Poll rebindStatus. |
| `CancelRebind` | function | `InputActions.CancelRebind()` | Cancels a waiting rebind (rebindStatus becomes "Cancelled"). |
| `rebindStatus` | property (read-only) | `"None"\|"Waiting"\|"Completed"\|"Cancelled"` | The state of the last StartRebind of this scene. |
| `rebindPath` | property (read-only) | `string\|nil` | The control the last rebind chose (when rebindStatus is "Completed"). |

### Debug (namespace)

Logging with the caller's file and line, and debug lines drawn over the scene.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `Log` | function | `Debug.Log(...: any)` | Logs the values (tostring, separated by tabs) at Info level with the caller's file:line. |
| `LogWarning` | function | `Debug.LogWarning(...: any)` | Logs the values at Warning level. |
| `LogError` | function | `Debug.LogError(...: any)` | Logs the values at Error level (the script keeps running). |
| `Break` | function | `Debug.Break()` | Stops the game here in the Lua debugger, like a breakpoint, when one is attached (the editor, or a debug adapter attached to the game player); does nothing otherwise. |
| `DrawLine` | function | `Debug.DrawLine(from: Vec3, to: Vec3, color?: Color, duration?: number)` | Draws a line for duration seconds (default: one frame). Color defaults to white. |
| `DrawRay` | function | `Debug.DrawRay(origin: Vec3, direction: Vec3, color?: Color, duration?: number)` | Draws a line from origin to origin + direction. |
| `DrawWireBox` | function | `Debug.DrawWireBox(center: Vec3, size: Vec3, rotation?: Quat, color?: Color, duration?: number)` | Draws the edges of a box. |
| `DrawWireSphere` | function | `Debug.DrawWireSphere(center: Vec3, radius: number, color?: Color, duration?: number)` | Draws three circles outlining a sphere. |

### Entity (class)

An entity of the running scene. One Entity value exists per live entity, so ==, rawequal and table keys work. Every member except id, isValid and tostring raises an error once the entity is destroyed.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `id` | property (read-only) | `string` | The persistent ID as a decimal string (64-bit IDs do not fit Lua integers exactly). |
| `isValid` | property (read-only) | `boolean` | False once the entity has been destroyed. |
| `name` | property | `string` | The entity's name. |
| `tag` | property | `string` | The entity's tag. |
| `layer` | property | `integer` | The layer (0 to 31) used by physics and cameras. |
| `active` | property | `boolean` | The entity's own active flag (activeSelf). Changing it runs OnEnable/OnDisable at once. |
| `activeInHierarchy` | property (read-only) | `boolean` | True when the entity and all its parents are active. |
| `parent` | property | `Entity\|nil` | The parent (nil for a root). Assigning keeps the world transform. |
| `transform` | property (read-only) | `Transform` | The entity's transform (position, rotation and scale, world and local). |
| `SetParent` | method | `Entity:SetParent(parent: Entity\|nil, keepWorldTransform?: boolean)` | Moves the entity under parent (nil: root) as its last child; keepWorldTransform defaults to true. |
| `GetChildren` | method | `Entity:GetChildren(): Entity[]` | The children in order, as a new array. |
| `FindChild` | method | `Entity:FindChild(path: string): Entity\|nil` | The child with that name, or the entity at a path of names below this one ("Model/Armature": Armature under the child Model); nil when there is none. The first child with a name wins. |
| `FindDescendant` | method | `Entity:FindDescendant(name: string): Entity\|nil` | The nearest entity below this one with that name, however deep (children before grandchildren), or nil. |
| `CompareTag` | method | `Entity:CompareTag(tag: string): boolean` | True when the entity's tag is tag. |
| `GetComponent` | method | `Entity:GetComponent(name: string): any` | The component named name ("Light", "Rigidbody", ...) as a proxy with camelCase fields, or nil if the entity has none. |
| `GetComponentInChildren` | method | `Entity:GetComponentInChildren(name: string, includeInactive?: boolean): any` | The component of the entity itself or, failing that, of the first entity below it that has one (in hierarchy order), or nil: a model's Animator from the entity that moves it. Inactive children and what is below them are skipped unless includeInactive is true. |
| `GetComponentInParent` | method | `Entity:GetComponentInParent(name: string): any` | The component of the entity itself or, failing that, of its nearest parent that has one, or nil: the Rigidbody a collider belongs to. |
| `AddComponent` | method | `Entity:AddComponent(name: string): any` | Adds the component (or returns the existing one) and returns its proxy. |
| `HasComponent` | method | `Entity:HasComponent(name: string): boolean` | True when the entity has the component. |
| `RemoveComponent` | method | `Entity:RemoveComponent(name: string)` | Removes the component (Transform cannot be removed). |
| `GetScript` | method | `Entity:GetScript(name: string): table\|nil` | The behaviour instance whose class name ("Player") or script path is name, or nil. |
| `AddScript` | method | `Entity:AddScript(script: string\|Asset, properties?: table): table\|nil` | Adds a behaviour (script path, id or Asset) with optional property values; returns its instance (nil while the entity is inactive). |
| `SendMessage` | method | `Entity:SendMessage(method: string, ...: any)` | Calls method on every enabled behaviour of the entity that has it; errors stop only the receiver. |
| `Destroy` | method | `Entity:Destroy(delay?: number)` | Destroys the entity and its children at the end of the frame, or after delay seconds of game time. |
| `__eq` | operator | `__eq(other: Entity): boolean` | True for the same entity. |
| `__tostring` | operator | `__tostring(): string` | Text such as "Entity('Crate', 1795385630925148461)". |

### Asset (class)

A reference to an asset (from component fields and script properties).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `id` | property (read-only) | `string` | The asset handle as a decimal string. |
| `type` | property (read-only) | `string` | The asset type ("Prefab", "Material", "LuaScript", ...). |
| `path` | property (read-only) | `string` | The asset path ("Assets/Prefabs/Crate.prefab", "Builtin/Cube", "Assets/Models/Crate.glb#Mesh0"); empty for assets made at run time. |
| `isValid` | property (read-only) | `boolean` | False for the empty reference. |
| `__eq` | operator | `__eq(other: Asset\|Material): boolean` | True for the same asset. |
| `__tostring` | operator | `__tostring(): string` | Text such as "Asset(Prefab, 1234)". |

### Transform (class)

Position, rotation and scale of an entity, in world space and relative to its parent (local). Values are copies: assign whole vectors (transform.position = v), changing a component of a returned vector has no effect.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `position` | property | `Vec3` | World position. |
| `localPosition` | property | `Vec3` | Position relative to the parent. |
| `rotation` | property | `Quat` | World rotation. |
| `localRotation` | property | `Quat` | Rotation relative to the parent. |
| `eulerAngles` | property | `Vec3` | World rotation as Euler angles in degrees. |
| `localEulerAngles` | property | `Vec3` | Local rotation as Euler angles in degrees (as entered in the inspector). |
| `localScale` | property | `Vec3` | Scale relative to the parent. |
| `lossyScale` | property (read-only) | `Vec3` | Approximate world scale (lengths of the world matrix axes). |
| `forward` | property (read-only) | `Vec3` | World direction of local -Z. |
| `right` | property (read-only) | `Vec3` | World direction of local +X. |
| `up` | property (read-only) | `Vec3` | World direction of local +Y. |
| `entity` | property (read-only) | `Entity` | The entity this transform belongs to. |
| `Translate` | method | `Transform:Translate(translation: Vec3, space?: "Self"\|"World")` | Moves the entity; in "Self" space (the default) along its own axes. |
| `Rotate` | method | `Transform:Rotate(eulerDegrees: Vec3, space?: "Self"\|"World")` | Rotates the entity by Euler angles about its own axes ("Self", the default) or the world axes. |
| `LookAt` | method | `Transform:LookAt(target: Vec3\|Entity\|Transform, worldUp?: Vec3)` | Turns the entity so its forward (-Z) points at the target, a point in the world (not a direction: for one, set rotation = Quat.LookRotation(direction)), with up close to worldUp (default +Y). |
| `RotateAround` | method | `Transform:RotateAround(point: Vec3, axis: Vec3, degrees: number)` | Orbits the entity about the line through a world point along axis by an angle in degrees, turning it by the same angle (nothing for a zero axis). |
| `TransformPoint` | method | `Transform:TransformPoint(point: Vec3): Vec3` | Local point to world space. |
| `InverseTransformPoint` | method | `Transform:InverseTransformPoint(point: Vec3): Vec3` | World point to local space. |
| `TransformDirection` | method | `Transform:TransformDirection(direction: Vec3): Vec3` | Local direction to world space (rotation only). |
| `InverseTransformDirection` | method | `Transform:InverseTransformDirection(direction: Vec3): Vec3` | World direction to local space (rotation only). |
| `__eq` | operator | `__eq(other: Transform): boolean` | True for the same entity's transform. |
| `__tostring` | operator | `__tostring(): string` | Text such as "Transform('Crate')". |

### Scene (namespace)

The running scene: create, find and destroy entities.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `name` | property (read-only) | `string` | The scene's name. |
| `CreateEntity` | function | `Scene.CreateEntity(name?: string, parent?: Entity): Entity` | Creates an entity (default name "Entity") at the origin, as a root or under parent. |
| `DestroyEntity` | function | `Scene.DestroyEntity(entity: Entity)` | Destroys the entity and its children at the end of the frame (same as entity:Destroy()). |
| `Instantiate` | function | `Scene.Instantiate(prefab: Asset\|string, position?: Vec3, rotation?: Quat, parent?: Entity): Entity` | Copies a prefab (Asset, id or "Assets/..." path) into the scene; its behaviours run OnCreate before this returns. |
| `FindEntityByName` | function | `Scene.FindEntityByName(name: string): Entity\|nil` | The first entity with the name, in hierarchy order. |
| `FindEntitiesWithTag` | function | `Scene.FindEntitiesWithTag(tag: string): Entity[]` | Every entity with the tag, in hierarchy order. |
| `GetEntityByID` | function | `Scene.GetEntityByID(id: string): Entity\|nil` | The entity with the ID (a decimal string, see Entity.id). |
| `GetRootEntities` | function | `Scene.GetRootEntities(): Entity[]` | The entities without a parent, in order. |
| `Load` | function | `Scene.Load(scene: string\|Asset)` | Switches to another scene (a path such as "Assets/Scenes/Level2.scene", a scene name such as "Level2", an id or an Asset) at the end of the frame; this scene stops (OnDisable, OnDestroy) and the new one starts. The last request of a frame wins. |

### Ray (table)

A ray in world space (a new table per call).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `origin` | field | `Vec3` | Where the ray starts (on the camera's near plane). |
| `direction` | field | `Vec3` | The ray's direction (unit length). |

### Camera (namespace)

The main camera and conversions between screen pixels (from the top-left corner of the view, like Input.mousePosition) and world space. The Camera component itself is CameraComponent.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `main` | property (read-only) | `Entity\|nil` | The entity of the camera that renders the game (the active primary camera with the highest depth), or nil. |
| `ScreenToWorldRay` | function | `Camera.ScreenToWorldRay(screenPoint: Vec2\|Vec3, camera?: Entity): Ray\|nil` | The ray from the camera through a screen point (Unity's ScreenPointToRay), for Physics.Raycast(ray.origin, ray.direction). camera: an Entity with a Camera component; default Camera.main. nil when there is no camera or the screen has no area. |
| `WorldToScreenPoint` | function | `Camera.WorldToScreenPoint(worldPoint: Vec3, camera?: Entity): Vec3\|nil` | The screen position of a world point: x and y in pixels, z = its distance in front of the camera (negative behind it). camera: an Entity with a Camera component; default Camera.main. nil when there is no camera or the screen has no area. |
| `ScreenToWorldPoint` | function | `Camera.ScreenToWorldPoint(screenPoint: Vec3, camera?: Entity): Vec3\|nil` | The world point under the pixel (x, y) at depth z in front of the camera. camera: an Entity with a Camera component; default Camera.main. nil when there is no camera or the screen has no area. |

### TransformComponent (component)

Position, rotation and scale relative to the parent.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `translation` | property | `Vec3` | Position (Translation). |
| `rotation` | property | `Vec3` | Euler angles in degrees (X, then Y, then Z about the parent's axes). |
| `scale` | property | `Vec3` | Scale (Scale). |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### CameraComponent (component)

Renders the scene; the active primary camera with the highest depth drives the Game view.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `primary` | property | `boolean` | Primary (Primary). |
| `projection` | property | `"Perspective"\|"Orthographic"` | Projection (Projection). |
| `fieldOfView` | property | `number` | Vertical field of view in degrees. Range [1, 179]. |
| `orthographicSize` | property | `number` | Half of the view height in world units. Range [0.001, 100000]. |
| `nearClip` | property | `number` | Near Clip (NearClip). Range [0.0001, 100000]. |
| `farClip` | property | `number` | Far Clip (FarClip). Range [0.001, 10000000]. |
| `clearMode` | property | `"Skybox"\|"SolidColor"` | Clear Mode (ClearMode). |
| `backgroundColor` | property | `Color` | Background Color (BackgroundColor). |
| `depth` | property | `integer` | Among primary cameras, the highest depth renders the Game view. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### Light (component)

A directional, point or spot light.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `type` | property | `"Directional"\|"Point"\|"Spot"` | Type (Type). |
| `color` | property | `Color` | Color (Color). |
| `intensity` | property | `number` | Intensity (Intensity). Range [0, 1000000]. |
| `range` | property | `number` | Point and spot lights: distance where the light fades out. Range [0.001, 100000]. |
| `innerConeAngle` | property | `number` | Spot lights: full-intensity cone angle in degrees. Range [0, 179]. |
| `outerConeAngle` | property | `number` | Spot lights: cone angle where the light reaches zero, in degrees. Range [0, 179]. |
| `castShadows` | property | `boolean` | Cast Shadows (CastShadows). |
| `shadowSoftness` | property | `number` | Light size for soft (PCSS) shadows. Range [0, 100]. |
| `shadowBias` | property | `number` | Shadow Bias (ShadowBias). Range [0, 1]. |
| `shadowNormalBias` | property | `number` | Shadow Normal Bias (ShadowNormalBias). Range [0, 1]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### MeshRenderer (component)

Draws a mesh with one material per submesh.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `mesh` | property | `Asset\|nil` | Mesh (Mesh). |
| `materials` | property | `(Material\|nil)[]` | Materials (Materials). |
| `castShadows` | property | `boolean` | Cast Shadows (CastShadows). |
| `receiveShadows` | property | `boolean` | Receive Shadows (ReceiveShadows). |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `SetMaterialParameter` | method | `MeshRenderer:SetMaterialParameter(Name: string, Value: any)` | Sets a surface shader property on this renderer's own material instance (made on first use) of every slot whose shader declares it; nil resets it to the default. Play mode only. |
| `GetMaterialFloat` | method | `MeshRenderer:GetMaterialFloat(Name: string): number` | The value of a float surface shader property (the first slot that declares it). |
| `GetMaterialVector` | method | `MeshRenderer:GetMaterialVector(Name: string): Vec4` | A float, float2, float3, float4 or color surface shader property as a Vec4 (missing components 0). |
| `GetMaterialColor` | method | `MeshRenderer:GetMaterialColor(Name: string): Color` | The value of a color (or float4) surface shader property. |
| `GetMaterialTexture` | method | `MeshRenderer:GetMaterialTexture(Name: string): Asset\|nil` | The texture of a texture surface shader property (an asset with id 0 when it has none). |
| `GetMaterial` | method | `MeshRenderer:GetMaterial(slot?: integer): Material\|nil` | The material of a slot (1 = first submesh, the default), shared with everything that uses it; nil for an empty slot (drawn with the default material). |
| `GetMaterialInstance` | method | `MeshRenderer:GetMaterialInstance(slot?: integer): Material` | This renderer's own copy of a slot's material (Unity's renderer.material): made on first use from the slot's material (or the default material) and assigned to the slot, so changes affect only this renderer. |
| `SetMaterial` | method | `MeshRenderer:SetMaterial(slot: integer, material: Material\|string\|nil)` | Assigns a material (a Material, an asset path or id) to a slot; nil empties it (the default material). |

### SkinnedMeshRenderer (component)

Draws a mesh deformed by bones: each skeleton joint's entity moves the vertices weighted to it.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `mesh` | property | `Asset\|nil` | A mesh with joint weights. |
| `skeleton` | property | `Asset\|nil` | The inverse bind matrices, one per joint. |
| `materials` | property | `(Material\|nil)[]` | Materials (Materials). |
| `bones` | property | `(Entity\|nil)[]` | The entity of each skeleton joint, in the skeleton's order. |
| `castShadows` | property | `boolean` | Cast Shadows (CastShadows). |
| `receiveShadows` | property | `boolean` | Receive Shadows (ReceiveShadows). |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### SkyLight (component)

Image-based lighting and skybox from an HDR environment.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `environment` | property | `Asset\|nil` | Environment (Environment). |
| `intensity` | property | `number` | Intensity (Intensity). Range [0, 100000]. |
| `rotation` | property | `number` | Rotation about +Y in degrees. Range [-360, 360]. |
| `showSkybox` | property | `boolean` | Show Skybox (ShowSkybox). |
| `skyboxBlur` | property | `number` | Skybox Blur (SkyboxBlur). Range [0, 1]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### Fog (component)

Fog that hides what is far away, thinning out above a height.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `color` | property | `Color` | Color (Color). |
| `intensity` | property | `number` | Multiplies the colour, for skies brighter than white. Range [0, 1000]. |
| `density` | property | `number` | How much fog a metre holds at and below Height: at 0.02, half of what is 35 metres away shows through. Range [0, 10]. |
| `height` | property | `number` | The world height above which the fog thins out. |
| `heightFalloff` | property | `number` | How fast the fog thins out above Height, per metre; 0: as dense everywhere. Range [0, 10]. |
| `startDistance` | property | `number` | Metres in front of the camera without fog. Range [0, 100000]. |
| `maxOpacity` | property | `number` | Max Opacity (MaxOpacity). Range [0, 1]. |
| `skyOpacity` | property | `number` | How much of the fog covers the skybox; 0: none. Range [0, 1]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### PostProcess (component)

Exposure, tonemapping, bloom, ambient occlusion and anti-aliasing.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `exposure` | property | `number` | Exposure compensation in EV. Range [-16, 16]. |
| `autoExposure` | property | `boolean` | Auto Exposure (AutoExposure). |
| `tonemapper` | property | `"ACES"\|"AgX"\|"PBRNeutral"\|"Reinhard"\|"None"` | Tonemapper (Tonemapper). |
| `bloomEnabled` | property | `boolean` | Bloom Enabled (BloomEnabled). |
| `bloomIntensity` | property | `number` | Bloom Intensity (BloomIntensity). Range [0, 1]. |
| `bloomThreshold` | property | `number` | Bloom Threshold (BloomThreshold). Range [0, 100]. |
| `ssaoEnabled` | property | `boolean` | SSAO Enabled (SSAOEnabled). |
| `ssaoRadius` | property | `number` | SSAO Radius (SSAORadius). Range [0.01, 10]. |
| `ssaoIntensity` | property | `number` | SSAO Intensity (SSAOIntensity). Range [0, 4]. |
| `fxaaEnabled` | property | `boolean` | FXAA Enabled (FXAAEnabled). |
| `gamma` | property | `number` | Gamma (Gamma). Range [1, 3]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### SpriteRenderer (component)

Draws a 2D sprite in the entity's XY plane, sorted by layer and order.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `sprite` | property | `Asset\|nil` | Sprite (Sprite). |
| `color` | property | `Color` | Tint multiplied with the sprite. |
| `flipX` | property | `boolean` | Mirrors the image about its pivot. |
| `flipY` | property | `boolean` | Mirrors the image about its pivot. |
| `drawMode` | property | `"Simple"\|"Sliced"` | Simple: the sprite's own size. Sliced: 9-sliced to Size. |
| `size` | property | `Vec2` | World size of a sliced sprite. |
| `sortingLayer` | property | `integer` | Lower layers draw first. Range [-32768, 32767]. |
| `orderInLayer` | property | `integer` | Within a layer, lower orders draw first. Range [-32768, 32767]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### LODGroup (component)

Shows one level of detail of an object at a time, chosen by its size on screen.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `levels` | property | `{ ScreenRelativeHeight: number, Renderers: (Entity\|nil)[] }[]` | The most detailed level first: each shows its renderers while the object's height on screen is at least its ScreenRelativeHeight. |
| `localReferencePoint` | property | `Vec3` | The object's centre in the entity's space (RecalculateBounds sets it). |
| `size` | property | `number` | The object's largest extent in the entity's space (RecalculateBounds sets it). Range [0.0001, 1000000]. |
| `forceLOD` | property | `integer` | -1: chosen by size on screen; else always this level (past the last: none). Range [-1, 8]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `GetCurrentLOD` | method | `LODGroup:GetCurrentLOD(): integer` | The level the main camera shows now (-1: none, the group is culled, an enclosing group hides it, or there is no main camera). |
| `RecalculateBounds` | method | `LODGroup:RecalculateBounds(): boolean` | Sets Size and LocalReferencePoint from the bounds of every level's meshes; false when no renderer has a mesh. |

### Rigidbody (component)

Simulates the entity as a dynamic or kinematic body.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `mass` | property | `number` | Kilograms. Range [0.0001, 1000000]. |
| `linearDamping` | property | `number` | Linear Damping (LinearDamping). Range [0, 100]. |
| `angularDamping` | property | `number` | Angular Damping (AngularDamping). Range [0, 100]. |
| `useGravity` | property | `boolean` | Use Gravity (UseGravity). |
| `isKinematic` | property | `boolean` | Moved by its transform, not by forces. |
| `interpolate` | property | `boolean` | Smooths rendering between physics steps. |
| `continuousCollision` | property | `boolean` | Prevents fast bodies from passing through thin colliders. |
| `freezePosition` | property | `boolean[]` | Locks movement along X, Y, Z. |
| `freezeRotation` | property | `boolean[]` | Locks rotation about X, Y, Z. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `AddForce` | method | `Rigidbody:AddForce(force: Vec3, mode: string)` | Adds a force (mode: Force, Acceleration, Impulse or VelocityChange; default Force). |
| `AddForceAtPosition` | method | `Rigidbody:AddForceAtPosition(force: Vec3, position: Vec3, mode: string)` | Adds a force at a world position, which also adds torque. |
| `AddTorque` | method | `Rigidbody:AddTorque(torque: Vec3, mode: string)` | Adds a torque (mode: Force, Acceleration, Impulse or VelocityChange; default Force). |
| `GetVelocity` | method | `Rigidbody:GetVelocity(): Vec3` | The linear velocity of the center of mass (m/s). |
| `SetVelocity` | method | `Rigidbody:SetVelocity(velocity: Vec3)` | Sets the linear velocity (dynamic bodies only). |
| `GetAngularVelocity` | method | `Rigidbody:GetAngularVelocity(): Vec3` | The angular velocity (rad/s). |
| `SetAngularVelocity` | method | `Rigidbody:SetAngularVelocity(velocity: Vec3)` | Sets the angular velocity (dynamic bodies only). |
| `MovePosition` | method | `Rigidbody:MovePosition(position: Vec3)` | Moves the body to a world position at the next physics step. |
| `MoveRotation` | method | `Rigidbody:MoveRotation(rotation: Quat)` | Rotates the body to a world rotation at the next physics step. |
| `Sleep` | method | `Rigidbody:Sleep()` | Puts the body to sleep until something wakes it. |
| `WakeUp` | method | `Rigidbody:WakeUp()` | Wakes the body up. |
| `IsSleeping` | method | `Rigidbody:IsSleeping(): boolean` | Whether the body is asleep. |

### BoxCollider (component)

A box-shaped collider.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `size` | property | `Vec3` | Size (Size). |
| `center` | property | `Vec3` | Offset from the entity's origin, in local space. |
| `isTrigger` | property | `boolean` | Reports overlaps instead of colliding. |
| `friction` | property | `number` | Friction (Friction). Range [0, 10]. |
| `restitution` | property | `number` | Bounciness. Range [0, 1]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### SphereCollider (component)

A sphere-shaped collider.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `radius` | property | `number` | Radius (Radius). Range [0.0001, 100000]. |
| `center` | property | `Vec3` | Offset from the entity's origin, in local space. |
| `isTrigger` | property | `boolean` | Reports overlaps instead of colliding. |
| `friction` | property | `number` | Friction (Friction). Range [0, 10]. |
| `restitution` | property | `number` | Bounciness. Range [0, 1]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### CapsuleCollider (component)

A capsule-shaped collider along local Y.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `radius` | property | `number` | Radius (Radius). Range [0.0001, 100000]. |
| `height` | property | `number` | Total height including the caps. Range [0.0001, 100000]. |
| `center` | property | `Vec3` | Offset from the entity's origin, in local space. |
| `isTrigger` | property | `boolean` | Reports overlaps instead of colliding. |
| `friction` | property | `number` | Friction (Friction). Range [0, 10]. |
| `restitution` | property | `number` | Bounciness. Range [0, 1]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### MeshCollider (component)

A collider built from a mesh.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `mesh` | property | `Asset\|nil` | Empty: use the Mesh Renderer's mesh. |
| `convex` | property | `boolean` | Required on dynamic bodies. |
| `isTrigger` | property | `boolean` | Is Trigger (IsTrigger). |
| `friction` | property | `number` | Friction (Friction). Range [0, 10]. |
| `restitution` | property | `number` | Restitution (Restitution). Range [0, 1]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### CharacterController (component)

A capsule character moved by scripts that slides along walls and climbs steps.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `height` | property | `number` | Height (Height). Range [0.01, 1000]. |
| `radius` | property | `number` | Radius (Radius). Range [0.001, 1000]. |
| `stepHeight` | property | `number` | Step Height (StepHeight). Range [0, 100]. |
| `slopeLimit` | property | `number` | Steepest walkable slope in degrees. Range [0, 90]. |
| `center` | property | `Vec3` | Center (Center). |
| `rideMovingGround` | property | `boolean` | Move carries the character along with the ground it stands on (lifts, moving platforms, turntables). Off: scripts do it. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `Move` | method | `CharacterController:Move(motion: Vec3, deltaTime: number): integer` | Moves the character now, sliding along walls and climbing steps, and along with moving ground (rideMovingGround); returns collision flags (Sides 1, Above 2, Below 4). |
| `IsGrounded` | method | `CharacterController:IsGrounded(): boolean` | Whether the last Move ended on walkable ground. |
| `GetVelocity` | method | `CharacterController:GetVelocity(): Vec3` | The velocity of the last Move (m/s), relative to the ground the character rides. |
| `GetGroundVelocity` | method | `CharacterController:GetGroundVelocity(): Vec3` | The velocity of the moving ground the last Move ended on (m/s), zero in the air. A jump keeps it when the script adds it to the moves until landing. |

### FixedJoint (component)

Glues this rigidbody to another one (or to the world).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `connectedBody` | property | `Entity\|nil` | An entity with a Rigidbody; empty = the world. |
| `anchor` | property | `Vec3` | Where the joint attaches, in this entity's local space. |
| `autoConfigureConnectedAnchor` | property | `boolean` | The connected body's anchor is where Anchor is when the joint starts. |
| `connectedAnchor` | property | `Vec3` | The connected body's anchor in its local space (world space for the world), when not configured automatically. |
| `breakForce` | property | `number` | Newtons that break the joint; 0 = unbreakable. Range [0, 1000000000]. |
| `breakTorque` | property | `number` | Newton metres that break the joint; 0 = unbreakable. Range [0, 1000000000]. |
| `enableCollision` | property | `boolean` | Whether the two bodies still collide with each other. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `IsConnected` | method | `FixedJoint:IsConnected(): boolean` | Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step). |
| `GetForce` | method | `FixedJoint:GetForce(): number` | The force (N) the joint applied in the last physics step: what BreakForce is compared with. |
| `GetTorque` | method | `FixedJoint:GetTorque(): number` | The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with. |

### HingeJoint (component)

Lets this rigidbody rotate about one axis only: doors, wheels, levers.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `connectedBody` | property | `Entity\|nil` | An entity with a Rigidbody; empty = the world. |
| `anchor` | property | `Vec3` | Where the joint attaches, in this entity's local space. |
| `autoConfigureConnectedAnchor` | property | `boolean` | The connected body's anchor is where Anchor is when the joint starts. |
| `connectedAnchor` | property | `Vec3` | The connected body's anchor in its local space (world space for the world), when not configured automatically. |
| `breakForce` | property | `number` | Newtons that break the joint; 0 = unbreakable. Range [0, 1000000000]. |
| `breakTorque` | property | `number` | Newton metres that break the joint; 0 = unbreakable. Range [0, 1000000000]. |
| `enableCollision` | property | `boolean` | Whether the two bodies still collide with each other. |
| `axis` | property | `Vec3` | The rotation axis in local space. |
| `useLimits` | property | `boolean` | Use Limits (UseLimits). |
| `minAngle` | property | `number` | Degrees from the start orientation. Range [-180, 0]. |
| `maxAngle` | property | `number` | Max Angle (MaxAngle). Range [0, 180]. |
| `useMotor` | property | `boolean` | Use Motor (UseMotor). |
| `motorTargetVelocity` | property | `number` | Degrees per second. Range [-1000000000, 1000000000]. |
| `motorMaxTorque` | property | `number` | Newton metres. Range [0, 1000000000]. |
| `useSpring` | property | `boolean` | Use Spring (UseSpring). |
| `springTargetAngle` | property | `number` | The angle the spring pulls towards (when the motor is off). Range [-180, 180]. |
| `springFrequency` | property | `number` | Hertz. Range [0, 1000]. |
| `springDamping` | property | `number` | 1 = critically damped. Range [0, 100]. |
| `frictionTorque` | property | `number` | Newton metres resisting rotation. Range [0, 1000000000]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `IsConnected` | method | `HingeJoint:IsConnected(): boolean` | Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step). |
| `GetForce` | method | `HingeJoint:GetForce(): number` | The force (N) the joint applied in the last physics step: what BreakForce is compared with. |
| `GetTorque` | method | `HingeJoint:GetTorque(): number` | The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with. |
| `GetAngle` | method | `HingeJoint:GetAngle(): number` | The current angle in degrees from the orientation the joint started in. |

### SliderJoint (component)

Lets this rigidbody move along one axis only: drawers, pistons, elevators.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `connectedBody` | property | `Entity\|nil` | An entity with a Rigidbody; empty = the world. |
| `anchor` | property | `Vec3` | Where the joint attaches, in this entity's local space. |
| `autoConfigureConnectedAnchor` | property | `boolean` | The connected body's anchor is where Anchor is when the joint starts. |
| `connectedAnchor` | property | `Vec3` | The connected body's anchor in its local space (world space for the world), when not configured automatically. |
| `breakForce` | property | `number` | Newtons that break the joint; 0 = unbreakable. Range [0, 1000000000]. |
| `breakTorque` | property | `number` | Newton metres that break the joint; 0 = unbreakable. Range [0, 1000000000]. |
| `enableCollision` | property | `boolean` | Whether the two bodies still collide with each other. |
| `axis` | property | `Vec3` | The movement axis in local space. |
| `useLimits` | property | `boolean` | Use Limits (UseLimits). |
| `minDistance` | property | `number` | Metres from the start position. Range [-1000000000, 0]. |
| `maxDistance` | property | `number` | Max Distance (MaxDistance). Range [0, 1000000000]. |
| `useMotor` | property | `boolean` | Use Motor (UseMotor). |
| `motorTargetVelocity` | property | `number` | Metres per second. Range [-1000000000, 1000000000]. |
| `motorMaxForce` | property | `number` | Newtons. Range [0, 1000000000]. |
| `frictionForce` | property | `number` | Newtons resisting movement. Range [0, 1000000000]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `IsConnected` | method | `SliderJoint:IsConnected(): boolean` | Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step). |
| `GetForce` | method | `SliderJoint:GetForce(): number` | The force (N) the joint applied in the last physics step: what BreakForce is compared with. |
| `GetTorque` | method | `SliderJoint:GetTorque(): number` | The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with. |
| `GetPosition` | method | `SliderJoint:GetPosition(): number` | The current position along the axis in metres from the start. |

### DistanceJoint (component)

Keeps the anchors of two bodies within a distance range: ropes, chains, rods, springs.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `connectedBody` | property | `Entity\|nil` | An entity with a Rigidbody; empty = the world. |
| `anchor` | property | `Vec3` | Where the joint attaches, in this entity's local space. |
| `autoConfigureConnectedAnchor` | property | `boolean` | The connected body's anchor is where Anchor is when the joint starts. |
| `connectedAnchor` | property | `Vec3` | The connected body's anchor in its local space (world space for the world), when not configured automatically. |
| `breakForce` | property | `number` | Newtons that break the joint; 0 = unbreakable. Range [0, 1000000000]. |
| `breakTorque` | property | `number` | Newton metres that break the joint; 0 = unbreakable. Range [0, 1000000000]. |
| `enableCollision` | property | `boolean` | Whether the two bodies still collide with each other. |
| `minDistance` | property | `number` | Metres; negative = the distance when the joint starts. Range [-1, 1000000000]. |
| `maxDistance` | property | `number` | Metres; negative = the distance when the joint starts. Range [-1, 1000000000]. |
| `springFrequency` | property | `number` | Hertz; 0 = rigid limits. Range [0, 1000]. |
| `springDamping` | property | `number` | Spring Damping (SpringDamping). Range [0, 100]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `IsConnected` | method | `DistanceJoint:IsConnected(): boolean` | Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step). |
| `GetForce` | method | `DistanceJoint:GetForce(): number` | The force (N) the joint applied in the last physics step: what BreakForce is compared with. |
| `GetTorque` | method | `DistanceJoint:GetTorque(): number` | The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with. |
| `GetDistance` | method | `DistanceJoint:GetDistance(): number` | The current distance between the anchors in metres. |

### PointJoint (component)

A ball and socket: the anchors stay together, any rotation.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `connectedBody` | property | `Entity\|nil` | An entity with a Rigidbody; empty = the world. |
| `anchor` | property | `Vec3` | Where the joint attaches, in this entity's local space. |
| `autoConfigureConnectedAnchor` | property | `boolean` | The connected body's anchor is where Anchor is when the joint starts. |
| `connectedAnchor` | property | `Vec3` | The connected body's anchor in its local space (world space for the world), when not configured automatically. |
| `breakForce` | property | `number` | Newtons that break the joint; 0 = unbreakable. Range [0, 1000000000]. |
| `breakTorque` | property | `number` | Newton metres that break the joint; 0 = unbreakable. Range [0, 1000000000]. |
| `enableCollision` | property | `boolean` | Whether the two bodies still collide with each other. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `IsConnected` | method | `PointJoint:IsConnected(): boolean` | Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step). |
| `GetForce` | method | `PointJoint:GetForce(): number` | The force (N) the joint applied in the last physics step: what BreakForce is compared with. |
| `GetTorque` | method | `PointJoint:GetTorque(): number` | The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with. |

### SwingTwistJoint (component)

Limits rotation to a cone and a twist range: shoulders, hips and other ragdoll joints.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `connectedBody` | property | `Entity\|nil` | An entity with a Rigidbody; empty = the world. |
| `anchor` | property | `Vec3` | Where the joint attaches, in this entity's local space. |
| `autoConfigureConnectedAnchor` | property | `boolean` | The connected body's anchor is where Anchor is when the joint starts. |
| `connectedAnchor` | property | `Vec3` | The connected body's anchor in its local space (world space for the world), when not configured automatically. |
| `breakForce` | property | `number` | Newtons that break the joint; 0 = unbreakable. Range [0, 1000000000]. |
| `breakTorque` | property | `number` | Newton metres that break the joint; 0 = unbreakable. Range [0, 1000000000]. |
| `enableCollision` | property | `boolean` | Whether the two bodies still collide with each other. |
| `twistAxis` | property | `Vec3` | The limb's axis in local space. |
| `swingAxis` | property | `Vec3` | A local axis perpendicular to TwistAxis: the plane cone's axis. |
| `normalConeAngle` | property | `number` | Half angle of the swing towards the normal (TwistAxis x SwingAxis), degrees. Range [0, 180]. |
| `planeConeAngle` | property | `number` | Half angle of the swing in the plane, degrees. Range [0, 180]. |
| `twistMinAngle` | property | `number` | Degrees about TwistAxis. Range [-180, 180]. |
| `twistMaxAngle` | property | `number` | Twist Max Angle (TwistMaxAngle). Range [-180, 180]. |
| `frictionTorque` | property | `number` | Newton metres resisting rotation. Range [0, 1000000000]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `IsConnected` | method | `SwingTwistJoint:IsConnected(): boolean` | Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step). |
| `GetForce` | method | `SwingTwistJoint:GetForce(): number` | The force (N) the joint applied in the last physics step: what BreakForce is compared with. |
| `GetTorque` | method | `SwingTwistJoint:GetTorque(): number` | The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with. |

### NavMeshSurface (component)

Bakes where agents can walk from the scene's static geometry (navigation.bake, or Bake in the Inspector).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `navMeshData` | property | `Asset\|nil` | The baked navmesh (a .navmesh next to the scene). |
| `useGeometry` | property | `"PhysicsColliders"\|"RenderMeshes"` | Static colliders (triggers excluded) or static MeshRenderers. |
| `collectChildrenOnly` | property | `boolean` | Only this entity and its children, instead of the whole scene. |
| `includeLayers` | property | `integer` | Bit mask of the layers to bake (-1 = all). |
| `agentRadius` | property | `number` | Walkable area keeps this distance from walls. Range [0, 50]. |
| `agentHeight` | property | `number` | Headroom agents need. Range [0.01, 100]. |
| `maxSlope` | property | `number` | Steepest walkable slope, degrees. Range [0, 89]. |
| `stepHeight` | property | `number` | Highest step agents climb. Range [0, 50]. |
| `voxelSize` | property | `number` | 0 = AgentRadius / 3; smaller follows walls closely and bakes slower. Range [0, 10]. |
| `minRegionArea` | property | `number` | Islands smaller than this (square metres) are dropped. Range [0, 10000]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### NavMeshAgent (component)

Walks its entity along paths on the scene's navmesh, steering around other agents.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `speed` | property | `number` | Maximum speed, metres per second. Range [0, 1000000]. |
| `acceleration` | property | `number` | Metres per second squared. Range [0, 1000000]. |
| `angularSpeed` | property | `number` | Degrees per second the entity turns towards its movement. Range [0, 1000000]. |
| `stoppingDistance` | property | `number` | Stops this far from the destination. Range [0, 1000000]. |
| `radius` | property | `number` | For avoiding other agents. Range [0.05, 50]. |
| `height` | property | `number` | Height (Height). Range [0.1, 100]. |
| `obstacleAvoidance` | property | `boolean` | Steer around other agents. |
| `avoidanceQuality` | property | `integer` | 0 (cheapest) to 3 (best). Range [0, 3]. |
| `baseOffset` | property | `number` | The entity's height above the navmesh. Range [-1000000, 1000000]. |
| `updatePosition` | property | `boolean` | Off: the agent plans and steers, scripts move the entity (a CharacterController with the agent's velocity). |
| `updateRotation` | property | `boolean` | Turn the entity towards its movement. |
| `isStopped` | property | `boolean` | Pauses the agent without dropping its path. |
| `hasPath` | property (read-only) | `boolean` | A destination was set and not reached yet. |
| `remainingDistance` | property (read-only) | `number` | Along the path to the destination (infinite without one). |
| `velocity` | property (read-only) | `Vec3` | Metres per second. |
| `destination` | property (read-only) | `Vec3` | The navmesh point the agent walks to. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `SetDestination` | method | `NavMeshAgent:SetDestination(destination: Vec3): boolean` | Walks to the navmesh point nearest the destination; false when it is off the navmesh. |
| `Stop` | method | `NavMeshAgent:Stop()` | Drops the path and halts (set isStopped to pause and keep it). |
| `Warp` | method | `NavMeshAgent:Warp(position: Vec3): boolean` | Moves the agent to the navmesh point nearest the position without walking; false when it is off the navmesh. |

### AudioSource (component)

Plays an audio clip, in 3D or 2D.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `clip` | property | `Asset\|nil` | Clip (Clip). |
| `volume` | property | `number` | Volume (Volume). Range [0, 1]. |
| `pitch` | property | `number` | Playback speed; 2 is an octave higher. Range [0.01, 3]. |
| `loop` | property | `boolean` | Loop (Loop). |
| `playOnAwake` | property | `boolean` | Plays when the scene starts or the entity becomes active. |
| `spatial` | property | `boolean` | 3D positional audio; off plays at the listener. |
| `minDistance` | property | `number` | Full volume within this distance. Range [0.01, 100000]. |
| `maxDistance` | property | `number` | Logarithmic: no further attenuation beyond it; Linear: silent at it. Range [0.02, 100000]. |
| `rolloff` | property | `"Logarithmic"\|"Linear"` | Rolloff (Rolloff). |
| `dopplerLevel` | property | `number` | Pitch shift from relative motion; 0 disables it. Range [0, 5]. |
| `outputBus` | property | `string` | The mixer bus it plays on (Project Settings > Audio): Music, Effects, Voice, UI, ...; empty = Master. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `Play` | method | `AudioSource:Play()` | Plays the clip from the start (resumes a paused source). |
| `Pause` | method | `AudioSource:Pause()` | Pauses the clip and the source's one-shots. |
| `UnPause` | method | `AudioSource:UnPause()` | Resumes a paused source. |
| `Stop` | method | `AudioSource:Stop()` | Stops and rewinds the clip and ends the source's one-shots. |
| `IsPlaying` | method | `AudioSource:IsPlaying(): boolean` | Whether the clip is playing (paused or finished: false). |
| `PlayOneShot` | method | `AudioSource:PlayOneShot(Clip: Asset\|nil, VolumeScale: number)` | Plays a clip once on top of the source, scaled by VolumeScale (default 1). |
| `GetTime` | method | `AudioSource:GetTime(): number` | The playback position in seconds. |
| `SetTime` | method | `AudioSource:SetTime(Seconds: number)` | Moves the playback position (seconds, clamped to the clip). |

### AudioListener (component)

The position the scene is heard from.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `volume` | property | `number` | Volume (Volume). Range [0, 10]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### Animator (component)

Plays an animator controller (states, parameters and crossfades) on the entity's bones.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `controller` | property | `Asset\|nil` | Controller (Controller). |
| `speed` | property | `number` | Multiplies the speed of every state. Range [0, 100]. |
| `rootMotion` | property | `"Off"\|"Apply"\|"Manual"` | Off: the root bone keeps its motion. Apply: the motion moves the entity (or its CharacterController). Manual: scripts read it with GetDeltaPosition/GetDeltaRotation. |
| `updateMode` | property | `"Normal"\|"UnscaledTime"` | UnscaledTime keeps animating while the time scale is 0. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `Play` | method | `Animator:Play(State: string, NormalizedTime: number)` | Switches to a state at once, at NormalizedTime (default 0). |
| `CrossFade` | method | `Animator:CrossFade(State: string, Duration: number, NormalizedTime: number)` | Blends to a state over Duration seconds, starting it at NormalizedTime (default 0). |
| `SetFloat` | method | `Animator:SetFloat(Name: string, Value: number)` | Sets a Float parameter. |
| `GetFloat` | method | `Animator:GetFloat(Name: string): number` | The value of a Float parameter. |
| `SetInteger` | method | `Animator:SetInteger(Name: string, Value: integer)` | Sets an Int parameter. |
| `GetInteger` | method | `Animator:GetInteger(Name: string): integer` | The value of an Int parameter. |
| `SetBool` | method | `Animator:SetBool(Name: string, Value: boolean)` | Sets a Bool parameter. |
| `GetBool` | method | `Animator:GetBool(Name: string): boolean` | The value of a Bool parameter. |
| `SetTrigger` | method | `Animator:SetTrigger(Name: string)` | Sets a Trigger parameter; the next transition that tests it consumes it. |
| `ResetTrigger` | method | `Animator:ResetTrigger(Name: string)` | Clears a Trigger parameter that no transition consumed. |
| `GetCurrentState` | method | `Animator:GetCurrentState(): string` | The name of the current state (a crossfade's source). |
| `GetNextState` | method | `Animator:GetNextState(): string` | The name of a running crossfade's destination, or "". |
| `IsInTransition` | method | `Animator:IsInTransition(): boolean` | Whether a crossfade is running. |
| `GetNormalizedTime` | method | `Animator:GetNormalizedTime(): number` | The current state's time in clip lengths (1.5 = halfway through the second loop). |
| `HasState` | method | `Animator:HasState(State: string): boolean` | Whether the controller has a state of that name. |
| `GetBone` | method | `Animator:GetBone(Name: string): Entity\|nil` | The first entity named Name below the Animator (a bone), or nil. |
| `Attach` | method | `Animator:Attach(Entity: Entity\|nil, Bone: string)` | Parents Entity to the bone named Bone, keeping its local transform as the offset (a sword in a hand). |
| `GetDeltaPosition` | method | `Animator:GetDeltaPosition(): Vec3` | The root motion of the last update in world space (zero with RootMotion Off). |
| `GetDeltaRotation` | method | `Animator:GetDeltaRotation(): Quat` | The root rotation of the last update about the entity's up axis (identity with RootMotion Off). |

### ParticleSystem (component)

Emits, simulates and draws particles (fire, smoke, sparks, magic).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `duration` | property | `number` | Seconds of one cycle. Range [0.05000000074505806, 100000]. |
| `looping` | property | `boolean` | Restart the cycle at its end. |
| `prewarm` | property | `boolean` | A looping system starts as if one cycle had already run. |
| `startDelay` | property | `Vec2` | Seconds before emission starts after Play. Range [0, 100000]. |
| `startLifetime` | property | `Vec2` | Seconds a particle lives. Range [0, 100000]. |
| `startSpeed` | property | `Vec2` | Units per second along the shape's direction. Range [-100000, 100000]. |
| `startSize` | property | `Vec2` | Width of a particle in world units. Range [0, 100000]. |
| `startRotation` | property | `Vec2` | Degrees about the view axis. Range [-100000, 100000]. |
| `startColor` | property | `Color` | Tint at birth. |
| `randomStartColor` | property | `boolean` | Each particle starts with a random mix of Start Color and Start Color 2. |
| `startColor2` | property | `Color` | The second colour of Random Start Color. |
| `gravityModifier` | property | `number` | Multiplies the scene's gravity. Range [-100, 100]. |
| `simulationSpace` | property | `"Local"\|"World"` | Local: particles move with the entity. World: they stay where they were emitted. |
| `simulationSpeed` | property | `number` | Multiplies the time step. Range [0, 100]. |
| `updateMode` | property | `"Normal"\|"UnscaledTime"` | UnscaledTime keeps simulating while the time scale is 0. |
| `playOnAwake` | property | `boolean` | Start when the scene starts or the entity appears. |
| `maxParticles` | property | `integer` | Live particles at most; emission beyond it is dropped. Range [1, 1000000]. |
| `seed` | property | `integer` | Random seed; 0 derives one from the entity's ID. The same seed, calls and frame times replay the same particles. |
| `stopAction` | property | `"None"\|"Disable"\|"Destroy"` | What happens to the entity once the system stopped and its last particle died (play mode). |
| `particleCount` | property (read-only) | `integer` | Live particles. |
| `rateOverTime` | property | `number` | Particles per second. Range [0, 1000000]. |
| `rateOverDistance` | property | `number` | Particles per unit the entity moves. Range [0, 1000000]. |
| `bursts` | property | `{ Time: number, Count: integer, Cycles: integer, Interval: number, Probability: number }[]` | Count particles at Time seconds into the cycle, then every Interval seconds, Cycles times in total (0 = until the cycle ends), each with Probability. |
| `shape` | property | `"Point"\|"Sphere"\|"Hemisphere"\|"Cone"\|"Box"\|"Circle"` | Where particles are born; the axis is the entity's +Y. |
| `shapeEmitFrom` | property | `"Volume"\|"Surface"` | Surface: the sphere's skin, the box's faces, the rim of a cone's base or circle. |
| `shapeRadius` | property | `number` | Radius (ShapeRadius). Range [0, 100000]. |
| `shapeAngle` | property | `number` | Cone half angle in degrees. Range [0, 90]. |
| `shapeArc` | property | `number` | Degrees around the axis that emit. Range [0, 360]. |
| `shapeBoxSize` | property | `Vec3` | Box Size (ShapeBoxSize). Range [0, 100000]. |
| `shapeRandomizeDirection` | property | `number` | 0: the shape's direction; 1: a random direction. Range [0, 1]. |
| `velocityOverLifetimeEnabled` | property | `boolean` | Turns the Velocity over Lifetime module on. |
| `velocityOverLifetimeLinear` | property | `Vec3` | Units per second added to every particle's motion. Range [-100000, 100000]. |
| `velocityOverLifetimeSpace` | property | `"Local"\|"World"` | The space of Linear. |
| `velocityOverLifetimeDrag` | property | `number` | Velocity loses this fraction per second (exponentially). Range [0, 1000]. |
| `colorOverLifetimeEnabled` | property | `boolean` | Turns the Color over Lifetime module on. |
| `colorOverLifetime` | property | `{ Time: number, Color: Color }[]` | Multiplies the start colour over a particle's life. |
| `sizeOverLifetimeEnabled` | property | `boolean` | Turns the Size over Lifetime module on. |
| `sizeOverLifetime` | property | `{ Time: number, Value: number }[]` | Multiplies the start size over a particle's life. |
| `rotationOverLifetimeEnabled` | property | `boolean` | Turns the Rotation over Lifetime module on. |
| `rotationOverLifetime` | property | `Vec2` | Degrees per second. Range [-100000, 100000]. |
| `noiseEnabled` | property | `boolean` | Turns the Noise module on. |
| `noiseStrength` | property | `number` | Units per second of turbulent motion. Range [0, 10000]. |
| `noiseFrequency` | property | `number` | Features per unit. Range [0.0001, 1000]. |
| `noiseScrollSpeed` | property | `number` | How fast the noise changes over time. Range [-1000, 1000]. |
| `textureSheetEnabled` | property | `boolean` | Turns the Texture Sheet Animation module on. |
| `textureSheetStartFrame` | property | `integer` | The first frame (a sprite of the texture's grid). Range [0, 65535]. |
| `textureSheetFrameCount` | property | `integer` | Frames used; 0 = every frame from the start frame. Range [0, 65535]. |
| `textureSheetTimeMode` | property | `"Lifetime"\|"FPS"` | Time Mode (TextureSheetTimeMode). |
| `textureSheetCycles` | property | `number` | Plays of the animation over a particle's life (Lifetime mode). Range [0.0001, 10000]. |
| `textureSheetFPS` | property | `number` | Frames per second (FPS mode). Range [0, 1000]. |
| `textureSheetRandomStartFrame` | property | `boolean` | Random Start Frame (TextureSheetRandomStartFrame). |
| `renderMode` | property | `"Billboard"\|"StretchedBillboard"\|"HorizontalBillboard"\|"VerticalBillboard"` | Billboards face the camera; stretched ones follow the velocity; horizontal ones lie flat; vertical ones stay upright. |
| `texture` | property | `Asset\|nil` | The particle image (none: plain squares); grid sprites are the texture sheet's frames. |
| `blendMode` | property | `"Alpha"\|"Additive"` | Blend Mode (BlendMode). |
| `intensity` | property | `number` | Multiplies the colour (above 1: HDR glow for bloom). Range [0, 1000]. |
| `sortMode` | property | `"ByDistance"\|"OldestInFront"\|"YoungestInFront"` | Draw order of alpha-blended particles (additive ones need none). |
| `lengthScale` | property | `number` | Stretched billboards: length = size x Length Scale + speed x Speed Scale. Range [0, 1000]. |
| `speedScale` | property | `number` | Stretched billboards: seconds of motion added to the length. Range [0, 1000]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `Play` | method | `ParticleSystem:Play()` | Starts the system (from the beginning when stopped) or resumes it when paused. |
| `Pause` | method | `ParticleSystem:Pause()` | Freezes the system and its particles until Play. |
| `Stop` | method | `ParticleSystem:Stop(Clear: boolean)` | Stops emitting; live particles finish their lives unless Clear is true. |
| `Restart` | method | `ParticleSystem:Restart()` | Stops, clears, restarts the random stream from the seed and plays: the same seed replays the same effect. |
| `Clear` | method | `ParticleSystem:Clear()` | Removes every live particle. |
| `Emit` | method | `ParticleSystem:Emit(Count: integer): integer` | Emits Count particles now from the shape (0 to MaxParticles), whatever the playback state; returns how many were added (fewer when the system is full). |
| `Simulate` | method | `ParticleSystem:Simulate(Seconds: number)` | Fast-forwards the system by Seconds (also while paused, after a pending prewarm). Only the last two lifetimes are simulated, in 1/30 s steps, coarser for very large MaxParticles; a finish on the way runs the stop action at the next frame. |
| `IsPlaying` | method | `ParticleSystem:IsPlaying(): boolean` | Whether the system plays (a finished non-looping cycle plays until its last particle is gone). |
| `IsPaused` | method | `ParticleSystem:IsPaused(): boolean` | Whether the system is paused. |
| `IsEmitting` | method | `ParticleSystem:IsEmitting(): boolean` | Whether the system emits now (playing, not paused, in its cycle). |
| `IsAlive` | method | `ParticleSystem:IsAlive(): boolean` | Whether the system plays or still has particles. |

### Script (component)

Lua behaviours attached to the entity.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `scripts` | property (read-only) | `any[]` | Scripts (Scripts). Read-only from scripts: use Entity:AddScript and behaviour:SetEnabled. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### Canvas (component)

The root of a screen-space UI, laid out at the screen's size and scaled from a reference resolution.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `sortOrder` | property | `integer` | Higher canvases draw on top and get the pointer first. Range [-32768, 32767]. |
| `scaleMode` | property | `"ConstantPixelSize"\|"ScaleWithScreenSize"` | ScaleWithScreenSize keeps the layout's proportions at every resolution. |
| `referenceResolution` | property | `Vec2` | The screen size the layout was designed for, in pixels. |
| `screenMatchMode` | property | `"MatchWidthOrHeight"\|"Expand"\|"Shrink"` | Expand keeps the whole reference resolution visible; Shrink fills the screen with it. |
| `matchWidthOrHeight` | property | `number` | 0 follows the screen's width, 1 its height. Range [0, 1]. |
| `scaleFactor` | property | `number` | ConstantPixelSize: screen pixels per canvas unit. Range [0.001, 1000]. |
| `firstSelected` | property | `Entity\|nil` | Focused when keyboard or gamepad navigation starts with nothing focused (empty: the first selectable). |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `GetScaleFactor` | method | `Canvas:GetScaleFactor(): number` | Screen pixels per canvas unit at the current screen size, or nil for a nested or inactive canvas. |
| `GetSize` | method | `Canvas:GetSize(): Vec2` | The canvas's size in canvas units at the current screen size, or nil for a nested or inactive canvas. |

### RectTransform (component)

Places a UI element in its parent's rect with anchors, a pivot, a position and a size.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `anchorMin` | property | `Vec2` | Fraction of the parent's rect for the top-left anchor: (0, 0) top-left, (1, 1) bottom-right. |
| `anchorMax` | property | `Vec2` | Fraction of the parent's rect for the bottom-right anchor; different from Anchor Min, the element stretches. |
| `pivot` | property | `Vec2` | The point of the element that is placed, rotated and scaled: (0, 0) top-left, (1, 1) bottom-right. |
| `anchoredPosition` | property | `Vec2` | The pivot's offset from the anchors in canvas units, +x right, +y down. |
| `sizeDelta` | property | `Vec2` | The size minus the anchors' size: the size itself when the anchors meet. |
| `rotation` | property | `number` | Degrees, clockwise, about the pivot. |
| `scale` | property | `Vec2` | About the pivot; the layout ignores it. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `GetScreenRect` | method | `RectTransform:GetScreenRect(): Vec4` | The element's screen rectangle (x, y, width, height in pixels from the top-left; the bounding box when rotated), or nil when it is not part of an active canvas. |
| `ContainsScreenPoint` | method | `RectTransform:ContainsScreenPoint(point: Vec2): boolean` | Whether a screen point (pixels, like Input.mousePosition) lies inside the element's rect and its masks. |

### Image (component)

Draws a sprite, a texture or a solid colour in the element's rect.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `sprite` | property | `Asset\|nil` | Empty: the texture, else a solid rectangle. |
| `texture` | property | `Asset\|nil` | A whole texture, when there is no sprite. |
| `color` | property | `Color` | Color (Color). |
| `type` | property | `"Simple"\|"Sliced"\|"Filled"` | Sliced keeps the sprite's border at its size; Filled shows a part of the image. |
| `preserveAspect` | property | `boolean` | Simple and Filled: keep the image's proportions inside the rect. |
| `fillCenter` | property | `boolean` | Sliced: draw the middle part. |
| `fillMethod` | property | `"Horizontal"\|"Vertical"\|"Radial360"` | Fill Method (FillMethod). |
| `fillOrigin` | property | `"Left"\|"Right"\|"Top"\|"Bottom"` | Horizontal: Left or Right. Vertical: Top or Bottom. Radial: the edge the fill starts from. |
| `fillAmount` | property | `number` | Fill Amount (FillAmount). Range [0, 1]. |
| `fillClockwise` | property | `boolean` | Radial: the fill turns clockwise. |
| `raycastTarget` | property | `boolean` | Receives the pointer and blocks it from what is below. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### RectMask (component)

Clips the element's children to its rect.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `padding` | property | `Vec4` | Inset of the clip rect: left, top, right, bottom. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### Button (component)

Sends Click when pressed and released over it, or submitted while focused.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `interactable` | property | `boolean` | Accepts the pointer, the focus and submits; otherwise drawn in Disabled Color. |
| `targetGraphic` | property | `Entity\|nil` | The Image or text tinted by the state colours. Empty: this element's own. |
| `normalColor` | property | `Color` | Normal Color (NormalColor). |
| `highlightedColor` | property | `Color` | While the pointer is over it. |
| `pressedColor` | property | `Color` | Pressed Color (PressedColor). |
| `selectedColor` | property | `Color` | While it has the keyboard and gamepad focus. |
| `disabledColor` | property | `Color` | While not interactable. |
| `fadeDuration` | property | `number` | Seconds of a colour change (unscaled time). Range [0, 10]. |
| `navigation` | property | `"Automatic"\|"Horizontal"\|"Vertical"\|"Explicit"\|"None"` | How the arrow keys and the gamepad leave this element: to the nearest selectable, along one axis, to the Select On entities, or not at all. |
| `selectOnUp` | property | `Entity\|nil` | Explicit navigation. |
| `selectOnDown` | property | `Entity\|nil` | Explicit navigation. |
| `selectOnLeft` | property | `Entity\|nil` | Explicit navigation. |
| `selectOnRight` | property | `Entity\|nil` | Explicit navigation. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### Toggle (component)

An on/off switch: a click or submit flips IsOn and sends ValueChanged.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `interactable` | property | `boolean` | Accepts the pointer, the focus and submits; otherwise drawn in Disabled Color. |
| `targetGraphic` | property | `Entity\|nil` | The Image or text tinted by the state colours. Empty: this element's own. |
| `normalColor` | property | `Color` | Normal Color (NormalColor). |
| `highlightedColor` | property | `Color` | While the pointer is over it. |
| `pressedColor` | property | `Color` | Pressed Color (PressedColor). |
| `selectedColor` | property | `Color` | While it has the keyboard and gamepad focus. |
| `disabledColor` | property | `Color` | While not interactable. |
| `fadeDuration` | property | `number` | Seconds of a colour change (unscaled time). Range [0, 10]. |
| `navigation` | property | `"Automatic"\|"Horizontal"\|"Vertical"\|"Explicit"\|"None"` | How the arrow keys and the gamepad leave this element: to the nearest selectable, along one axis, to the Select On entities, or not at all. |
| `selectOnUp` | property | `Entity\|nil` | Explicit navigation. |
| `selectOnDown` | property | `Entity\|nil` | Explicit navigation. |
| `selectOnLeft` | property | `Entity\|nil` | Explicit navigation. |
| `selectOnRight` | property | `Entity\|nil` | Explicit navigation. |
| `isOn` | property | `boolean` | Is On (IsOn). |
| `graphic` | property | `Entity\|nil` | Shown while on (the checkmark). |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `SetIsOnWithoutNotify` | method | `Toggle:SetIsOnWithoutNotify(isOn: boolean)` | Turns the toggle on or off without sending ValueChanged. |

### Slider (component)

A value between two limits, set by dragging, clicking or the arrow keys; sends ValueChanged.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `interactable` | property | `boolean` | Accepts the pointer, the focus and submits; otherwise drawn in Disabled Color. |
| `targetGraphic` | property | `Entity\|nil` | The Image or text tinted by the state colours. Empty: this element's own. |
| `normalColor` | property | `Color` | Normal Color (NormalColor). |
| `highlightedColor` | property | `Color` | While the pointer is over it. |
| `pressedColor` | property | `Color` | Pressed Color (PressedColor). |
| `selectedColor` | property | `Color` | While it has the keyboard and gamepad focus. |
| `disabledColor` | property | `Color` | While not interactable. |
| `fadeDuration` | property | `number` | Seconds of a colour change (unscaled time). Range [0, 10]. |
| `navigation` | property | `"Automatic"\|"Horizontal"\|"Vertical"\|"Explicit"\|"None"` | How the arrow keys and the gamepad leave this element: to the nearest selectable, along one axis, to the Select On entities, or not at all. |
| `selectOnUp` | property | `Entity\|nil` | Explicit navigation. |
| `selectOnDown` | property | `Entity\|nil` | Explicit navigation. |
| `selectOnLeft` | property | `Entity\|nil` | Explicit navigation. |
| `selectOnRight` | property | `Entity\|nil` | Explicit navigation. |
| `value` | property | `number` | Value (Value). |
| `minValue` | property | `number` | Min Value (MinValue). |
| `maxValue` | property | `number` | Max Value (MaxValue). |
| `wholeNumbers` | property | `boolean` | The value is rounded to integers. |
| `direction` | property | `"LeftToRight"\|"RightToLeft"\|"BottomToTop"\|"TopToBottom"` | Direction (Direction). |
| `fillRect` | property | `Entity\|nil` | Its anchors stretch from the start edge to the value. |
| `handleRect` | property | `Entity\|nil` | Its anchors sit at the value. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `SetValueWithoutNotify` | method | `Slider:SetValueWithoutNotify(value: number)` | Sets the value (clamped) without sending ValueChanged. |

### ScrollRect (component)

Scrolls its Content inside its Viewport by dragging and the mouse wheel.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `content` | property | `Entity\|nil` | The element that moves: a child of the viewport. |
| `viewport` | property | `Entity\|nil` | The visible area (with a Rect Mask). Empty: this element. |
| `horizontal` | property | `boolean` | Horizontal (Horizontal). |
| `vertical` | property | `boolean` | Vertical (Vertical). |
| `inertia` | property | `boolean` | The content keeps moving after a drag, slowing down. |
| `decelerationRate` | property | `number` | Share of the speed kept per second. Range [0, 1]. |
| `scrollSensitivity` | property | `number` | Wheel notches times 40 canvas units. Range [-100, 100]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `GetNormalizedPosition` | method | `ScrollRect:GetNormalizedPosition(): Vec2` | Where the content is scrolled to: (0, 0) at the left and top, (1, 1) at the right and bottom. |
| `SetNormalizedPosition` | method | `ScrollRect:SetNormalizedPosition(position: Vec2)` | Scrolls the content to a normalized position (0 to 1 per axis; clamped). |

### HorizontalLayoutGroup (component)

Places its children in a row.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `padding` | property | `Vec4` | Space kept free inside the rect: left, top, right, bottom. |
| `spacing` | property | `number` | Space between children. |
| `childAlignment` | property | `"UpperLeft"\|"UpperCenter"\|"UpperRight"\|"MiddleLeft"\|"MiddleCenter"\|"MiddleRight"\|"LowerLeft"\|"LowerCenter"\|"LowerRight"` | Where the children sit when they do not fill the rect. |
| `controlChildWidth` | property | `boolean` | The group sets the children's widths (from their Layout Element sizes). |
| `controlChildHeight` | property | `boolean` | The group sets the children's heights (from their Layout Element sizes). |
| `childForceExpandWidth` | property | `boolean` | Free width is shared out among the children. |
| `childForceExpandHeight` | property | `boolean` | Free height is shared out among the children. |
| `reverseArrangement` | property | `boolean` | The last child comes first. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### VerticalLayoutGroup (component)

Places its children in a column.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `padding` | property | `Vec4` | Space kept free inside the rect: left, top, right, bottom. |
| `spacing` | property | `number` | Space between children. |
| `childAlignment` | property | `"UpperLeft"\|"UpperCenter"\|"UpperRight"\|"MiddleLeft"\|"MiddleCenter"\|"MiddleRight"\|"LowerLeft"\|"LowerCenter"\|"LowerRight"` | Where the children sit when they do not fill the rect. |
| `controlChildWidth` | property | `boolean` | The group sets the children's widths (from their Layout Element sizes). |
| `controlChildHeight` | property | `boolean` | The group sets the children's heights (from their Layout Element sizes). |
| `childForceExpandWidth` | property | `boolean` | Free width is shared out among the children. |
| `childForceExpandHeight` | property | `boolean` | Free height is shared out among the children. |
| `reverseArrangement` | property | `boolean` | The last child comes first. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### GridLayoutGroup (component)

Places its children in a grid of equal cells.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `padding` | property | `Vec4` | Space kept free inside the rect: left, top, right, bottom. |
| `cellSize` | property | `Vec2` | Cell Size (CellSize). |
| `spacing` | property | `Vec2` | Spacing (Spacing). |
| `startCorner` | property | `"UpperLeft"\|"UpperRight"\|"LowerLeft"\|"LowerRight"` | Start Corner (StartCorner). |
| `startAxis` | property | `"Horizontal"\|"Vertical"` | Fill rows (Horizontal) or columns (Vertical) first. |
| `childAlignment` | property | `"UpperLeft"\|"UpperCenter"\|"UpperRight"\|"MiddleLeft"\|"MiddleCenter"\|"MiddleRight"\|"LowerLeft"\|"LowerCenter"\|"LowerRight"` | Child Alignment (ChildAlignment). |
| `constraint` | property | `"Flexible"\|"FixedColumnCount"\|"FixedRowCount"` | Flexible: as many columns as fit. |
| `constraintCount` | property | `integer` | Constraint Count (ConstraintCount). Range [1, 10000]. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### LayoutElement (component)

Overrides the sizes a layout group gives this element.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `ignoreLayout` | property | `boolean` | The layout group leaves this element where its Rect Transform puts it. |
| `minSize` | property | `Vec2` | Negative: unset (0). |
| `preferredSize` | property | `Vec2` | Negative: unset (the element's own size). |
| `flexibleSize` | property | `Vec2` | Share of the free space; negative: unset (0). |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### TextRenderer (component)

Draws text on screen, in the world or, with a Rect Transform, inside a UI element.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `text` | property | `string` | Text (Text). |
| `font` | property | `Asset\|nil` | Empty: the built-in Inter font. |
| `fontSize` | property | `number` | Pixels (screen text), canvas units (UI text) or 100 per world unit (world text). Range [1, 1000]. |
| `color` | property | `Color` | Color (Color). |
| `space` | property | `"Screen"\|"World"` | Ignored by UI text (an entity with a Rect Transform). |
| `anchor` | property | `"TopLeft"\|"TopCenter"\|"TopRight"\|"MiddleLeft"\|"Center"\|"MiddleRight"\|"BottomLeft"\|"BottomCenter"\|"BottomRight"` | Screen space: the point of the screen and of the text block that meet (BottomRight puts the block's bottom-right corner on the screen's, before Offset). World space: the block's pivot at the entity. Ignored by UI text. |
| `offset` | property | `Vec2` | Screen pixels added after anchoring, whatever the anchor: +x right, +y down (from BottomRight, (-20, -20) moves the text 20 px inward). Screen space only. |
| `alignment` | property | `"Left"\|"Center"\|"Right"` | Aligns each line inside the text block (UI text: inside the rect); it never moves a screen text's block (Anchor does). |
| `verticalAlignment` | property | `"Top"\|"Middle"\|"Bottom"` | UI text: where the lines sit in the rect. |
| `wrap` | property | `boolean` | UI text: break lines at the rect's width. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### NetworkIdentity (component)

Makes the entity networked: the server spawns it on clients (or binds it when the scene holds it) and decides who owns it.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `networkId` | property (read-only) | `integer` | Set while a session runs; 0 = not networked. |
| `owner` | property (read-only) | `integer` | The peer that speaks for it; 0 = the server. |
| `destroyWithOwner` | property | `boolean` | The server destroys it when its owner disconnects (else the server takes it over). |
| `replicateActive` | property | `boolean` | Snapshots carry its active state. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |
| `IsOwner` | method | `NetworkIdentity:IsOwner(): boolean` | Whether this side owns the networked entity (its owner is the local peer; a server owns what no client does). |
| `SendToServer` | method | `NetworkIdentity:SendToServer(Name: string, Data: any, Reliable: boolean)` | Clients: sends a message to this entity's scripts on the server (OnNetworkEntityMessage). Only the owner may; Reliable defaults to true. |
| `SendToClients` | method | `NetworkIdentity:SendToClients(Name: string, Data: any, Reliable: boolean)` | Servers: sends a message to this entity's scripts on every client, a host's own client too (OnNetworkEntityMessage). |
| `SendToOwner` | method | `NetworkIdentity:SendToOwner(Name: string, Data: any, Reliable: boolean)` | Servers: sends a message to this entity's scripts on its owner (OnNetworkEntityMessage). |
| `SetOwner` | method | `NetworkIdentity:SetOwner(Peer: integer)` | Servers: gives the entity to a peer (0 = the server); every client learns it. |

### NetworkTransform (component)

Replicates the local transform of a networked entity from the server to the clients, interpolated between snapshots.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `syncPosition` | property | `boolean` | Sync Position (SyncPosition). |
| `syncRotation` | property | `boolean` | Sync Rotation (SyncRotation). |
| `syncScale` | property | `boolean` | Sync Scale (SyncScale). |
| `interpolate` | property | `boolean` | Clients blend between snapshots, Network.InterpolationDelay behind the server; off: they jump to each one. |
| `entity` | property (read-only) | `Entity` | The entity the component belongs to. |

### Behaviour (class)

A script instance (self in the lifecycle callbacks): the class table returned by the script, with its Properties copied into fields.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `entity` | field | `Entity` | The entity the behaviour is attached to (set before OnCreate). |
| `transform` | field | `Transform` | The entity's transform (set before OnCreate). |
| `StartCoroutine` | method | `Behaviour:StartCoroutine(routine: fun(...), ...: any): integer` | Runs routine as a coroutine owned by this behaviour, right away until its first wait; returns its id. Stopped when the behaviour is destroyed, its entity is deactivated, or it fails. |
| `StopCoroutine` | method | `Behaviour:StopCoroutine(id: integer)` | Stops one of this behaviour's coroutines (unknown ids are ignored). |
| `StopAllCoroutines` | method | `Behaviour:StopAllCoroutines()` | Stops every coroutine of this behaviour. |
| `IsEnabled` | method | `Behaviour:IsEnabled(): boolean` | Whether the behaviour is enabled (receives updates). |
| `SetEnabled` | method | `Behaviour:SetEnabled(enabled: boolean)` | Enables or disables the behaviour; OnEnable/OnDisable run at once. Coroutines keep running. |
| `OnCreate` | callback | `Behaviour.OnCreate()` | Called once when the instance is created (its entity is active), before OnEnable. Unity's Awake. |
| `OnStart` | callback | `Behaviour.OnStart()` | Called once before the first OnFixedUpdate/OnUpdate, at the start of the frame after creation. |
| `OnUpdate` | callback | `Behaviour.OnUpdate(dt: number)` | Called every frame with the scaled frame time. |
| `OnFixedUpdate` | callback | `Behaviour.OnFixedUpdate(dt: number)` | Called every fixed step (before physics) with the fixed timestep. |
| `OnLateUpdate` | callback | `Behaviour.OnLateUpdate(dt: number)` | Called every frame after every OnUpdate. |
| `OnEnable` | callback | `Behaviour.OnEnable()` | Called when the behaviour becomes enabled and its entity active. |
| `OnDisable` | callback | `Behaviour.OnDisable()` | Called when the behaviour is disabled, its entity deactivated, or before OnDestroy. |
| `OnDestroy` | callback | `Behaviour.OnDestroy()` | Called when the entity or the script is removed, or the scene stops. |
| `OnCollisionEnter` | callback | `Behaviour.OnCollisionEnter(collision: Collision)` | Called when a collision starts (collision.entity, .point, .normal, .impulse, .relativeVelocity). |
| `OnCollisionStay` | callback | `Behaviour.OnCollisionStay(collision: Collision)` | Called every physics step while a collision lasts. |
| `OnCollisionExit` | callback | `Behaviour.OnCollisionExit(collision: Collision)` | Called when a collision ends. |
| `OnTriggerEnter` | callback | `Behaviour.OnTriggerEnter(other: Entity)` | Called when another collider enters a trigger. |
| `OnTriggerStay` | callback | `Behaviour.OnTriggerStay(other: Entity)` | Called every physics step while another collider is inside a trigger. |
| `OnTriggerExit` | callback | `Behaviour.OnTriggerExit(other: Entity)` | Called when another collider leaves a trigger. |
| `OnJointBreak` | callback | `Behaviour.OnJointBreak(info: JointBreak)` | Called when a joint of this entity breaks (its BreakForce or BreakTorque was exceeded); the joint component is removed right after. |

### JointBreak (table)

The table passed to OnJointBreak (a new table per call).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `joint` | field | `string` | The joint's component name ("HingeJoint", ...). |
| `connectedBody` | field | `Entity\|nil` | The connected entity, or nil when the joint held on to the world. |
| `force` | field | `number` | The force (N) in the step that broke the joint. |
| `torque` | field | `number` | The torque (N m) in the step that broke the joint. |

### Collision (table)

The table passed to OnCollisionEnter/Stay/Exit (a new table per call).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `entity` | field | `Entity` | The other entity. |
| `point` | field | `Vec3` | A world-space contact point. |
| `normal` | field | `Vec3` | The contact normal, pointing away from the other entity. |
| `impulse` | field | `Vec3` | The impulse applied to resolve the contact. |
| `relativeVelocity` | field | `Vec3` | The relative velocity of the two bodies. |

### Coroutine (namespace)

Waits for coroutines started with self:StartCoroutine. A plain coroutine.yield() waits one frame.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `WaitForSeconds` | function | `Coroutine.WaitForSeconds(seconds: number)` | Waits the given scaled game time (stops while Time.timeScale is 0). |
| `WaitForFrames` | function | `Coroutine.WaitForFrames(frames: integer)` | Waits the given number of frames. |
| `WaitUntil` | function | `Coroutine.WaitUntil(predicate: fun(): boolean)` | Waits until predicate() returns a truthy value (checked once per frame). |

### Application (namespace)

The application running the scene.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `isEditor` | property (read-only) | `boolean` | True inside the editor (Play mode), false in an exported game. |
| `platform` | property (read-only) | `"Windows"\|"Linux"\|"macOS"` | The operating system. |
| `isPlaying` | property (read-only) | `boolean` | True while the scene is playing. |
| `version` | property (read-only) | `string` | The game's version from the project settings (Project.Version, "1.0" when none is set). |
| `engineVersion` | property (read-only) | `string` | The version of the Melaphyre engine running the game ("major.minor.patch"). |
| `targetFrameRate` | property | `integer` | Frames per second the game asks the host to cap to: -1 (the default) for no cap beyond VSync, else 1 to 1000. It is not reset when the scene changes. |
| `Quit` | function | `Application.Quit(exitCode?: integer)` | Asks the host to quit after the current frame: an exported game closes and exits with exitCode (0 to 255, default 0; automated test runs report their failure count with it), the editor leaves Play mode. |

### Prefs (namespace)

Strings, numbers and booleans that persist between runs, per project (Unity's PlayerPrefs). Saved by Save(), when Play stops and when the application exits.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `GetString` | function | `Prefs.GetString(key: string, default?: string): string\|nil` | The stored string, else default (or nil). |
| `SetString` | function | `Prefs.SetString(key: string, value: string)` | Stores a string (keys up to 256 bytes, values up to 1 MiB). |
| `GetNumber` | function | `Prefs.GetNumber(key: string, default?: number): number\|nil` | The stored number, else default (or nil). |
| `SetNumber` | function | `Prefs.SetNumber(key: string, value: number)` | Stores a finite number. |
| `GetBool` | function | `Prefs.GetBool(key: string, default?: boolean): boolean\|nil` | The stored boolean, else default (or nil). |
| `SetBool` | function | `Prefs.SetBool(key: string, value: boolean)` | Stores a boolean. |
| `HasKey` | function | `Prefs.HasKey(key: string): boolean` | True when a value is stored under key. |
| `DeleteKey` | function | `Prefs.DeleteKey(key: string)` | Removes the value stored under key. |
| `DeleteAll` | function | `Prefs.DeleteAll()` | Removes every stored value. |
| `Save` | function | `Prefs.Save()` | Writes the values to disk now. |

### Screen (namespace)

The view the game draws into (the window, or the editor's Game view) and the mouse cursor.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `width` | property (read-only) | `integer` | Width of the view in pixels (0 while it has no area, for example when minimized). |
| `height` | property (read-only) | `integer` | Height of the view in pixels. |
| `fullScreen` | property | `boolean` | Whether the game's window covers the screen (borderless). Setting it switches the window of an exported game; the editor's Game view and headless runs only record it. |
| `cursorVisible` | property | `boolean` | Whether the mouse cursor is shown over the view (Unity's Cursor.visible). |
| `cursorLockMode` | property | `"None"\|"Locked"\|"Confined"` | None: the cursor moves freely; Locked: it stays at the centre and Input.mouseDelta keeps reporting movement (mouse look); Confined: it cannot leave the view. |

### Graphics (namespace)

Rendering quality settings of every view (like Unity's QualitySettings) and the statistics of the game's last frame. The settings start from the project's Rendering settings and are not reset when the scene changes.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `instancing` | property | `boolean` | Draws objects that share a mesh, a material and pipeline state together (instanced draws; the default). Off draws every object separately: the same image, for comparing frame times. |
| `lodBias` | property | `number` | Multiplies every LOD group's size on screen before its level is chosen: above 1 keeps detailed levels longer, below 1 switches to coarser ones sooner (0.01 to 100, default 1). |
| `maximumLODLevel` | property | `integer` | The most detailed LOD level drawn: 0 draws every level, 1 never draws LOD 0, and so on (0 to 7; a group with fewer levels uses its last). |
| `stats` | property (read-only) | `GraphicsStats` | The statistics of the last frame drawn for the game (the window, or the editor's Game view), as a new table; zeros before the first frame and without graphics. |

### GraphicsStats (table)

What one frame drew (Graphics.stats).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `drawCalls` | field | `integer` | Draw calls outside the shadow maps: meshes, sprites, canvases, particles and overlays. |
| `shadowDrawCalls` | field | `integer` | Draw calls of the shadow maps. |
| `batches` | field | `integer` | Mesh draw calls of every pass (each draws one or more instances). |
| `instances` | field | `integer` | Mesh instances those draws drew: the mesh draw calls the frame would take without instancing. |
| `triangles` | field | `integer` | Triangles of every mesh instance in every pass. |
| `renderables` | field | `integer` | Submeshes of the active mesh renderers that LOD groups did not hide. |
| `visible` | field | `integer` | Of those, the ones inside the camera's view. |
| `lodGroups` | field | `integer` | Active LOD groups. |
| `lodHidden` | field | `integer` | Renderers the LOD groups hid (other levels, culled groups). |
| `instancing` | field | `boolean` | Whether the frame was drawn with instancing. |

### Profiler (namespace)

Markers around your own code in the engine's profiler (the editor's Profiler window, profiler.* commands, Melaphyre-Runtime --profile), and the last frame's times. Samples nest and must end in the callback that began them.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `BeginSample` | function | `Profiler.BeginSample(name: string)` | Starts a sample named `name` (1 to 256 bytes of UTF-8) inside the current callback; it shows in the profiler under the callback. Costs next to nothing while the profiler does not record. |
| `EndSample` | function | `Profiler.EndSample(name?: string)` | Ends the innermost open sample; with a name, raises an error unless that is the innermost one. Raises an error when the callback has no open sample. |
| `Sample` | function | `Profiler.Sample(name: string, fn: function, ...: any): any` | Calls fn(...) inside a sample and returns its results; the sample ends even when fn raises an error. fn must not yield. |
| `enabled` | property | `boolean` | Whether the profiler records frames; set it to start or stop recording (like the Profiler window's record button). |
| `lastCpuFrameTime` | property (read-only) | `number\|nil` | Milliseconds of the main thread's last recorded frame; nil while nothing was recorded. |
| `lastGpuFrameTime` | property (read-only) | `number\|nil` | Milliseconds of the GPU's passes in the last frame whose timings are in (a few frames late); nil without GPU timings. |

### UI (namespace)

The running scene's game UI: keyboard and gamepad focus, the element under the pointer, event listeners and the standard elements. Elements also send their events to their own behaviours as methods: OnClick(), OnValueChanged(value), OnSelect(), OnDeselect(), OnSubmit(), OnCancel() (also sent to the ancestors), OnPointerEnter(), OnPointerExit(), OnPointerDown(), OnPointerUp().

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `focused` | property | `Entity\|nil` | The Button, Toggle or Slider with the keyboard and gamepad focus, or nil. Setting it moves the focus (nil clears it); OnSelect and OnDeselect follow at the next frame. |
| `hovered` | property (read-only) | `Entity\|nil` | The element under the mouse pointer: the Button, Toggle, Slider or scroll view the pointer is over (also over one of its children), else the Image with raycastTarget it is over; nil over nothing. |
| `IsPointerOverUI` | function | `UI.IsPointerOverUI(): boolean` | Whether the mouse pointer is over an element that takes pointer input (Images with raycastTarget, Buttons, Toggles, Sliders, scroll views): gameplay clicks there should be ignored. |
| `AddListener` | function | `UI.AddListener(entity: Entity, event: "PointerEnter"\|"PointerExit"\|"PointerDown"\|"PointerUp"\|"Click"\|"Select"\|"Deselect"\|"Submit"\|"Cancel"\|"ValueChanged", listener: fun(entity: Entity, value: any)): integer` | Calls listener(entity, value) whenever the element sends the event (value: the slider's number, the toggle's boolean or the scroll view's Vec2 for ValueChanged; nil otherwise). Returns an id for RemoveListener. A listener that raises an error is logged and removed; listeners go away with their entity. |
| `RemoveListener` | function | `UI.RemoveListener(id: integer): boolean` | Removes a listener added with AddListener; false when there is none with that id. |
| `CreateCanvas` | function | `UI.CreateCanvas(sortOrder?: integer): Entity` | Creates a screen-space canvas that fills the screen (reference resolution 1920 x 1080, scaled with the screen size); canvases with a higher sortOrder draw on top. |
| `CreatePanel` | function | `UI.CreatePanel(parent: Entity): Entity` | Creates a panel (a rounded dark background) that fills parent, a canvas or UI element. |
| `CreateImage` | function | `UI.CreateImage(parent: Entity, sprite?: Asset\|string): Entity` | Creates a 100 x 100 image centred in parent showing sprite (a white rectangle without one). |
| `CreateText` | function | `UI.CreateText(parent: Entity, text?: string): Entity` | Creates a 400 x 80 centred text element. |
| `CreateButton` | function | `UI.CreateButton(parent: Entity, text?: string): Entity` | Creates a 320 x 72 button with a label child ("Label"). Its OnClick and "Click" listeners run when it is clicked or submitted. |
| `CreateToggle` | function | `UI.CreateToggle(parent: Entity, text?: string, isOn?: boolean): Entity` | Creates a toggle (a check box with a label; on by default). Its value is the Toggle's isOn. |
| `CreateSlider` | function | `UI.CreateSlider(parent: Entity, minValue?: number, maxValue?: number, value?: number): Entity` | Creates a horizontal slider from minValue (default 0) to maxValue (default 1) at value (default minValue). |
| `CreateScrollView` | function | `UI.CreateScrollView(parent: Entity): Entity` | Creates a vertical scroll view; add the scrolled elements under its "Viewport/Content" child, which stacks them. |

### RaycastHit (table)

What a physics query hit (a new table per hit).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `entity` | field | `Entity` | The entity whose collider was hit. |
| `body` | field | `Entity` | The entity that owns the collider's body: its Rigidbody (or CharacterController) entity, else entity itself. |
| `point` | field | `Vec3` | The world-space point where the ray (or the sphere) touched the collider. |
| `normal` | field | `Vec3` | The surface normal at point (unit length). |
| `distance` | field | `number` | Distance from the origin along the direction. |

### Physics (namespace)

Queries and world settings of the running scene's physics. Colliders added or moved this frame are found from the next fixed step.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `Raycast` | function | `Physics.Raycast(origin: Vec3, direction: Vec3, maxDistance?: number, layerMask?: integer\|string\|string[]): RaycastHit\|nil` | The closest collider along the ray (maxDistance defaults to unlimited), or nil. Rays starting inside a collider do not hit it; triggers count unless queriesHitTriggers is false. layerMask: an integer bit mask (bit i = layer i, -1 = all), a layer name or an array of layer names; default all layers. |
| `RaycastAll` | function | `Physics.RaycastAll(origin: Vec3, direction: Vec3, maxDistance?: number, layerMask?: integer\|string\|string[]): RaycastHit[]` | Every collider along the ray (the closest hit of each body), nearest first. |
| `SphereCast` | function | `Physics.SphereCast(origin: Vec3, radius: number, direction: Vec3, maxDistance?: number, layerMask?: integer\|string\|string[]): RaycastHit\|nil` | The first collider a sphere moving along the ray touches (colliders it overlaps at the start are ignored), or nil. |
| `OverlapSphere` | function | `Physics.OverlapSphere(center: Vec3, radius: number, layerMask?: integer\|string\|string[]): Entity[]` | The entities whose colliders overlap the sphere, each once, in a fixed order. |
| `OverlapBox` | function | `Physics.OverlapBox(center: Vec3, halfExtents: Vec3, rotation?: Quat, layerMask?: integer\|string\|string[]): Entity[]` | The entities whose colliders overlap the (rotated) box, each once, in a fixed order. |
| `RaycastPlane` | function | `Physics.RaycastPlane(origin: Vec3, direction: Vec3, planeNormal?: Vec3, planePoint?: Vec3): Vec3\|nil, number\|nil` | Where the ray meets an infinite plane (default: the ground, normal +Y through the origin) and the distance along the ray; nil when the ray is parallel to the plane or points away from it. Pure geometry: no colliders, no physics needed. |
| `GetLayerMask` | function | `Physics.GetLayerMask(...: string): integer` | The bit mask of the named layers (layer names come from the project's physics settings). |
| `NameToLayer` | function | `Physics.NameToLayer(name: string): integer\|nil` | The index (0 to 31) of the layer with that name, or nil. |
| `LayerToName` | function | `Physics.LayerToName(layer: integer): string\|nil` | The name of a layer (0 to 31), or nil when it has none. |
| `gravity` | property | `Vec3` | The world's gravity in m/s² (starts as the project's setting). |
| `queriesHitTriggers` | property | `boolean` | Whether queries report trigger colliders (Unity's Physics.queriesHitTriggers). |

### Audio (namespace)

Sounds owned by the running scene and the master volume. Sounds that follow an entity: AudioSource:PlayOneShot.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `PlayClipAtPoint` | function | `Audio.PlayClipAtPoint(clip: Asset\|string, position: Vec3, volume?: number, bus?: string)` | Plays a clip (Asset, id or path) once as a 3D sound at a fixed world position (Unity's AudioSource.PlayClipAtPoint); volume 0 to 1, default 1; bus: the mixer bus (default Master). |
| `PlayOneShot` | function | `Audio.PlayOneShot(clip: Asset\|string, volume?: number, bus?: string)` | Plays a clip once as a 2D sound (interface sounds, music stingers); volume 0 to 1, default 1; bus: the mixer bus (default Master). |
| `masterVolume` | property | `number` | Volume of everything the application plays, 0 to 1. It is not reset when the scene changes. |

### AudioMixer (namespace)

The project's audio buses (Project Settings > Audio): volumes in decibels with fades, mute, solo and effect parameters. Changes last until the game quits (the editor resets them when play stops).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `GetBuses` | function | `AudioMixer.GetBuses(): string[]` | The bus names in the settings' order (Master first). |
| `HasBus` | function | `AudioMixer.HasBus(bus: string): boolean` | Whether the mixer has the bus. |
| `GetVolume` | function | `AudioMixer.GetVolume(bus: string): number` | The bus's volume in decibels (moving while a fade runs). |
| `SetVolume` | function | `AudioMixer.SetVolume(bus: string, decibels: number, fadeSeconds?: number)` | Sets the bus's volume in decibels (0 = unchanged, -6 = about half, -80 and below = silent, at most +20), at once or over fadeSeconds of unscaled time. |
| `IsMuted` | function | `AudioMixer.IsMuted(bus: string): boolean` | Whether the bus is muted. |
| `SetMuted` | function | `AudioMixer.SetMuted(bus: string, muted: boolean)` | Mutes or unmutes the bus and everything under it. |
| `IsSoloed` | function | `AudioMixer.IsSoloed(bus: string): boolean` | Whether the bus is soloed. |
| `SetSoloed` | function | `AudioMixer.SetSoloed(bus: string, soloed: boolean)` | Solos the bus: while any bus is soloed, only soloed buses, their parents and children are heard. |
| `GetEffectiveGain` | function | `AudioMixer.GetEffectiveGain(bus: string): number` | The linear gain a sound on the bus gets from the mixer: its and its parents' volumes, mutes and solos. |
| `GetEffectCount` | function | `AudioMixer.GetEffectCount(bus: string): integer` | How many effects the bus has. |
| `GetEffectParameter` | function | `AudioMixer.GetEffectParameter(bus: string, effect: integer, parameter: "Enabled"\|"Cutoff"\|"Feedback"\|"Wet"\|"Dry"): number` | A parameter of the bus's effect number `effect` (1 = the first): Enabled 0 or 1, Cutoff in hertz (filters), Feedback, Wet and Dry 0 to 1 (delays). |
| `SetEffectParameter` | function | `AudioMixer.SetEffectParameter(bus: string, effect: integer, parameter: "Enabled"\|"Cutoff"\|"Feedback"\|"Wet"\|"Dry", value: number)` | Changes an effect parameter (see GetEffectParameter); values are clamped to their range. |
| `DecibelsToLinear` | function | `AudioMixer.DecibelsToLinear(decibels: number): number` | The linear gain of a volume (0 dB = 1, -6 dB = about 0.5, -80 and below = 0). |
| `LinearToDecibels` | function | `AudioMixer.LinearToDecibels(linear: number): number` | The volume in decibels of a linear gain, for 0 to 1 sliders (0 and below = -80). |

### NavMesh (namespace)

Queries on the running scene's baked navmesh. Agents walk with NavMeshAgent components (agent:SetDestination(point)).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `HasNavMesh` | function | `NavMesh.HasNavMesh(): boolean` | Whether the scene has a baked NavMeshSurface (agents and queries need one). |
| `FindPath` | function | `NavMesh.FindPath(from: Vec3, to: Vec3): Vec3[]\|nil, boolean` | The path's corners between the navmesh points nearest from and to, and whether it reaches to (false: it ends as close as it gets); nil when either point is off the navmesh. |
| `Raycast` | function | `NavMesh.Raycast(from: Vec3, to: Vec3): NavMeshHit\|nil` | Walks from from towards to along the navmesh and stops at the first edge; nil when from is off the navmesh. |
| `SamplePosition` | function | `NavMesh.SamplePosition(position: Vec3, maxDistance: number): Vec3\|nil` | The navmesh point nearest position, or nil when none is within maxDistance. |

### NavMeshHit (table)

What NavMesh.Raycast found (a new table per call).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `hit` | field | `boolean` | True when an edge of the navmesh stopped the ray before to. |
| `position` | field | `Vec3` | Where the ray stopped (to when nothing was hit). |
| `normal` | field | `Vec3` | The edge's horizontal normal (zero without a hit). |
| `distance` | field | `number` | From the start to position. |

### Network (namespace)

Multiplayer sessions of the running scene: a server (dedicated or a player's host) and its clients. Behaviours hear OnPeerConnected(peer), OnPeerDisconnected(peer, reason), OnNetworkMessage(peer, name, data) for scene-wide messages (from any peer) and OnNetworkEntityMessage(peer, name, data) for their entity's messages (on the server only from its owner); entity messages and ownership are NetworkIdentity methods.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `StartServer` | function | `Network.StartServer(port?: integer, maxClients?: integer, address?: string): integer` | Listens for clients (defaults: the project's Network settings; port 0 picks a free one) and returns the bound port. Scene-placed NetworkIdentity entities become networked. |
| `StartHost` | function | `Network.StartHost(port?: integer, maxClients?: integer, address?: string): integer` | Like StartServer, with a local client in this game (a listen server): its scripts get OnPeerConnected(0) at the next network tick. |
| `Connect` | function | `Network.Connect(address: string, port?: integer)` | Connects to a server (an IPv4 address or a host name). Asynchronous: OnPeerConnected(0) follows once the server sent its world, or OnPeerDisconnected(0, reason). |
| `Disconnect` | function | `Network.Disconnect()` | Ends the session at once: a server's clients get "ServerShutdown", a client's server "Disconnected". No callbacks follow on this side. |
| `Kick` | function | `Network.Kick(peer: integer)` | Servers: disconnects a client (reason "Kicked"); OnPeerDisconnected follows here too. |
| `Send` | function | `Network.Send(peer: integer, name: string, data?: any, reliable?: boolean)` | Sends a message (OnNetworkMessage on the other side): servers to a client, clients to the server (peer 0). data: nil, booleans, numbers, strings, vectors, colors, networked entities, assets and tables of them. Reliable by default. |
| `Broadcast` | function | `Network.Broadcast(name: string, data?: any, reliable?: boolean)` | Servers: sends a message to every client (a host's own client too). |
| `Spawn` | function | `Network.Spawn(prefab: Asset\|string, position?: Vec3, rotation?: Quat, owner?: integer): Entity` | Servers: instantiates a prefab whose root has a NetworkIdentity and spawns it on every client, owned by `owner` (default 0, the server). Destroy it on the server to despawn it. |
| `GetPeers` | function | `Network.GetPeers(): integer[]` | Servers: the connected clients' peer IDs (0 first on a host); clients: {0} once connected. |
| `GetStats` | function | `Network.GetStats(peer: integer): NetworkStats\|nil` | Statistics of a connection (clients: peer 0, the server); nil for an unknown peer. |
| `state` | property (read-only) | `string` | "Offline", "Connecting", "Client", "Server" or "Host". |
| `isServer` | property (read-only) | `boolean` | Whether this side is a server (or a host). |
| `isClient` | property (read-only) | `boolean` | Whether this side is a client (or a host, which is also its own client). |
| `isHost` | property (read-only) | `boolean` | Whether this side is a host: a server with a local client. |
| `isConnected` | property (read-only) | `boolean` | Servers: listening; clients: connected and synchronized with the server. |
| `localPeer` | property (read-only) | `integer\|nil` | This side's peer ID: 0 on servers and hosts, the ID the server assigned on a connected client, nil otherwise. |
| `port` | property (read-only) | `integer` | The port a server listens on, or the port a client connects to; 0 offline. |
| `tick` | property (read-only) | `integer` | Network ticks since the session started (Network.TickRate per second of unscaled time). |

### NetworkStats (table)

Statistics of one connection (Network.GetStats).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `rtt` | field | `integer` | Smoothed round-trip time in milliseconds (0 for a host's own client). |
| `loss` | field | `number` | Packet loss of reliable packets, 0 to 1. |
| `bytesSent` | field | `integer` | Bytes of packets sent to the peer. |
| `bytesReceived` | field | `integer` | Bytes of packets received from the peer. |
| `messagesSent` | field | `integer` | Packets sent to the peer (every kind). |
| `messagesReceived` | field | `integer` | Packets received from the peer. |
| `rejected` | field | `integer` | Messages of the peer the server dropped (for an entity it does not own). |

### TweenOptions (table)

How a tween plays (every field optional); an ease name alone works too.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `ease` | field | `string` | The easing: "Linear", or In/Out/InOut followed by Sine, Quad, Cubic, Quart, Quint, Expo, Circ, Back, Elastic or Bounce (default "OutQuad"). |
| `delay` | field | `number` | Seconds before it starts; the start value is read then (default 0). |
| `loops` | field | `integer` | Repetitions after the first play; -1 repeats forever (default 0). |
| `yoyo` | field | `boolean` | Every other repetition plays backwards (default false). |
| `unscaled` | field | `boolean` | Runs on unscaled time, also while Time.timeScale is 0 (default false). |
| `onComplete` | field | `fun()` | Called once when the tween finishes (or Complete() is called); not after Stop(). |

### Tweener (class)

A running tween returned by Tween.To or Tween.Value.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `Stop` | method | `Tweener:Stop()` | Stops the tween where it is (onComplete does not run). |
| `Complete` | method | `Tweener:Complete()` | Jumps to the end value and runs onComplete. |
| `Pause` | method | `Tweener:Pause()` | Pauses the tween until Resume(). |
| `Resume` | method | `Tweener:Resume()` | Continues a paused tween. |
| `isPlaying` | property (read-only) | `boolean` | False once the tween finished or stopped, and while it is paused. |
| `progress` | property (read-only) | `number` | Progress of the current play from 0 to 1 (1 once finished). |
| `__tostring` | operator | `__tostring(): string` | Text such as "Tweener(3)". |

### Tween (namespace)

Eased animation of numbers, vectors, colours and rotations: component fields, script properties and table fields. Tweens run after OnUpdate.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `To` | function | `Tween.To(target: table\|userdata, key: string, to: number\|Vec2\|Vec3\|Vec4\|Color\|Quat, duration: number, options?: string\|TweenOptions): Tweener` | Animates target[key] from its current value to `to` over `duration` seconds (a component field such as entity.transform.position, a script property, a table field). |
| `Value` | function | `Tween.Value(from: number\|Vec2\|Vec3\|Vec4\|Color\|Quat, to: number\|Vec2\|Vec3\|Vec4\|Color\|Quat, duration: number, onUpdate: fun(value: any), options?: string\|TweenOptions): Tweener` | Calls onUpdate(value) every frame with a value going from `from` to `to` over `duration` seconds. |
| `StopAll` | function | `Tween.StopAll(target?: table\|userdata): integer` | Stops every tween (of a target, compared with ==); returns how many. |
| `Ease` | function | `Tween.Ease(name: string, t: number): number` | The eased progress of t (0..1) for an easing name. |

### Assets (namespace)

The project's assets: find and load them by path ("Assets/Materials/Red.mat", "Builtin/Cube", "Assets/Models/Crate.glb#Mesh0"), id or Asset.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `Find` | function | `Assets.Find(reference: string\|Asset, type?: string): Asset\|Material\|nil` | The asset a path, id or Asset refers to, without loading it; nil when there is none (or it is not of type, e.g. "Prefab"). Materials are returned as Material. |
| `Load` | function | `Assets.Load(reference: string\|Asset, type?: string): Asset\|Material\|nil` | Like Find, and loads (imports) the asset now; nil when it does not exist or fails to load (the reason is logged). |
| `CreateMaterial` | function | `Assets.CreateMaterial(properties?: table\|Material): Material` | A new material owned by the running scene (removed when it stops): a copy of a Material, or the defaults with the given properties ({ baseColor = Color(1, 0, 0), metallic = 0.5, name = "Red" }). |

### Material (class)

A material asset and its PBR properties (metallic-roughness). Project and built-in materials are read-only from scripts; change a copy from renderer:GetMaterialInstance() or Assets.CreateMaterial(). Every change is seen by the renderer at once.

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `id` | property (read-only) | `string` | The asset handle as a decimal string. |
| `name` | property (read-only) | `string` | The material's name. |
| `path` | property (read-only) | `string` | The asset path ("Assets/Materials/Red.mat", "Builtin/DefaultMaterial"); empty for materials made at run time. |
| `isValid` | property (read-only) | `boolean` | False once the material no longer exists. |
| `isReadOnly` | property (read-only) | `boolean` | True for project and built-in materials (scripts change copies). |
| `shadingModel` | property | `"Lit"\|"Unlit"` | Lit: physically based lighting. Unlit: the colour as it is (base colour, vertex colour, emission), no lighting. |
| `vertexColor` | property | `boolean` | Multiply the base colour by the mesh's vertex colour. |
| `shader` | property | `Asset\|nil` | The surface shader (a .hlsl SurfaceShader asset) whose Surface() edits the surface, or nil for the built-in surface. |
| `baseColor` | property | `Color` | Base colour (sRGB like every Color; alpha is the opacity for Mask and Blend). |
| `baseColorMap` | property | `Asset\|nil` | Base colour texture (Texture2D) multiplied with baseColor, or nil. |
| `baseColorMapUVSet` | property | `integer` | UV set (0 or 1) baseColorMap samples. |
| `metallic` | property | `number` | Metalness, 0 to 1. |
| `roughness` | property | `number` | Roughness, 0 (mirror) to 1 (matte). |
| `metallicRoughnessMap` | property | `Asset\|nil` | Texture with roughness in G and metalness in B, or nil. |
| `metallicRoughnessMapUVSet` | property | `integer` | UV set (0 or 1) metallicRoughnessMap samples. |
| `normalMap` | property | `Asset\|nil` | Tangent-space normal map, or nil. |
| `normalMapUVSet` | property | `integer` | UV set (0 or 1) normalMap samples. |
| `normalScale` | property | `number` | Strength of the normal map, -100 to 100. |
| `occlusionMap` | property | `Asset\|nil` | Ambient occlusion texture (R channel), or nil. |
| `occlusionMapUVSet` | property | `integer` | UV set (0 or 1) occlusionMap samples. |
| `occlusionStrength` | property | `number` | Strength of the occlusion map, 0 to 1. |
| `emissive` | property | `Color` | Emitted colour (sRGB; alpha is ignored). |
| `emissiveIntensity` | property | `number` | Multiplier of the emitted colour, 0 to 1000000 (above 1 for HDR glow). |
| `emissiveMap` | property | `Asset\|nil` | Emission texture multiplied with emissive, or nil. |
| `emissiveMapUVSet` | property | `integer` | UV set (0 or 1) emissiveMap samples. |
| `alphaMode` | property | `"Opaque"\|"Mask"\|"Blend"` | How alpha is used: Opaque ignores it, Mask cuts pixels below alphaCutoff, Blend is transparent. |
| `alphaCutoff` | property | `number` | Alpha below which Mask materials discard pixels, 0 to 1. |
| `doubleSided` | property | `boolean` | Draw back faces too. |
| `tiling` | property | `Vec2` | UV scale of every texture. |
| `offset` | property | `Vec2` | UV offset of every texture. |
| `uvRotation` | property | `number` | UV rotation of every texture in degrees (counter-clockwise), -36000 to 36000. |
| `GetParameter` | method | `Material:GetParameter(name: string): any` | The value of a surface shader property: number, Vec2, Vec3, Vec4, Color or Asset by its declaration (the stored value, else the default; nil for a texture property without a texture). |
| `SetParameter` | method | `Material:SetParameter(name: string, value: any)` | Sets a surface shader property (checked against the shader's declaration and range); nil resets it to the default. Raises for project and built-in materials, like every property. |
| `HasParameter` | method | `Material:HasParameter(name: string): boolean` | True when the material's surface shader declares the property. |
| `GetParameterNames` | method | `Material:GetParameterNames(): string[]` | The properties the material's surface shader declares, in declaration order (empty without a shader). |
| `__eq` | operator | `__eq(other: Material\|Asset): boolean` | True for the same material asset. |
| `__tostring` | operator | `__tostring(): string` | Text such as "Material('Red', 1234)". |

### Plugins (namespace)

Functions of C# plugins (registered with ScriptBridge.Register in a plugin's OnLoad).

| Member | Kind | Signature or type | Description |
|--------|------|-------------------|-------------|
| `Call` | function | `Plugins.Call(name: string, ...: any): any` | Calls the plugin function name with the arguments (numbers, strings, booleans, tables, vectors, entities) and returns its result; raises when no plugin registered name or the function fails. |
| `Has` | function | `Plugins.Has(name: string): boolean` | True when a loaded plugin registered a function called name. |

<!-- END GENERATED API -->
