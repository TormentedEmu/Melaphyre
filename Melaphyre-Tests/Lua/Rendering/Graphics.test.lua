-- Graphics: the process-wide quality settings and the game's frame statistics. The unit tests render
-- nothing, so the statistics are those of no frame (zeros).

describe("Graphics", function()
	it("switches instancing for comparisons", function()
		expect(Graphics.instancing):toBe(true)
		Graphics.instancing = false
		expect(Graphics.instancing):toBe(false)
		Graphics.instancing = true
		expect(Graphics.instancing):toBe(true)
	end)

	it("sets the LOD bias and the most detailed level, within their ranges", function()
		expect(Graphics.lodBias):toBeNear(1, 1e-6)
		expect(Graphics.maximumLODLevel):toBe(0)
		Graphics.lodBias = 2.5
		expect(Graphics.lodBias):toBeNear(2.5, 1e-6)
		Graphics.maximumLODLevel = 7
		expect(Graphics.maximumLODLevel):toBe(7)
		expect(function() Graphics.lodBias = 101 end):toFail("lodBias")
		expect(function() Graphics.lodBias = 0 / 0 end):toFail("lodBias")
		expect(function() Graphics.maximumLODLevel = -1 end):toFail("maximumLODLevel")
		expect(Graphics.lodBias):toBeNear(2.5, 1e-6)
		Graphics.lodBias = 1
		Graphics.maximumLODLevel = 0
	end)

	it("reports the statistics of the game's last frame", function()
		local stats = Graphics.stats
		expect(stats):toHaveType("table")
		for _, name in ipairs({ "drawCalls", "shadowDrawCalls", "batches", "instances", "triangles", "renderables", "visible", "lodGroups", "lodHidden" }) do
			expect(math.type(stats[name])):toBe("integer")
			expect(stats[name] >= 0):toBe(true)
		end
		expect(type(stats.instancing)):toBe("boolean")
		-- A new table per read.
		expect(rawequal(Graphics.stats, stats)):toBe(false)
	end)
end)
