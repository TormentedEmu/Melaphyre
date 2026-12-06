-- SelfTest.lua: the EffectsDemo's in-game test run (only in Assets/Scenes/SelfTest.scene, a copy of Main.scene
-- with this behaviour):
--   Melaphyre-Runtime --project Projects/EffectsDemo/EffectsDemo.mproj --test --headless --scene Assets/Scenes/SelfTest.scene
-- Checks that every looping effect plays within its budget, that the orb's trail comes from its motion alone,
-- that the explosion bursts, replays the same burst and ends, that effects switch off and on again, and quits
-- with the number of failures as the exit code.
local SelfTest = {}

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
		local function system(name)
			return Scene.FindEntityByName(name):GetComponent("ParticleSystem")
		end

		-- Two seconds at the test run's fixed 1/60 s per frame.
		Coroutine.WaitForFrames(120)
		for _, name in ipairs({ "Fire", "Smoke", "Sparks", "Magic Orb" }) do
			local particles = system(name)
			check(name .. " plays on awake", particles:IsPlaying() and particles:IsEmitting())
			check(name .. " has particles", particles.particleCount > 0, particles.particleCount)
			check(name .. " stays within its MaxParticles", particles.particleCount <= particles.maxParticles, particles.particleCount)
		end
		local fire = system("Fire").particleCount
		check("the fire holds 30 to 70 particles (60 a second living 0.6 to 1 s)", fire >= 30 and fire <= 70, fire)
		local orb = system("Magic Orb")
		check("the orb's trail emits by distance only", orb.rateOverTime == 0 and orb.rateOverDistance > 0 and orb.particleCount > 10, orb.particleCount)

		-- The explosion waits for Space; the showcase sets it off.
		local explosion = system("Explosion")
		local smoke = system("Explosion Smoke")
		check("the explosion waits for Space", not explosion:IsPlaying() and explosion.particleCount == 0)
		local showcase = Scene.FindEntityByName("Showcase"):GetScript("Showcase")
		showcase:Explode()
		Coroutine.WaitForFrames(6)
		check("Space bursts 80 sparks", explosion.particleCount == 80, explosion.particleCount)
		check("and 12 puffs of smoke", smoke.particleCount == 12, smoke.particleCount)
		Coroutine.WaitForFrames(180)
		check("the explosion is over after three seconds", not explosion:IsAlive() and not smoke:IsAlive(), explosion.particleCount + smoke.particleCount)
		showcase:Explode()
		Coroutine.WaitForFrames(6)
		check("a second explosion replays the same burst", explosion.particleCount == 80 and smoke.particleCount == 12, explosion.particleCount)
		check("two explosions were counted", showcase.explosions == 2, showcase.explosions)

		-- Switching an effect off clears it; switching it on replays it on awake.
		showcase:Toggle(1)
		Coroutine.WaitForFrames(1)
		check("1 switches the fire off and clears it", not Scene.FindEntityByName("Fire").active and system("Fire").particleCount == 0)
		showcase:Toggle(1)
		Coroutine.WaitForFrames(30)
		check("1 again switches it back on", system("Fire"):IsPlaying() and system("Fire").particleCount > 0, system("Fire").particleCount)

		Debug.Log("EffectsDemo self-test finished with " .. failures .. " failure(s)")
		Application.Quit(failures)
	end)
end

return SelfTest
