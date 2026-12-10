-- Generic access to every reflected component field (Docs/Design/Scripting.md §13).
describe("Components", function()
	it("read and write every field of every component", function()
		local entity = Scene.CreateEntity("Everything")
		for _, name in ipairs(Test.ComponentNames()) do
			local component = entity:GetComponent(name) or entity:AddComponent(name)
			expect(component):toBeTruthy()
			for field, value in pairs(component) do
				if type(value) ~= "function" then
					local ok, message = pcall(function() component[field] = value end)
					if not ok then
						expect(message):toBeTruthy()
						expect(string.find(message, "read-only", 1, true) ~= nil):toBe(true)
					end
				end
			end
		end
	end)

	it("know the entity they belong to", function()
		local entity = Scene.CreateEntity("Owner")
		for _, name in ipairs(Test.ComponentNames()) do
			local component = entity:GetComponent(name) or entity:AddComponent(name)
			expect(component.entity):toBe(entity)
			expect(function() component.entity = entity end):toFail("read-only")
			for field in pairs(component) do
				expect(field ~= "entity"):toBe(true)
			end
		end
		local light = entity:GetComponent("Light")
		expect(light.entity.name):toBe("Owner")
		expect(function() return light.entiti end):toFail("did you mean 'entity'")
		entity:RemoveComponent("Light")
		expect(function() return light.entity end):toFail("was removed")
	end)

	it("convert values to the field types", function()
		local entity = Scene.CreateEntity("Lamp")
		local light = entity:AddComponent("Light")
		light.intensity = 3
		expect(light.intensity):toBe(3)
		light.type = "Spot"
		expect(light.type):toBe("Spot")
		light.type = 1
		expect(light.type):toBe("Point")
		light.color = Color(1, 0, 0)
		expect(light.color):toEqual(Color(1, 0, 0, 1))
		light.castShadows = false
		expect(light.castShadows):toBe(false)
		local camera = entity:AddComponent("Camera")
		camera.fieldOfView = 75
		expect(camera.fieldOfView):toBe(75)
		local post = entity:AddComponent("PostProcess")
		post.ssaoEnabled = false
		expect(post.ssaoEnabled):toBe(false)
		post.fxaaEnabled = false
		expect(post.fxaaEnabled):toBe(false)
		local body = entity:AddComponent("Rigidbody")
		body.freezeRotation = { true, false, true }
		expect(body.freezeRotation):toEqual({ true, false, true })
		local transform = entity:GetComponent("Transform")
		transform.translation = Vec3(1, 2, 3)
		expect(entity.transform.localPosition):toEqual(Vec3(1, 2, 3))
		transform.rotation = Vec3(0, 90, 0)
		expect(transform.rotation):toBeNear(Vec3(0, 90, 0), 1e-4)
		expect(getmetatable(transform)):toBe("TransformComponent")
	end)

	it("report invalid values, unknown members and read-only fields", function()
		local entity = Scene.CreateEntity("Errors")
		local light = entity:AddComponent("Light")
		expect(function() light.intensity = "bright" end):toFail("Light.intensity: expected number, got string")
		expect(function() light.type = "Laser" end):toFail("'Laser' is not one of")
		expect(function() return light.intensty end):toFail("did you mean 'intensity'")
		expect(function() light.brightness = 1 end):toFail("Light has no member 'brightness'")
		local scripts = entity:AddComponent("Script")
		expect(function() scripts.scripts = {} end):toFail("Script.scripts is read-only")
		expect(tostring(light)):toBe("Light(entity 'Errors')")
		expect(light == entity:GetComponent("Light")):toBe(true)
		expect(light == scripts):toBe(false)
	end)

	it("fail cleanly once removed or destroyed", function()
		local entity = Scene.CreateEntity("Gone")
		local light = entity:AddComponent("Light")
		entity:RemoveComponent("Light")
		expect(function() return light.intensity end):toFail("Light was removed from 'Gone'")
		local camera = entity:AddComponent("Camera")
		entity:Destroy()
		Test.StepFrames(1)
		expect(function() return camera.depth end):toFail("destroyed entity")
		expect(tostring(camera)):toBe("CameraComponent(destroyed entity)")
	end)
end)
