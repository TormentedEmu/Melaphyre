-- Records every lifecycle, collision and trigger callback as "<label>:<callback>" in Shared and keeps
-- the last collision and trigger partner.
local Shared = require("Scripts.FeatureTest.Shared")

local Recorder = {}

Recorder.Properties = {
	label = "R",
}

local function Record(self, name)
	Shared.Record(self.label .. ":" .. name)
end

function Recorder:OnCreate()
	Record(self, "OnCreate")
end

function Recorder:OnEnable()
	Record(self, "OnEnable")
end

function Recorder:OnStart()
	Record(self, "OnStart")
end

function Recorder:OnFixedUpdate(dt)
	self.fixedDelta = dt
	self.fixedInStep = Time.inFixedTimeStep
	Record(self, "OnFixedUpdate")
end

function Recorder:OnUpdate(dt)
	self.updateDelta = dt
	self.updateInStep = Time.inFixedTimeStep
	Record(self, "OnUpdate")
end

function Recorder:OnLateUpdate(dt)
	self.lateDelta = dt
	Record(self, "OnLateUpdate")
end

function Recorder:OnDisable()
	Record(self, "OnDisable")
end

function Recorder:OnDestroy()
	Record(self, "OnDestroy")
end

function Recorder:OnCollisionEnter(collision)
	self.collision = collision
	Record(self, "OnCollisionEnter")
end

function Recorder:OnCollisionStay(collision)
	self.collision = collision
	Record(self, "OnCollisionStay")
end

function Recorder:OnCollisionExit(collision)
	self.collision = collision
	Record(self, "OnCollisionExit")
end

function Recorder:OnTriggerEnter(other)
	self.other = other
	Record(self, "OnTriggerEnter")
end

function Recorder:OnTriggerStay(other)
	self.other = other
	Record(self, "OnTriggerStay")
end

function Recorder:OnTriggerExit(other)
	self.other = other
	Record(self, "OnTriggerExit")
end

-- A message for Entity:SendMessage.
function Recorder:Ping(value)
	Record(self, "Ping:" .. tostring(value))
end

return Recorder
