-- Records OnJointBreak calls (the joint's name, the connected entity, force and torque).
local JointBreakProbe = {}

function JointBreakProbe:OnCreate()
	self.breaks = {}
end

function JointBreakProbe:OnJointBreak(info)
	table.insert(self.breaks, info)
end

return JointBreakProbe
