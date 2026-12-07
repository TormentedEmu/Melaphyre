-- NavMesh queries and NavMeshAgents on a level baked with Test.BakeNavMesh: a 20 x 20 m floor at x = 300 with
-- a 1 x 2 x 10 m wall across its middle. The level bakes only its own children (other tests share the scene).

local made = {}

local function Make(name, parent)
	local entity = Scene.CreateEntity(name)
	made[#made + 1] = entity
	if parent then
		entity:SetParent(parent, false)
	end
	return entity
end

local function Level()
	local level = Make("NavLevel")
	level.transform.position = Vec3(300, 0, 0)
	local floor = Make("NavFloor", level)
	floor.transform.localPosition = Vec3(0, -0.5, 0)
	floor:AddComponent("BoxCollider").size = Vec3(20, 1, 20)
	local wall = Make("NavWall", level)
	wall.transform.localPosition = Vec3(0, 1, 0)
	wall:AddComponent("BoxCollider").size = Vec3(1, 2, 10)
	local surface = level:AddComponent("NavMeshSurface")
	surface.collectChildrenOnly = true
	expect(Test.BakeNavMesh(level) > 0):toBe(true)
	return level
end

describe("NavMesh", function()
	afterEach(function()
		for _, entity in ipairs(made) do
			if entity.isValid then
				entity:Destroy()
			end
		end
		made = {}
		Test.StepFrames(1)
	end)

	it("finds paths, casts rays and samples positions on the baked navmesh", function()
		expect(NavMesh.HasNavMesh()):toBe(false)
		Level()
		expect(NavMesh.HasNavMesh()):toBe(true)
		local path, complete = NavMesh.FindPath(Vec3(296, 0, 0), Vec3(304, 0, 0))
		expect(complete):toBe(true)
		expect(#path >= 3):toBe(true)
		expect(path[1].x):toBeNear(296, 0.1)
		expect(path[#path].x):toBeNear(304, 0.1)
		local hit = NavMesh.Raycast(Vec3(296, 0, 0), Vec3(304, 0, 0))
		expect(hit.hit):toBe(true)
		expect(hit.position.x):toBeNear(299, 0.15)
		expect(hit.normal.x < -0.9):toBe(true)
		expect(hit.distance):toBeNear(3, 0.2)
		expect(NavMesh.Raycast(Vec3(296, 0, 7), Vec3(304, 0, 7)).hit):toBe(false)
		expect(NavMesh.SamplePosition(Vec3(305, 0.4, 5), 1).y):toBeNear(0, 0.2)
		expect(NavMesh.SamplePosition(Vec3(350, 0, 0), 1)):toBeNil()
		expect(NavMesh.FindPath(Vec3(350, 0, 0), Vec3(304, 0, 0))):toBeNil()
		expect(NavMesh.Raycast(Vec3(350, 0, 0), Vec3(304, 0, 0))):toBeNil()
		expect(function() NavMesh.SamplePosition(Vec3(300, 0, 0), 0) end):toFail("maxDistance must be a positive number")
		expect(function() NavMesh.FindPath(Vec3(0 / 0, 0, 0), Vec3(1, 0, 0)) end):toFail("from is not finite")
	end)

	it("walks agents to their destination, pauses, stops and warps them", function()
		Level()
		local walker = Make("Walker")
		walker.transform.position = Vec3(296, 0, 7)
		local agent = walker:AddComponent("NavMeshAgent")
		agent.speed = 6
		agent.acceleration = 30
		Test.StepFrames(1)
		expect(agent:SetDestination(Vec3(304, 0, 7))):toBe(true)
		expect(agent.hasPath):toBe(true)
		expect(agent.destination.x):toBeNear(304, 0.1)
		Test.StepFrames(150)
		expect(agent.hasPath):toBe(false)
		expect(walker.transform.position.x):toBeNear(304, 0.2)
		expect(agent.remainingDistance < 0.1):toBe(true)

		agent:SetDestination(Vec3(296, 0, 7))
		Test.StepFrames(10)
		agent.isStopped = true
		Test.StepFrames(40)
		local x = walker.transform.position.x
		Test.StepFrames(10)
		expect(walker.transform.position.x):toBeNear(x, 0.01)
		expect(agent.hasPath):toBe(true)
		agent.isStopped = false
		agent:Stop()
		expect(agent.hasPath):toBe(false)
		expect(agent.velocity.y):toBeNear(0, 0.01)

		expect(agent:Warp(Vec3(305, 0, -7))):toBe(true)
		expect(walker.transform.position.z):toBeNear(-7, 0.2)
		expect(agent:Warp(Vec3(400, 0, 0))):toBe(false)
		expect(agent:SetDestination(Vec3(400, 0, 0))):toBe(false)
		expect(function() agent:SetDestination("east") end):toFail()
		expect(function() agent.remainingDistance = 1 end):toFail()
	end)
end)
