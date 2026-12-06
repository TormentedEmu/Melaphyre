-- Game.lua: the UIDemo controller. The main menu (Play, Settings, Quit), the settings (master volume,
-- fullscreen), the in-game HUD (health bar, score) and the pause menu are canvases in the scene; this
-- script wires their buttons with UI.AddListener and switches between them. Keyboard (arrows, Enter,
-- Escape) and gamepad (D-pad or left stick, A, B, Start) navigate every menu.
local Game = {}

Game.Properties = {
	drainPerSecond = { default = 4.0, min = 0, tooltip = "Health lost per second while playing" },
	coinHeal = { default = 12.0, min = 0, tooltip = "Health a coin gives back" },
	coinScore = { type = "Int", default = 10, min = 0 },
	pickupRadius = { default = 0.6, min = 0.1, tooltip = "World units between the ship and a coin to collect it" },
	arenaHalfSize = { type = "Vec2", default = Vec2(8, 4.5), tooltip = "Where coins appear, around the origin" },
}

local MaxHealth = 100

local function Find(name)
	local entity = Scene.FindEntityByName(name)
	if not entity then
		error("UIDemo: the scene has no entity named '" .. name .. "'")
	end
	return entity
end

function Game:OnCreate()
	self.menu = Find("Menu Canvas")
	self.title = Find("Title")
	self.mainPanel = Find("Main Panel")
	self.settingsPanel = Find("Settings Panel")
	self.playButton = Find("Play Button")
	self.settingsButton = Find("Settings Button")
	self.quitButton = Find("Quit Button")
	self.volumeSlider = Find("Volume Slider")
	self.volumeLabel = Find("Volume Label")
	self.fullscreenToggle = Find("Fullscreen Toggle")
	self.backButton = Find("Back Button")
	self.hud = Find("HUD Canvas")
	self.healthBar = Find("Health Bar")
	self.scoreText = Find("Score Text")
	self.pause = Find("Pause Canvas")
	self.resumeButton = Find("Resume Button")
	self.menuButton = Find("Menu Button")
	self.player = Find("Player")
	self.coins = Find("Coins"):GetChildren()

	self.state = "menu"
	self.health = MaxHealth
	self.score = 0
	self.best = Prefs.GetNumber("bestScore", 0)

	-- Settings come back from the last run; the widgets show them without sending ValueChanged.
	Audio.masterVolume = Mathf.Clamp(Prefs.GetNumber("masterVolume", Audio.masterVolume), 0, 1)
	self.volumeSlider:GetComponent("Slider"):SetValueWithoutNotify(Audio.masterVolume)
	self.fullscreenToggle:GetComponent("Toggle"):SetIsOnWithoutNotify(Screen.fullScreen)
	self:UpdateVolumeLabel()

	UI.AddListener(self.playButton, "Click", function() self:StartGame() end)
	UI.AddListener(self.settingsButton, "Click", function() self:ShowSettings(true) end)
	UI.AddListener(self.quitButton, "Click", function() Application.Quit(0) end)
	UI.AddListener(self.backButton, "Click", function() self:ShowSettings(false) end)
	UI.AddListener(self.volumeSlider, "ValueChanged", function(_, value) self:SetVolume(value) end)
	UI.AddListener(self.fullscreenToggle, "ValueChanged", function(_, isOn) Screen.fullScreen = isOn end)
	UI.AddListener(self.resumeButton, "Click", function() self:SetPaused(false) end)
	UI.AddListener(self.menuButton, "Click", function() self:ShowMenu() end)
end

function Game:OnStart()
	self:ShowMenu()
end

-- --- Screens ------------------------------------------------------------------------------------

function Game:ShowMenu()
	Time.timeScale = 1
	self.state = "menu"
	self.menu.active = true
	self.mainPanel.active = true
	self.settingsPanel.active = false
	self.pause.active = false
	self.hud.active = false
	self.player:GetScript("Player"):SetEnabled(false)
	UI.focused = self.playButton
end

function Game:ShowSettings(show)
	self.mainPanel.active = not show
	self.settingsPanel.active = show
	self.state = show and "settings" or "menu"
	if show then
		UI.focused = self.volumeSlider
	else
		Prefs.Save()
		UI.focused = self.settingsButton
	end
end

function Game:StartGame()
	self.state = "playing"
	self.menu.active = false
	self.pause.active = false
	self.hud.active = true
	self.health = MaxHealth
	self.score = 0
	self.player.transform.position = Vec3(0, 0, 0)
	self.player:GetScript("Player"):SetEnabled(true)
	for _, coin in ipairs(self.coins) do
		self:PlaceCoin(coin)
	end
	UI.focused = nil
	self:UpdateHud()
end

function Game:SetPaused(paused)
	if paused == (self.state == "paused") then
		return
	end
	self.state = paused and "paused" or "playing"
	self.pause.active = paused
	Time.timeScale = paused and 0 or 1
	UI.focused = paused and self.resumeButton or nil
end

function Game:GameOver()
	self.best = math.max(self.best, self.score)
	Prefs.SetNumber("bestScore", self.best)
	Prefs.Save()
	self.title:GetComponent("TextRenderer").text = string.format("Game Over - Score %d (best %d)", self.score, self.best)
	self:ShowMenu()
end

-- --- Settings -----------------------------------------------------------------------------------

function Game:SetVolume(value)
	Audio.masterVolume = value
	Prefs.SetNumber("masterVolume", value)
	self:UpdateVolumeLabel()
end

function Game:UpdateVolumeLabel()
	self.volumeLabel:GetComponent("TextRenderer").text = string.format("Master Volume  %d%%", math.floor(Audio.masterVolume * 100 + 0.5))
end

-- --- Play ---------------------------------------------------------------------------------------

-- Half the size of what the camera shows (narrower on 4:3 screens), within arenaHalfSize.
function Game:VisibleHalfSize(margin)
	local half = self.arenaHalfSize
	local camera = Camera.main and Camera.main:GetComponent("Camera")
	if camera and Screen.height > 0 then
		local halfHeight = camera.orthographicSize
		half = Vec2(math.min(half.x, halfHeight * Screen.width / Screen.height), math.min(half.y, halfHeight))
	end
	return Vec2(math.max(half.x - margin, 0.5), math.max(half.y - margin, 0.5))
end

function Game:PlaceCoin(coin)
	-- Somewhere on screen, not right under the ship.
	local half = self:VisibleHalfSize(0.7)
	local ship = self.player.transform.position
	local position
	repeat
		position = Vec3((math.random() * 2 - 1) * half.x, (math.random() * 2 - 1) * half.y, 0)
	until Vec3.Distance(position, Vec3(ship.x, ship.y, 0)) > 2
	coin.transform.position = position
end

function Game:UpdateHud()
	local fraction = self.health / MaxHealth
	local bar = self.healthBar:GetComponent("Image")
	bar.fillAmount = fraction
	-- Green when full, through yellow, to red when empty.
	bar.color = Color(Mathf.Clamp(2 - 2 * fraction, 0, 1), Mathf.Clamp(2 * fraction, 0, 1), 0.25, 1)
	self.scoreText:GetComponent("TextRenderer").text = string.format("%d", self.score)
end

function Game:OnUpdate(dt)
	-- Escape or gamepad B / Start: pause and resume, and leave the settings.
	local back = Input.GetKeyDown(Key.Escape) or Input.GetGamepadButtonDown(0, GamepadButton.B) or Input.GetGamepadButtonDown(0, GamepadButton.Start)
	if self.state == "settings" then
		if back then
			self:ShowSettings(false)
		end
		return
	elseif self.state == "paused" then
		if back then
			self:SetPaused(false)
		end
		return
	elseif self.state ~= "playing" then
		return
	end
	if back then
		self:SetPaused(true)
		return
	end

	local position = self.player.transform.position
	for _, coin in ipairs(self.coins) do
		if Vec3.Distance(position, coin.transform.position) < self.pickupRadius then
			self.score = self.score + self.coinScore
			self.health = math.min(MaxHealth, self.health + self.coinHeal)
			self:PlaceCoin(coin)
		end
	end
	self.health = self.health - self.drainPerSecond * dt
	if self.health <= 0 then
		self.health = 0
		self:UpdateHud()
		self:GameOver()
		return
	end
	self:UpdateHud()
end

return Game
