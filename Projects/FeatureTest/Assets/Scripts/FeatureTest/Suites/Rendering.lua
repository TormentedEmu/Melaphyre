-- Rendering: the main camera and screen conversions, the fields of every rendering component
-- (Camera, Light, SkyLight, Fog, PostProcess, MeshRenderer, TextRenderer, SpriteRenderer, LODGroup), and the
-- Graphics settings and statistics. The renderer draws whatever these tests leave in the scene for a frame (headless
-- runs render offscreen when a GPU exists).
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect, afterEach = T.describe, T.it, T.expect, T.afterEach

local made = {}

local function Make(name)
	local entity = Scene.CreateEntity(name)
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

describe("Camera", function()
	it("converts between screen pixels and the world with the main camera", function()
		local main = Camera.main
		expect(main):toBe(Scene.FindEntityByName("Main Camera"))
		local transform = main.transform
		local centre = Vec2(Screen.width / 2, Screen.height / 2)
		local ahead = transform.position + transform.forward * 10
		expect(Camera.WorldToScreenPoint(ahead)):toBeNear(Vec3(centre.x, centre.y, 10), 1e-2)
		local ray = Camera.ScreenToWorldRay(centre)
		expect(ray.direction):toBeNear(transform.forward, 1e-4)
		local world = Camera.ScreenToWorldPoint(Vec3(Screen.width * 0.25, Screen.height * 0.75, 7.5))
		expect(Camera.WorldToScreenPoint(world)):toBeNear(Vec3(Screen.width * 0.25, Screen.height * 0.75, 7.5), 1e-2)
		expect(function() Camera.main = main end):toFail("read-only")
	end)

	it("converts with another camera, here orthographic", function()
		local overview = Scene.FindEntityByName("Overview Camera")
		local centre = Vec2(Screen.width / 2, Screen.height / 2)
		local ray = Camera.ScreenToWorldRay(centre, overview)
		expect(ray.direction):toBeNear(Vec3(0, -1, 0), 1e-5)
		expect(Camera.WorldToScreenPoint(Vec3(0, 0, 0), overview)):toBeNear(Vec3(centre.x, centre.y, 30), 1e-2)
		expect(Camera.ScreenToWorldPoint(Vec3(centre.x, centre.y, 10), overview)):toBeNear(Vec3(0, 20, 0), 1e-3)
	end)
end)

describe("Rendering components", function()
	afterEach(DestroyMade)

	it("Camera reads and writes every field", function()
		local camera = Make("Spare Camera"):AddComponent("Camera")
		camera.primary = false
		camera.projection = "Orthographic"
		camera.fieldOfView = 75
		camera.orthographicSize = 8
		camera.nearClip = 0.3
		camera.farClip = 250
		camera.clearMode = "SolidColor"
		camera.backgroundColor = Color(0.2, 0.3, 0.4, 1)
		camera.depth = -5
		expect(camera.primary):toBe(false)
		expect(camera.projection):toBe("Orthographic")
		expect(camera.fieldOfView):toBe(75)
		expect(camera.orthographicSize):toBe(8)
		expect(camera.nearClip):toBeNear(0.3, 1e-6)
		expect(camera.farClip):toBe(250)
		expect(camera.clearMode):toBe("SolidColor")
		expect(camera.backgroundColor):toBeNear(Color(0.2, 0.3, 0.4, 1), 1e-6)
		expect(camera.depth):toBe(-5)
		expect(Camera.main.name):toBe("Main Camera")
	end)

	it("Light reads and writes every field", function()
		local light = Make("Spare Light"):AddComponent("Light")
		light.type = "Spot"
		light.color = Color(1, 0.5, 0.25)
		light.intensity = 30
		light.range = 12
		light.innerConeAngle = 15
		light.outerConeAngle = 30
		light.castShadows = false
		light.shadowSoftness = 2
		light.shadowBias = 0.005
		light.shadowNormalBias = 0.05
		expect(light.type):toBe("Spot")
		expect(light.color):toBeNear(Color(1, 0.5, 0.25, 1), 1e-6)
		expect(light.intensity):toBe(30)
		expect(light.range):toBe(12)
		expect(light.innerConeAngle):toBe(15)
		expect(light.outerConeAngle):toBe(30)
		expect(light.castShadows):toBe(false)
		expect(light.shadowSoftness):toBe(2)
		expect(light.shadowBias):toBeNear(0.005, 1e-6)
		expect(light.shadowNormalBias):toBeNear(0.05, 1e-6)
		Coroutine.WaitForFrames(1)
	end)

	it("Fog reads and writes every field", function()
		local fog = Make("Spare Fog"):AddComponent("Fog")
		expect(fog.density):toBeNear(0.02, 1e-6)
		fog.color = Color(1, 0.5, 0.25)
		fog.intensity = 2
		fog.density = 0.1
		fog.height = -3
		fog.heightFalloff = 0.5
		fog.startDistance = 12
		fog.maxOpacity = 0.75
		fog.skyOpacity = 0.25
		expect(fog.color):toBeNear(Color(1, 0.5, 0.25, 1), 1e-6)
		expect(fog.intensity):toBe(2)
		expect(fog.density):toBeNear(0.1, 1e-6)
		expect(fog.height):toBe(-3)
		expect(fog.heightFalloff):toBe(0.5)
		expect(fog.startDistance):toBe(12)
		expect(fog.maxOpacity):toBe(0.75)
		expect(fog.skyOpacity):toBe(0.25)
		expect(fog.entity.name):toBe("Spare Fog")
	end)

	it("SkyLight and PostProcess read and write every field", function()
		local entity = Make("Spare Environment")
		local sky = entity:AddComponent("SkyLight")
		sky.environment = Assets.Find("Builtin/StudioSmall")
		sky.intensity = 0.5
		sky.rotation = 90
		sky.showSkybox = false
		sky.skyboxBlur = 0.5
		expect(sky.environment.path):toBe("Builtin/StudioSmall")
		expect(sky.intensity):toBe(0.5)
		expect(sky.rotation):toBe(90)
		expect(sky.showSkybox):toBe(false)
		expect(sky.skyboxBlur):toBe(0.5)

		local post = entity:AddComponent("PostProcess")
		post.exposure = 1
		post.autoExposure = true
		post.tonemapper = "PBRNeutral"
		post.bloomEnabled = false
		post.bloomIntensity = 0.1
		post.bloomThreshold = 2
		post.ssaoEnabled = false
		post.ssaoRadius = 1
		post.ssaoIntensity = 0.5
		post.fxaaEnabled = false
		post.gamma = 2.4
		expect(post.exposure):toBe(1)
		expect(post.autoExposure):toBe(true)
		expect(post.tonemapper):toBe("PBRNeutral")
		expect(post.bloomEnabled):toBe(false)
		expect(post.bloomIntensity):toBeNear(0.1, 1e-6)
		expect(post.bloomThreshold):toBe(2)
		expect(post.ssaoEnabled):toBe(false)
		expect(post.ssaoRadius):toBe(1)
		expect(post.ssaoIntensity):toBe(0.5)
		expect(post.fxaaEnabled):toBe(false)
		expect(post.gamma):toBeNear(2.4, 1e-6)
	end)

	it("MeshRenderer reads and writes every field", function()
		local renderer = Make("Spare Renderer"):AddComponent("MeshRenderer")
		renderer.mesh = Assets.Find("Builtin/Cone")
		renderer.materials = { Assets.Load("Assets/Materials/Red.mat") }
		renderer.castShadows = false
		renderer.receiveShadows = false
		expect(renderer.mesh.path):toBe("Builtin/Cone")
		expect(#renderer.materials):toBe(1)
		expect(renderer.materials[1].path):toBe("Assets/Materials/Red.mat")
		expect(renderer.castShadows):toBe(false)
		expect(renderer.receiveShadows):toBe(false)
		Coroutine.WaitForFrames(1)
	end)

	it("TextRenderer reads and writes every field", function()
		local text = Make("Spare Text"):AddComponent("TextRenderer")
		text.text = "Hello, Melaphyre"
		text.font = Assets.Find("Builtin/JetBrainsMono")
		text.fontSize = 20
		text.color = Color(0, 1, 0.5, 1)
		text.space = "Screen"
		text.anchor = "BottomRight"
		text.offset = Vec2(-10, -10)
		text.alignment = "Right"
		expect(text.text):toBe("Hello, Melaphyre")
		expect(text.font.path):toBe("Builtin/JetBrainsMono")
		expect(text.fontSize):toBe(20)
		expect(text.color):toBeNear(Color(0, 1, 0.5, 1), 1e-6)
		expect(text.space):toBe("Screen")
		expect(text.anchor):toBe("BottomRight")
		expect(text.offset):toEqual(Vec2(-10, -10))
		expect(text.alignment):toBe("Right")
		Coroutine.WaitForFrames(1)
	end)

	it("SpriteRenderer reads and writes every field and draws sheet sprites", function()
		local authored = Scene.FindEntityByName("Sprite"):GetComponent("SpriteRenderer")
		expect(authored.sprite.path):toBe("Assets/Textures/Sprites.png#Sprite0")
		expect(authored.sprite.type):toBe("Sprite")
		local sprite = Make("Spare Sprite"):AddComponent("SpriteRenderer")
		sprite.sprite = Assets.Find("Assets/Textures/Sprites.png#Sprite:Sprites_1")
		sprite.color = Color(1, 0.5, 0.25, 0.75)
		sprite.flipX = true
		sprite.flipY = true
		sprite.drawMode = "Sliced"
		sprite.size = Vec2(2, 1)
		sprite.sortingLayer = 3
		sprite.orderInLayer = -2
		expect(sprite.sprite.path):toBe("Assets/Textures/Sprites.png#Sprite1")
		expect(sprite.color):toBeNear(Color(1, 0.5, 0.25, 0.75), 1e-6)
		expect(sprite.flipX):toBe(true)
		expect(sprite.flipY):toBe(true)
		expect(sprite.drawMode):toBe("Sliced")
		expect(sprite.size):toEqual(Vec2(2, 1))
		expect(sprite.sortingLayer):toBe(3)
		expect(sprite.orderInLayer):toBe(-2)
		sprite.sprite = Assets.Find("Builtin/RoundedRect")
		expect(sprite.sprite.path):toBe("Builtin/RoundedRect")
		Coroutine.WaitForFrames(1)
	end)
end)

describe("LODGroup", function()
	afterEach(function()
		local group = Scene.FindEntityByName("LOD Tree"):GetComponent("LODGroup")
		group.forceLOD = -1
		group.size = 1
		group.localReferencePoint = Vec3(0, 0.5, 0)
		Graphics.lodBias = 1
		Graphics.maximumLODLevel = 0
	end)

	it("reads the scene's group and shows the level its size on screen picks", function()
		local tree = Scene.FindEntityByName("LOD Tree")
		local group = tree:GetComponent("LODGroup")
		expect(#group.levels):toBe(2)
		expect(group.levels[1].ScreenRelativeHeight):toBeNear(0.1, 1e-6)
		expect(group.levels[1].Renderers[1]):toBe(Scene.FindEntityByName("LOD Tree_LOD0"))
		expect(group.levels[2].Renderers[1]):toBe(Scene.FindEntityByName("LOD Tree_LOD1"))
		expect(group.localReferencePoint):toBeNear(Vec3(0, 0.5, 0), 1e-6)
		expect(group.size):toBe(1)
		expect(group.forceLOD):toBe(-1)
		-- About 20 units from the main camera: 1 / (2 * 20 * tan 30°) = 0.043, between 0.1 and 0.02.
		expect(group:GetCurrentLOD()):toBe(1)
		Graphics.lodBias = 3
		expect(group:GetCurrentLOD()):toBe(0)
		Graphics.maximumLODLevel = 1
		expect(group:GetCurrentLOD()):toBe(1)
		Graphics.maximumLODLevel = 0
		Graphics.lodBias = 0.25
		expect(group:GetCurrentLOD()):toBe(-1)
		Coroutine.WaitForFrames(1)
		local stats = Graphics.stats
		if stats.renderables > 0 then
			-- The culled tree's two renderers are hidden.
			expect(stats.lodGroups >= 1):toBe(true)
			expect(stats.lodHidden >= 2):toBe(true)
		end
		Graphics.lodBias = 1
		group.forceLOD = 0
		expect(group:GetCurrentLOD()):toBe(0)
		group.forceLOD = 2
		expect(group:GetCurrentLOD()):toBe(-1)
	end)

	it("writes every field and recalculates its bounds", function()
		local tree = Scene.FindEntityByName("LOD Tree")
		local group = tree:GetComponent("LODGroup")
		group.size = 4
		group.localReferencePoint = Vec3(1, 2, 3)
		expect(group.size):toBe(4)
		expect(group.localReferencePoint):toBeNear(Vec3(1, 2, 3), 1e-6)
		-- A unit sphere and a unit cube centred 0.5 up.
		expect(group:RecalculateBounds()):toBe(true)
		expect(group.size):toBeNear(1, 1e-5)
		expect(group.localReferencePoint):toBeNear(Vec3(0, 0.5, 0), 1e-5)
		local levels = group.levels
		group.levels = { { ScreenRelativeHeight = 0.2, Renderers = { Scene.FindEntityByName("LOD Tree_LOD1") } } }
		expect(#group.levels):toBe(1)
		expect(group.levels[1].ScreenRelativeHeight):toBeNear(0.2, 1e-6)
		group.levels = levels
		expect(#group.levels):toBe(2)
		-- Out-of-range values are clamped like every ranged field.
		group.forceLOD = 9
		expect(group.forceLOD):toBe(8)
	end)
end)

describe("Graphics", function()
	afterEach(function()
		Graphics.instancing = true
		Graphics.lodBias = 1
		Graphics.maximumLODLevel = 0
	end)

	it("sets the LOD quality settings within their ranges", function()
		Graphics.lodBias = 2
		expect(Graphics.lodBias):toBe(2)
		Graphics.maximumLODLevel = 3
		expect(Graphics.maximumLODLevel):toBe(3)
		expect(function() Graphics.lodBias = 0 end):toFail("lodBias")
		expect(function() Graphics.maximumLODLevel = 8 end):toFail("maximumLODLevel")
	end)

	it("switches instancing and reports the game's frame statistics", function()
		expect(Graphics.instancing):toBe(true)
		Coroutine.WaitForFrames(1)
		local stats = Graphics.stats
		for _, name in ipairs({ "drawCalls", "shadowDrawCalls", "batches", "instances", "triangles", "renderables", "visible", "lodGroups", "lodHidden" }) do
			expect(math.type(stats[name])):toBe("integer")
		end
		-- Every instance is drawn by some batch; without graphics every count is 0.
		expect(stats.batches <= stats.instances):toBe(true)
		expect(stats.visible <= stats.renderables):toBe(true)
		expect(stats.instancing):toBe(true)

		-- Without instancing every instance is its own draw (the same image).
		Graphics.instancing = false
		expect(Graphics.instancing):toBe(false)
		Coroutine.WaitForFrames(2)
		local separate = Graphics.stats
		expect(separate.batches):toBe(separate.instances)
		expect(separate.instancing == false or separate.drawCalls == 0):toBe(true)
	end)
end)
