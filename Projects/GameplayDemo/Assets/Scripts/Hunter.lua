-- Hunter.lua: a NavMeshAgent that chases the player while it sees them (within sightRange and with a clear
-- line along the navmesh: NavMesh.Raycast), and walks back to where it started otherwise.
local Hunter = {}

Hunter.Properties = {
	sightRange = { default = 12.0, min = 0, tooltip = "Metres the hunter sees" },
	repathInterval = { default = 0.25, min = 0.05, tooltip = "Seconds between new destinations" },
}

function Hunter:OnCreate()
	self.agent = self.entity:GetComponent("NavMeshAgent")
	self.player = Scene.FindEntityByName("Player")
	self.home = self.transform.position
	self.timer = 0
	self.chasing = false
end

function Hunter:Sees(target)
	local position = self.transform.position
	if (target - position).magnitude > self.sightRange then
		return false
	end
	local hit = NavMesh.Raycast(position, target)
	return hit ~= nil and not hit.hit
end

function Hunter:OnUpdate(dt)
	self.timer = self.timer - dt
	if self.timer > 0 or not self.player then
		return
	end
	self.timer = self.repathInterval
	local target = self.player.transform.position
	self.chasing = self:Sees(target)
	self.agent:SetDestination(self.chasing and target or self.home)
end

return Hunter
