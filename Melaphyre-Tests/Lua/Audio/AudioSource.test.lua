-- AudioSource methods (registered by the Audio module as component methods) called from Lua. The test
-- engine renders offline, so playback state advances with the scene's frames.

local function MakeSource(name, clip)
	local entity = Scene.CreateEntity(name)
	local source = entity:AddComponent("AudioSource")
	source.playOnAwake = false
	source.spatial = false
	source.clip = clip
	return source
end

describe("AudioSource methods", function()
	it("play, pause, resume, seek and stop a clip", function()
		local clip = Test.MakeAudioClip(2.0)
		local source = MakeSource("Speaker", clip)
		expect(source:IsPlaying()):toBe(false)

		source:Play()
		Test.StepFrames(1)
		expect(source:IsPlaying()):toBe(true)

		source:Pause()
		expect(source:IsPlaying()):toBe(false)
		source:UnPause()
		expect(source:IsPlaying()):toBe(true)

		source:SetTime(1.5)
		expect(source:GetTime()):toBeNear(1.5, 0.05)

		source:Stop()
		expect(source:IsPlaying()):toBe(false)
		expect(source:GetTime()):toBeNear(0, 1e-3)
	end)

	it("plays one-shots on top of the source", function()
		local clip = Test.MakeAudioClip(0.5)
		local source = MakeSource("OneShots", clip)
		source:PlayOneShot(clip, 0.5)
		Test.StepFrames(1)
		expect(source:IsPlaying()):toBe(false) -- one-shots do not count as the source's clip
		local ok = pcall(function() source:PlayOneShot(clip, 1) end)
		expect(ok):toBe(true)
		-- The volume scale is optional (an omitted argument used to fail "VolumeScale: ...").
		source:PlayOneShot(clip)
		expect(function() source:PlayOneShot(clip, "loud") end):toFail("VolumeScale")
	end)
end)
