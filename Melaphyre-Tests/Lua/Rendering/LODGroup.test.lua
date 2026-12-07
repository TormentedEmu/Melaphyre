-- LODGroup: levels chosen by size on screen from the main camera, the quality settings (Graphics.lodBias,
-- Graphics.maximumLODLevel), ForceLOD, bounds from the meshes and validation (Docs/Design/Instancing.md §5).

local made = {}

local function Make(name, parent)
	local entity = Scene.CreateEntity(name, parent)
	made[#made + 1] = entity
	return entity
end

-- A camera at z = 10 looking down -Z with a 60 degree field of view, and a group of two cube levels at the
-- origin, 2 units tall: its screen-relative height is 2 / (2 * distance * tan 30°).
local function MakeGroup()
	local eye = Make("LOD Eye")
	eye.transform.position = Vec3(0, 0, 10)
	local camera = eye:AddComponent("Camera")
	camera.primary = true
	camera.fieldOfView = 60
	local root = Make("Tree")
	local near = Make("Tree_LOD0", root)
	near:AddComponent("MeshRenderer").mesh = Assets.Load("Builtin/Cube")
	local far = Make("Tree_LOD1", root)
	far:AddComponent("MeshRenderer").mesh = Assets.Load("Builtin/Cube")
	local group = root:AddComponent("LODGroup")
	group.levels = { { ScreenRelativeHeight = 0.5, Renderers = { near } }, { ScreenRelativeHeight = 0.1, Renderers = { far } } }
	group.size = 2
	return root, group, near, far
end

describe("LODGroup", function()
	afterEach(function()
		for _, entity in ipairs(made) do
			if entity.isValid then
				entity:Destroy()
			end
		end
		made = {}
		Graphics.lodBias = 1
		Graphics.maximumLODLevel = 0
		Test.StepFrames(1)
	end)

	it("shows the level that matches the group's height on screen", function()
		local root, group = MakeGroup()
		-- Distance 10: 2 / 11.55 = 0.17, below LOD 0's 0.5 and above LOD 1's 0.1.
		expect(group:GetCurrentLOD()):toBe(1)
		-- Distance 2: 0.87.
		root.transform.position = Vec3(0, 0, 8)
		expect(group:GetCurrentLOD()):toBe(0)
		-- Distance 110: 0.016, below the last level: culled.
		root.transform.position = Vec3(0, 0, -100)
		expect(group:GetCurrentLOD()):toBe(-1)
		-- Scaling the entity scales its size on screen.
		root.transform.localScale = Vec3(8, 8, 8)
		expect(group:GetCurrentLOD()):toBe(1)
	end)

	it("follows the LOD bias, the most detailed level allowed and ForceLOD", function()
		local root, group = MakeGroup()
		root.transform.position = Vec3(0, 0, -100)
		expect(group:GetCurrentLOD()):toBe(-1)
		Graphics.lodBias = 10
		expect(Graphics.lodBias):toBeNear(10, 1e-6)
		expect(group:GetCurrentLOD()):toBe(1)
		Graphics.lodBias = 1
		root.transform.position = Vec3(0, 0, 8)
		expect(group:GetCurrentLOD()):toBe(0)
		Graphics.maximumLODLevel = 1
		expect(Graphics.maximumLODLevel):toBe(1)
		expect(group:GetCurrentLOD()):toBe(1)
		Graphics.maximumLODLevel = 0
		group.forceLOD = 1
		expect(group.forceLOD):toBe(1)
		expect(group:GetCurrentLOD()):toBe(1)
		group.forceLOD = 5
		expect(group:GetCurrentLOD()):toBe(-1)
		group.forceLOD = -1
		expect(group:GetCurrentLOD()):toBe(0)
	end)

	it("reads its levels and recalculates its bounds from its meshes", function()
		local root, group, near, far = MakeGroup()
		near.transform.localPosition = Vec3(1, 0, 0)
		far.transform.localPosition = Vec3(-1, 0, 0)
		expect(#group.levels):toBe(2)
		expect(group.levels[1].ScreenRelativeHeight):toBeNear(0.5, 1e-6)
		expect(group.levels[2].Renderers[1]):toBe(far)
		expect(group:RecalculateBounds()):toBe(true)
		-- Unit cubes at x = -1 and 1: the box spans 3 units in x.
		expect(group.size):toBeNear(3, 1e-5)
		expect(group.localReferencePoint):toBeNear(Vec3(0, 0, 0), 1e-5)
		group.localReferencePoint = Vec3(0, 1, 0)
		expect(group.localReferencePoint):toBeNear(Vec3(0, 1, 0), 1e-6)
		expect(root:GetComponent("LODGroup").size):toBeNear(3, 1e-5)
	end)

	it("refuses bad levels and settings", function()
		local _, group = MakeGroup()
		expect(function() group.levels = { { ScreenRelativeHeight = "high" } } end):toFail("ScreenRelativeHeight")
		expect(function() group.levels = { { ScreenRelativeHeight = 0 / 0 } } end):toFail("finite")
		expect(#group.levels):toBe(2)
		local many = {}
		for i = 1, 9 do
			many[i] = { ScreenRelativeHeight = 0.1 }
		end
		expect(function() group.levels = many end):toFail("at most 8")
		expect(function() Graphics.lodBias = 0 end):toFail("lodBias")
		expect(function() Graphics.maximumLODLevel = 8 end):toFail("maximumLODLevel")
	end)
end)
