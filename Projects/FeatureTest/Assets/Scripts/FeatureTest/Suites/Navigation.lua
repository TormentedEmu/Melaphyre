-- Navigation: the "Nav Level" at x = 40 (a 12 x 12 m floor with a 1 x 2 x 6 m wall across it) baked into
-- Assets/Scenes/FeatureTest.navmesh (an asset: in the export it comes from Assets.mpak), NavMesh queries, and
-- "Nav Agent" walking around the wall, pausing, stopping and warping.
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect = T.describe, T.it, T.expect

local SurfaceFields = { "navMeshData", "useGeometry", "collectChildrenOnly", "includeLayers", "agentRadius", "agentHeight", "maxSlope", "stepHeight", "voxelSize", "minRegionArea" }
local AgentFields = { "speed", "acceleration", "angularSpeed", "stoppingDistance", "radius", "height", "baseOffset", "obstacleAvoidance", "avoidanceQuality", "updatePosition", "updateRotation", "isStopped" }

local function Agent()
	return Scene.FindEntityByName("Nav Agent")
end

describe("Navigation", function()
	it("keeps every field through a read and a write", function()
		local surface = Scene.FindEntityByName("Nav Level"):GetComponent("NavMeshSurface")
		for _, field in ipairs(SurfaceFields) do
			local value = surface[field]
			surface[field] = value
			expect(surface[field]):toEqual(value)
		end
		expect(surface.navMeshData.type):toBe("NavMesh")
		local agent = Agent():GetComponent("NavMeshAgent")
		for _, field in ipairs(AgentFields) do
			local value = agent[field]
			agent[field] = value
			expect(agent[field]):toEqual(value)
		end
		expect(agent.speed):toBe(5)
		expect(function() agent.hasPath = true end):toFail()
		expect(function() agent.velocity = Vec3(1, 0, 0) end):toFail()
	end)

	it("answers queries on the baked navmesh", function()
		expect(NavMesh.HasNavMesh()):toBe(true)
		local path, complete = NavMesh.FindPath(Vec3(36, 0, 0), Vec3(44, 0, 0))
		expect(complete):toBe(true)
		expect(#path >= 3):toBe(true)
		local hit = NavMesh.Raycast(Vec3(36, 0, 0), Vec3(44, 0, 0))
		expect(hit.hit):toBe(true)
		expect(hit.position.x):toBeNear(39, 0.2)
		expect(hit.normal.x < -0.9):toBe(true)
		expect(hit.distance):toBeNear(3, 0.25)
		expect(NavMesh.SamplePosition(Vec3(44, 0.5, 4), 1).y):toBeNear(0, 0.2)
		expect(NavMesh.SamplePosition(Vec3(80, 0, 0), 1)):toBeNil()
	end)

	it("walks an agent around the wall to its destination", function()
		local entity = Agent()
		local agent = entity:GetComponent("NavMeshAgent")
		expect(agent:SetDestination(Vec3(44, 0, 0))):toBe(true)
		expect(agent.hasPath):toBe(true)
		expect(agent.destination.x):toBeNear(44, 0.1)
		Coroutine.WaitForFrames(10)
		expect(agent.velocity.magnitude > 0.5):toBe(true)
		expect(agent.remainingDistance > 1):toBe(true)
		local farthest = 0
		Coroutine.WaitUntil(function()
			farthest = math.max(farthest, math.abs(entity.transform.position.z))
			return not agent.hasPath
		end)
		expect(entity.transform.position.x):toBeNear(44, 0.2)
		expect(farthest > 3):toBe(true)

		agent:SetDestination(Vec3(36, 0, 4))
		Coroutine.WaitForFrames(10)
		agent.isStopped = true
		Coroutine.WaitForFrames(30)
		local paused = entity.transform.position
		Coroutine.WaitForFrames(10)
		expect(entity.transform.position.x):toBeNear(paused.x, 0.01)
		agent.isStopped = false
		agent:Stop()
		expect(agent.hasPath):toBe(false)
		expect(agent:Warp(Vec3(36, 0, 0))):toBe(true)
		expect(entity.transform.position.x):toBeNear(36, 0.2)
		expect(agent:Warp(Vec3(80, 0, 0))):toBe(false)
	end)
end)
