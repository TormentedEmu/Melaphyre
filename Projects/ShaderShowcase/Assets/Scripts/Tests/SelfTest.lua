-- SelfTest.lua: the ShaderShowcase's in-game test run (only in Assets/Scenes/SelfTest.scene, a copy of
-- Main.scene with this behaviour):
--   Melaphyre-Runtime --project Projects/ShaderShowcase/ShaderShowcase.mproj --test --headless --scene Assets/Scenes/SelfTest.scene
-- Loads every surface shader (a compile error is an engine error, which fails the run), checks the
-- materials' shading models and parameters, changes parameters on renderer instances, and quits with the
-- number of failures as the exit code.
local SelfTest = {}

function SelfTest:OnStart()
	self:StartCoroutine(function()
		local failures = 0
		local function check(name, ok, detail)
			if ok then
				Debug.Log("PASS " .. name)
			else
				failures = failures + 1
				Debug.LogError("FAIL " .. name .. (detail ~= nil and (": " .. tostring(detail)) or ""))
			end
		end
		local function renderer(name)
			return Scene.FindEntityByName(name):GetComponent("MeshRenderer")
		end

		Coroutine.WaitForFrames(10)
		for _, path in ipairs({ "Assets/Shaders/Dissolve.hlsl", "Assets/Shaders/Toon.hlsl", "Assets/Shaders/Hologram.hlsl" }) do
			local shader = Assets.Load(path)
			check(path .. " loads as a surface shader", shader ~= nil and shader.type == "SurfaceShader")
		end

		local unlit = renderer("Unlit Cube"):GetMaterial()
		check("the cube is unlit", unlit.shadingModel == "Unlit" and unlit.shader == nil)
		local dissolve = renderer("Dissolve Sphere"):GetMaterial()
		check("the dissolve material masks", dissolve.alphaMode == "Mask" and dissolve:HasParameter("Progress"))
		check("the dissolve progress comes from the material", math.abs(dissolve:GetParameter("Progress") - 0.45) < 1e-5, dissolve:GetParameter("Progress"))
		local toon = renderer("Toon Torus"):GetMaterial()
		check("the toon material lights itself", toon.shadingModel == "Unlit" and math.abs(toon:GetParameter("Bands") - 3) < 1e-5)
		local hologram = renderer("Hologram Capsule"):GetMaterial()
		check("the hologram blends", hologram.alphaMode == "Blend" and hologram:GetParameter("LineDensity") == 40)

		-- Parameters change on the renderer's own instance; the project material stays.
		local sphere = renderer("Dissolve Sphere")
		sphere:SetMaterialParameter("Progress", 0.8)
		check("a renderer instance takes the new progress", math.abs(sphere:GetMaterialFloat("Progress") - 0.8) < 1e-5)
		check("the project material keeps its progress", math.abs(dissolve:GetParameter("Progress") - 0.45) < 1e-5)
		local ok = pcall(function() sphere:SetMaterialParameter("Progress", 2) end)
		check("values outside the declared range are refused", not ok)

		Coroutine.WaitForFrames(60)
		check("two seconds of frames ran", Time.frameCount >= 70, Time.frameCount)
		Debug.Log(string.format("ShaderShowcase self-test: %d failure(s)", failures))
		Application.Quit(failures)
	end)
end

return SelfTest
