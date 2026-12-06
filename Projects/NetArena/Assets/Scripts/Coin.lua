-- Coin.lua: spins and bobs a coin on every side. The coin has a NetworkIdentity but no NetworkTransform:
-- the server's spawn message places it, and each side animates it on its own.
local Coin = {}
Coin.Properties = {
	spin = { type = "Float", default = 180, tooltip = "Degrees per second" },
}

function Coin:OnStart()
	self.base = self.transform.position
	self.time = 0
end

function Coin:OnUpdate(dt)
	self.time = self.time + dt
	self.transform.rotation = Quat.Euler(0, self.time * self.spin, 0)
	self.transform.position = self.base + Vec3(0, 0.15 * math.sin(self.time * 3), 0)
end

return Coin
