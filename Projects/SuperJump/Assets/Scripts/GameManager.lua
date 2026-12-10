-- GameManager: the rules of a level. One instance lives on the entity named "Game".
-- It counts coins, gems, hearts and time, remembers the last checkpoint, and decides win and lose.
-- Other scripts find it with:  Scene.FindEntityByName("Game"):GetScript("GameManager")
local GameManager = {}

GameManager.Properties = {
	player = { type = "Entity", tooltip = "The entity with the PlayerController" },
	lives = { type = "Int", default = 3, min = 1, max = 9, tooltip = "Hearts at the start of the level" },
	fallDistance = { default = 12.0, tooltip = "Falling this far below the last ground she stood on costs a heart" },
	parTime = { default = 80.0, tooltip = "Finish faster than this many seconds for the third star" },
	menuScene = { default = "MainMenu", tooltip = "Scene the Menu buttons load" },
	hurtSound = { type = "AudioClip" },
	checkpointSound = { type = "AudioClip" },
	winSound = { type = "AudioClip" },
	loseSound = { type = "AudioClip" },
}

function GameManager:OnCreate()
	self.state = "Playing"            -- "Playing", "Paused", "Won" or "Lost"
	self.hearts = self.lives
	self.coins, self.totalCoins = 0, 0
	self.gems, self.totalGems = 0, 0
	self.time = 0                     -- seconds since the level started
	self.stars = 0
	-- Time.timeScale survives a scene switch: a level restarted from the pause menu must run again.
	Time.timeScale = 1
end

function GameManager:OnStart()
	self.playerScript = self.player:GetScript("PlayerController")
	-- Until a checkpoint is touched, she respawns where the level placed her.
	self.spawnPosition = self.player.transform.position
	self.spawnRotation = self.player.transform.rotation
	local camera = Camera.main
	self.followCamera = camera and camera:GetScript("FollowCamera")
	local menus = Scene.FindEntityByName("Menus")
	self.menus = menus and menus:GetScript("GameMenus")
	self.music = self.entity:GetComponent("AudioSource")
	-- Prefs keeps numbers, strings and booleans between runs of the game (one file per project).
	self.bestTime = Prefs.GetNumber("bestTime." .. Scene.name)      -- nil until the level was won once
	Debug.Log("Level started: " .. Scene.name)
end

function GameManager:OnUpdate(dt)
	if self.state ~= "Playing" then
		return
	end
	self.time = self.time + dt
	-- No floor catches a fall here: compare her height with the last ground she stood on.
	if self.player.transform.position.y < self.playerScript.lastGroundY - self.fallDistance then
		self:OnPlayerHurt()
	end
end

-- ---------------------------------------------------------------------------- collectibles

-- Every Collectible calls this from its OnStart, so the totals count what the level really contains.
function GameManager:RegisterCollectible(kind)
	if kind == "Gem" then
		self.totalGems = self.totalGems + 1
	else
		self.totalCoins = self.totalCoins + 1
	end
end

function GameManager:Collect(kind)
	if kind == "Gem" then
		self.gems = self.gems + 1
	else
		self.coins = self.coins + 1
	end
end

-- ---------------------------------------------------------------------------- hearts and checkpoints

-- Sent by PlayerController:Hurt (entity:SendMessage) and called above when she falls.
function GameManager:OnPlayerHurt()
	if self.state ~= "Playing" then
		return
	end
	self.hearts = self.hearts - 1
	if self.hurtSound then
		Audio.PlayOneShot(self.hurtSound, 0.9, "Effects")
	end
	if self.hearts <= 0 then
		self:Finish("Lost")
		return
	end
	self.playerScript:Respawn(self.spawnPosition, self.spawnRotation)
	if self.followCamera then
		self.followCamera:Snap()      -- jump the camera there instead of flying across the level
	end
end

-- Checkpoints call this; true means it is a new one (they raise their flag once).
function GameManager:SetCheckpoint(position, rotation)
	if (position - self.spawnPosition).sqrMagnitude < 0.01 then
		return false
	end
	self.spawnPosition, self.spawnRotation = position, rotation
	if self.checkpointSound then
		Audio.PlayOneShot(self.checkpointSound, 0.9, "Effects")
	end
	return true
end

-- ---------------------------------------------------------------------------- winning, losing, pausing

-- The Goal calls this when the player runs through the ring.
function GameManager:OnGoalReached()
	if self.state == "Playing" then
		self:Finish("Won")
	end
end

function GameManager:Finish(state)
	self.state = state
	self.playerScript:SetFrozen(true)
	if self.music then
		self.music.volume = self.music.volume * 0.3          -- duck the music under the jingle
	end
	if state == "Won" then
		-- Stars: one for finishing, one for every gem, one for beating the par time.
		self.stars = 1 + (self.gems == self.totalGems and 1 or 0) + (self.time <= self.parTime and 1 or 0)
		self.newRecord = self.bestTime == nil or self.time < self.bestTime
		if self.newRecord then
			self.bestTime = self.time
			Prefs.SetNumber("bestTime." .. Scene.name, self.time)
			Prefs.Save()
		end
		if self.winSound then
			Audio.PlayOneShot(self.winSound, 1, "Effects")
		end
		Debug.Log(string.format("Level complete: %.2f s, %d/%d coins, %d/%d gems, %d stars",
			self.time, self.coins, self.totalCoins, self.gems, self.totalGems, self.stars))
	else
		if self.loseSound then
			Audio.PlayOneShot(self.loseSound, 1, "Effects")
		end
		Debug.Log("Game over")
	end
	if self.menus then
		self.menus:ShowResult(state)
	end
end

-- Pausing stops game time: OnUpdate still runs, but dt is 0 and physics stands still.
-- The UI keeps working because it runs on unscaled time.
function GameManager:SetPaused(paused)
	if self.state == "Playing" and paused then
		self.state = "Paused"
		Time.timeScale = 0
	elseif self.state == "Paused" and not paused then
		self.state = "Playing"
		Time.timeScale = 1
	end
	if self.music then
		if self.state == "Paused" then self.music:Pause() else self.music:UnPause() end
	end
	return self.state == "Paused"
end

function GameManager:Restart()
	Scene.Load(Scene.name)            -- loading the scene that runs starts it afresh, at the end of this frame
end

function GameManager:ExitToMenu()
	Scene.Load(self.menuScene)
end

-- "1:07.4" for the HUD and the result screen.
function GameManager.FormatTime(seconds)
	local minutes = math.floor(seconds / 60)
	return string.format("%d:%04.1f", minutes, seconds - minutes * 60)
end

return GameManager
