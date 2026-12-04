-- Camera and Screen: the main camera, conversions between screen pixels (from the top-left corner)
-- and the world with the engine's projection (forward is -Z), and the host's view size and cursor.
-- The test host reports an 800 x 600 view.

local cameras = {}

local function MakeCamera(name, position, primary)
	local entity = Scene.CreateEntity(name)
	entity.transform.position = position
	local camera = entity:AddComponent("Camera")
	camera.primary = primary ~= false
	cameras[#cameras + 1] = entity
	return entity, camera
end

describe("Camera", function()
	afterEach(function()
		for _, entity in ipairs(cameras) do
			entity:Destroy()
		end
		cameras = {}
		Test.StepFrames(1)
	end)

	it("has no main camera until one exists", function()
		expect(Camera.main):toBeNil()
		expect(Camera.ScreenToWorldRay(Vec2(400, 300))):toBeNil()
		expect(Camera.WorldToScreenPoint(Vec3(0, 0, -5))):toBeNil()
		expect(Camera.ScreenToWorldPoint(Vec3(400, 300, 5))):toBeNil()
		local entity = MakeCamera("Eye", Vec3(0, 0, 0))
		expect(Camera.main):toBe(entity)
		expect(tostring(entity:GetComponent("Camera"))):toBe("CameraComponent(entity 'Eye')")
	end)

	it("converts between screen pixels and the world", function()
		local entity, camera = MakeCamera("Eye", Vec3(0, 0, 0))
		camera.fieldOfView = 90

		-- The centre of the view is straight ahead; rays start on the near plane.
		local ray = Camera.ScreenToWorldRay(Vec2(400, 300))
		expect(ray.direction):toBeNear(Vec3(0, 0, -1), 1e-5)
		expect(ray.origin):toBeNear(Vec3(0, 0, -camera.nearClip), 1e-5)
		expect(Camera.WorldToScreenPoint(Vec3(0, 0, -10))):toBeNear(Vec3(400, 300, 10), 1e-3)
		-- A 90 degree vertical field of view on a 4:3 view: the top edge is as far up as the depth.
		expect(Camera.WorldToScreenPoint(Vec3(0, 10, -10))):toBeNear(Vec3(400, 0, 10), 1e-3)
		expect(Camera.WorldToScreenPoint(Vec3(40 / 3, 0, -10))):toBeNear(Vec3(800, 300, 10), 1e-3)
		expect(Camera.ScreenToWorldPoint(Vec3(800, 600, 10))):toBeNear(Vec3(40 / 3, -10, -10), 1e-3)
		expect(Camera.ScreenToWorldRay(Vec3(400, 300, 99)).direction):toBeNear(Vec3(0, 0, -1), 1e-5)

		-- A moved and turned camera: round trips, and rays through the mouse position.
		entity.transform.position = Vec3(5, 2, 1)
		entity.transform.rotation = Quat.Euler(-20, 30, 0)
		local world = Camera.ScreenToWorldPoint(Vec3(123, 456, 7.5))
		expect(Camera.WorldToScreenPoint(world)):toBeNear(Vec3(123, 456, 7.5), 1e-2)
		Test.InjectMousePosition(200, 150)
		Test.StepFrames(1)
		ray = Camera.ScreenToWorldRay(Input.mousePosition)
		local through = Camera.ScreenToWorldPoint(Vec3(200, 150, 20))
		expect((through - ray.origin).normalized):toBeNear(ray.direction, 1e-4)
		-- Points behind the camera have a negative depth.
		local behind = entity.transform.position - entity.transform.forward * 3
		expect(Camera.WorldToScreenPoint(behind).z):toBeNear(-3, 1e-3)
	end)

	it("converts with orthographic cameras", function()
		local entity, camera = MakeCamera("Top", Vec3(0, 10, 0))
		entity.transform.rotation = Quat.Euler(-90, 0, 0) -- looking down; the top of the view is -Z
		camera.projection = "Orthographic"
		camera.orthographicSize = 5
		local ray = Camera.ScreenToWorldRay(Vec2(800, 600))
		expect(ray.direction):toBeNear(Vec3(0, -1, 0), 1e-5)
		expect(ray.origin):toBeNear(Vec3(20 / 3, 10 - camera.nearClip, 5), 1e-4)
		expect(Camera.WorldToScreenPoint(Vec3(0, 0, -5))):toBeNear(Vec3(400, 0, 10), 1e-3)
		expect(Camera.ScreenToWorldPoint(Vec3(0, 300, 4))):toBeNear(Vec3(-20 / 3, 6, 0), 1e-4)
	end)

	it("uses a given camera and rejects other values", function()
		MakeCamera("Main", Vec3(0, 0, 0))
		local side = MakeCamera("Side", Vec3(0, 0, 0), false)
		side.transform.rotation = Quat.Euler(0, 90, 0) -- looks along -X
		expect(Camera.main.name):toBe("Main")
		expect(Camera.ScreenToWorldRay(Vec2(400, 300), side).direction):toBeNear(Vec3(-1, 0, 0), 1e-5)
		expect(Camera.WorldToScreenPoint(Vec3(-10, 0, 0), side)):toBeNear(Vec3(400, 300, 10), 1e-3)
		expect(Camera.ScreenToWorldPoint(Vec3(400, 300, 2), side)):toBeNear(Vec3(-2, 0, 0), 1e-4)
		local plain = Scene.CreateEntity("Plain")
		expect(function() Camera.ScreenToWorldRay(Vec2(0, 0), plain) end):toFail("'Plain' has no Camera component")
		expect(function() Camera.WorldToScreenPoint(Vec3(0, 0, 0), 5) end):toFail("camera must be an Entity")
		expect(function() Camera.ScreenToWorldPoint(Vec2(1, 2)) end):toFail("expects a Vec3")
		expect(function() Camera.ScreenToWorldRay("centre") end):toFail("expects a Vec2 or Vec3")
		expect(function() Camera.main = side end):toFail("read-only")
		plain:Destroy()
	end)

	it("gives nil while the view has no area", function()
		MakeCamera("Eye", Vec3(0, 0, 0))
		Test.SetScreenSize(0, 0)
		expect(Camera.ScreenToWorldRay(Vec2(0, 0))):toBeNil()
		expect(Camera.WorldToScreenPoint(Vec3(0, 0, -1))):toBeNil()
		expect(Camera.ScreenToWorldPoint(Vec3(0, 0, 1))):toBeNil()
		Test.SetScreenSize(800, 600)
		expect(Camera.ScreenToWorldRay(Vec2(0 / 0, 0))):toBeNil()
		expect(Camera.WorldToScreenPoint(Vec3(1 / 0, 0, 0))):toBeNil()
	end)
end)

describe("Screen", function()
	it("reports the host's view size", function()
		expect(Screen.width):toBe(800)
		expect(Screen.height):toBe(600)
		Test.SetScreenSize(1920, 1080)
		expect(Screen.width):toBe(1920)
		expect(Screen.height):toBe(1080)
		Test.SetScreenSize(800, 600)
		expect(function() Screen.width = 5 end):toFail("read-only")
	end)

	it("forwards cursor requests to the host", function()
		expect(Screen.cursorVisible):toBe(true)
		expect(Screen.cursorLockMode):toBe("None")
		Screen.cursorVisible = false
		Screen.cursorLockMode = "Locked"
		local count, visible, mode = Test.CursorRequests()
		expect(count):toBe(2)
		expect(visible):toBe(false)
		expect(mode):toBe("Locked")
		Screen.cursorLockMode = "Locked" -- unchanged: not forwarded again
		expect((Test.CursorRequests())):toBe(2)
		Screen.cursorLockMode = "Confined"
		expect(Screen.cursorLockMode):toBe("Confined")
		expect(function() Screen.cursorLockMode = "Hidden" end):toFail("not one of")
		expect(function() Screen.cursorVisible = "no" end):toFail()
		Screen.cursorVisible = true
		Screen.cursorLockMode = "None"
	end)
end)
