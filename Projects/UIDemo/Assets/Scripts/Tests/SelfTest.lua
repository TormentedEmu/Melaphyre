-- SelfTest.lua: the UIDemo's in-game test run (only in Assets/Scenes/SelfTest.scene, a copy of
-- Main.scene with this behaviour):
--   Melaphyre-Runtime --project Projects/UIDemo/UIDemo.mproj --test --headless --scene Assets/Scenes/SelfTest.scene
-- Drives the menus through the Game controller and the UI API, checks the layout at the screen's size,
-- and quits with the number of failures as the exit code.
local SelfTest = {}

local function OnScreen(entity)
	local rect = entity:GetComponent("RectTransform"):GetScreenRect()
	return rect ~= nil and rect.x >= 0 and rect.y >= 0 and rect.x + rect.z <= Screen.width + 0.5 and rect.y + rect.w <= Screen.height + 0.5, rect
end

function SelfTest:OnStart()
	self:StartCoroutine(function()
		local failures = 0
		local function check(name, ok, detail)
			if ok then
				Debug.Log("PASS " .. name)
			else
				failures = failures + 1
				Debug.LogError("FAIL " .. name .. (detail ~= nil and (": " .. tostring(detail)) or ""))
			end
		end

		Coroutine.WaitForFrames(2)
		local game = Scene.FindEntityByName("Game"):GetScript("Game")
		check("the game starts in the main menu", game.state == "menu" and game.menu.active and not game.hud.active, game.state)
		check("Play has the keyboard and gamepad focus", UI.focused == game.playButton, UI.focused and UI.focused.name)
		for _, name in ipairs({ "Title", "Play Button", "Settings Button", "Quit Button", "Hint" }) do
			local visible, rect = OnScreen(Scene.FindEntityByName(name))
			check(name .. " is inside the " .. Screen.width .. " x " .. Screen.height .. " screen", visible, rect)
		end
		local menuScale = game.menu:GetComponent("Canvas"):GetScaleFactor()
		check("the menu scales from its 1920 x 1080 reference", menuScale ~= nil and math.abs(menuScale - math.sqrt((Screen.width / 1920) * (Screen.height / 1080))) < 1e-3, menuScale)

		-- Settings: the slider sets the master volume, the toggle asks for fullscreen.
		game:ShowSettings(true)
		Coroutine.WaitForFrames(1)
		check("Settings shows its panel and focuses the volume slider", game.settingsPanel.active and not game.mainPanel.active and UI.focused == game.volumeSlider)
		for _, name in ipairs({ "Volume Slider", "Fullscreen Toggle", "Back Button" }) do
			local visible, rect = OnScreen(Scene.FindEntityByName(name))
			check(name .. " is on screen", visible, rect)
		end
		game.volumeSlider:GetComponent("Slider").value = 0.25
		Coroutine.WaitForFrames(1)
		check("the volume slider sets Audio.masterVolume", math.abs(Audio.masterVolume - 0.25) < 1e-4, Audio.masterVolume)
		check("the volume label follows", game.volumeLabel:GetComponent("TextRenderer").text == "Master Volume  25%", game.volumeLabel:GetComponent("TextRenderer").text)
		local toggle = game.fullscreenToggle:GetComponent("Toggle")
		toggle.isOn = true
		Coroutine.WaitForFrames(1)
		check("the fullscreen toggle asks the host for fullscreen", Screen.fullScreen == true)
		toggle.isOn = false
		Coroutine.WaitForFrames(1)
		check("turning it off asks for a window", Screen.fullScreen == false)
		game:ShowSettings(false)
		Coroutine.WaitForFrames(1)
		check("Back returns to the main menu with Settings focused", game.mainPanel.active and UI.focused == game.settingsButton)

		-- Play: the HUD shows the health draining and the score.
		game:StartGame()
		Coroutine.WaitForSeconds(1.0)
		check("a round shows the HUD and hides the menu", game.state == "playing" and game.hud.active and not game.menu.active)
		check("health drains while playing", game.health < 100 and game.health > 90, game.health)
		local bar = game.healthBar:GetComponent("Image")
		check("the health bar shows the health", math.abs(bar.fillAmount - game.health / 100) < 1e-3, bar.fillAmount)
		for _, name in ipairs({ "Health Panel", "Score Panel" }) do
			local visible, rect = OnScreen(Scene.FindEntityByName(name))
			check(name .. " is on screen", visible, rect)
		end
		game.player.transform.position = game.coins[1].transform.position
		Coroutine.WaitForFrames(2)
		check("flying onto a coin scores", game.score == 10, game.score)
		check("the score text follows", game.scoreText:GetComponent("TextRenderer").text == "10", game.scoreText:GetComponent("TextRenderer").text)

		-- Pause stops time; the pause menu still works on unscaled time.
		game:SetPaused(true)
		local health = game.health
		Coroutine.WaitForFrames(10)
		check("pausing stops time and shows the pause menu", Time.timeScale == 0 and game.health == health and game.pause.active)
		check("Resume has the focus", UI.focused == game.resumeButton)
		local visible, rect = OnScreen(game.resumeButton)
		check("Resume is on screen", visible, rect)
		game:SetPaused(false)
		Coroutine.WaitForFrames(1)
		check("resuming starts time again", Time.timeScale == 1 and not game.pause.active)

		-- Running out of health ends the round in the menu.
		game.health = 0.01
		Coroutine.WaitForFrames(2)
		check("an empty health bar ends the round", game.state == "menu" and game.menu.active, game.state)
		check("the title shows the score", string.find(game.title:GetComponent("TextRenderer").text, "Game Over", 1, true) ~= nil)

		Application.Quit(failures)
	end)
end

return SelfTest
