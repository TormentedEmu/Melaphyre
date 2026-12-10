-- SelfTest.lua: the GameplayDemo's in-game test run (only in Assets/Scenes/SelfTest.scene, a copy of
-- Main.scene with this behaviour):
--   Melaphyre-Runtime --project Projects/GameplayDemo/GameplayDemo.mproj --test --headless --scene Assets/Scenes/SelfTest.scene
-- Drives the player through its script (the game player has no injected input), checks the patrolling and
-- chasing agents, the door and the chain joints, the pause menu's volume sliders on the mixer's buses and the
-- Jump binding, and quits with the number of failures as the exit code.
local SelfTest = {}

local function Find(name)
	return Scene.FindEntityByName(name)
end

local function Distance(a, b)
	return (a.transform.position - b.transform.position).magnitude
end

function SelfTest:OnStart()
	self:StartCoroutine(function()
		local failures = 0
		local function check(name, ok, detail)
			if ok then
				Debug.Log("PASS " .. name)
			else
				failures = failures + 1
				Debug.LogError("FAIL " .. name .. (detail ~= nil and (": " .. tostring(detail)) or ""))
			end
		end

		InputActions.ResetBindingOverrides()
		Coroutine.WaitForFrames(2)
		local player = Find("Player")
		local hunter = Find("Hunter")
		local patroller = Find("Patroller")
		local game = Find("Game"):GetScript("Game")
		check("the level has a baked navmesh", NavMesh.HasNavMesh())
		check("the pause menu starts hidden", not Find("Pause Canvas").active)

		-- The player walks and jumps through its CharacterController.
		local driver = player:GetScript("Player")
		check("the input actions are the project's", InputActions.GetActionType("Move") == "Vector2" and InputActions.GetBindings("Jump")[1].path == "Keyboard/Space")
		local start = player.transform.position
		driver:Drive(1, 0, false)
		Coroutine.WaitForSeconds(0.5)
		driver:Drive(0, 0, false)
		Coroutine.WaitForFrames(2)
		check("the player walks", player.transform.position.x > start.x + 1.5, player.transform.position)
		driver:Drive(0, 0, true)
		Coroutine.WaitForFrames(8)
		check("the player jumps", player.transform.position.y > start.y + 0.3, player.transform.position.y)
		Coroutine.WaitForSeconds(1.5)
		check("the player lands again", math.abs(player.transform.position.y - start.y) < 0.2, player.transform.position.y)
		driver:Drive(nil)

		-- The patroller walks its route.
		local patrol = patroller:GetScript("Patrol")
		local waited = 0
		while patrol.reached < 2 and waited < 20 do
			Coroutine.WaitForSeconds(0.25)
			waited = waited + 0.25
		end
		check("the patroller reaches its waypoints", patrol.reached >= 2, patrol.reached)

		-- The hunter guards its post until it sees the player, then chases.
		local hunterScript = hunter:GetScript("Hunter")
		check("the hunter starts at its post", not hunterScript.chasing)
		player.transform.position = hunter.transform.position + Vec3(-6, 0, 0)
		Coroutine.WaitForSeconds(0.5)
		check("the hunter sees the player", hunterScript.chasing)
		local before = Distance(hunter, player)
		Coroutine.WaitForSeconds(1.0)
		check("the hunter closes in", Distance(hunter, player) < before - 1, Distance(hunter, player))
		check("its agent walks a path", hunter:GetComponent("NavMeshAgent").hasPath or Distance(hunter, player) < 2)
		-- Behind the shed's walls the hunter loses sight and walks back to its post.
		player.transform.position = Find("Hide Spot").transform.position
		Coroutine.WaitForSeconds(1)
		check("out of sight, the hunter heads home", not hunterScript.chasing)

		-- The door: a hinge motor opens it while the player stands in its sensor.
		local door = Find("Door"):GetComponent("HingeJoint")
		check("the door starts closed", math.abs(door:GetAngle()) < 5, door:GetAngle())
		player.transform.position = Find("Door Sensor").transform.position
		Coroutine.WaitForSeconds(1.5)
		check("the door swings open for the player", math.abs(door:GetAngle()) > 60, door:GetAngle())
		player.transform.position = Find("Player Start").transform.position
		Coroutine.WaitForSeconds(2)
		check("the door swings shut behind them", math.abs(door:GetAngle()) < 10, door:GetAngle())

		-- The chain: point joints keep its links together while it swings.
		local tail = Find("Chain Link 6")
		local first = tail.transform.position
		local swing = 0
		for _ = 1, 10 do   -- the furthest it gets: after a whole swing it is back where it started
			Coroutine.WaitForSeconds(0.1)
			swing = math.max(swing, (tail.transform.position - first).magnitude)
		end
		check("the chain swings", swing > 0.05, swing)
		local apart = Distance(Find("Chain Link 1"), Find("Chain Link 2"))
		check("the chain's links stay together", math.abs(apart - 0.6) < 0.1, apart)

		-- The pause menu (the Pause action: Escape or Start): the sliders set the buses' volumes in decibels.
		game:SetPaused(true)
		Coroutine.WaitForFrames(1)
		check("the pause menu opens and stops time", Find("Pause Canvas").active and Time.timeScale == 0)
		check("the player's actions are off while paused", not InputActions.IsMapEnabled("Player") and InputActions.IsMapEnabled("Menu"))
		Find("Music Slider"):GetComponent("Slider").value = 0.5
		Find("Effects Slider"):GetComponent("Slider").value = 0.25
		Coroutine.WaitForFrames(1)
		check("the music slider sets the Music bus", math.abs(AudioMixer.GetVolume("Music") - AudioMixer.LinearToDecibels(0.5)) < 0.01, AudioMixer.GetVolume("Music"))
		check("the effects slider sets the Effects bus", math.abs(AudioMixer.GetEffectiveGain("Effects") - 0.25) < 0.01, AudioMixer.GetEffectiveGain("Effects"))
		check("the music source plays on the Music bus", Find("Music"):GetComponent("AudioSource").outputBus == "Music")

		-- Rebinding Jump: the menu's button waits for the next key (Backspace cancels); a rebound slot shows up
		-- in the menu.
		game:StartRebind()
		Coroutine.WaitForFrames(1)
		check("the rebind button waits for a key", InputActions.rebindStatus == "Waiting" and Find("Jump Label"):GetComponent("TextRenderer").text == "Jump: press a key...")
		InputActions.CancelRebind()
		Coroutine.WaitForFrames(1)
		check("a cancelled rebind keeps Space", InputActions.rebindStatus == "Cancelled" and Find("Jump Label"):GetComponent("TextRenderer").text == "Jump: Space",
			Find("Jump Label"):GetComponent("TextRenderer").text)
		InputActions.SetBindingOverride("Jump", 1, "Keyboard/J")
		game:UpdateJumpLabel()
		check("a rebound Jump shows its key", Find("Jump Label"):GetComponent("TextRenderer").text == "Jump: J", Find("Jump Label"):GetComponent("TextRenderer").text)
		game:SetPaused(false)
		Coroutine.WaitForFrames(1)
		check("resuming hides the menu and restarts time", not Find("Pause Canvas").active and Time.timeScale == 1 and InputActions.IsMapEnabled("Player"))
		InputActions.ResetBindingOverrides()
		AudioMixer.SetVolume("Music", -6)
		AudioMixer.SetVolume("Effects", 0)

		Debug.Log(string.format("GameplayDemo self-test: %d failure(s)", failures))
		Application.Quit(failures)
	end)
end

return SelfTest
