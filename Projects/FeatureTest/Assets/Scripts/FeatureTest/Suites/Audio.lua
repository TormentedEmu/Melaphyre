-- Audio: one-shots, the master volume, AudioSource playback and fields, and the listener. Headless runs
-- mix offline at game speed, so playback state advances with the frames.
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect, afterEach = T.describe, T.it, T.expect, T.afterEach

local BlipPath = "Assets/Audio/Blip.wav"
local made = {}

local function MakeSource(name, clip)
	local entity = Scene.CreateEntity(name)
	made[#made + 1] = entity
	local source = entity:AddComponent("AudioSource")
	source.playOnAwake = false
	source.spatial = false
	source.volume = 0.2
	source.clip = clip
	return source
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

describe("Audio", function()
	afterEach(DestroyMade)

	it("plays clips at a point and as 2D one-shots", function()
		local clip = Assets.Find(BlipPath)
		expect(clip.type):toBe("AudioClip")
		Audio.PlayClipAtPoint(clip, Vec3(1, 2, 3), 0.2)
		Audio.PlayClipAtPoint(BlipPath, Vec3(0, 0, 0))
		Audio.PlayOneShot(clip, 0.2)
		Audio.PlayOneShot(clip.id, 0.1)
		Coroutine.WaitForFrames(1)
		expect(function() Audio.PlayOneShot("Assets/Audio/Missing.wav") end):toFail("no audio clip at 'Assets/Audio/Missing.wav'")
		expect(function() Audio.PlayOneShot(clip, 2) end):toFail("between 0 and 1")
	end)

	it("reads and sets the master volume", function()
		local volume = Audio.masterVolume
		expect(volume >= 0 and volume <= 1):toBe(true)
		Audio.masterVolume = 0.5
		expect(Audio.masterVolume):toBeNear(0.5, 1e-6)
		Audio.masterVolume = volume
		expect(function() Audio.masterVolume = 1.5 end):toFail("between 0 and 1")
	end)
end)

describe("AudioSource", function()
	afterEach(DestroyMade)

	it("plays, pauses, resumes, seeks and stops a clip", function()
		local source = MakeSource("FeatureTest Speaker", Assets.Find(BlipPath))
		source.loop = true
		expect(source:IsPlaying()):toBe(false)
		source:Play()
		Coroutine.WaitForFrames(1)
		expect(source:IsPlaying()):toBe(true)
		source:Pause()
		expect(source:IsPlaying()):toBe(false)
		source:UnPause()
		expect(source:IsPlaying()):toBe(true)
		source:SetTime(0.1)
		expect(source:GetTime()):toBeNear(0.1, 0.05)
		source:PlayOneShot(Assets.Find(BlipPath), 0.5)
		source:Stop()
		expect(source:IsPlaying()):toBe(false)
		expect(source:GetTime()):toBeNear(0, 1e-3)
	end)

	it("finishes a clip that does not loop", function()
		local source = MakeSource("Short Speaker", Assets.Find(BlipPath))
		source:Play()
		Coroutine.WaitForFrames(1)
		expect(source:IsPlaying()):toBe(true)
		Coroutine.WaitForSeconds(0.6)
		expect(source:IsPlaying()):toBe(false)
	end)

	it("reads and writes every field", function()
		local source = MakeSource("Field Speaker", nil)
		expect(source.clip):toBeNil()
		source.clip = Assets.Find("Assets/Audio/Tone.ogg")
		source.volume = 0.25
		source.pitch = 1.5
		source.loop = true
		source.playOnAwake = true
		source.spatial = true
		source.minDistance = 2
		source.maxDistance = 40
		source.rolloff = "Linear"
		source.dopplerLevel = 0.5
		expect(source.clip.path):toBe("Assets/Audio/Tone.ogg")
		expect(source.volume):toBe(0.25)
		expect(source.pitch):toBe(1.5)
		expect(source.loop):toBe(true)
		expect(source.playOnAwake):toBe(true)
		expect(source.spatial):toBe(true)
		expect(source.minDistance):toBe(2)
		expect(source.maxDistance):toBe(40)
		expect(source.rolloff):toBe("Linear")
		expect(source.dopplerLevel):toBe(0.5)
	end)
end)

describe("AudioListener", function()
	it("scales the scene's volume", function()
		local listener = Scene.FindEntityByName("Main Camera"):GetComponent("AudioListener")
		expect(listener.volume):toBe(1)
		listener.volume = 0.5
		expect(listener.volume):toBe(0.5)
		listener.volume = 1
	end)
end)
