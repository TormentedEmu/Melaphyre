-- GameMenus: the pause menu and the result screen (level complete / game over) of a level.
-- It lives on the "Menus" canvas; the panels are its children and are shown by switching them active.
local GameMenus = {}

GameMenus.Properties = {
	starFull = { type = "Texture2D" },
	starEmpty = { type = "Texture2D" },
	clickSound = { type = "AudioClip" },
}

function GameMenus:OnStart()
	local game = Scene.FindEntityByName("Game")
	self.game = game and game:GetScript("GameManager")

	-- FindDescendant searches below this entity by name, however deep.
	local function find(name)
		return self.entity:FindDescendant(name)
	end
	self.dim = find("Dim")
	self.pausePanel = find("Pause Panel")
	self.resultPanel = find("Result Panel")
	self.winBanner = find("Win Banner")
	self.loseBanner = find("Lose Banner")
	self.resultTextEntity = find("Result Text")
	self.resultText = self.resultTextEntity:GetComponent("TextRenderer")
	self.resumeButton = find("Resume Button")
	self.resultRestartButton = find("Result Restart Button")
	self.stars = { find("Star 1"), find("Star 2"), find("Star 3") }

	-- Buttons send "Click" when pressed with the mouse, or submitted with Enter, Space or gamepad A.
	self:Bind(self.resumeButton, function() self:SetPaused(false) end)
	self:Bind(find("Pause Restart Button"), function() self.game:Restart() end)
	self:Bind(find("Pause Menu Button"), function() self.game:ExitToMenu() end)
	self:Bind(self.resultRestartButton, function() self.game:Restart() end)
	self:Bind(find("Result Menu Button"), function() self.game:ExitToMenu() end)

	self.dim.active = false
	self.pausePanel.active = false
	self.resultPanel.active = false
end

-- Runs `action` (after the click sound) whenever `button` is clicked.
function GameMenus:Bind(button, action)
	UI.AddListener(button, "Click", function()
		if self.clickSound then
			Audio.PlayOneShot(self.clickSound, 0.8, "UI")
		end
		action()
	end)
end

function GameMenus:OnUpdate()
	-- "Pause" is an input action of this project (Escape, P, gamepad Start): see Project Settings > Input.
	-- UI events run before OnUpdate, so an Escape that OnCancel already used this frame must not reopen the menu.
	if InputActions.WasPressedThisFrame("Pause") and self.closedFrame ~= Time.frameCount then
		self:SetPaused(self.game.state == "Playing")
	end
end

-- Escape or gamepad B on a focused button sends "Cancel" to the button and to every parent above it.
function GameMenus:OnCancel()
	if self.game.state == "Paused" then
		self:SetPaused(false)
	end
end

function GameMenus:SetPaused(paused)
	local isPaused = self.game:SetPaused(paused)   -- refuses when the level is already won or lost
	self.dim.active = isPaused
	self.pausePanel.active = isPaused
	if isPaused then
		UI.focused = self.resumeButton             -- keyboard and gamepad navigation start here
	else
		self.closedFrame = Time.frameCount
	end
end

-- Called by the GameManager with "Won" or "Lost".
function GameMenus:ShowResult(state)
	local game = self.game
	local won = state == "Won"
	self.dim.active = true
	self.resultPanel.active = true
	self.winBanner.active = won
	self.loseBanner.active = not won
	for index, star in ipairs(self.stars) do
		star.active = won
		star:GetComponent("Image").texture = index <= game.stars and self.starFull or self.starEmpty
	end
	local lines = {
		"Time   " .. game.FormatTime(game.time),
		"Coins  " .. game.coins .. " / " .. game.totalCoins .. "     Gems  " .. game.gems .. " / " .. game.totalGems,
	}
	if won and game.newRecord then
		lines[#lines + 1] = "New best time!"
	elseif game.bestTime then
		lines[#lines + 1] = "Best   " .. game.FormatTime(game.bestTime)
	end
	-- The C# plugin (Plugins/SuperJumpTools) measured the run. Plugins.Has keeps the game working
	-- where the plugin could not be built (no .NET SDK): then the line is simply left out.
	if Plugins.Has("SuperJump.RunStats") then
		local stats = Plugins.Call("SuperJump.RunStats")   -- a C# object arrives as a Lua table
		lines[#lines + 1] = string.format("Ran %d m with %d jumps", math.floor(stats.Distance + 0.5), stats.Jumps)
	end
	self.resultText.text = table.concat(lines, "\n")
	-- Without the stars the text has the backdrop to itself: centre it there. A UI element is moved by
	-- its RectTransform (anchoredPosition is in canvas units, y down), not by transform.position.
	local rect = self.resultTextEntity:GetComponent("RectTransform")
	rect.anchoredPosition = Vec2(0, won and 130 or 60)
	UI.focused = self.resultRestartButton
end

return GameMenus
