-- Hazard: anything that hurts the player on touch (spikes, saw blades, spiked balls, spike blobs).
-- The entity needs a collider with "Is Trigger" ticked: triggers report overlaps instead of blocking.
local Hazard = {}

-- Called once when another collider enters the trigger. `other` is the entity that came in.
function Hazard:OnTriggerEnter(other)
	self:Touch(other)
end

-- Called every physics step while it stays inside: catches a player who respawned on top of the hazard
-- or whose safety time ran out while still touching it.
function Hazard:OnTriggerStay(other)
	self:Touch(other)
end

function Hazard:Touch(other)
	if other.tag ~= "Player" then
		return
	end
	local player = other:GetScript("PlayerController")   -- the other entity's script instance (its self)
	if player then
		player:Hurt()
	end
end

return Hazard
