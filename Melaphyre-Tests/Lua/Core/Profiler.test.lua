-- Profiler: markers around script code pair inside one callback (mismatches are errors that name both
-- samples), Sample returns the function's results and ends its sample on errors too, and the recording
-- switch and the last frame's times are readable.

describe("Profiler", function()
	it("pairs samples and reports mismatches", function()
		Profiler.BeginSample("Outer")
		Profiler.BeginSample("Inner")
		Profiler.EndSample("Inner")
		expect(function() Profiler.EndSample("Inner") end):toFail("the innermost open sample is 'Outer'")
		Profiler.EndSample()
		expect(function() Profiler.EndSample() end):toFail("no sample is open")
	end)

	it("refuses names that are empty or too long", function()
		expect(function() Profiler.BeginSample("") end):toFail("1 to 256 characters")
		expect(function() Profiler.BeginSample(string.rep("x", 300)) end):toFail("1 to 256 characters")
		expect(function() Profiler.EndSample("") end):toFail("1 to 256 characters")
	end)

	it("samples a function and returns its results", function()
		local sum, product = Profiler.Sample("Arithmetic", function(x, y) return x + y, x * y end, 3, 4)
		expect(sum):toBe(7)
		expect(product):toBe(12)
		expect(function() Profiler.Sample("Fails", function() error("boom") end) end):toFail("boom")
		-- The failed call's sample ended: nothing is left open.
		expect(function() Profiler.EndSample() end):toFail("no sample is open")
		expect(function() Profiler.Sample(5, function() end) end):toFail("must be a string")
		expect(function() Profiler.Sample("Bad", 5) end):toFail("must be a function")
	end)

	it("switches recording and reads the last frame's times", function()
		local was = Profiler.enabled
		Profiler.enabled = true
		expect(Profiler.enabled):toBe(true)
		Profiler.enabled = false
		expect(Profiler.enabled):toBe(false)
		Profiler.enabled = was
		local cpu, gpu = Profiler.lastCpuFrameTime, Profiler.lastGpuFrameTime
		expect(cpu == nil or type(cpu) == "number"):toBe(true)
		expect(gpu == nil or type(gpu) == "number"):toBe(true)
	end)
end)
