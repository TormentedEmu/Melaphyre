-- Shared state of the test behaviours: modules run once per scene, so every script that requires
-- this one sees the same table.
local Shared = { events = {} }

function Shared.Record(event)
	Shared.events[#Shared.events + 1] = event
end

function Shared.Clear()
	for i = #Shared.events, 1, -1 do
		Shared.events[i] = nil
	end
end

-- The recorded events that start with `prefix`, joined with spaces.
function Shared.Joined(prefix)
	local matching = {}
	for _, event in ipairs(Shared.events) do
		if prefix == nil or string.sub(event, 1, #prefix) == prefix then
			matching[#matching + 1] = event
		end
	end
	return table.concat(matching, " ")
end

return Shared
