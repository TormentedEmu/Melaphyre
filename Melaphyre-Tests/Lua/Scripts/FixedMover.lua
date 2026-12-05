-- Moves its CharacterController 0.05 along +X in every OnFixedUpdate without a deltaTime argument (the
-- move then covers one fixed step) and records whether Time saw the fixed step.
local FixedMover = {}

function FixedMover:OnFixedUpdate()
	local controller = self.entity:GetComponent("CharacterController")
	controller:Move(Vec3(0.05, 0, 0))
	self.velocity = controller:GetVelocity()
	self.inFixedStep = Time.inFixedTimeStep
end

function FixedMover:OnUpdate()
	self.inFixedStepDuringUpdate = Time.inFixedTimeStep
end

return FixedMover
