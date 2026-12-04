-- Coroutines with every kind of wait; progress is recorded in Scripts.Shared.
local Shared = require("Scripts.Shared")

local Waiter = {}

function Waiter:OnStart()
	self.ready = false
	self.secondsId = self:StartCoroutine(function(label)
		Shared.Record(label .. ":begin@" .. Time.frameCount)
		Coroutine.WaitForSeconds(0.05)
		Shared.Record(label .. ":seconds@" .. Time.frameCount)
		Coroutine.WaitForFrames(2)
		Shared.Record(label .. ":frames@" .. Time.frameCount)
		Coroutine.WaitUntil(function()
			return self.ready
		end)
		Shared.Record(label .. ":until@" .. Time.frameCount)
		coroutine.yield()
		Shared.Record(label .. ":done@" .. Time.frameCount)
	end, "W")
end

return Waiter
