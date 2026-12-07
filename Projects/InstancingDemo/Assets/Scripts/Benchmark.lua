-- Benchmark.lua: measures the field (only in Assets/Scenes/Benchmark.scene, whose camera stands still).
-- After `warmup` frames it averages the frame time over `frames` frames, logs one "BENCH" line and quits.
-- Run it with a Release build (the project turns VSync off; Docs/Design/Instancing.md §7):
--   Melaphyre-Runtime --project Projects/InstancingDemo/InstancingDemo.mproj --scene Assets/Scenes/Benchmark.scene
-- Change the Field's count, and these properties, to compare.
local Benchmark = {}

Benchmark.Properties = {
	field = { type = "Entity" },
	warmup = 120,
	frames = 300,
	instancing = true,
	lodGroups = true, -- false: every object without its LOD group, at LOD 0 (the field without LOD)
	churn = false, -- true: one unrelated entity created and one destroyed every frame (spawned effects)
}

function Benchmark:OnCreate()
	Graphics.instancing = self.instancing
	self.frame = 0
	self.total = 0.0
end

function Benchmark:OnStart()
	if self.lodGroups then
		return
	end
	-- The field spawned in its OnCreate: keep LOD 0 of every object and drop the groups.
	for _, object in ipairs(self.field:GetScript("Field").objects) do
		object:RemoveComponent("LODGroup")
		for _, child in ipairs(object:GetChildren()) do
			if not child.name:find("_LOD0$") then
				child.active = false
			end
		end
	end
end

function Benchmark:OnUpdate()
	if self.churn then
		if self.spawned and self.spawned.isValid then
			self.spawned:Destroy()
		end
		self.spawned = Scene.CreateEntity("Spark")
	end
	self.frame = self.frame + 1
	if self.frame > self.warmup then
		self.total = self.total + Time.unscaledDeltaTime
	end
	if self.frame == self.warmup + self.frames then
		local stats = Graphics.stats
		local milliseconds = self.total / self.frames * 1000.0
		Debug.Log(string.format("BENCH instancing=%s lodGroups=%s churn=%s frames=%d avg_ms=%.3f fps=%.1f batches=%d instances=%d triangles=%d lodHidden=%d",
			tostring(self.instancing), tostring(self.lodGroups), tostring(self.churn), self.frames, milliseconds, 1000.0 / milliseconds, stats.batches, stats.instances,
			stats.triangles, stats.lodHidden))
		Application.Quit(0)
	end
end

return Benchmark
