-- Records the joints of its entity that broke (OnJointBreak), for the Joints suite.
local JointBreakProbe = {}

function JointBreakProbe:OnCreate()
	self.breaks = {}
end

function JointBreakProbe:OnJointBreak(info)
	self.breaks[#self.breaks + 1] = info
end

return JointBreakProbe
