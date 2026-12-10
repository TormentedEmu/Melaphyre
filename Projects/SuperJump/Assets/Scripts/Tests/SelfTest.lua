-- SelfTest: a bot that plays Level1 from start to goal and checks the result.
--
--   "Super Jump.exe" --test --headless --scene Assets/Scenes/SelfTest.scene
--   (from the sources: Melaphyre-Runtime --project "Projects/SuperJump/Super Jump.mproj" --test --headless --scene ...)
--
-- A --test run steps the game with a fixed timestep as fast as it can, and the process exit code is the
-- number of failures passed to Application.Quit (plus any script error). SelfTest.scene only sets a flag
-- and loads Level1; this script sits on the level's "Self Test" entity and does nothing without the flag,
-- so the level you play and the level that is tested are the same scene.
local SelfTest = {}

function SelfTest:OnStart()
	if not Prefs.GetBool("selfTest", false) then
		return                                     -- a normal play: stay out of the way
	end
	Prefs.DeleteKey("selfTest")                    -- one run per request
	self.failures = 0
	-- A coroutine can wait (for frames, for a condition) in the middle of a function: ideal for "do this, then that".
	self:StartCoroutine(function()
		-- pcall: catch an error raised by a step that timed out, so the run still ends with a failure count.
		local ok, message = pcall(function() self:Play() end)
		if not ok then
			self:Check("the bot finished its route", false, message)
		end
		Debug.Log(string.format("Self test finished: %d failure(s)", self.failures))
		Application.Quit(self.failures)
	end)
end

function SelfTest:Check(name, ok, detail)
	if ok then
		Debug.Log("PASS " .. name)
	else
		self.failures = self.failures + 1
		Debug.LogError("FAIL " .. name .. (detail and (": " .. tostring(detail)) or ""))
	end
end

function SelfTest:Play()
	local function find(name)
		return assert(Scene.FindEntityByName(name), "no entity named " .. name)
	end
	local game = find("Game"):GetScript("GameManager")
	local playerEntity = find("Player")
	local player = playerEntity:GetScript("PlayerController")
	local controller = playerEntity:GetComponent("CharacterController")

	-- The bot's "gamepad": PlayerController asks this function instead of the real input actions.
	local stick, jumpPressed = Vec2(0, 0), false
	player.inputOverride = function()
		local pressed = jumpPressed
		jumpPressed = false
		return stick, pressed, false               -- never releases early: every jump is a full one
	end

	local function position()
		return playerEntity.transform.position
	end

	-- Push the stick towards a point on the map; returns how far away it is. The camera looks along -Z,
	-- so stick up (+y) means -Z in the world.
	local function steer(x, z)
		local p = position()
		local dx, dz = x - p.x, z - p.z
		local distance = math.sqrt(dx * dx + dz * dz)
		if distance < 0.05 then
			stick = Vec2(0, 0)
		else
			local push = math.min(1, distance / 0.4)   -- ease off near the target instead of overshooting
			stick = Vec2(dx / distance * push, -dz / distance * push)
		end
		return distance
	end

	-- Every wait has a frame limit: a stuck bot must fail the test, not hang it.
	local function waitUntil(what, condition, limit)
		for _ = 1, limit or 900 do
			if condition() then
				return
			end
			coroutine.yield()                      -- continue next frame
		end
		error("timed out waiting for " .. what, 0)
	end

	-- Targets are numbers, or functions for targets that move (a platform).
	local function value(v)
		return type(v) == "function" and v() or v
	end

	local function runTo(x, z)
		waitUntil("the run to " .. value(x) .. ", " .. value(z), function()
			return steer(value(x), value(z)) < 0.15
		end)
		stick = Vec2(0, 0)
	end

	local function jumpTo(x, z)
		jumpPressed = true
		coroutine.yield()
		coroutine.yield()                          -- two frames later she is in the air
		waitUntil("the landing at " .. value(x) .. ", " .. value(z), function()
			return steer(value(x), value(z)) < 0.5 and controller:IsGrounded()
		end, 300)
		stick = Vec2(0, 0)
	end

	local function moverOf(name)
		local entity = find(name)
		return entity, entity:GetScript("Mover")
	end

	coroutine.yield()                              -- let every OnStart of the level run first
	self:Check("the level counts its coins and gems", game.totalCoins == 42 and game.totalGems == 3,
		game.totalCoins .. " coins, " .. game.totalGems .. " gems")
	self:Check("FormatTime writes minutes, seconds and tenths", game.FormatTime(67.42) == "1:07.4", game.FormatTime(67.42))

	-- ------------------------------------------------------------------ A: the meadow
	runTo(0, -3.9)
	jumpTo(0, -9.0)
	runTo(0.5, -10.4)
	jumpTo(2.8, -15.0)
	runTo(1.7, -16.4)
	jumpTo(-1.6, -21.2)
	runTo(-1.0, -22.6)
	jumpTo(0, -26.2)
	runTo(0.6, -27.2)
	self:Check("checkpoint 1 becomes the respawn point", math.abs(game.spawnPosition.z + 27.2) < 0.1, game.spawnPosition)

	-- ------------------------------------------------------------------ B: stone steps, with a detour for gem 1
	runTo(1.6, -30.0)
	jumpTo(3.4, -34.0)
	runTo(4.3, -34.9)
	jumpTo(7.5, -38.5)
	self:Check("gem 1 is on the side ledge", game.gems == 1, game.gems)
	runTo(6.9, -37.8)
	jumpTo(3.8, -34.4)
	runTo(2.6, -34.9)
	jumpTo(0, -38.6)
	runTo(-0.8, -39.5)
	jumpTo(-3.4, -43.2)
	runTo(-2.9, -44.2)
	jumpTo(-0.4, -48.3)
	runTo(0, -51.0)

	-- ------------------------------------------------------------------ C: ferry, lift and shuttle
	local ferry, ferryMover = moverOf("Ferry")
	local lift = find("Lift")
	local shuttle, shuttleMover = moverOf("Shuttle")
	local function ferryX() return ferry.transform.position.x end
	local function shuttleZ() return shuttle.transform.position.z end

	-- Jump when the ferry is on its way to the middle: it arrives there about when she lands.
	waitUntil("the ferry", function()
		local x, speed = ferryX(), ferryMover.velocity.x
		return (x > -3.2 and x < -1.6 and speed > 0.5) or (x < 3.2 and x > 1.6 and speed < -0.5)
	end)
	jumpTo(ferryX, -55)
	self:Check("she lands on the ferry", math.abs(position().y - 5.0) < 0.1, position())
	runTo(ferryX, -56.3)                           -- to its far edge, riding along
	waitUntil("the ferry to pass the lowered lift", function()
		steer(ferryX(), -56.3)
		return math.abs(ferryX()) < 1.0 and lift.transform.position.y < 5.6
	end, 1800)
	self:Check("standing still, she rides the moving platform", math.abs(position().x - ferryX()) < 0.4, position())
	jumpTo(0, -60.6)
	runTo(0, -61)
	-- Gem 2 hangs above the lift: jump straight up near the top of the ride.
	waitUntil("the lift to rise", function() return lift.transform.position.y > 7.9 end)
	jumpTo(0, -61)
	self:Check("gem 2 is above the lift", game.gems == 2, game.gems)
	-- Hop over while the lift is up and the shuttle waits at its near end (else ride another round).
	waitUntil("the shuttle to wait at the lift", function()
		steer(0, -62.3)
		return lift.transform.position.y > 8.1 and shuttleZ() > -67.3 and shuttleMover.velocity.z > -0.5
			and position().z < -62.1
	end, 1800)
	jumpTo(0, function() return shuttleZ() + 0.6 end)
	runTo(0, function() return shuttleZ() - 1.2 end)
	waitUntil("the shuttle to arrive", function()
		steer(0, shuttleZ() - 1.2)
		return shuttleZ() < -73.3
	end)
	jumpTo(0, -78.6)
	runTo(0.6, -80.2)
	self:Check("checkpoint 2 becomes the respawn point", math.abs(game.spawnPosition.z + 80.2) < 0.1, game.spawnPosition)

	-- ------------------------------------------------------------------ D: the hazard walkway
	runTo(0.6, -83.0)
	jumpTo(0.9, -86.0)
	runTo(0.9, -89.6)                              -- right of the first spikes
	runTo(-0.9, -89.9)                             -- then left of the second
	runTo(-0.9, -94.0)
	local saw, sawMover = moverOf("Saw")
	waitUntil("the saw to slide away", function()
		return saw.transform.position.x > 0.9 and sawMover.velocity.x > -0.05
	end)
	runTo(-0.9, -97.2)
	runTo(0, -97.8)
	-- The ball swings across the path: go when it is far out and still moving away.
	local ball = find("Swinging Ball"):FindDescendant("Ball")
	local lastX = ball.transform.position.x
	waitUntil("the spiked ball to swing away", function()
		local x = ball.transform.position.x
		local movingOut = x > lastX
		lastX = x
		return x > 2.2 and movingOut
	end)
	runTo(0, -101.1)
	jumpTo(0, -104.5)                              -- over the spikes in the middle
	runTo(0, -104.8)
	jumpTo(0, -107.7)

	-- ------------------------------------------------------------------ E: bounce pad, blobs and the goal
	stick = Vec2(0, 1)                             -- run into the pad
	waitUntil("the bounce pad", function() return player.verticalSpeed > 10 end, 120)
	-- Gem 3 floats beside the arc: steer right in the air, then back over the island.
	waitUntil("the flight past gem 3", function()
		steer(2.0, -112.2)
		return game.gems == 3 or position().z < -112.9
	end, 120)
	self:Check("gem 3 is beside the bounce pad's arc", game.gems == 3, game.gems)
	waitUntil("the landing on the high island", function()
		return steer(0, -116.5) < 0.5 and controller:IsGrounded()
	end, 300)
	self:Check("the bounce pad lifts her to the high island", math.abs(position().y - 13.2) < 0.1, position())
	runTo(0, -118.7)
	jumpTo(0, -122.9)
	local blob1, blob1Mover = moverOf("Blob 1")
	waitUntil("blob 1 to walk right", function()
		return blob1.transform.position.x > 0.9 and blob1Mover.velocity.x > -0.05
	end)
	runTo(-1.6, -124.3)
	runTo(-1.2, -126.0)
	local blob2, blob2Mover = moverOf("Blob 2")
	waitUntil("blob 2 to walk left", function()
		return blob2.transform.position.x < -0.9 and blob2Mover.velocity.x < 0.05
	end)
	runTo(1.6, -127.7)
	runTo(0.9, -129.6)
	jumpTo(2.6, -134.3)
	runTo(2.0, -136.0)
	jumpTo(-1.2, -139.7)
	runTo(-0.9, -141.5)
	jumpTo(0, -145.4)
	stick = Vec2(0, 1)                             -- through the ring
	waitUntil("the goal", function() return game.state == "Won" end, 300)
	stick = Vec2(0, 0)

	-- ------------------------------------------------------------------ the result
	self:Check("the level is won without losing a heart", game.hearts == game.lives, game.hearts)
	self:Check("all three gems are collected", game.gems == 3, game.gems)
	self:Check("most coins lie on the way", game.coins >= 30, game.coins)
	self:Check("the run earns three stars", game.stars == 3, game.stars .. " stars in " .. game.FormatTime(game.time))
	local menus = find("Menus")
	self:Check("the result screen is shown", menus:FindDescendant("Result Panel").active and menus:FindDescendant("Win Banner").active)
	self:Check("the result screen focuses its first button", UI.focused == menus:FindDescendant("Result Restart Button"),
		UI.focused and UI.focused.name)
	if Plugins.Has("SuperJump.RunStats") then      -- skipped where the C# plugin is not available
		local stats = Plugins.Call("SuperJump.RunStats")
		self:Check("the C# plugin measured the run", stats.Distance > 150 and stats.Jumps >= 20,
			string.format("%.1f m, %d jumps", stats.Distance, stats.Jumps))
	end
	-- (In the editor an earlier, faster run may already be stored: then that one stays.)
	local best = Prefs.GetNumber("bestTime." .. Scene.name)
	self:Check("the best time is saved", best ~= nil and best <= game.time, best)
end

return SelfTest
