---
name: write-lua-scripts
description: Write gameplay code for Melaphyre games in Lua - behaviour scripts with Inspector properties, the lifecycle callbacks, coroutines, input, spawning and destroying entities, components, messages and persistence - and test it. Use when making or changing scripts under a project's Assets/Scripts, or when a game needs behaviour.
---

# Write Lua game scripts

The reference is `Docs/ScriptingAPI.md` (and `melaphyre.d.lua` for autocompletion). This skill is
the working recipe. Scripts live in `Assets/Scripts/`; attach them to entities through the `Script`
component (several per entity, run in component order).

## A behaviour

```lua
-- Assets/Scripts/Player.lua
local Player = {}

Player.Properties = {
	speed = 6.0,                                              -- Float
	jumpImpulse = { default = 6.5, min = 0, max = 20, tooltip = "Upward impulse" },
	lives = { type = "Int", default = 3, min = 0 },
	bullet = { type = "Prefab" },
	target = { type = "Entity" },
}

function Player:OnCreate()
	-- Cache components once; proxies stay valid while the component exists.
	self.light = self.entity:GetComponent("Light")
end

function Player:OnUpdate(dt)
	-- Named input actions (the project's Input settings): keyboard and gamepad, rebindable by players.
	local stick = InputActions.ReadVector2("Move")      -- +Y is up/forward
	local move = Vec3(stick.x, 0, -stick.y)
	if move.sqrMagnitude > 0 then
		self.transform.position = self.transform.position + move * self.speed * dt
	end
	if InputActions.WasPressedThisFrame("Jump") and self.bullet then
		Scene.Instantiate(self.bullet, self.transform.position, self.transform.rotation)
	end
end

return Player
```

- Prefer `InputActions` (named actions: `IsPressed`, `WasPressedThisFrame`, `ReadValue`, `ReadVector2`;
  the `input` skill) over raw keys: players can rebind them and gamepads work. Raw `Input.GetKey` stays for
  debug keys and text-like input.
- The file **returns** the class table; the class name is the file name (`Player`).
- Properties become fields of `self` and appear in the Inspector; plain numbers are Float (declare
  `type = "Int"` for integers). Use the long form for ranges, tooltips, enums, arrays and assets.
- Reserved: `entity`, `transform`, `Properties`, lifecycle names, `StartCoroutine`,
  `StopCoroutine`, `StopAllCoroutines`, `IsEnabled`, `SetEnabled`.
- Top-level locals are shared by every instance of the script: keep per-instance state in `self`.
- Modules for `require` (`Assets/Scripts/Utils.lua` → `require("Scripts.Utils")`) may return anything:
  a table of functions, one function, a value. `lua.check` reports them as `kind: "module"` (`ok`);
  only behaviours (a returned table, normally with `Properties` or lifecycle methods) can be attached.

## Lifecycle

`OnCreate` (once, entity active) → `OnEnable` → next frame `OnStart` → each frame `OnFixedUpdate`
(fixed step, before physics) / `OnUpdate(dt)` / `OnLateUpdate(dt)` → `OnDisable` → `OnDestroy`.
Use `OnCreate` to cache, `OnStart` to look up other entities (all exist by then), `OnLateUpdate`
for cameras that follow. `self:SetEnabled(false)` stops updates (coroutines continue); deactivating
the entity (`entity.active = false`) stops updates and coroutines.

## Common patterns

```lua
-- Timers and sequences: coroutines.
function Door:Open()
	self:StartCoroutine(function()
		for i = 1, 30 do
			self.transform.localPosition = self.transform.localPosition + Vec3(0, 0.05, 0)
			coroutine.yield()                        -- next frame
		end
		Coroutine.WaitForSeconds(3)
		Coroutine.WaitUntil(function() return not self.blocked end)
		self:Close()
	end)
end

-- Finding things.
local player = Scene.FindEntityByName("Player")
local enemies = Scene.FindEntitiesWithTag("Enemy")
local controller = player:GetScript("PlayerController")      -- the other behaviour's self

-- Talking to other behaviours.
enemy:SendMessage("TakeDamage", 10)                          -- every behaviour with TakeDamage

-- Spawning and cleaning up.
local shot = Scene.Instantiate(self.bullet, position, rotation)
shot:Destroy(2.0)                                            -- after 2 s of game time

-- Components by name, fields in camelCase.
local light = entity:GetComponent("Light") or entity:AddComponent("Light")
light.intensity = 3
light.type = "Spot"                                          -- enums are names

-- Saving between runs.
Prefs.SetNumber("bestScore", math.max(score, Prefs.GetNumber("bestScore", 0)))
Prefs.Save()                       -- Play mode in the editor has Prefs of its own, apart from the player's

-- Shared code.
local Utils = require("Scripts.Utils")                       -- Assets/Scripts/Utils.lua
```

## Moving and turning a character

`Docs/ScriptingAPI.md` ("Moving and turning") has the whole recipe; the parts people get wrong:

```lua
function Player:OnUpdate(dt)
	local move = InputActions.ReadVector2("Move")             -- +Y is up
	local direction = Vec3(move.x, 0, -move.y)                -- world: +X right, -Z forward
	if direction.sqrMagnitude < 0.0001 then return end        -- LookRotation of zero is no rotation
	self.transform:Translate(direction * self.speed * dt, "World")   -- "Self" (the default) turns with the entity
	local target = Quat.LookRotation(direction)               -- a direction; LookAt takes a point
	self.transform.rotation = Quat.RotateTowards(self.transform.rotation, target, self.turnSpeed * dt)
end
```

- Turning: at once (`rotation = target`), constant speed (`Quat.RotateTowards`, degrees), eased
  (`Quat.Slerp(current, target, math.min(1, 12 * dt))`), eased in and out on the yaw
  (`self.yaw, self.yawVelocity = Mathf.SmoothDampAngle(self.yaw, targetYaw, self.yawVelocity, 0.1)` with
  `targetYaw = Mathf.Atan2(-direction.x, -direction.z) * Mathf.rad2Deg`). `SmoothDamp` (Mathf, Vec3) returns
  the value and the velocity: keep the velocity on `self`.
- Camera-relative input: `Vec3.ProjectOnPlane(Camera.main.transform.forward, Vec3.up).normalized` and the
  same of `.right`. Follow cameras move in `OnLateUpdate` with `Vec3.SmoothDamp`; `RotateAround` orbits.
- A model whose front is +Z walks backwards (forward is -Z): the model's **Flip Facing** import setting,
  then instantiate it again (instances placed before keep their pose until animated), or parent the
  model under the moving entity turned 180 degrees about Y.

## Gravity, floors and jumping

`Docs/ScriptingAPI.md` ("Gravity, floors and jumping") has the table of which component moves what and two
whole player behaviours; `Melaphyre-Tests/Lua/Scripts/Recipes/` holds the same scripts, run by the tests.

- A CharacterController rides moving ground by itself (`rideMovingGround`, on by default): never add the
  platform's velocity to `Move` too. A jump leaves it; `controller:GetGroundVelocity()` is there to keep it.

- A character: a **CharacterController** on the entity that moves (Height, Radius, Center Y = half the
  height for a model whose origin is at its feet), the model as a child, no Rigidbody. The script adds
  gravity itself and calls `Move` once a frame, also while standing still (`IsGrounded()` is about the last
  `Move`):

  ```lua
  if self.controller:IsGrounded() then
  	self.verticalSpeed = -2                                   -- keeps the feet on the ground
  	if InputActions.WasPressedThisFrame("Jump") then
  		self.verticalSpeed = Mathf.Sqrt(2 * -Physics.gravity.y * self.jumpHeight)
  	end
  else
  	self.verticalSpeed = self.verticalSpeed + Physics.gravity.y * dt
  end
  local flags = self.controller:Move((direction * self.speed + Vec3(0, self.verticalSpeed, 0)) * dt, dt)
  if flags & 2 ~= 0 and self.verticalSpeed > 0 then self.verticalSpeed = 0 end   -- bumped its head
  ```

- A physics body: a **Rigidbody** needs a collider on its entity or a child, or it falls through every
  floor. Drive it in `OnFixedUpdate` with `SetVelocity`/`AddForce`, never with `transform:Translate` (a
  teleport); a character built this way freezes rotation X, Y and Z and has a frictionless capsule.
- The model's Animator from the entity that moves it: `self.entity:GetComponentInChildren("Animator")`;
  entities below by name: `self.entity:FindChild("Model/Armature")`, `self.entity:FindDescendant("Hand.R")`.

## Physics, camera, materials, sound and scenes

```lua
-- Raycast shooting: from the camera through the mouse, on the "Enemies" layer.
function Gun:OnUpdate(dt)
	if Input.GetMouseButtonDown(MouseButton.Left) then
		local ray = Camera.ScreenToWorldRay(Input.mousePosition)  -- nil without a camera
		local hit = ray and Physics.Raycast(ray.origin, ray.direction, 200, "Enemies")
		if hit then
			hit.entity:SendMessage("TakeDamage", 10)
			Audio.PlayClipAtPoint(self.hitSound, hit.point)         -- property { type = "AudioClip" }
		end
	end
end

-- Spawning prefabs where the mouse points at the ground (y = 0; no collider needed).
local ray = Camera.ScreenToWorldRay(Input.mousePosition)
local point = ray and Physics.RaycastPlane(ray.origin, ray.direction)
if point then
	Scene.Instantiate(self.crate, point + Vec3(0, 0.5, 0))
end

-- Changing colours at run time: this renderer's own copy of its material.
local material = self.entity:GetComponent("MeshRenderer"):GetMaterialInstance()
material.baseColor = Color(1, 0.2, 0.2)
material.emissive = Color(1, 0, 0)
material.emissiveIntensity = 4

-- One material shared by many renderers (made once, assigned to each).
self.highlight = self.highlight or Assets.CreateMaterial({ baseColor = Color(1, 1, 0), name = "Highlight" })
other:GetComponent("MeshRenderer"):SetMaterial(1, self.highlight)

-- Sounds: 2D interface sounds, 3D sounds at a point, sounds that follow an entity.
Audio.PlayOneShot(self.clickSound, 0.8)
Audio.PlayClipAtPoint("Assets/Audio/Explosion.wav", self.transform.position)
self.entity:GetComponent("AudioSource"):PlayOneShot(self.stepSound)

-- Switching scenes (at the end of the frame; this scene's OnDestroy runs first).
if self.lives == 0 then
	Scene.Load("Assets/Scenes/GameOver.scene")                -- or Scene.Load("GameOver")
end

-- Mouse look: lock the cursor; Input.mouseDelta keeps reporting movement.
Screen.cursorLockMode = "Locked"
Screen.cursorVisible = false

-- Finding nearby things.
for _, entity in ipairs(Physics.OverlapSphere(self.transform.position, 5, "Pickups")) do
	entity:Destroy()
end
```

## Animated characters and tweens

Animated models (`Docs/Design/Animation.md`, the `animation` skill) have an `Animator` on their root
entity; its controller (`.controller`) holds states, parameters and transitions. Scripts set parameters
in `OnUpdate`; the Animator runs after every `OnUpdate`, so `OnLateUpdate` sees (and may override) the
new pose.

```lua
local Hero = { Properties = { sword = { type = "Prefab" } } }

function Hero:OnStart()
	self.animator = self.entity:GetComponent("Animator")
	-- Bones are entities: attach a weapon to the right hand (its local transform is the grip offset).
	local sword = Scene.Instantiate(self.sword)
	self.animator:Attach(sword, "hand_r")
end

function Hero:OnUpdate(dt)
	local move = Vec3(Input.GetAxis("Horizontal"), 0, Input.GetAxis("Vertical"))
	self.animator:SetFloat("Speed", move.magnitude)           -- transitions test it (Greater/Less)
	if Input.GetKeyDown(Key.Space) then
		self.animator:SetTrigger("Jump")                      -- consumed by the transition that fires
	end
	if Input.GetKeyDown(Key.F) then
		self.animator:CrossFade("Attack", 0.15)               -- or Play("Attack") without blending
	end
end

function Hero:OnLateUpdate(dt)
	-- RootMotion "Manual": this frame's root motion (the Animator ran after OnUpdate); move the
	-- CharacterController yourself, gravity included.
	local controller = self.entity:GetComponent("CharacterController")
	controller:Move(self.animator:GetDeltaPosition() + Vec3(0, -9.81 * dt, 0), dt)
end

-- Tweens: eased property animation of numbers, vectors, colours and rotations.
Tween.To(self.transform, "position", Vec3(0, 2, 0), 0.5, "OutBack")
Tween.To(light, "intensity", 0, 1, { ease = "InOutSine", delay = 0.2, onComplete = function() light.entity:Destroy() end })
Tween.To(self, "health", 100, 2)                              -- a behaviour property
local pulse = Tween.To(text, "color", Color(1, 0, 0, 1), 0.3, { loops = -1, yoyo = true })
pulse:Stop()
Tween.Value(0, score, 1.5, function(v) label.text = tostring(math.floor(v)) end, "OutQuad")
```

- `animator:GetCurrentState()`, `GetNormalizedTime()` (not wrapped: 1.5 = halfway through the second
  loop), `IsInTransition()` and `GetNextState()` describe the state machine; parameter getters and
  setters fail for unknown names and for the wrong type (`SetFloat` on a Bool).
- Root motion: `RootMotion = "Apply"` moves the entity (through its CharacterController when it has
  one); `"Manual"` only reports `GetDeltaPosition()`/`GetDeltaRotation()`; `"Off"` leaves the motion in
  the root bone (use in-place clips then).
- Tweens run after `OnUpdate` and the coroutines; a tween whose target is destroyed stops with a
  warning. `Tween.StopAll(target)` compares targets with `==`.

## Menus and HUDs (game UI)

Build menus and HUDs on a canvas (`Docs/ScriptingAPI.md` "Game UI", the `game-ui` skill), not with
screen-space `TextRenderer`s: canvases scale with the resolution, and buttons, toggles and sliders
come with mouse, keyboard and gamepad input.

```lua
-- On the pause canvas (always active); `panel` is the menu inside it, hidden until opened. Listeners
-- bring the buttons' events here; Cancel bubbles up from the focused element.
local PauseMenu = {}
PauseMenu.Properties = { panel = { type = "Entity" }, resume = { type = "Entity" }, volume = { type = "Entity" } }

function PauseMenu:OnStart()
	UI.AddListener(self.resume, "Click", function() self:Close() end)
	self.volume:GetComponent("Slider"):SetValueWithoutNotify(Audio.masterVolume)
	UI.AddListener(self.volume, "ValueChanged", function(_, value) Audio.masterVolume = value end)
	self:Close()
end

function PauseMenu:OnUpdate()
	-- UI events run before OnUpdate: an Escape that OnCancel handled this frame is done.
	if not Input.GetKeyDown(Key.Escape) or self.closedFrame == Time.frameCount then
		return
	end
	if self.panel.active then
		self:Close()                                  -- nothing had the focus to receive Cancel
	else
		self.panel.active = true
		Time.timeScale = 0                            -- the UI keeps running on unscaled time
		UI.focused = self.resume                      -- gamepad and keyboard start here
	end
end

function PauseMenu:Close()
	self.panel.active = false
	self.closedFrame = Time.frameCount
	Time.timeScale = 1
end

function PauseMenu:OnCancel()                       -- Escape or gamepad B on any element inside
	self:Close()
end

return PauseMenu
```

- A button's own script can implement `OnClick()`, a slider's or toggle's `OnValueChanged(value)`.
- Health bars: an `Image` with `type = "Filled"`; set `fillAmount` (0 to 1) each frame.
- Ignore gameplay clicks over the UI: `if Input.GetMouseButtonDown(0) and not UI.IsPointerOverUI() then`.

## Pitfalls

- Vectors are copies: `self.transform.position.x = 1` does nothing; assign the whole vector.
- Use `entity.id` strings for IDs; compare entities with `==`.
- Check `entity.isValid` before using an entity another script may have destroyed.
- Angles are degrees (`Quat.Euler`, `transform.eulerAngles`); compare rotations with `Quat.Angle`,
  not Euler triples. Forward is -Z (`transform.forward`).
- `transform:LookAt(v)` looks at the *point* v; a direction goes through `Quat.LookRotation`. And
  `transform:Translate(v)` is along the entity's own axes: pass `"World"` for world directions.
- Project materials are read-only from scripts (`... is a project material and read-only`): change
  `renderer:GetMaterialInstance()` or a material from `Assets.CreateMaterial(...)` instead.
- Screen coordinates are pixels from the **top-left** (like `Input.mousePosition`), not Unity's
  bottom-left. `Camera.main` is the camera's Entity; its settings are `:GetComponent("Camera")`.
- UI elements are laid out by their `RectTransform` on a canvas; a script moving `transform.position`
  of a UI element changes nothing on screen (`rect.anchoredPosition` does).
- Screen text (`TextRenderer`, `Docs/ScriptingAPI.md` "Screen text"): `anchor` is the screen point and
  the block's own point that meet (also the pivot); `offset` is screen pixels, +x right and +y down
  for every anchor (from `"BottomRight"`, `Vec2(-20, -20)` is 20 px inward; `Vec2(20, 20)` is off the
  screen); `alignment` only aligns lines inside the block. Corners with a 20 px margin: TopLeft
  `(20, 20)`, TopRight `(-20, 20)`, BottomLeft `(20, -20)`, BottomRight `(-20, -20)`.
- Colliders created or moved this frame are invisible to `Physics.*` queries until the next fixed
  step.
- `Time.unscaledDeltaTime` keeps running while `Time.timeScale` is 0: use it for pause menus.
- Errors stop only the failing behaviour; read the log line (file:line and traceback) and fix it. When the
  log is not enough, stop the game at the line and look (the `lua-debugging` skill: breakpoints,
  `debug.evaluate`, stepping; `debug.setExceptionBreakpoints {"uncaught": true}` stops where an error is
  raised). `Debug.Break()` in a script stops there when a debugger is attached.
- Endless loops are stopped by the instruction budget: wait in a coroutine instead of spinning.
- No `io`, `os.execute`, `debug` or binary chunks: scripts are sandboxed.

## Test it

Play the scene (or step it in a test) and watch the log. For engine-level tests of a behaviour, add a
Lua test (`Melaphyre-Tests/Lua/`, see the `lua-api` skill) that adds the script to an entity with
`entity:AddScript(path, properties)`, steps frames with `Test.StepFrames(n)` and checks fields of the
returned instance.
