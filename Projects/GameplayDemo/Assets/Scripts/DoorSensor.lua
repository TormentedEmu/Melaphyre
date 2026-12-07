-- DoorSensor.lua: on a trigger in front of the door. While the player is inside, the door's HingeJoint
-- motor swings it open (up to its limit); when they leave, it swings shut.
local DoorSensor = {}

DoorSensor.Properties = {
	door = { type = "String", default = "Door", tooltip = "The entity with the HingeJoint" },
	speed = { default = 120.0, min = 0, tooltip = "Degrees per second" },
}

function DoorSensor:OnCreate()
	local door = Scene.FindEntityByName(self.door)
	self.hinge = door and door:GetComponent("HingeJoint")
	self.inside = 0
	self.opened = 0
end

function DoorSensor:Drive()
	if not self.hinge then
		return
	end
	self.hinge.useMotor = true
	self.hinge.motorTargetVelocity = self.inside > 0 and self.speed or -self.speed
end

function DoorSensor:OnTriggerEnter(other)
	if other.name ~= "Player" then
		return
	end
	self.inside = self.inside + 1
	if self.inside == 1 then
		self.opened = self.opened + 1
		Audio.PlayClipAtPoint("Assets/Audio/Click.wav", self.transform.position, 0.6, "Effects")
	end
	self:Drive()
end

function DoorSensor:OnTriggerExit(other)
	if other.name ~= "Player" then
		return
	end
	self.inside = math.max(0, self.inside - 1)
	self:Drive()
end

return DoorSensor
