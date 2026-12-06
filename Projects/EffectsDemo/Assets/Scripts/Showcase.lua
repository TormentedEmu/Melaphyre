-- Showcase.lua: the effects showcase's controls. Space sets off the explosion (its burst and its smoke
-- restart from their seeds); keys 1 to 5 switch the fire, the smoke, the sparks, the magic orb and the
-- explosion on and off.
local Showcase = {}
Showcase.Properties = {
	explosion = { type = "Entity" },
	explosionSmoke = { type = "Entity" },
}

function Showcase:OnStart()
	self.explosions = 0
	self.effects = {}
	for _, name in ipairs({ "Fire", "Smoke", "Sparks", "Magic Orb", "Explosion" }) do
		self.effects[#self.effects + 1] = Scene.FindEntityByName(name)
	end
	self.hint = Scene.FindEntityByName("Hint")
end

function Showcase:Explode()
	for _, entity in ipairs({ self.explosion, self.explosionSmoke }) do
		if entity ~= nil and entity.activeInHierarchy then
			entity:GetComponent("ParticleSystem"):Restart()
		end
	end
	self.explosions = self.explosions + 1
end

function Showcase:Toggle(index)
	local entity = self.effects[index]
	if entity ~= nil then
		entity.active = not entity.active
	end
end

function Showcase:OnUpdate(dt)
	if Input.GetKeyDown(Key.Space) then
		self:Explode()
	end
	for index, key in ipairs({ Key.D1, Key.D2, Key.D3, Key.D4, Key.D5 }) do
		if Input.GetKeyDown(key) then
			self:Toggle(index)
		end
	end
end

return Showcase
