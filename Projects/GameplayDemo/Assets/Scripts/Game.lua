-- Game.lua: the GameplayDemo controller. The "Pause" input action (Escape or Start) opens the pause menu:
-- Music and Effects volume sliders on the audio mixer's buses (kept in Prefs), a button that rebinds the
-- player's Jump to the next key or button pressed (kept for the player by the input system), and Resume.
-- The HUD shows the controls and what the hunter is doing.
local Game = {}

local function Find(name)
	local entity = Scene.FindEntityByName(name)
	if not entity then
		error("GameplayDemo: the scene has no entity named '" .. name .. "'")
	end
	return entity
end

local function Text(entity, text)
	entity:GetComponent("TextRenderer").text = text
end

function Game:OnCreate()
	self.pause = Find("Pause Canvas")
	self.musicSlider = Find("Music Slider")
	self.effectsSlider = Find("Effects Slider")
	self.musicLabel = Find("Music Label")
	self.effectsLabel = Find("Effects Label")
	self.jumpButton = Find("Jump Button")
	self.jumpLabel = Find("Jump Label")
	self.resumeButton = Find("Resume Button")
	self.status = Find("Status")
	self.hunter = Find("Hunter")
	self.paused = false
	self.rebinding = false

	-- The player's volumes come back from the last run (the mixer itself starts from the project's settings).
	for _, bus in ipairs({ { "Music", self.musicSlider }, { "Effects", self.effectsSlider } }) do
		local value = Mathf.Clamp(Prefs.GetNumber("volume" .. bus[1], AudioMixer.DecibelsToLinear(AudioMixer.GetVolume(bus[1]))), 0, 1)
		bus[2]:GetComponent("Slider"):SetValueWithoutNotify(value)
		self:SetVolume(bus[1], value)
	end
	UI.AddListener(self.musicSlider, "ValueChanged", function(_, value) self:SetVolume("Music", value) end)
	UI.AddListener(self.effectsSlider, "ValueChanged", function(_, value) self:SetVolume("Effects", value) end)
	UI.AddListener(self.jumpButton, "Click", function() self:StartRebind() end)
	UI.AddListener(self.resumeButton, "Click", function() self:SetPaused(false) end)
	self:UpdateJumpLabel()
	self.pause.active = false
end

function Game:SetVolume(bus, value)
	AudioMixer.SetVolume(bus, AudioMixer.LinearToDecibels(value))
	Prefs.SetNumber("volume" .. bus, value)
	Text(bus == "Music" and self.musicLabel or self.effectsLabel, string.format("%s  %d%%", bus, math.floor(value * 100 + 0.5)))
end

function Game:SetPaused(paused)
	if paused == self.paused then
		return
	end
	self.paused = paused
	self.pause.active = paused
	Time.timeScale = paused and 0 or 1
	-- The player's actions read nothing while the menu is open (the Menu map keeps Pause working).
	if paused then
		InputActions.DisableMap("Player")
		UI.focused = self.musicSlider
	else
		InputActions.CancelRebind()
		InputActions.EnableMap("Player")
		Prefs.Save()
		UI.focused = nil
	end
end

function Game:StartRebind()
	-- Escape would close the menu: Backspace cancels a rebind instead.
	InputActions.StartRebind("Jump", 1, { cancel = "Keyboard/Backspace", devices = { "Keyboard", "Gamepad" } })
	self.rebinding = true
	Text(self.jumpLabel, "Jump: press a key...")
end

function Game:UpdateJumpLabel()
	local slot = InputActions.GetBindings("Jump")[1]
	Text(self.jumpLabel, "Jump: " .. (slot and slot.displayName or "?"))
end

function Game:OnUpdate(dt)
	if InputActions.WasPressedThisFrame("Pause") and not self.rebinding then
		self:SetPaused(not self.paused)
	end
	if self.rebinding and InputActions.rebindStatus ~= "Waiting" then
		self.rebinding = false
		self:UpdateJumpLabel()
	end
	local hunter = self.hunter:GetScript("Hunter")
	Text(self.status, hunter and hunter.chasing and "The hunter sees you!" or "The hunter is guarding its post")
end

return Game
