-- SelfTest.lua: the InstancingDemo's in-game test run (only in Assets/Scenes/SelfTest.scene, Main.scene with
-- a smaller field, the camera standing still and this behaviour):
--   Melaphyre-Runtime --project Projects/InstancingDemo/InstancingDemo.mproj --test --headless --scene Assets/Scenes/SelfTest.scene
-- Checks the field's LOD groups and the levels the camera sees, then (when a GPU renders the frames) the
-- renderer's statistics with and without instancing and with every object at its most detailed level.
-- Quits with the number of failures as the exit code.
local SelfTest = {}

SelfTest.Properties = {
	field = { type = "Entity" },
	hud = { type = "Entity" },
}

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

		Coroutine.WaitForFrames(3)
		local field = self.field:GetScript("Field")
		local hud = self.hud:GetScript("Hud")
		local objects = field.objects
		check("the field spawned every object", #objects == field.count and field.trees + field.rocks == field.count, #objects)
		check("trees and rocks", field.trees > field.rocks and field.rocks > 0, field.rocks)

		-- Every object is a LOD group of three levels with one renderer each, made from the model's nodes.
		local groups, nearest, farthest = 0, nil, nil
		local camera = Camera.main.transform.position
		for _, entity in ipairs(objects) do
			local group = entity:GetComponent("LODGroup")
			if group and #group.levels == 3 and #group.levels[1].Renderers == 1 and group.size > 0.5 then
				groups = groups + 1
			end
			local distance = (entity.transform.position - camera).magnitude
			if not nearest or distance < nearest.distance then
				nearest = { entity = entity, distance = distance }
			end
			-- The farthest tree (small rocks far away are culled: their last level ends at 1 % of the view).
			if entity.name == "Tree" and (not farthest or distance > farthest.distance) then
				farthest = { entity = entity, distance = distance }
			end
		end
		check("every object has a three-level LOD group", groups == #objects, groups)
		local first = objects[1]:GetComponent("LODGroup")
		check("the levels show the model's _LOD nodes", first.levels[1].Renderers[1].name:find("_LOD0$") ~= nil and first.levels[3].Renderers[1].name:find("_LOD2$") ~= nil)
		check("the nearest object shows LOD 0", nearest.entity:GetComponent("LODGroup"):GetCurrentLOD() == 0, nearest.distance)
		check("the farthest tree shows LOD 2", farthest.entity:GetComponent("LODGroup"):GetCurrentLOD() == 2, farthest.distance)

		Coroutine.WaitForFrames(2)
		local instanced = Graphics.stats
		if instanced.renderables > 0 then
			check("every group is counted", instanced.lodGroups == #objects, instanced.lodGroups)
			-- Each group hides the two levels it does not show (and all three when culled).
			check("the other levels are hidden", instanced.lodHidden >= 2 * #objects, instanced.lodHidden)
			check("instancing draws thousands of objects in few draws", instanced.instancing and instanced.batches * 20 < instanced.instances, instanced.batches .. " / " .. instanced.instances)

			hud:ToggleInstancing()
			Coroutine.WaitForFrames(2)
			local separate = Graphics.stats
			check("instancing off draws every instance separately", not separate.instancing and separate.batches == separate.instances, separate.batches)
			check("the same instances and triangles either way", separate.instances == instanced.instances and separate.triangles == instanced.triangles, separate.triangles .. " vs " .. instanced.triangles)
			hud:ToggleInstancing()

			-- Bias 100: every object at its most detailed level, none culled.
			Graphics.lodBias = 100
			Coroutine.WaitForFrames(2)
			local detailed = Graphics.stats
			check("bias 100 shows LOD 0 everywhere", detailed.lodHidden == 2 * #objects, detailed.lodHidden)
			check("the detailed field has far more triangles", detailed.triangles > instanced.triangles * 2, detailed.triangles .. " vs " .. instanced.triangles)
			Graphics.lodBias = 1
		else
			Debug.Log("no GPU: the renderer statistics are not checked")
		end

		hud:NextLODBias()
		check("B cycles the LOD bias", Graphics.lodBias == 2, Graphics.lodBias)
		Graphics.lodBias = 1
		Coroutine.WaitForFrames(40)
		local text = self.hud:GetComponent("TextRenderer").text
		check("the HUD shows the frame rate and the field", text:find("FPS", 1, true) ~= nil and text:find(tostring(#objects), 1, true) ~= nil, text)
		Debug.Log(string.format("InstancingDemo self-test: %d failure(s)", failures))
		Application.Quit(failures)
	end)
end

return SelfTest
