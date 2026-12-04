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
	local move = Vec3(Input.GetAxis("Horizontal"), 0, -Input.GetAxis("Vertical"))
	if move.sqrMagnitude > 0 then
		self.transform.position = self.transform.position + move.normalized * self.speed * dt
	end
	if Input.GetKeyDown(Key.Space) and self.bullet then
		Scene.Instantiate(self.bullet, self.transform.position, self.transform.rotation)
	end
end

return Player
```

- The file **returns** the class table; the class name is the file name (`Player`).
- Properties become fields of `self` and appear in the Inspector; plain numbers are Float (declare
  `type = "Int"` for integers). Use the long form for ranges, tooltips, enums, arrays and assets.
- Reserved: `entity`, `transform`, `Properties`, lifecycle names, `StartCoroutine`,
  `StopCoroutine`, `StopAllCoroutines`, `IsEnabled`, `SetEnabled`.
- Top-level locals are shared by every instance of the script: keep per-instance state in `self`.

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
Prefs.Save()

-- Shared code.
local Utils = require("Scripts.Utils")                       -- Assets/Scripts/Utils.lua
```

## Pitfalls

- Vectors are copies: `self.transform.position.x = 1` does nothing; assign the whole vector.
- Use `entity.id` strings for IDs; compare entities with `==`.
- Check `entity.isValid` before using an entity another script may have destroyed.
- Angles are degrees (`Quat.Euler`, `transform.eulerAngles`); compare rotations with `Quat.Angle`,
  not Euler triples. Forward is -Z (`transform.forward`).
- Errors stop only the failing behaviour; read the log line (file:line and traceback) and fix it.
- Endless loops are stopped by the instruction budget: wait in a coroutine instead of spinning.
- No `io`, `os.execute`, `debug` or binary chunks: scripts are sandboxed.

## Test it

Play the scene (or step it in a test) and watch the log. For engine-level tests of a behaviour, add a
Lua test (`Melaphyre-Tests/Lua/`, see the `lua-api` skill) that adds the script to an entity with
`entity:AddScript(path, properties)`, steps frames with `Test.StepFrames(n)` and checks fields of the
returned instance.
