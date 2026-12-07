-- Hud.lua: the frame rate and the renderer's statistics of the last frame (Graphics.stats), and the keys
-- that change the quality settings: I switches instancing (the same image, one draw per object), B cycles
-- the LOD bias (100 draws every object at its most detailed level).
local Hud = {}

Hud.Properties = {
	field = { type = "Entity" },
}

local Biases = { 1, 2, 0.5, 100 }

function Hud:OnStart()
	self.text = self.entity:GetComponent("TextRenderer")
	self.biasIndex = 1
	self.frames = 0
	self.seconds = 0
	self.fps = 0
	self.milliseconds = 0
	self:Refresh()
end

-- Switches instanced drawing (key I).
function Hud:ToggleInstancing()
	Graphics.instancing = not Graphics.instancing
end

-- The next LOD bias (key B): 1, 2, 0.5, then 100 (LOD 0 everywhere, nothing culled).
function Hud:NextLODBias()
	self.biasIndex = self.biasIndex % #Biases + 1
	Graphics.lodBias = Biases[self.biasIndex]
end

function Hud:Refresh()
	local field = self.field and self.field.isValid and self.field:GetScript("Field")
	local objects = field and field.objects and #field.objects or 0
	local stats = Graphics.stats
	local bias = Graphics.lodBias
	self.text.text = string.format(
		"Instancing demo: %d trees and rocks with 3 LOD levels each\n%.0f FPS  %.2f ms\nDraw calls %d (+%d shadow)\nBatches %d for %d instances\nTriangles %d\nLOD groups %d, renderers hidden %d\n\nI  instancing: %s\nB  LOD bias: %s\nSpace  pause the camera   A / D  turn",
		objects, self.fps, self.milliseconds, stats.drawCalls, stats.shadowDrawCalls, stats.batches, stats.instances, stats.triangles, stats.lodGroups,
		stats.lodHidden, Graphics.instancing and "on" or "off", bias >= 100 and "100 (always LOD 0)" or string.format("%g", bias))
end

function Hud:OnUpdate()
	if Input.GetKeyDown(Key.I) then
		self:ToggleInstancing()
	end
	if Input.GetKeyDown(Key.B) then
		self:NextLODBias()
	end
	-- The frame rate over half a second.
	self.frames = self.frames + 1
	self.seconds = self.seconds + Time.unscaledDeltaTime
	if self.seconds >= 0.5 then
		self.fps = self.frames / self.seconds
		self.milliseconds = self.seconds * 1000 / self.frames
		self.frames = 0
		self.seconds = 0
	end
	self:Refresh()
end

return Hud
