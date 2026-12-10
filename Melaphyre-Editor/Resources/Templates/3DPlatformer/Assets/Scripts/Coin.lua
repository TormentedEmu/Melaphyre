-- Coin: spins until the player touches its trigger collider.
local Coin = {}

Coin.Properties = {
	spinSpeed = { default = 180.0, tooltip = "Degrees per second" },
}

function Coin:OnStart()
	local game = Scene.FindEntityByName("Game")
	self.game = game and game:GetScript("PlatformerGame")
	if self.game then
		self.game:AddCoin()
	end
end

function Coin:OnUpdate(dt)
	self.transform:Rotate(Vec3(0, self.spinSpeed * dt, 0))
end

function Coin:OnTriggerEnter(other)
	if other.tag ~= "Player" or self.taken then
		return
	end
	self.taken = true
	if self.game then
		self.game:CollectCoin()
	end
	self.entity:Destroy()
end

return Coin
