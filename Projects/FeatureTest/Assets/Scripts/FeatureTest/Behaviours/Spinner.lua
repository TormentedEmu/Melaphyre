-- Turns its entity about Y and bobs it: a scene object that changes every frame (rendering, transforms).
local Spinner = {}

Spinner.Properties = {
	degreesPerSecond = 45.0,
	bobHeight = { default = 0.25, min = 0 },
}

function Spinner:OnStart()
	self.base = self.transform.localPosition
	self.turned = 0
end

function Spinner:OnUpdate(dt)
	self.transform:Rotate(Vec3(0, self.degreesPerSecond * dt, 0))
	self.turned = self.turned + self.degreesPerSecond * dt
	self.transform.localPosition = self.base + Vec3(0, Mathf.Sin(Time.time * 2) * self.bobHeight, 0)
end

return Spinner
