-- Waits outside a coroutine (in a message handler) and keeps the error.
local WaitMisuse = {}

function WaitMisuse:TryWait()
	local ok, message = pcall(Coroutine.WaitForSeconds, 1)
	self.ok = ok
	self.message = message
end

return WaitMisuse
