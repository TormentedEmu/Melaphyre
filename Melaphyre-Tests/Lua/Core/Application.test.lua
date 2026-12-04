describe("Application", function()
	it("describes the host", function()
		expect(Application.isEditor):toBe(false)
		Test.SetEditor(true)
		expect(Application.isEditor):toBe(true)
		Test.SetEditor(false)
		local platform = Application.platform
		expect(platform == "Windows" or platform == "Linux" or platform == "macOS"):toBe(true)
		expect(Application.isPlaying):toBe(true)
	end)

	it("reports the engine version", function()
		expect(string.match(Application.version, "^%d+%.%d+%.%d+$")):toBeTruthy()
		expect(function() Application.version = "2.0.0" end):toFail("read-only")
	end)

	it("records the target frame rate for the host", function()
		expect(Application.targetFrameRate):toBe(-1)
		Application.targetFrameRate = 30
		expect(Application.targetFrameRate):toBe(30)
		expect(function() Application.targetFrameRate = 0 end):toFail("must be -1 (no cap) or between 1 and 1000 (got 0)")
		expect(function() Application.targetFrameRate = 5000 end):toFail("between 1 and 1000")
		expect(function() Application.targetFrameRate = 2.5 end):toFail()
		Application.targetFrameRate = -1
		expect(Application.targetFrameRate):toBe(-1)
	end)

	it("forwards quit requests to the host", function()
		Application.Quit()
		expect(Test.QuitRequests()):toBe(1)
	end)
end)
