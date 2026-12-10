-- Spinner: turns an entity at a constant speed. Saw blades spin about Z, coins about Y.
local Spinner = {}

Spinner.Properties = {
	degreesPerSecond = { type = "Vec3", default = Vec3(0, 180, 0), tooltip = "Turn rate about each local axis" },
}

function Spinner:OnUpdate(dt)
	-- Rotate adds to the current rotation, about the entity's own axes.
	self.transform:Rotate(self.degreesPerSecond * dt)
end

return Spinner
