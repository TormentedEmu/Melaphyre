-- Hud: shows hearts, coins, gems and the clock. It lives on the "HUD" canvas.
--
-- UI in a nutshell: a Canvas is the screen; its children are elements with a RectTransform (anchors keep
-- them in a corner at every resolution). Images draw pictures, TextRenderers draw text.
local Hud = {}

Hud.Properties = {
	coinText = { type = "Entity", tooltip = "Text element for the coin count" },
	gemText = { type = "Entity", tooltip = "Text element for the gem count" },
	timeText = { type = "Entity", tooltip = "Text element for the clock" },
	heartFull = { type = "Texture2D" },
	heartEmpty = { type = "Texture2D" },
}

function Hud:OnStart()
	local game = Scene.FindEntityByName("Game")
	self.game = game and game:GetScript("GameManager")
	-- A component proxy has the component's fields in camelCase: text.text, image.texture, ...
	self.coinLabel = self.coinText:GetComponent("TextRenderer")
	self.gemLabel = self.gemText:GetComponent("TextRenderer")
	self.timeLabel = self.timeText:GetComponent("TextRenderer")
	-- The hearts are children named "Heart 1", "Heart 2", ...: collect their Image components.
	self.hearts = {}
	while true do
		local heart = self.entity:FindDescendant("Heart " .. (#self.hearts + 1))
		if not heart then
			break
		end
		self.hearts[#self.hearts + 1] = heart:GetComponent("Image")
	end
	self.shown = {}                   -- what is on screen now, to change texts only when a value changes
end

-- Late: after the GameManager's OnUpdate, so the numbers are this frame's.
function Hud:OnLateUpdate()
	local game = self.game
	if not game then
		return
	end
	self:Show(self.coinLabel, "coins", game.coins .. " / " .. game.totalCoins)
	self:Show(self.gemLabel, "gems", game.gems .. " / " .. game.totalGems)
	self:Show(self.timeLabel, "time", game.FormatTime(game.time))
	if self.shown.hearts ~= game.hearts then
		self.shown.hearts = game.hearts
		for index, image in ipairs(self.hearts) do
			image.texture = index <= game.hearts and self.heartFull or self.heartEmpty
		end
	end
end

function Hud:Show(label, key, text)
	if self.shown[key] ~= text then
		self.shown[key] = text
		label.text = text
	end
end

return Hud
