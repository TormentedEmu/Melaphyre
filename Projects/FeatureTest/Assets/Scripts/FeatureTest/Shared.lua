-- A log the helper behaviours write to and the suites read (one module per Lua state, so it is shared
-- by every behaviour of the scene).
local Shared = {}

local events = {}

function Shared.Record(event)
	events[#events + 1] = event
end

function Shared.Clear()
	events = {}
end

-- The recorded events that start with `prefix`, joined with spaces.
function Shared.Joined(prefix)
	local matches = {}
	for _, event in ipairs(events) do
		if string.sub(event, 1, #prefix) == prefix then
			matches[#matches + 1] = event
		end
	end
	return table.concat(matches, " ")
end

function Shared.Count(prefix)
	local count = 0
	for _, event in ipairs(events) do
		if string.sub(event, 1, #prefix) == prefix then
			count = count + 1
		end
	end
	return count
end

return Shared
