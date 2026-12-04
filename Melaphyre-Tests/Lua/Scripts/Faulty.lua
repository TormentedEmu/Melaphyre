-- Fails in OnUpdate on the frame `failOnFrame`.
local Faulty = {}

Faulty.Properties = {
	failOnFrame = { type = "Int", default = 2 },
}

function Faulty:OnStart()
	self.updates = 0
end

function Faulty:OnUpdate()
	self.updates = self.updates + 1
	if self.updates == self.failOnFrame then
		local missing = nil
		return missing.field
	end
end

return Faulty
