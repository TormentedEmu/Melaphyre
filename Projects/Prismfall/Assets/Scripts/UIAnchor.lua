-- UIAnchor.lua: keeps a screen-space TextRenderer at the screen position of a world point and
-- scales its font with the window height, so the HUD stays on its 3D panels at any resolution.
-- The TextRenderer's anchor is also the text's pivot (TopLeft: its top-left corner sits on the
-- point; Center: it is centred on it), and offsets are pixels right/down from that anchor.
local UIAnchor = {}

UIAnchor.Properties = {
	worldPoint = { type = "Vec3", default = Vec3(0, 0, 0), tooltip = "World position the text follows" },
	fontSize = { default = 32, min = 1, max = 400, tooltip = "Font size at the reference height" },
	referenceHeight = { default = 720, min = 120, max = 4320 },
}

local PIVOTS = {
	TopLeft = { 0, 0 }, TopCenter = { 0.5, 0 }, TopRight = { 1, 0 },
	MiddleLeft = { 0, 0.5 }, Center = { 0.5, 0.5 }, MiddleRight = { 1, 0.5 },
	BottomLeft = { 0, 1 }, BottomCenter = { 0.5, 1 }, BottomRight = { 1, 1 },
}

function UIAnchor:OnStart()
	self.text = self.entity:GetComponent("TextRenderer")
	self:Place()
end

function UIAnchor:OnLateUpdate()
	self:Place()
end

function UIAnchor:Place()
	local text = self.text
	local w, h = Screen.width, Screen.height
	if not text or w <= 0 or h <= 0 then
		return
	end
	local p = Camera.WorldToScreenPoint(self.worldPoint)
	if not p then
		return
	end
	local pivot = PIVOTS[text.anchor] or PIVOTS.TopLeft
	text.offset = Vec2(p.x - pivot[1] * w, p.y - pivot[2] * h)
	local size = self.fontSize * h / self.referenceHeight
	if math.abs(text.fontSize - size) > 0.01 then
		text.fontSize = size
	end
end

return UIAnchor
