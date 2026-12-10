-- PlatformerGame: the rules of the level. It counts the coins, shows them, and brings the player back after a
-- fall. It sits on the entity named Game, where the other scripts find it.
local PlatformerGame = {}

PlatformerGame.Properties = {
	player = { type = "Entity", tooltip = "None: the entity with the tag Player" },
	coinLabel = { type = "Entity", tooltip = "The UI text that shows the coins" },
	message = { type = "Entity", tooltip = "The UI text that shows up at the end" },
	fallHeight = { default = -8.0, tooltip = "Below this the player has fallen off the level" },
}

function PlatformerGame:OnCreate()
	self.coins = 0
	self.coinsInLevel = 0
	self.won = false
end

function PlatformerGame:OnStart()
	if not self.player then
		self.player = Scene.FindEntitiesWithTag("Player")[1]
	end
	self.checkpoint = self.player and self.player.transform.position
	if self.message then
		self.message.active = false
	end
	self:ShowCoins()
end

function PlatformerGame:OnUpdate(dt)
	if self.player and self.player.isValid and self.player.transform.position.y < self.fallHeight then
		self:Respawn()
	end
end

function PlatformerGame:Respawn()
	local character = self.player:GetScript("PlatformerCharacter")
	if character then
		character:Teleport(self.checkpoint)
	else
		self.player.transform.position = self.checkpoint
	end
end

function PlatformerGame:SetCheckpoint(position)
	self.checkpoint = position
end

-- Every coin says that it is there.
function PlatformerGame:AddCoin()
	self.coinsInLevel = self.coinsInLevel + 1
	self:ShowCoins()
end

function PlatformerGame:CollectCoin()
	self.coins = self.coins + 1
	self:ShowCoins()
end

function PlatformerGame:ShowCoins()
	if self.coinLabel then
		self.coinLabel:GetComponent("TextRenderer").text = string.format("Coins %d / %d", self.coins, self.coinsInLevel)
	end
end

function PlatformerGame:Win()
	if self.won then
		return
	end
	self.won = true
	if self.message then
		self.message.active = true
		self.message:GetComponent("TextRenderer").text = string.format("You made it with %d of %d coins!", self.coins, self.coinsInLevel)
	end
end

return PlatformerGame
