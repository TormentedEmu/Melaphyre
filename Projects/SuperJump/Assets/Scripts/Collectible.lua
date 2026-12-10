-- Collectible: a coin or a gem. It spins, bobs, and is picked up when the player touches its trigger.
local Collectible = {}

Collectible.Properties = {
	kind = { type = "Enum", values = { "Coin", "Gem" }, default = "Coin" },
	spinSpeed = { default = 160.0, tooltip = "Degrees per second" },
	bobHeight = { default = 0.15, tooltip = "Metres up and down" },
	sound = { type = "AudioClip" },
	effect = { type = "Prefab", tooltip = "A one-shot particle effect left behind" },
}

-- OnStart runs before the first update, when every entity of the scene exists: the place to find others.
function Collectible:OnStart()
	self.home = self.transform.position
	-- Start each one at a different point of the bob, from where it stands, so a row of coins makes a wave.
	self.time = (self.home.x + self.home.z) * 0.35
	local game = Scene.FindEntityByName("Game")
	self.game = game and game:GetScript("GameManager")
	if self.game then
		self.game:RegisterCollectible(self.kind)   -- the HUD shows "collected / total"
	end
end

function Collectible:OnUpdate(dt)
	self.time = self.time + dt
	self.transform:Rotate(Vec3(0, self.spinSpeed * dt, 0))
	self.transform.position = self.home + Vec3(0, Mathf.Sin(self.time * 3) * self.bobHeight, 0)
end

function Collectible:OnTriggerEnter(other)
	if other.tag ~= "Player" or self.taken then
		return
	end
	self.taken = true                              -- two physics steps may report the same touch
	if self.game then
		self.game:Collect(self.kind)
	end
	if self.sound then
		Audio.PlayOneShot(self.sound, 0.8, "Effects")
	end
	if self.effect then
		-- Instantiate copies a prefab into the scene; the effect removes itself when it has finished.
		Scene.Instantiate(self.effect, self.transform.position)
	end
	self.entity:Destroy()                          -- at the end of this frame
end

return Collectible
