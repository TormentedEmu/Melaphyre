-- Assets and Material: finding and loading assets, materials made at run time, and the material slots
-- of MeshRenderer with Unity's shared-material / material-instance semantics. Changes go through the
-- asset system (memory assets and version bumps), which is what the renderer watches.

local function MakeRenderer(name)
	local entity = Scene.CreateEntity(name)
	local renderer = entity:AddComponent("MeshRenderer")
	renderer.mesh = Assets.Find("Builtin/Cube")
	return entity, renderer
end

describe("Assets", function()
	it("find and load assets by path, id and Asset", function()
		local cube = Assets.Find("Builtin/Cube")
		expect(cube):toHaveType("Asset")
		expect(cube.type):toBe("StaticMesh")
		expect(cube.path):toBe("Builtin/Cube")
		expect(Assets.Load("Builtin/Cube")):toBe(cube)
		expect(Assets.Load(cube.id)):toBe(cube)
		expect(Assets.Find(cube)):toBe(cube)
		expect(Assets.Find("Builtin/Cube", "StaticMesh")):toBe(cube)
		expect(Assets.Find("Builtin/Cube", "Texture2D")):toBeNil()
		expect(Assets.Load("Builtin/White", "Texture2D").type):toBe("Texture2D")

		-- Materials come back as Material objects.
		local default = Assets.Load("Builtin/DefaultMaterial")
		expect(default):toHaveType("Material")
		expect(default.path):toBe("Builtin/DefaultMaterial")
		expect(default == Assets.Find("Builtin/DefaultMaterial", "Material")):toBe(true)
	end)

	it("give nil for unknown references and reject bad arguments", function()
		expect(Assets.Find("Assets/Nothing/Here.png")):toBeNil()
		expect(Assets.Load("Assets/Nothing/Here.png")):toBeNil()
		expect(Assets.Load("Builtin/Nothing")):toBeNil()
		expect(Assets.Find("1234")):toBeNil()
		expect(Assets.Find("0")):toBeNil()
		expect(function() Assets.Find(5) end):toFail("expects an asset path")
		expect(function() Assets.Load("Builtin/Cube", "Mesh") end):toFail("unknown asset type 'Mesh'")
	end)
end)

describe("Material", function()
	it("exposes every PBR property of a material made at run time", function()
		local before = Test.MaterialCount()
		local material = Assets.CreateMaterial({ name = "Red", baseColor = Color(1, 0, 0), metallic = 0.25 })
		expect(Test.MaterialCount()):toBe(before + 1)
		expect(material.name):toBe("Red")
		expect(material.path):toBe("")
		expect(material.isReadOnly):toBe(false)
		expect(material.isValid):toBe(true)
		expect(#material.id > 0):toBe(true)
		expect(tostring(material)):toBe("Material('Red', " .. material.id .. ")")
		expect(material.baseColor):toEqual(Color(1, 0, 0, 1))
		expect(material.metallic):toBeNear(0.25, 1e-6)

		local version = Test.AssetVersion(material)
		material.baseColor = Color(0, 0.5, 1, 0.5)
		material.metallic = 1
		material.roughness = 0.1
		material.normalScale = -2
		material.occlusionStrength = 0.75
		material.emissive = Color(1, 1, 0, 0.2)
		material.emissiveIntensity = 20
		material.alphaMode = "Blend"
		material.alphaCutoff = 0.3
		material.doubleSided = true
		material.tiling = Vec2(2, 3)
		material.offset = Vec2(0.5, -0.5)
		material.uvRotation = 45
		expect(Test.AssetVersion(material)):toBe(version + 13)

		expect(material.baseColor):toBeNear(Color(0, 0.5, 1, 0.5), 1e-6)
		expect(material.metallic):toBe(1)
		expect(material.roughness):toBeNear(0.1, 1e-6)
		expect(material.normalScale):toBe(-2)
		expect(material.occlusionStrength):toBe(0.75)
		expect(material.emissive):toEqual(Color(1, 1, 0, 1)) -- emission has no alpha
		expect(material.emissiveIntensity):toBe(20)
		expect(material.alphaMode):toBe("Blend")
		expect(material.alphaCutoff):toBeNear(0.3, 1e-6)
		expect(material.doubleSided):toBe(true)
		expect(material.tiling):toEqual(Vec2(2, 3))
		expect(material.offset):toEqual(Vec2(0.5, -0.5))
		expect(material.uvRotation):toBe(45)
		material.alphaMode = 1
		expect(material.alphaMode):toBe("Mask")
	end)

	it("assigns textures by Asset, path or id, with their UV sets", function()
		local material = Assets.CreateMaterial()
		expect(material.name):toBe("Material")
		local white = Assets.Find("Builtin/White")
		material.baseColorMap = white
		material.metallicRoughnessMap = "Builtin/White"
		material.normalMap = Assets.Find("Builtin/FlatNormal").id
		material.occlusionMap = white
		material.emissiveMap = "Builtin/Black"
		expect(material.baseColorMap):toBe(white)
		expect(material.metallicRoughnessMap):toBe(white)
		expect(material.normalMap.path):toBe("Builtin/FlatNormal")
		expect(material.occlusionMap):toBe(white)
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
		expect(function() material.normalMap = "Assets/Missing.png" end):toFail("no texture at 'Assets/Missing.png'")
		expect(function() material.normalMapUVSet = 2 end):toFail("must be 0 or 1")
	end)

	it("rejects invalid values and leaves the material unchanged", function()
		local material = Assets.CreateMaterial({ metallic = 0.5 })
		expect(function() material.metallic = 2 end):toFail("Material.metallic must be between 0 and 1 (got 2)")
		expect(function() material.roughness = 0 / 0 end):toFail("between 0 and 1")
		expect(function() material.emissiveIntensity = -1 end):toFail("between 0 and 1000000")
		expect(function() material.metallic = "shiny" end):toFail("expects a number")
		expect(function() material.baseColor = Vec3(1, 0, 0) end):toFail("expects a Color")
		expect(function() material.baseColor = Color(1, 1 / 0, 0) end):toFail("finite colour")
		expect(function() material.tiling = Vec2(1 / 0, 1) end):toFail("must be finite")
		expect(function() material.alphaMode = "Glass" end):toFail("is not one of")
		expect(function() material.alphaMode = 7 end):toFail("not an alpha mode")
		expect(function() material.doubleSided = 1 end):toFail("expects a boolean")
		expect(function() material.shininess = 1 end):toFail()
		expect(function() material.id = "5" end):toFail()
		expect(material.metallic):toBe(0.5)

		expect(function() Assets.CreateMaterial({ metalic = 1 }) end):toFail("did you mean 'metallic'")
		expect(function() Assets.CreateMaterial({ roughness = 5 }) end):toFail("roughness must be between 0 and 1")
		expect(function() Assets.CreateMaterial({ [1] = 0 }) end):toFail("property names must be strings")
		expect(function() Assets.CreateMaterial({ name = 5 }) end):toFail("expects a string")
		expect(function() Assets.CreateMaterial(42) end):toFail("expects a table of properties or a Material")
	end)

	it("keeps project and built-in materials read-only", function()
		local default = Assets.Load("Builtin/DefaultMaterial")
		expect(default.isReadOnly):toBe(true)
		expect(default.roughness >= 0):toBe(true)
		expect(function() default.roughness = 0.2 end):toFail("read-only from scripts")
		local copy = Assets.CreateMaterial(default)
		expect(copy.isReadOnly):toBe(false)
		expect(copy.roughness):toBe(default.roughness)
		expect(copy == default):toBe(false)
		copy.roughness = 0.2
		expect(copy.roughness):toBeNear(0.2, 1e-6)
	end)
end)

describe("MeshRenderer materials", function()
	it("reads and assigns shared materials by slot", function()
		local _, renderer = MakeRenderer("Shared")
		expect(renderer:GetMaterial()):toBeNil()
		local red = Assets.CreateMaterial({ name = "Red", baseColor = Color(1, 0, 0) })
		renderer:SetMaterial(1, red)
		expect(renderer:GetMaterial(1)):toBe(red)
		expect(renderer.materials[1]):toBe(red)
		renderer:SetMaterial(1, "Builtin/DefaultMaterial")
		expect(renderer:GetMaterial().path):toBe("Builtin/DefaultMaterial")
		renderer:SetMaterial(1, red.id)
		expect(renderer:GetMaterial()):toBe(red)
		renderer:SetMaterial(1, nil)
		expect(renderer:GetMaterial()):toBeNil()
		renderer.materials = { red }
		expect(renderer:GetMaterial(1).name):toBe("Red")

		expect(function() renderer:GetMaterial(2) end):toFail("slot 2 does not exist (the renderer has 1 material slot)")
		expect(function() renderer:SetMaterial(0, red) end):toFail("slot 0 does not exist")
		expect(function() renderer:SetMaterial(1, "Builtin/Cube") end):toFail("expects a Material or nil (got a StaticMesh)")
		expect(function() renderer:SetMaterial(1, "Assets/Missing.mat") end):toFail("no material at 'Assets/Missing.mat'")
		expect(function() renderer.GetMaterial(5) end):toFail("call it with ':'")
		expect(function() renderer.materials = { Assets.Find("Builtin/Cube") } end):toFail("expected a Material asset, got a StaticMesh")
	end)

	it("gives each renderer its own material instance (renderer.material)", function()
		local shared = Assets.CreateMaterial({ name = "Paint", baseColor = Color(0, 1, 0) })
		local first, firstRenderer = MakeRenderer("First")
		local _, secondRenderer = MakeRenderer("Second")
		firstRenderer:SetMaterial(1, shared)
		secondRenderer:SetMaterial(1, shared)

		local instance = firstRenderer:GetMaterialInstance()
		expect(instance.name):toBe("Paint (Instance)")
		expect(instance == shared):toBe(false)
		expect(firstRenderer:GetMaterial()):toBe(instance)
		expect(firstRenderer:GetMaterialInstance(1)):toBe(instance) -- made once
		instance.baseColor = Color(1, 0, 1)
		expect(shared.baseColor):toEqual(Color(0, 1, 0, 1))
		expect(secondRenderer:GetMaterial()):toBe(shared)

		-- A copy of the entity shares the instance until it asks for its own.
		local prefab = Test.MakePrefab(first)
		local copy = Scene.Instantiate(prefab)
		local copyRenderer = copy:GetComponent("MeshRenderer")
		expect(copyRenderer:GetMaterial()):toBe(instance)
		local copyInstance = copyRenderer:GetMaterialInstance()
		expect(copyInstance == instance):toBe(false)
		expect(copyInstance.baseColor):toEqual(Color(1, 0, 1, 1))
	end)

	it("makes instances of the default material for empty slots", function()
		local _, renderer = MakeRenderer("Plain")
		local instance = renderer:GetMaterialInstance()
		expect(instance.name):toBe("DefaultMaterial (Instance)")
		expect(instance.isReadOnly):toBe(false)
		instance.baseColor = Color(0.2, 0.4, 0.6)
		expect(renderer:GetMaterial().baseColor):toBeNear(Color(0.2, 0.4, 0.6, 1), 1e-6)
		expect(#renderer.materials):toBe(1)
	end)
end)
