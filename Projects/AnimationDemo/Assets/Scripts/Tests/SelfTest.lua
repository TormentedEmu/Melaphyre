-- SelfTest.lua: the in-game test run of the AnimationDemo (only in Assets/Scenes/SelfTest.scene):
--   Melaphyre-Runtime --project Projects/AnimationDemo --test --headless --scene Assets/Scenes/SelfTest.scene
-- Drives the player through its Drive/PressJump/PressAttack methods (the devices' stand-in) and checks
-- the animator states, root motion, the jump, the sword in the hand and the in-place dancer. Quits with
-- the number of failures, which becomes the process exit code.
local SelfTest = {}

local function Horizontal(vector)
	return Vec3(vector.x, 0, vector.z)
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

		Coroutine.WaitForFrames(2)
		local player = Scene.FindEntityByName("Player")
		local script = player and player:GetScript("Player")
		local animator = player and player:GetComponent("Animator")
		check("the player has its Animator and script", script ~= nil and animator ~= nil)
		if not (script and animator) then
			Application.Quit(failures)
			return
		end
		check("the player starts idle", animator:GetCurrentState() == "Idle", animator:GetCurrentState())

		local sword = Scene.FindEntityByName("Sword")
		local hand = animator:GetBone("hand_r")
		check("the sword is attached to the right hand", sword ~= nil and hand ~= nil and sword.parent == hand)
		if sword and hand then
			check("the sword stays in the hand", (sword.transform.position - hand.transform.position).magnitude < 0.3,
				(sword.transform.position - hand.transform.position).magnitude)
		end

		-- Walking: the Speed parameter crossfades Idle into Walk; root motion moves the character.
		local start = player.transform.position
		script:Drive(0, 1, false)
		Coroutine.WaitForSeconds(1.0)
		check("walking crossfades into Walk", animator:GetCurrentState() == "Walk", animator:GetCurrentState())
		local walkStart = player.transform.position
		Coroutine.WaitForSeconds(1.0)
		local walked = Horizontal(player.transform.position - walkStart).magnitude
		check("root motion walks the character about 1 m/s", walked > 0.6 and walked < 2.0, walked)
		if hand and sword then
			check("the sword follows the walking hand", (sword.transform.position - hand.transform.position).magnitude < 0.3)
		end

		-- Running is faster.
		script:Drive(0, 1, true)
		Coroutine.WaitForSeconds(0.8)
		check("holding run crossfades into Run", animator:GetCurrentState() == "Run", animator:GetCurrentState())
		local runStart = player.transform.position
		Coroutine.WaitForSeconds(1.0)
		local ran = Horizontal(player.transform.position - runStart).magnitude
		check("running covers more ground than walking", ran > walked * 1.5, string.format("%.2f vs %.2f", ran, walked))

		-- Releasing the input stops the character.
		script:Drive(0, 0, false)
		Coroutine.WaitForSeconds(1.2)
		check("releasing the input returns to Idle", animator:GetCurrentState() == "Idle", animator:GetCurrentState())
		local idleStart = player.transform.position
		Coroutine.WaitForSeconds(0.5)
		check("an idle character stays in place", Horizontal(player.transform.position - idleStart).magnitude < 0.05)
		check("the character went forward (away from the camera)", (player.transform.position - start).z < -1.0, player.transform.position.z)

		-- Turning: input to the right turns the character's face (+Z) towards +X.
		script:Drive(1, 0, false)
		Coroutine.WaitForSeconds(1.0)
		local facing = player.transform:TransformDirection(Vec3(0, 0, 1))
		check("the character turns towards the input", facing.x > 0.9, facing)
		script:Drive(0, 0, false)
		Coroutine.WaitForSeconds(1.0)

		-- Jumping: the trigger starts the jump, physics lifts the character, it lands back in Idle.
		local groundY = player.transform.position.y
		script:PressJump()
		Coroutine.WaitForFrames(2)
		local jumping = animator:GetCurrentState() == "JumpStart" or animator:GetNextState() == "JumpStart"
		check("the jump trigger starts the jump", jumping, animator:GetCurrentState() .. " -> " .. animator:GetNextState())
		local highest = groundY
		for _ = 1, 90 do
			Coroutine.WaitForFrames(1)
			highest = math.max(highest, player.transform.position.y)
		end
		check("the character leaves the ground", highest > groundY + 0.5, highest - groundY)
		Coroutine.WaitForSeconds(2.0)
		check("the character lands and returns to Idle", animator:GetCurrentState() == "Idle" and math.abs(player.transform.position.y - groundY) < 0.05,
			animator:GetCurrentState() .. string.format(" at %.3f", player.transform.position.y - groundY))

		-- Attacking with the sword.
		script:PressAttack()
		Coroutine.WaitForFrames(3)
		local attacking = animator:GetCurrentState() == "Attack" or animator:GetNextState() == "Attack"
		check("the attack trigger swings the sword", attacking, animator:GetCurrentState())
		Coroutine.WaitForSeconds(2.0)
		check("the attack returns to Idle", animator:GetCurrentState() == "Idle", animator:GetCurrentState())
		script:Drive(nil)

		-- The dancer plays an in-place clip (the standard file) without moving.
		local dancer = Scene.FindEntityByName("Dancer")
		local dancerAnimator = dancer and dancer:GetComponent("Animator")
		check("the dancer dances", dancerAnimator ~= nil and dancerAnimator:GetCurrentState() == "Dance")
		if dancer then
			check("the dancer stays in place", Horizontal(dancer.transform.position - Vec3(3, 0, -3)).magnitude < 1e-3)
		end

		-- The HUD reads the animator.
		local hud = Scene.FindEntityByName("HUD")
		local hudText = hud and hud:GetComponent("TextRenderer").text or ""
		check("the HUD shows the animator state", hudText:find("State: Idle", 1, true) ~= nil, hudText)

		-- The beacon bobs with a yoyo tween.
		local beacon = Scene.FindEntityByName("Beacon")
		if beacon then
			local y0 = beacon.transform.position.y
			Coroutine.WaitForSeconds(0.4)
			check("the beacon bobs (tweens)", math.abs(beacon.transform.position.y - y0) > 0.01)
		else
			check("the beacon exists", false)
		end

		Debug.Log(string.format("Self test finished: %d failure(s)", failures))
		Application.Quit(failures)
	end)
end

return SelfTest
