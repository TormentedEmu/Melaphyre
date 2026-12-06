-- ParticleSystem (Docs/Design/Particles.md §8): every field through reflection and the methods the Particles
-- module registers. The scene simulates particles after the scripts, at 1/60 s per frame.

local made = {}

local function MakeEmitter(name)
	local entity = Scene.CreateEntity(name or "Emitter")
	made[#made + 1] = entity
	return entity, entity:AddComponent("ParticleSystem")
end

describe("ParticleSystem", function()
	afterEach(function()
		for _, entity in ipairs(made) do
			if entity.isValid then
				entity:Destroy()
			end
		end
		made = {}
		Test.StepFrames(1)
	end)

	it("plays on awake, emits at its rate and counts its particles", function()
		local _, ps = MakeEmitter()
		ps.rateOverTime = 30
		ps.seed = 3
		Test.StepFrames(60)
		expect(ps:IsPlaying()):toBe(true)
		expect(ps:IsEmitting()):toBe(true)
		expect(ps:IsAlive()):toBe(true)
		expect(ps:IsPaused()):toBe(false)
		expect(math.abs(ps.particleCount - 30) <= 1):toBe(true)
		expect(function() ps.particleCount = 3 end):toFail("ParticleSystem.particleCount is read-only")
	end)

	it("pauses, stops, clears, restarts, emits and simulates", function()
		local _, ps = MakeEmitter()
		-- Play on awake already started it when the component was added.
		expect(ps:IsPlaying()):toBe(true)
		ps:Stop(true)
		ps.rateOverTime = 60
		Test.StepFrames(10)
		expect(ps:IsPlaying()):toBe(false)
		expect(ps.particleCount):toBe(0)

		expect(ps:Emit(12)):toBe(12)
		expect(ps.particleCount):toBe(12)
		expect(function() ps:Emit(-1) end):toFail("Count must be between 0 and MaxParticles")
		ps:Clear()
		expect(ps.particleCount):toBe(0)

		ps:Play()
		Test.StepFrames(10)
		local count = ps.particleCount
		expect(count > 5):toBe(true)
		ps:Pause()
		expect(ps:IsPaused()):toBe(true)
		expect(ps:IsEmitting()):toBe(false)
		Test.StepFrames(10)
		expect(ps.particleCount):toBe(count)

		ps:Stop()
		expect(ps:IsPlaying()):toBe(false)
		expect(ps:IsAlive()):toBe(true)
		ps:Stop(true)
		expect(ps:IsAlive()):toBe(false)

		ps:Restart()
		ps:Simulate(1)
		expect(ps.particleCount >= 59):toBe(true)
		expect(function() ps:Simulate(-2) end):toFail("Seconds must be between 0")
	end)

	it("replays the same particles for the same seed", function()
		local _, first = MakeEmitter("First")
		local _, second = MakeEmitter("Second")
		for _, ps in ipairs({ first, second }) do
			ps.seed = 77
			ps.startSpeed = Vec2(1, 5)
			ps:Restart()
			ps:Simulate(0.5)
		end
		expect(second.particleCount):toBe(first.particleCount)
		second.seed = 78
		first:Restart()
		second:Restart()
		first:Simulate(2)
		second:Simulate(2)
		expect(first.particleCount > 0):toBe(true)
	end)

	it("reads and writes every field", function()
		local _, ps = MakeEmitter()
		ps.duration = 2.5
		ps.looping = false
		ps.prewarm = true
		ps.startDelay = Vec2(0.5, 1)
		ps.startLifetime = Vec2(1, 2)
		ps.startSpeed = Vec2(-1, 3)
		ps.startSize = Vec2(0.25, 0.5)
		ps.startRotation = Vec2(0, 90)
		ps.startColor = Color(1, 0.5, 0, 1)
		ps.randomStartColor = true
		ps.startColor2 = Color(0, 0, 1, 0.5)
		ps.gravityModifier = 0.5
		ps.simulationSpace = "World"
		ps.simulationSpeed = 2
		ps.updateMode = "UnscaledTime"
		ps.playOnAwake = false
		ps.maxParticles = 500
		ps.seed = 9
		ps.stopAction = "Disable"
		ps.rateOverTime = 25
		ps.rateOverDistance = 4
		ps.bursts = { { Time = 0.5, Count = 20, Cycles = 2, Interval = 0.25, Probability = 0.5 }, { Count = 3 } }
		ps.shape = "Box"
		ps.shapeEmitFrom = "Surface"
		ps.shapeRadius = 2
		ps.shapeAngle = 40
		ps.shapeArc = 180
		ps.shapeBoxSize = Vec3(1, 2, 3)
		ps.shapeRandomizeDirection = 0.25
		ps.velocityOverLifetimeEnabled = true
		ps.velocityOverLifetimeLinear = Vec3(0, 1, 0)
		ps.velocityOverLifetimeSpace = "World"
		ps.velocityOverLifetimeDrag = 0.5
		ps.colorOverLifetimeEnabled = true
		ps.colorOverLifetime = { { Time = 0, Color = Color(1, 1, 1, 1) }, { Time = 1, Color = Color(1, 0, 0, 0) } }
		ps.sizeOverLifetimeEnabled = true
		ps.sizeOverLifetime = { { Time = 0, Value = 0 }, { Time = 0.5, Value = 1 }, { Time = 1, Value = 0 } }
		ps.rotationOverLifetimeEnabled = true
		ps.rotationOverLifetime = Vec2(-90, 90)
		ps.noiseEnabled = true
		ps.noiseStrength = 2
		ps.noiseFrequency = 1.5
		ps.noiseScrollSpeed = 0.25
		ps.textureSheetEnabled = true
		ps.textureSheetStartFrame = 2
		ps.textureSheetFrameCount = 4
		ps.textureSheetTimeMode = "FPS"
		ps.textureSheetCycles = 2
		ps.textureSheetFPS = 12
		ps.textureSheetRandomStartFrame = true
		ps.renderMode = "StretchedBillboard"
		ps.texture = Assets.Find("Builtin/CircleTexture")
		ps.blendMode = "Additive"
		ps.intensity = 3
		ps.sortMode = "OldestInFront"
		ps.lengthScale = 1.5
		ps.speedScale = 0.25

		expect(ps.duration):toBe(2.5)
		expect(ps.looping):toBe(false)
		expect(ps.prewarm):toBe(true)
		expect(ps.startDelay):toBeNear(Vec2(0.5, 1), 1e-6)
		expect(ps.startLifetime):toBeNear(Vec2(1, 2), 1e-6)
		expect(ps.startSpeed):toBeNear(Vec2(-1, 3), 1e-6)
		expect(ps.startSize):toBeNear(Vec2(0.25, 0.5), 1e-6)
		expect(ps.startRotation):toBeNear(Vec2(0, 90), 1e-6)
		expect(ps.startColor):toBeNear(Color(1, 0.5, 0, 1), 1e-6)
		expect(ps.randomStartColor):toBe(true)
		expect(ps.startColor2):toBeNear(Color(0, 0, 1, 0.5), 1e-6)
		expect(ps.gravityModifier):toBe(0.5)
		expect(ps.simulationSpace):toBe("World")
		expect(ps.simulationSpeed):toBe(2)
		expect(ps.updateMode):toBe("UnscaledTime")
		expect(ps.playOnAwake):toBe(false)
		expect(ps.maxParticles):toBe(500)
		expect(ps.seed):toBe(9)
		expect(ps.stopAction):toBe("Disable")
		expect(ps.rateOverTime):toBe(25)
		expect(ps.rateOverDistance):toBe(4)
		expect(#ps.bursts):toBe(2)
		expect(ps.bursts[1].Count):toBe(20)
		expect(ps.bursts[1].Probability):toBe(0.5)
		expect(ps.bursts[2].Cycles):toBe(1)
		expect(ps.shape):toBe("Box")
		expect(ps.shapeEmitFrom):toBe("Surface")
		expect(ps.shapeRadius):toBe(2)
		expect(ps.shapeAngle):toBe(40)
		expect(ps.shapeArc):toBe(180)
		expect(ps.shapeBoxSize):toBeNear(Vec3(1, 2, 3), 1e-6)
		expect(ps.shapeRandomizeDirection):toBe(0.25)
		expect(ps.velocityOverLifetimeEnabled):toBe(true)
		expect(ps.velocityOverLifetimeLinear):toBeNear(Vec3(0, 1, 0), 1e-6)
		expect(ps.velocityOverLifetimeSpace):toBe("World")
		expect(ps.velocityOverLifetimeDrag):toBe(0.5)
		expect(ps.colorOverLifetimeEnabled):toBe(true)
		expect(#ps.colorOverLifetime):toBe(2)
		expect(ps.colorOverLifetime[2].Color):toBeNear(Color(1, 0, 0, 0), 1e-6)
		expect(ps.sizeOverLifetimeEnabled):toBe(true)
		expect(ps.sizeOverLifetime[2].Value):toBe(1)
		expect(ps.rotationOverLifetimeEnabled):toBe(true)
		expect(ps.rotationOverLifetime):toBeNear(Vec2(-90, 90), 1e-6)
		expect(ps.noiseEnabled):toBe(true)
		expect(ps.noiseStrength):toBe(2)
		expect(ps.noiseFrequency):toBe(1.5)
		expect(ps.noiseScrollSpeed):toBe(0.25)
		expect(ps.textureSheetEnabled):toBe(true)
		expect(ps.textureSheetStartFrame):toBe(2)
		expect(ps.textureSheetFrameCount):toBe(4)
		expect(ps.textureSheetTimeMode):toBe("FPS")
		expect(ps.textureSheetCycles):toBe(2)
		expect(ps.textureSheetFPS):toBe(12)
		expect(ps.textureSheetRandomStartFrame):toBe(true)
		expect(ps.renderMode):toBe("StretchedBillboard")
		expect(ps.texture.path):toBe("Builtin/CircleTexture")
		expect(ps.blendMode):toBe("Additive")
		expect(ps.intensity):toBe(3)
		expect(ps.sortMode):toBe("OldestInFront")
		expect(ps.lengthScale):toBe(1.5)
		expect(ps.speedScale):toBe(0.25)

		-- Out-of-range values are clamped; malformed records are errors that name the record.
		ps.startLifetime = Vec2(-5, 3)
		expect(ps.startLifetime.x):toBe(0)
		expect(function() ps.bursts = { { Cout = 3 } } end):toFail("unknown key 'Cout'")
		expect(function() ps.sizeOverLifetime = { { Time = 0 } } end):toFail("missing 'Value'")
	end)
end)
