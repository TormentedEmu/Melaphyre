-- MainMenu: the title screen (Assets/Scenes/MainMenu.scene). It lives on the menu's canvas.
local MainMenu = {}

MainMenu.Properties = {
	firstLevel = { default = "Level1", tooltip = "Scene the Play button loads" },
	playButton = { type = "Entity" },
	quitButton = { type = "Entity" },
	logo = { type = "Entity", tooltip = "It floats up and down" },
	bestText = { type = "Entity", tooltip = "Text element for the best time" },
	clickSound = { type = "AudioClip" },
}

function MainMenu:OnStart()
	Time.timeScale = 1                -- we may arrive here from a paused level

	UI.AddListener(self.playButton, "Click", function()
		self:Click()
		-- Scene.Load takes a scene's name or its path; the switch happens at the end of the frame.
		Scene.Load(self.firstLevel)
	end)
	UI.AddListener(self.quitButton, "Click", function()
		self:Click()
		Application.Quit()            -- closes an exported game; in the editor it leaves Play mode
	end)
	UI.focused = self.playButton      -- so Enter, Space or gamepad A start the game at once

	if self.bestText then
		local best = Prefs.GetNumber("bestTime." .. self.firstLevel)   -- saved by the GameManager
		local label = self.bestText:GetComponent("TextRenderer")
		if best then
			local minutes = math.floor(best / 60)
			label.text = string.format("Best time  %d:%04.1f", minutes, best - minutes * 60)
		else
			label.text = "Reach the golden ring!"
		end
	end

	if self.logo then
		-- UI elements are placed by their RectTransform, not by transform.position.
		-- loops = -1 with yoyo: back and forth for ever. unscaled: keeps going whatever the time scale.
		local rect = self.logo:GetComponent("RectTransform")
		local home = rect.anchoredPosition
		Tween.To(rect, "anchoredPosition", home + Vec2(0, -18), 1.4,
			{ ease = "InOutSine", loops = -1, yoyo = true, unscaled = true })
	end
end

function MainMenu:Click()
	if self.clickSound then
		Audio.PlayOneShot(self.clickSound, 0.8, "UI")
	end
end

return MainMenu
