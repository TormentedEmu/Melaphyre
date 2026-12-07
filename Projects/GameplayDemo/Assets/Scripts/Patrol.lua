-- Patrol.lua: a NavMeshAgent that walks from waypoint to waypoint (the children of the `route` entity) in a
-- loop, waiting a moment at each one.
local Patrol = {}

Patrol.Properties = {
	route = { type = "String", default = "Patrol Route", tooltip = "The entity whose children are the waypoints" },
	wait = { default = 0.5, min = 0, tooltip = "Seconds at each waypoint" },
}

function Patrol:OnStart()
	self.agent = self.entity:GetComponent("NavMeshAgent")
	self.points = {}
	local route = Scene.FindEntityByName(self.route)
	if route then
		for _, waypoint in ipairs(route:GetChildren()) do
			self.points[#self.points + 1] = waypoint.transform.position
		end
	end
	self.index = 1
	self.reached = 0
	self.waiting = 0
	if #self.points > 0 then
		self.agent:SetDestination(self.points[1])
	end
end

function Patrol:OnUpdate(dt)
	if #self.points == 0 or self.agent.hasPath then
		return
	end
	if self.waiting <= 0 then
		self.reached = self.reached + 1
		self.waiting = self.wait
	end
	self.waiting = self.waiting - dt
	if self.waiting <= 0 then
		self.index = self.index % #self.points + 1
		self.agent:SetDestination(self.points[self.index])
	end
end

return Patrol
