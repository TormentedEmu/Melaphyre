-- Shading models, surface shaders and their parameters on Material and MeshRenderer
-- (Docs/Design/Materials.md §7). The shaders are made by Test.MakeSurfaceShader: declarations only,
-- no compiler involved.

local Source = [[
#pragma property float Progress = 0.5 range(0, 1)
#pragma property color EdgeColor = (1, 0.5, 0, 1)
#pragma property float2 Scroll = (0.25, 0)
#pragma property float3 Axis = (0, 1, 0)
#pragma property float4 Extra = 2
#pragma property texture NoiseMap
void Surface(SurfaceInput input, inout SurfaceOutput output) {}
]]

local function MakeRenderer(name, material)
	local entity = Scene.CreateEntity(name)
	local renderer = entity:AddComponent("MeshRenderer")
	renderer.mesh = Assets.Find("Builtin/Cube")
	if material then
		renderer:SetMaterial(1, material)
	end
	return entity, renderer
end

describe("Material shading", function()
	it("switches between Lit and Unlit and vertex colours", function()
		local material = Assets.CreateMaterial({ shadingModel = "Unlit", vertexColor = false })
		expect(material.shadingModel):toBe("Unlit")
		expect(material.vertexColor):toBe(false)
		material.shadingModel = "Lit"
		material.vertexColor = true
		expect(material.shadingModel):toBe("Lit")
		expect(material.vertexColor):toBe(true)
		expect(function() material.shadingModel = "Toon" end):toFail("is not one of \"Lit\", \"Unlit\"")
		expect(function() material.shadingModel = 1 end):toFail("expects \"Lit\" or \"Unlit\"")
		expect(material.shadingModel):toBe("Lit")
	end)

	it("assigns a surface shader and reads its parameters by declaration", function()
		local shader = Test.MakeSurfaceShader(Source)
		expect(shader.type):toBe("SurfaceShader")
		local material = Assets.CreateMaterial({ shader = shader })
		expect(material.shader):toBe(shader)
		expect(material:HasParameter("Progress")):toBe(true)
		expect(material:HasParameter("Nothing")):toBe(false)
		expect(material:GetParameterNames()):toEqual({ "Progress", "EdgeColor", "Scroll", "Axis", "Extra", "NoiseMap" })

		-- Defaults until set.
		expect(material:GetParameter("Progress")):toBeNear(0.5, 1e-6)
		expect(material:GetParameter("EdgeColor")):toBeNear(Color(1, 0.5, 0, 1), 1e-6)
		expect(material:GetParameter("Scroll")):toBeNear(Vec2(0.25, 0), 1e-6)
		expect(material:GetParameter("Axis")):toBeNear(Vec3(0, 1, 0), 1e-6)
		expect(material:GetParameter("Extra")):toHaveType("Vec4")
		expect(material:GetParameter("NoiseMap")):toBeNil()

		material:SetParameter("Progress", 0.75)
		material:SetParameter("EdgeColor", Color(0, 1, 0))
		material:SetParameter("Scroll", Vec2(1, 2))
		material:SetParameter("Axis", Vec3(1, 0, 0))
		material:SetParameter("NoiseMap", Assets.Find("Builtin/White"))
		expect(material:GetParameter("Progress")):toBeNear(0.75, 1e-6)
		expect(material:GetParameter("EdgeColor")):toBeNear(Color(0, 1, 0, 1), 1e-6)
		expect(material:GetParameter("Scroll")):toBeNear(Vec2(1, 2), 1e-6)
		expect(material:GetParameter("Axis")):toBeNear(Vec3(1, 0, 0), 1e-6)
		expect(material:GetParameter("NoiseMap")):toBe(Assets.Find("Builtin/White"))

		-- nil resets to the default.
		material:SetParameter("Progress", nil)
		expect(material:GetParameter("Progress")):toBeNear(0.5, 1e-6)
		material.shader = nil
		expect(material.shader):toBeNil()
		expect(material:GetParameterNames()):toEqual({})
	end)

	it("rejects unknown names, wrong types, values outside the range and read-only materials", function()
		local shader = Test.MakeSurfaceShader(Source)
		local material = Assets.CreateMaterial({ shader = shader })
		expect(function() material:SetParameter("Progress", 2) end):toFail("must be between 0 and 1")
		expect(function() material:SetParameter("Progress", "high") end):toFail("Material:SetParameter(Progress)")
		expect(function() material:SetParameter("Scroll", 3) end):toFail("Material:SetParameter(Scroll)")
		expect(function() material:SetParameter("NoiseMap", Assets.Find("Builtin/Cube")) end):toFail("expected a Texture2D asset")
		expect(function() material:SetParameter("Speed", 1) end):toFail("has no property 'Speed' (it declares Progress, EdgeColor")
		expect(function() material:GetParameter("Speed") end):toFail("has no property 'Speed'")
		expect(material:GetParameter("Progress")):toBeNear(0.5, 1e-6)

		local plain = Assets.CreateMaterial()
		expect(function() plain:GetParameter("Progress") end):toFail("the material has no surface shader")
		expect(function() plain.shader = Assets.Find("Builtin/White") end):toFail("expects a SurfaceShader")
		local default = Assets.Load("Builtin/DefaultMaterial")
		expect(function() default:SetParameter("Progress", 1) end):toFail("read-only")
	end)
end)

describe("MeshRenderer material parameters", function()
	it("set parameters on the renderer's own instance and read them back", function()
		local shader = Test.MakeSurfaceShader(Source)
		local shared = Assets.CreateMaterial({ shader = shader, name = "Shared" })
		local entity, renderer = MakeRenderer("Parameters", shared)
		local _, other = MakeRenderer("Other", shared)

		expect(renderer:GetMaterialFloat("Progress")):toBeNear(0.5, 1e-6)
		renderer:SetMaterialParameter("Progress", 0.25)
		renderer:SetMaterialParameter("EdgeColor", Color(0, 0, 1, 1))
		renderer:SetMaterialParameter("NoiseMap", Assets.Find("Builtin/Black"))
		expect(renderer:GetMaterialFloat("Progress")):toBeNear(0.25, 1e-6)
		expect(renderer:GetMaterialColor("EdgeColor")):toBeNear(Color(0, 0, 1, 1), 1e-6)
		expect(renderer:GetMaterialVector("Scroll")):toBeNear(Vec4(0.25, 0, 0, 0), 1e-6)
		expect(renderer:GetMaterialVector("Axis")):toBeNear(Vec4(0, 1, 0, 0), 1e-6)
		expect(renderer:GetMaterialVector("EdgeColor")):toBeNear(Vec4(0, 0, 1, 1), 1e-6)
		expect(renderer:GetMaterialColor("Extra")):toBeNear(Color(2, 2, 2, 2), 1e-6)
		expect(renderer:GetMaterialTexture("NoiseMap")):toBe(Assets.Find("Builtin/Black"))

		-- The renderer got its own instance; the shared material and the other renderer are unchanged.
		expect(renderer:GetMaterial() == shared):toBe(false)
		expect(renderer:GetMaterial().name):toBe("Shared (Instance)")
		expect(shared:GetParameter("Progress")):toBeNear(0.5, 1e-6)
		expect(other:GetMaterialFloat("Progress")):toBeNear(0.5, 1e-6)
		renderer:SetMaterialParameter("Progress", nil)
		expect(renderer:GetMaterialFloat("Progress")):toBeNear(0.5, 1e-6)
		entity:Destroy()
	end)

	it("change no slot when the value does not fit every slot that declares the property", function()
		local asFloat = Assets.CreateMaterial({ shader = Test.MakeSurfaceShader("#pragma property float Speed = 1\nvoid Surface(SurfaceInput i, inout SurfaceOutput o) {}") })
		local asColor = Assets.CreateMaterial({ shader = Test.MakeSurfaceShader("#pragma property color Speed\nvoid Surface(SurfaceInput i, inout SurfaceOutput o) {}") })
		local entity, renderer = MakeRenderer("Two Slots")
		renderer.materials = { asFloat, asColor }
		expect(function() renderer:SetMaterialParameter("Speed", 2) end):toFail("expects a colour")
		expect(renderer:GetMaterial(1)):toBe(asFloat)
		expect(renderer:GetMaterial(2)):toBe(asColor)
		expect(asFloat:GetParameter("Speed")):toBeNear(1, 1e-6)
		entity:Destroy()
	end)

	it("report unknown properties, wrong getters and bad values", function()
		local shader = Test.MakeSurfaceShader(Source)
		local _, renderer = MakeRenderer("Errors", Assets.CreateMaterial({ shader = shader }))
		local _, plain = MakeRenderer("Plain")
		expect(function() renderer:SetMaterialParameter("Speed", 1) end):toFail("no material of the renderer has a surface shader with the property 'Speed'")
		expect(function() plain:GetMaterialFloat("Progress") end):toFail("no material of the renderer")
		expect(function() renderer:GetMaterialFloat("EdgeColor") end):toFail("the property is a color")
		expect(function() renderer:GetMaterialColor("Progress") end):toFail("the property is a float")
		expect(function() renderer:GetMaterialTexture("Scroll") end):toFail("the property is a float2")
		expect(function() renderer:GetMaterialVector("NoiseMap") end):toFail("the property is a texture")
		expect(function() renderer:SetMaterialParameter("Progress", 5) end):toFail("must be between 0 and 1")
		expect(renderer:GetMaterialFloat("Progress")):toBeNear(0.5, 1e-6)
	end)
end)
