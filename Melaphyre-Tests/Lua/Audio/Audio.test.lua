-- The Audio namespace: sounds the scene owns and the master volume. The test engine renders offline,
-- so the scene's voice count shows what was started.

describe("Audio", function()
	it("plays clips at a point and as 2D one-shots", function()
		local clip = Test.MakeAudioClip(1.0)
		local before = Test.VoiceCount()
		Audio.PlayClipAtPoint(clip, Vec3(1, 2, 3), 0.5)
		Audio.PlayClipAtPoint(clip.id, Vec3(0, 0, 0))
		Audio.PlayOneShot(clip)
		Audio.PlayOneShot(clip.id, 0.25)
		expect(Test.VoiceCount()):toBe(before + 4)
	end)

	it("rejects missing clips, other assets and invalid volumes", function()
		local clip = Test.MakeAudioClip(0.5)
		expect(function() Audio.PlayOneShot("Assets/Audio/Missing.wav") end):toFail("no audio clip at 'Assets/Audio/Missing.wav'")
		expect(function() Audio.PlayOneShot("Builtin/Cube") end):toFail("expects an AudioClip (got a StaticMesh)")
		expect(function() Audio.PlayOneShot("0") end):toFail("no audio clip at '0'")
		expect(function() Audio.PlayOneShot(42) end):toFail("expects an asset path")
		expect(function() Audio.PlayOneShot(clip, 2) end):toFail("between 0 and 1")
		expect(function() Audio.PlayClipAtPoint(clip, Vec3(0, 0, 0), -1) end):toFail("between 0 and 1")
		expect(function() Audio.PlayClipAtPoint(clip, Vec3(0 / 0, 0, 0)) end):toFail("not finite")
	end)

	it("reads and sets the master volume", function()
		local volume = Audio.masterVolume
		expect(volume >= 0 and volume <= 1):toBe(true)
		Audio.masterVolume = 0.5
		expect(Audio.masterVolume):toBeNear(0.5, 1e-6)
		expect(function() Audio.masterVolume = 1.5 end):toFail("between 0 and 1")
		expect(function() Audio.masterVolume = 0 / 0 end):toFail("between 0 and 1")
		Audio.masterVolume = volume
	end)
end)
