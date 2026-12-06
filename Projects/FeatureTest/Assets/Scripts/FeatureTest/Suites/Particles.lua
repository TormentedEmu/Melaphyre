-- Particles: the ParticleSystem component (every field and method) on the authored "Particle Effect" (a looping
-- additive cone with a burst, colour and size over lifetime) and on emitters the tests make. Particles simulate
-- after the scripts, one fixed step per frame.
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect, afterEach = T.describe, T.it, T.expect, T.afterEach

local made = {}

local function MakeEmitter(name)
	local entity = Scene.CreateEntity(name)
	made[#made + 1] = entity
	entity.transform.position = Vec3(120, 0, 0)
	local ps = entity:AddComponent("ParticleSystem")
	-- Play on awake started it; each test decides when it plays.
	ps:Stop(true)
	return entity, ps
end

local function DestroyMade()
	for _, entity in ipairs(made) do
		if entity.isValid then
			entity:Destroy()
		end
	end
	made = {}
	Coroutine.WaitForFrames(1)
end

describe("Particles", function()
	afterEach(DestroyMade)

	it("the authored effect plays on awake with its burst, curve and gradient", function()
		local ps = Scene.FindEntityByName("Particle Effect"):GetComponent("ParticleSystem")
		Coroutine.WaitForFrames(10)
		expect(ps:IsPlaying()):toBe(true)
		expect(ps:IsEmitting()):toBe(true)
		expect(ps:IsAlive()):toBe(true)
		expect(ps.particleCount >= 10):toBe(true)
		expect(ps.blendMode):toBe("Additive")
		expect(#ps.bursts):toBe(1)
		expect(ps.bursts[1].Count):toBe(10)
		expect(ps.colorOverLifetime[2].Color):toBeNear(Color(1, 0.2, 0, 0), 1e-6)
		expect(ps.sizeOverLifetime[2].Value):toBe(0.25)
		expect(ps.texture.path):toBe("Builtin/ParticleTexture")
	end)

	it("plays, pauses, stops, clears, restarts, emits and simulates", function()
		local _, ps = MakeEmitter("Playback Emitter")
		expect(ps:IsPlaying()):toBe(false)
		ps.rateOverTime = 60
		expect(ps:Emit(8)):toBe(8)
		expect(ps.particleCount):toBe(8)
		expect(function() ps:Emit(ps.maxParticles + 1) end):toFail("Count must be between 0 and MaxParticles")
		ps:Clear()
		expect(ps.particleCount):toBe(0)

		ps:Play()
		Coroutine.WaitForFrames(30)
		local count = ps.particleCount
		expect(count >= 28):toBe(true)
		ps:Pause()
		expect(ps:IsPaused()):toBe(true)
		expect(ps:IsEmitting()):toBe(false)
		Coroutine.WaitForFrames(10)
		expect(ps.particleCount):toBe(count)
		ps:Play()
		expect(ps:IsPaused()):toBe(false)

		ps:Stop()
		expect(ps:IsPlaying()):toBe(false)
		expect(ps:IsAlive()):toBe(true)
		ps:Stop(true)
		expect(ps:IsAlive()):toBe(false)

		ps:Restart()
		ps:Simulate(0.5)
		expect(ps.particleCount >= 29):toBe(true)
		expect(function() ps:Simulate(-1) end):toFail("Seconds must be between 0")
	end)

	it("a finished one-shot destroys its entity (StopAction Destroy)", function()
		local entity, ps = MakeEmitter("One Shot")
		ps.looping = false
		ps.duration = 0.1
		ps.rateOverTime = 0
		ps.bursts = { { Count = 5 } }
		ps.startLifetime = Vec2(0.2, 0.2)
		ps.stopAction = "Destroy"
		ps:Play()
		Coroutine.WaitForFrames(2)
		expect(ps.particleCount):toBe(5)
		Coroutine.WaitForFrames(30)
		expect(entity.isValid):toBe(false)
	end)

	it("reads and writes every field", function()
		local _, ps = MakeEmitter("Field Emitter")
		ps.duration = 3
		ps.looping = false
		ps.prewarm = true
		ps.startDelay = Vec2(0.25, 0.5)
		ps.startLifetime = Vec2(1, 2)
		ps.startSpeed = Vec2(2, 4)
		ps.startSize = Vec2(0.1, 0.3)
		ps.startRotation = Vec2(0, 180)
		ps.startColor = Color(0.2, 0.6, 1, 1)
		ps.randomStartColor = true
		ps.startColor2 = Color(1, 1, 1, 0.5)
		ps.gravityModifier = -0.25
		ps.simulationSpace = "World"
		ps.simulationSpeed = 1.5
		ps.updateMode = "UnscaledTime"
		ps.playOnAwake = false
		ps.maxParticles = 300
		ps.seed = 21
		ps.stopAction = "None"
		ps.rateOverTime = 12
		ps.rateOverDistance = 3
		ps.bursts = { { Time = 1, Count = 4, Cycles = 0, Interval = 0.5, Probability = 1 } }
		ps.shape = "Hemisphere"
		ps.shapeEmitFrom = "Surface"
		ps.shapeRadius = 0.5
		ps.shapeAngle = 35
		ps.shapeArc = 90
		ps.shapeBoxSize = Vec3(2, 1, 2)
		ps.shapeRandomizeDirection = 0.5
		ps.velocityOverLifetimeEnabled = true
		ps.velocityOverLifetimeLinear = Vec3(1, 0, 0)
		ps.velocityOverLifetimeSpace = "World"
		ps.velocityOverLifetimeDrag = 1
		ps.colorOverLifetimeEnabled = false
		ps.colorOverLifetime = { { Time = 0.5, Color = Color(0, 1, 0, 1) } }
		ps.sizeOverLifetimeEnabled = false
		ps.sizeOverLifetime = { { Time = 0, Value = 2 }, { Time = 1, Value = 1 } }
		ps.rotationOverLifetimeEnabled = true
		ps.rotationOverLifetime = Vec2(30, 60)
		ps.noiseEnabled = true
		ps.noiseStrength = 0.5
		ps.noiseFrequency = 2
		ps.noiseScrollSpeed = 1
		ps.textureSheetEnabled = true
		ps.textureSheetStartFrame = 1
		ps.textureSheetFrameCount = 3
		ps.textureSheetTimeMode = "Lifetime"
		ps.textureSheetCycles = 2
		ps.textureSheetFPS = 24
		ps.textureSheetRandomStartFrame = true
		ps.renderMode = "VerticalBillboard"
		ps.texture = nil
		ps.blendMode = "Alpha"
		ps.intensity = 1.5
		ps.sortMode = "YoungestInFront"
		ps.lengthScale = 3
		ps.speedScale = 0.5

		expect(ps.duration):toBe(3)
		expect(ps.looping):toBe(false)
		expect(ps.prewarm):toBe(true)
		expect(ps.startDelay):toBeNear(Vec2(0.25, 0.5), 1e-6)
		expect(ps.startLifetime):toBeNear(Vec2(1, 2), 1e-6)
		expect(ps.startSpeed):toBeNear(Vec2(2, 4), 1e-6)
		expect(ps.startSize):toBeNear(Vec2(0.1, 0.3), 1e-6)
		expect(ps.startRotation):toBeNear(Vec2(0, 180), 1e-6)
		expect(ps.startColor):toBeNear(Color(0.2, 0.6, 1, 1), 1e-6)
		expect(ps.randomStartColor):toBe(true)
		expect(ps.startColor2):toBeNear(Color(1, 1, 1, 0.5), 1e-6)
		expect(ps.gravityModifier):toBe(-0.25)
		expect(ps.simulationSpace):toBe("World")
		expect(ps.simulationSpeed):toBe(1.5)
		expect(ps.updateMode):toBe("UnscaledTime")
		expect(ps.playOnAwake):toBe(false)
		expect(ps.maxParticles):toBe(300)
		expect(ps.seed):toBe(21)
		expect(ps.stopAction):toBe("None")
		expect(ps.particleCount):toBe(0)
		expect(ps.rateOverTime):toBe(12)
		expect(ps.rateOverDistance):toBe(3)
		expect(ps.bursts[1].Cycles):toBe(0)
		expect(ps.shape):toBe("Hemisphere")
		expect(ps.shapeEmitFrom):toBe("Surface")
		expect(ps.shapeRadius):toBe(0.5)
		expect(ps.shapeAngle):toBe(35)
		expect(ps.shapeArc):toBe(90)
		expect(ps.shapeBoxSize):toBeNear(Vec3(2, 1, 2), 1e-6)
		expect(ps.shapeRandomizeDirection):toBe(0.5)
		expect(ps.velocityOverLifetimeEnabled):toBe(true)
		expect(ps.velocityOverLifetimeLinear):toBeNear(Vec3(1, 0, 0), 1e-6)
		expect(ps.velocityOverLifetimeSpace):toBe("World")
		expect(ps.velocityOverLifetimeDrag):toBe(1)
		expect(ps.colorOverLifetimeEnabled):toBe(false)
		expect(ps.colorOverLifetime[1].Time):toBe(0.5)
		expect(ps.sizeOverLifetimeEnabled):toBe(false)
		expect(ps.sizeOverLifetime[1].Value):toBe(2)
		expect(ps.rotationOverLifetimeEnabled):toBe(true)
		expect(ps.rotationOverLifetime):toBeNear(Vec2(30, 60), 1e-6)
		expect(ps.noiseEnabled):toBe(true)
		expect(ps.noiseStrength):toBe(0.5)
		expect(ps.noiseFrequency):toBe(2)
		expect(ps.noiseScrollSpeed):toBe(1)
		expect(ps.textureSheetEnabled):toBe(true)
		expect(ps.textureSheetStartFrame):toBe(1)
		expect(ps.textureSheetFrameCount):toBe(3)
		expect(ps.textureSheetTimeMode):toBe("Lifetime")
		expect(ps.textureSheetCycles):toBe(2)
		expect(ps.textureSheetFPS):toBe(24)
		expect(ps.textureSheetRandomStartFrame):toBe(true)
		expect(ps.renderMode):toBe("VerticalBillboard")
		expect(ps.texture):toBeNil()
		expect(ps.blendMode):toBe("Alpha")
		expect(ps.intensity):toBe(1.5)
		expect(ps.sortMode):toBe("YoungestInFront")
		expect(ps.lengthScale):toBe(3)
		expect(ps.speedScale):toBe(0.5)
		expect(function() ps.particleCount = 1 end):toFail("read-only")
	end)
end)
