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

	it("reports the statistics of the game's last frame", function()
		local stats = Graphics.stats
		expect(stats):toHaveType("table")
		for _, name in ipairs({ "drawCalls", "shadowDrawCalls", "batches", "instances", "triangles", "renderables", "visible" }) do
			expect(math.type(stats[name])):toBe("integer")
			expect(stats[name] >= 0):toBe(true)
		end
		expect(type(stats.instancing)):toBe("boolean")
		-- A new table per read.
		expect(rawequal(Graphics.stats, stats)):toBe(false)
	end)
end)
