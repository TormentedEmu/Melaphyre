-- Scene, Entity, Transform and generic component access.
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect, afterEach = T.describe, T.it, T.expect, T.afterEach

-- Entities made by a test, destroyed after it.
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

describe("Scene", function()
	afterEach(DestroyMade)

	it("is the authored scene", function()
		expect(Scene.name):toBe("FeatureTest")
		local roots = Scene.GetRootEntities()
		expect(#roots >= 20):toBe(true)
		expect(roots[1].name):toBe("Main Camera")
	end)

	it("creates, finds and destroys entities", function()
		local root = Make()
		expect(root.name):toBe("Entity")
		local child = Make("Child", root)
		expect(child.parent):toBe(root)
		root.name = "FeatureTest Root"
		expect(Scene.FindEntityByName("FeatureTest Root")):toBe(root)
		expect(Scene.FindEntityByName("Nobody Has This Name")):toBeNil()
		child.tag = "Enemy"
		local enemies = Scene.FindEntitiesWithTag("Enemy")
		expect(#enemies):toBe(1)
		expect(enemies[1]):toBe(child)
		expect(Scene.GetEntityByID(root.id)):toBe(root)
		expect(Scene.GetEntityByID("1")):toBeNil()
		local doomed = Make("Doomed")
		Scene.DestroyEntity(doomed)
		expect(doomed.isValid):toBe(true) -- destroyed at the end of the frame
		Coroutine.WaitForFrames(1)
		expect(doomed.isValid):toBe(false)
		expect(function() return doomed.name end):toFail("destroyed entity")
	end)
end)

describe("Entity", function()
	afterEach(DestroyMade)

	it("has an identity, name, tag, layer and a stable Lua value", function()
		local entity = Make("Named")
		expect(type(entity.id)):toBe("string")
		expect(entity.isValid):toBe(true)
		expect(entity == Scene.FindEntityByName("Named")):toBe(true)
		expect(tostring(entity)):toBe("Entity('Named', " .. entity.id .. ")")
		entity.tag = "Respawn"
		expect(entity.tag):toBe("Respawn")
		expect(entity:CompareTag("Respawn")):toBe(true)
		expect(entity.layer):toBe(0)
		entity.layer = 8
		expect(entity.layer):toBe(8)
		expect(function() entity.layer = 32 end):toFail("between 0 and 31")
	end)

	it("activates, reparents and lists children", function()
		local parent = Make("Parent")
		local child = Make("Child", parent)
		parent.active = false
		expect(child.active):toBe(true)
		expect(child.activeInHierarchy):toBe(false)
		parent.active = true
		expect(child.activeInHierarchy):toBe(true)
		local other = Make("Other")
		other.transform.position = Vec3(5, 0, 0)
		child.parent = other
		expect(child.parent):toBe(other)
		expect(#other:GetChildren()):toBe(1)
		child.transform.position = Vec3(1, 0, 0)
		child:SetParent(nil, false)
		expect(child.parent):toBeNil()
		expect(child.transform.position):toBeNear(Vec3(-4, 0, 0), 1e-4)
		child:SetParent(other)
		expect(child.transform.position):toBeNear(Vec3(-4, 0, 0), 1e-4)
		expect(function() other.parent = child end):toFail("descendant")
	end)

	it("finds entities and components below and above it", function()
		local player = Make("FindRoot")
		local model = Make("Model", player)
		local armature = Make("Armature", model)
		local hand = Make("Hand.R", armature)
		expect(player:FindChild("Model")):toBe(model)
		expect(player:FindChild("Model/Armature/Hand.R")):toBe(hand)
		expect(player:FindChild("Hand.R")):toBeNil()
		expect(player:FindDescendant("Hand.R")):toBe(hand)
		expect(player:FindDescendant("Nobody")):toBeNil()
		local light = hand:AddComponent("Light")
		expect(player:GetComponentInChildren("Light") == light):toBe(true)
		armature.active = false
		expect(player:GetComponentInChildren("Light")):toBeNil()
		expect(player:GetComponentInChildren("Light", true) == light):toBe(true)
		armature.active = true
		local body = player:AddComponent("Rigidbody")
		expect(hand:GetComponentInParent("Rigidbody") == body):toBe(true)
		expect(hand:GetComponentInParent("Camera")):toBeNil()
	end)

	it("adds, gets and removes components by name", function()
		local entity = Make("Lamp")
		expect(entity:HasComponent("Light")):toBe(false)
		expect(entity:GetComponent("Light")):toBeNil()
		local light = entity:AddComponent("Light")
		expect(entity:HasComponent("Light")):toBe(true)
		expect(entity:GetComponent("Light") == light):toBe(true)
		entity:RemoveComponent("Light")
		expect(entity:HasComponent("Light")):toBe(false)
		expect(function() entity:RemoveComponent("Transform") end):toFail("cannot be removed")
		expect(function() entity:GetComponent("Lihgt") end):toFail("did you mean 'Light'")
	end)

	it("is destroyed after a delay", function()
		local later = Make("Later")
		later:Destroy(0.05)
		Coroutine.WaitForFrames(1)
		expect(later.isValid):toBe(true)
		Coroutine.WaitForSeconds(0.1)
		expect(later.isValid):toBe(false)
	end)
end)

describe("Transform", function()
	local parent, child

	T.beforeEach(function()
		parent = Make("Parent")
		child = Make("Child", parent)
		parent.transform.localPosition = Vec3(10, 0, 0)
		parent.transform.localEulerAngles = Vec3(0, 90, 0)
		parent.transform.localScale = Vec3(2, 2, 2)
	end)
	afterEach(DestroyMade)

	it("reads and writes local values", function()
		local transform = child.transform
		transform.localPosition = Vec3(1, 0, 0)
		expect(transform.localPosition):toEqual(Vec3(1, 0, 0))
		transform.localRotation = Quat.Euler(0, 0, 90)
		expect(transform.localRotation):toBeNear(Quat.Euler(0, 0, 90))
		transform.localEulerAngles = Vec3(10, 20, 30)
		expect(transform.localEulerAngles):toBeNear(Vec3(10, 20, 30), 1e-4)
		transform.localScale = Vec3(3)
		expect(transform.localScale):toEqual(Vec3(3))
		expect(transform.entity):toBe(child)
		expect(tostring(transform)):toBe("Transform('Child')")
		expect(child.transform == child.transform):toBe(true)
	end)

	it("computes and sets world values through the hierarchy", function()
		local transform = child.transform
		transform.localPosition = Vec3(0, 0, -1)
		expect(transform.position):toBeNear(Vec3(8, 0, 0), 1e-4)
		expect(transform.rotation):toBeNear(Quat.Euler(0, 90, 0), 1e-5)
		expect(Quat.Angle(Quat.Euler(transform.eulerAngles), transform.rotation) < 0.01):toBe(true)
		expect(transform.lossyScale):toBeNear(Vec3(2), 1e-5)
		expect(transform.forward):toBeNear(Vec3(-1, 0, 0), 1e-5)
		expect(transform.right):toBeNear(Vec3(0, 0, -1), 1e-5)
		expect(transform.up):toBeNear(Vec3(0, 1, 0), 1e-5)
		transform.position = Vec3(10, 4, 0)
		expect(transform.localPosition):toBeNear(Vec3(0, 2, 0), 1e-4)
		transform.rotation = Quat.identity
		expect(transform.localRotation):toBeNear(Quat.Euler(0, -90, 0), 1e-5)
		transform.eulerAngles = Vec3(0, 180, 0)
		expect(Quat.Angle(transform.localRotation, Quat.Euler(0, 90, 0)) < 0.01):toBe(true)
	end)

	it("moves, turns, looks at targets and converts between spaces", function()
		local transform = parent.transform
		transform.localEulerAngles = Vec3(0, 0, 0)
		transform.localScale = Vec3(1)
		transform:Translate(Vec3(0, 0, -1))
		expect(transform.position):toBeNear(Vec3(10, 0, -1))
		transform:Rotate(Vec3(0, 90, 0))
		transform:Translate(Vec3(1, 0, 0), "World")
		expect(transform.position):toBeNear(Vec3(11, 0, -1), 1e-4)
		transform:LookAt(Vec3(11, 0, -11))
		expect(transform.forward):toBeNear(Vec3(0, 0, -1), 1e-5)
		-- A quarter turn about the vertical line one metre to the west, and back.
		transform:RotateAround(Vec3(10, 0, -1), Vec3.up, 90)
		expect(transform.position):toBeNear(Vec3(10, 0, -2), 1e-4)
		expect(transform.forward):toBeNear(Vec3(-1, 0, 0), 1e-5)
		transform:RotateAround(Vec3(10, 0, -1), Vec3.up, -90)
		expect(transform.position):toBeNear(Vec3(11, 0, -1), 1e-4)
		expect(transform.forward):toBeNear(Vec3(0, 0, -1), 1e-5)
		expect(transform:TransformPoint(Vec3(0, 0, -1))):toBeNear(Vec3(11, 0, -2), 1e-4)
		expect(transform:InverseTransformPoint(Vec3(11, 0, -2))):toBeNear(Vec3(0, 0, -1), 1e-4)
		expect(transform:TransformDirection(Vec3.right)):toBeNear(Vec3.right, 1e-5)
		expect(transform:InverseTransformDirection(Vec3.forward)):toBeNear(Vec3.forward, 1e-5)
	end)
end)

describe("Components", function()
	afterEach(DestroyMade)

	it("expose the Transform component's fields", function()
		local entity = Make("Fields")
		local transform = entity:GetComponent("Transform")
		expect(getmetatable(transform)):toBe("TransformComponent")
		transform.translation = Vec3(1, 2, 3)
		expect(transform.translation):toEqual(Vec3(1, 2, 3))
		expect(entity.transform.localPosition):toEqual(Vec3(1, 2, 3))
		transform.rotation = Vec3(0, 90, 0)
		expect(transform.rotation):toBeNear(Vec3(0, 90, 0), 1e-4)
		transform.scale = Vec3(2, 3, 4)
		expect(transform.scale):toEqual(Vec3(2, 3, 4))
	end)

	it("know the entity they belong to", function()
		-- Inactive: none of them does anything.
		local entity = Make("Owner")
		entity.active = false
		for _, name in ipairs({ "Animator", "AudioListener", "AudioSource", "BoxCollider", "Button", "Camera", "Canvas", "CapsuleCollider",
			"CharacterController", "DistanceJoint", "FixedJoint", "Fog", "GridLayoutGroup", "HingeJoint", "HorizontalLayoutGroup", "Image", "LODGroup",
			"LayoutElement", "Light", "MeshCollider", "MeshRenderer", "NavMeshAgent", "NavMeshSurface", "NetworkIdentity", "NetworkTransform",
			"ParticleSystem", "PointJoint", "PostProcess", "RectMask", "RectTransform", "Rigidbody", "Script", "ScrollRect",
			"SkinnedMeshRenderer", "SkyLight", "Slider", "SliderJoint", "SphereCollider", "SpriteRenderer", "SwingTwistJoint",
			"TextRenderer", "Toggle", "Transform", "VerticalLayoutGroup" }) do
			local component = entity:GetComponent(name) or entity:AddComponent(name)
			expect(component.entity):toBe(entity)
		end
	end)

	it("read and write every field of every component, converting values", function()
		local entity = Make("Everything")
		for _, name in ipairs({ "Camera", "Light", "MeshRenderer", "SkyLight", "Fog", "PostProcess", "TextRenderer", "AudioSource", "AudioListener" }) do
			local component = entity:AddComponent(name)
			for field, value in pairs(component) do
				if type(value) ~= "function" then
					local ok, message = pcall(function() component[field] = value end)
					if not ok then
						expect(string.find(tostring(message), "read-only", 1, true) ~= nil):toBe(true)
					end
				end
			end
		end
		local light = entity:GetComponent("Light")
		light.type = 1
		expect(light.type):toBe("Point")
		expect(function() light.intensity = "bright" end):toFail("expected number, got string")
		expect(tostring(light)):toBe("Light(entity 'Everything')")
		local scripts = entity:AddComponent("Script")
		expect(#scripts.scripts):toBe(0)
		expect(function() scripts.scripts = {} end):toFail("read-only")
	end)
end)

describe("Asset", function()
	it("identifies assets", function()
		local cube = Assets.Find("Builtin/Cube")
		expect(type(cube.id)):toBe("string")
		expect(cube.type):toBe("StaticMesh")
		expect(cube.path):toBe("Builtin/Cube")
		expect(cube.isValid):toBe(true)
		expect(cube == Assets.Find("Builtin/Cube")):toBe(true)
		expect(cube == Assets.Find("Builtin/Sphere")):toBe(false)
		expect(tostring(cube)):toBe("Asset(StaticMesh, " .. cube.id .. ")")
	end)
end)
