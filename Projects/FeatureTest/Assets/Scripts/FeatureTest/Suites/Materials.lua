-- Materials: shading models (Lit, Unlit), the project's surface shader (Assets/Shaders/Pulse.hlsl,
-- compiled by the editor or read from Library/ShaderCache in an export) and its parameters on Material
-- and MeshRenderer (Docs/Design/Materials.md §7).
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect, afterEach = T.describe, T.it, T.expect, T.afterEach

local made = {}

local function Make(name, material)
	local entity = Scene.CreateEntity(name)
	made[#made + 1] = entity
	local renderer = entity:AddComponent("MeshRenderer")
	renderer.mesh = Assets.Find("Builtin/Cube")
	if material then
		renderer:SetMaterial(1, material)
	end
	return entity, renderer
end

describe("Materials", function()
	afterEach(function()
		for _, entity in ipairs(made) do
			if entity.isValid then
				entity:Destroy()
			end
		end
		made = {}
		Coroutine.WaitForFrames(1)
	end)

	it("load an unlit material and a surface shader material from the project", function()
		local unlit = Assets.Load("Assets/Materials/Unlit.mat")
		expect(unlit.shadingModel):toBe("Unlit")
		expect(unlit.vertexColor):toBe(true)
		expect(unlit.shader):toBeNil()

		local pulse = Assets.Load("Assets/Materials/Pulse.mat")
		local shader = Assets.Find("Assets/Shaders/Pulse.hlsl")
		expect(shader.type):toBe("SurfaceShader")
		expect(pulse.shader):toBe(shader)
		expect(pulse.shadingModel):toBe("Lit")
		expect(pulse:GetParameterNames()):toEqual({ "GlowColor", "Speed", "Scale", "Mask" })
		expect(pulse:HasParameter("Speed")):toBe(true)
		expect(pulse:GetParameter("Speed")):toBeNear(4, 1e-6)
		expect(pulse:GetParameter("GlowColor")):toBeNear(Color(1, 0.5, 0, 1), 1e-6)
		expect(pulse:GetParameter("Scale")):toBeNear(Vec2(1, 1), 1e-6)
		expect(pulse:GetParameter("Mask")):toBeNil()
		expect(function() pulse:SetParameter("Speed", 1) end):toFail("read-only")

		-- The scene's renderers use them.
		local sphere = Scene.FindEntityByName("Pulse Sphere"):GetComponent("MeshRenderer")
		expect(sphere:GetMaterial()):toBe(pulse)
		expect(sphere:GetMaterialFloat("Speed")):toBeNear(4, 1e-6)
		expect(Scene.FindEntityByName("Unlit Cube"):GetComponent("MeshRenderer"):GetMaterial()):toBe(unlit)
	end)

	it("change parameters on copies and renderer instances", function()
		local pulse = Assets.Load("Assets/Materials/Pulse.mat")
		local copy = Assets.CreateMaterial(pulse)
		copy.shadingModel = "Unlit"
		copy.vertexColor = false
		copy:SetParameter("Speed", 10)
		copy:SetParameter("Mask", Assets.Find("Assets/Textures/Checker.png"))
		expect(copy:GetParameter("Speed")):toBeNear(10, 1e-6)
		expect(copy:GetParameter("Mask")):toBe(Assets.Find("Assets/Textures/Checker.png"))
		expect(function() copy:SetParameter("Speed", 100) end):toFail("must be between 0 and 20")
		copy.shader = nil
		expect(copy:HasParameter("Speed")):toBe(false)

		local _, renderer = Make("Material Probe", pulse)
		renderer:SetMaterialParameter("Speed", 2)
		renderer:SetMaterialParameter("GlowColor", Color(0, 1, 0, 1))
		renderer:SetMaterialParameter("Mask", Assets.Find("Builtin/Black"))
		expect(renderer:GetMaterialFloat("Speed")):toBeNear(2, 1e-6)
		expect(renderer:GetMaterialColor("GlowColor")):toBeNear(Color(0, 1, 0, 1), 1e-6)
		expect(renderer:GetMaterialVector("Scale")):toBeNear(Vec4(1, 1, 0, 0), 1e-6)
		expect(renderer:GetMaterialTexture("Mask")):toBe(Assets.Find("Builtin/Black"))
		expect(pulse:GetParameter("Speed")):toBeNear(4, 1e-6)
		expect(function() renderer:SetMaterialParameter("Nothing", 1) end):toFail("no material of the renderer")
	end)
end)
