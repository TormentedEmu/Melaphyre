-- Animation: the SkinnedMeshRenderer and Animator components and the imported rig (Assets/Models/Rig.gltf,
-- a bar skinned to the joints Root and Tip).
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect, afterEach = T.describe, T.it, T.expect, T.afterEach

local made = {}

local function Make(name, parent)
	local entity = Scene.CreateEntity(name, parent)
	made[#made + 1] = entity
	return entity
end

local function DestroyMade()
	for _, entity in ipairs(made) do
		if entity.isValid then
			entity:Destroy()
		end
	end
	made = {}
	Coroutine.WaitForFrames(1)
end

describe("Animation components", function()
	afterEach(DestroyMade)

	it("the imported rig's renderer lists its joints as bones", function()
		local bar = Scene.FindEntityByName("Bar")
		local renderer = bar:GetComponent("SkinnedMeshRenderer")
		expect(renderer.mesh.path):toBe("Assets/Models/Rig.gltf#Mesh0")
		expect(renderer.skeleton.path):toBe("Assets/Models/Rig.gltf#Skeleton0")
		expect(#renderer.bones):toBe(2)
		expect(renderer.bones[1]):toBe(Scene.FindEntityByName("Root"))
		expect(renderer.bones[2]):toBe(Scene.FindEntityByName("Tip"))
	end)

	it("SkinnedMeshRenderer reads and writes every field", function()
		local root = Make("Spare Skeleton Root")
		local tip = Make("Spare Skeleton Tip", root)
		tip.transform.localPosition = Vec3(0, 1, 0)
		local renderer = Make("Spare Skinned Renderer", root):AddComponent("SkinnedMeshRenderer")
		renderer.mesh = Assets.Find("Assets/Models/Rig.gltf#Mesh0")
		renderer.skeleton = Assets.Find("Assets/Models/Rig.gltf#Skeleton0")
		renderer.materials = { Assets.Load("Assets/Materials/Red.mat") }
		renderer.bones = { root, tip }
		renderer.castShadows = false
		renderer.receiveShadows = false
		expect(renderer.mesh.path):toBe("Assets/Models/Rig.gltf#Mesh0")
		expect(renderer.skeleton.path):toBe("Assets/Models/Rig.gltf#Skeleton0")
		expect(renderer.materials[1].path):toBe("Assets/Materials/Red.mat")
		expect(renderer.bones[2]):toBe(tip)
		expect(renderer.castShadows):toBe(false)
		expect(renderer.receiveShadows):toBe(false)
		Coroutine.WaitForFrames(1)
	end)

	it("Animator reads and writes every field", function()
		local animator = Make("Spare Animator"):AddComponent("Animator")
		expect(animator.controller):toBeNil()
		animator.speed = 2.5
		animator.rootMotion = "Apply"
		animator.updateMode = "UnscaledTime"
		expect(animator.speed):toBe(2.5)
		expect(animator.rootMotion):toBe("Apply")
		expect(animator.updateMode):toBe("UnscaledTime")
		animator.controller = nil
		animator.speed = -1 -- clamped to the field's range
		expect(animator.speed):toBe(0)
		Coroutine.WaitForFrames(1)
	end)
end)
