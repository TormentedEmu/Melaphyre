-- Assets: finding and loading project and built-in assets (textures, materials, meshes from a glTF
-- model, audio, prefabs, scenes), materials made at run time with every PBR property, MeshRenderer
-- material slots and instances, and prefab instances.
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

describe("Assets", function()
	it("find and load project and built-in assets", function()
		local texture = Assets.Find("Assets/Textures/Checker.png")
		expect(texture.type):toBe("Texture2D")
		expect(texture.path):toBe("Assets/Textures/Checker.png")
		expect(Assets.Load(texture.id)):toBe(texture)
		expect(Assets.Find("Assets/Prefabs/Crate.prefab").type):toBe("Prefab")
		expect(Assets.Find("Assets/Scenes/FeatureTestLoaded.scene").type):toBe("Scene")
		expect(Assets.Find("Assets/Audio/Tone.ogg").type):toBe("AudioClip")
		expect(Assets.Find("Assets/Scripts/FeatureTest/Runner.lua").type):toBe("LuaScript")
		local mesh = Assets.Find("Assets/Models/Box.glb", "StaticMesh")
		expect(mesh.type):toBe("StaticMesh")
		expect(Assets.Load(mesh)):toBe(mesh)
		expect(Assets.Find("Builtin/Cube", "Texture2D")):toBeNil()
		expect(Assets.Find("Assets/Nothing/Here.png")):toBeNil()
		expect(function() Assets.Load("Builtin/Cube", "Mesh") end):toFail("unknown asset type 'Mesh'")
	end)

	it("load project materials read-only", function()
		local red = Assets.Load("Assets/Materials/Red.mat")
		expect(red):toHaveType("Material")
		expect(red.path):toBe("Assets/Materials/Red.mat")
		expect(red.name):toBe("Red")
		expect(red.isReadOnly):toBe(true)
		expect(red.baseColor):toBeNear(Color(1, 0, 0, 1), 1e-6)
		expect(red.roughness):toBeNear(0.4, 1e-6)
		expect(function() red.roughness = 0.2 end):toFail("read-only from scripts")
		local checker = Assets.Load("Assets/Materials/Checker.mat")
		expect(checker.baseColorMap.path):toBe("Assets/Textures/Checker.png")
		expect(checker.tiling):toEqual(Vec2(4, 4))
		expect(checker == Assets.Find("Assets/Materials/Checker.mat", "Material")):toBe(true)
	end)
end)

describe("Material", function()
	it("exposes every PBR property of a material made at run time", function()
		local material = Assets.CreateMaterial({ name = "Runtime Red", baseColor = Color(1, 0, 0), metallic = 0.25 })
		expect(material.name):toBe("Runtime Red")
		expect(material.path):toBe("")
		expect(material.isReadOnly):toBe(false)
		expect(material.isValid):toBe(true)
		expect(#material.id > 0):toBe(true)
		expect(tostring(material)):toBe("Material('Runtime Red', " .. material.id .. ")")
		material.baseColor = Color(0, 0.5, 1, 0.5)
		material.metallic = 1
		material.roughness = 0.1
		material.normalScale = -2
		material.occlusionStrength = 0.75
		material.emissive = Color(1, 1, 0)
		material.emissiveIntensity = 20
		material.alphaMode = "Blend"
		material.alphaCutoff = 0.3
		material.doubleSided = true
		material.tiling = Vec2(2, 3)
		material.offset = Vec2(0.5, -0.5)
		material.uvRotation = 45
		expect(material.baseColor):toBeNear(Color(0, 0.5, 1, 0.5), 1e-6)
		expect(material.metallic):toBe(1)
		expect(material.roughness):toBeNear(0.1, 1e-6)
		expect(material.normalScale):toBe(-2)
		expect(material.occlusionStrength):toBe(0.75)
		expect(material.emissive):toEqual(Color(1, 1, 0, 1))
		expect(material.emissiveIntensity):toBe(20)
		expect(material.alphaMode):toBe("Blend")
		expect(material.alphaCutoff):toBeNear(0.3, 1e-6)
		expect(material.doubleSided):toBe(true)
		expect(material.tiling):toEqual(Vec2(2, 3))
		expect(material.offset):toEqual(Vec2(0.5, -0.5))
		expect(material.uvRotation):toBe(45)
		expect(function() material.metallic = 2 end):toFail("between 0 and 1")
	end)

	it("assigns project and built-in textures with their UV sets", function()
		local material = Assets.CreateMaterial(Assets.Load("Assets/Materials/Checker.mat"))
		expect(material.isReadOnly):toBe(false)
		local checker = Assets.Find("Assets/Textures/Checker.png")
		material.baseColorMap = checker
		material.metallicRoughnessMap = "Builtin/White"
		material.normalMap = Assets.Find("Builtin/FlatNormal").id
		material.occlusionMap = checker
		material.emissiveMap = "Builtin/Black"
		expect(material.baseColorMap):toBe(checker)
		expect(material.metallicRoughnessMap.path):toBe("Builtin/White")
		expect(material.normalMap.path):toBe("Builtin/FlatNormal")
		expect(material.occlusionMap):toBe(checker)
		expect(material.emissiveMap.path):toBe("Builtin/Black")
		material.baseColorMapUVSet = 1
		material.metallicRoughnessMapUVSet = 1
		material.normalMapUVSet = 1
		material.occlusionMapUVSet = 1
		material.emissiveMapUVSet = 1
		expect(material.baseColorMapUVSet + material.metallicRoughnessMapUVSet + material.normalMapUVSet + material.occlusionMapUVSet + material.emissiveMapUVSet):toBe(5)
		material.baseColorMap = nil
		expect(material.baseColorMap):toBeNil()
		expect(function() material.normalMap = "Builtin/Cube" end):toFail("expects a Texture2D (got a StaticMesh)")
	end)
end)

describe("MeshRenderer materials", function()
	afterEach(DestroyMade)

	it("assign shared materials by slot and give each renderer its own instance", function()
		local entity = Make("Painted")
		local renderer = entity:AddComponent("MeshRenderer")
		renderer.mesh = Assets.Find("Builtin/Cube")
		entity.transform.position = Vec3(0, 3, 4)
		expect(renderer:GetMaterial()):toBeNil()
		local paint = Assets.CreateMaterial({ name = "Paint", baseColor = Color(0, 1, 0) })
		renderer:SetMaterial(1, paint)
		expect(renderer:GetMaterial(1)):toBe(paint)
		renderer:SetMaterial(1, "Assets/Materials/Red.mat")
		expect(renderer:GetMaterial().path):toBe("Assets/Materials/Red.mat")
		renderer:SetMaterial(1, paint.id)
		local instance = renderer:GetMaterialInstance()
		expect(instance.name):toBe("Paint (Instance)")
		expect(renderer:GetMaterialInstance(1)):toBe(instance)
		instance.baseColor = Color(1, 0, 1)
		expect(paint.baseColor):toEqual(Color(0, 1, 0, 1))
		Coroutine.WaitForFrames(1) -- rendered with the instance
		expect(function() renderer:GetMaterial(2) end):toFail("slot 2 does not exist")
	end)
end)

describe("Prefabs", function()
	afterEach(DestroyMade)

	it("instantiate with their children, components and behaviours", function()
		local parent = Make("Prefab Parent")
		local crate = Scene.Instantiate("Assets/Prefabs/Crate.prefab", Vec3(1, 2, 3), Quat.Euler(0, 90, 0), parent)
		made[#made + 1] = crate
		expect(crate.name):toBe("Crate")
		expect(crate.tag):toBe("Pickup")
		expect(crate.layer):toBe(8)
		expect(crate.parent):toBe(parent)
		expect(crate.transform.localPosition):toEqual(Vec3(1, 2, 3))
		expect(Quat.Angle(crate.transform.localRotation, Quat.Euler(0, 90, 0)) < 0.01):toBe(true)
		expect(crate:GetComponent("Rigidbody").mass):toBe(2)
		local props = crate:GetScript("Props")
		expect(props.created):toBe(true)
		expect(props.lives):toBe(7)
		expect(props.label):toBe("Crate")
		local children = crate:GetChildren()
		expect(#children):toBe(1)
		expect(children[1]:GetComponent("TextRenderer").text):toBe("Crate")
		local again = Scene.Instantiate(Assets.Find("Assets/Prefabs/Crate.prefab"), Vec3(300, 5, 300))
		made[#made + 1] = again
		expect(again == crate):toBe(false)
		expect(function() Scene.Instantiate("Assets/Prefabs/Missing.prefab") end):toFail("no prefab")
	end)
end)
