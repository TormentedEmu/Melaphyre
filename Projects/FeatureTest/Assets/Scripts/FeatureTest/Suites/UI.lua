-- UI: the canvas components and their fields (Canvas, RectTransform, Image, RectMask, Button, Toggle, Slider,
-- ScrollRect, the layout groups, LayoutElement and UI text). The authored HUD canvas of the scene is drawn
-- and runs its event system every frame these tests run.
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

-- Reads and writes the fields every selectable (Button, Toggle, Slider) shares.
local function CheckSelectableFields(selectable, target)
	selectable.interactable = false
	selectable.targetGraphic = target
	selectable.normalColor = Color(0.9, 0.9, 0.9, 1)
	selectable.highlightedColor = Color(1, 1, 1, 1)
	selectable.pressedColor = Color(0.5, 0.5, 0.5, 1)
	selectable.selectedColor = Color(0.95, 0.95, 1, 1)
	selectable.disabledColor = Color(0.4, 0.4, 0.4, 0.5)
	selectable.fadeDuration = 0.25
	selectable.navigation = "Explicit"
	selectable.selectOnUp = target
	selectable.selectOnDown = target
	selectable.selectOnLeft = target
	selectable.selectOnRight = target
	expect(selectable.interactable):toBe(false)
	expect(selectable.targetGraphic):toBe(target)
	expect(selectable.normalColor):toBeNear(Color(0.9, 0.9, 0.9, 1), 1e-6)
	expect(selectable.highlightedColor):toBeNear(Color(1, 1, 1, 1), 1e-6)
	expect(selectable.pressedColor):toBeNear(Color(0.5, 0.5, 0.5, 1), 1e-6)
	expect(selectable.selectedColor):toBeNear(Color(0.95, 0.95, 1, 1), 1e-6)
	expect(selectable.disabledColor):toBeNear(Color(0.4, 0.4, 0.4, 0.5), 1e-6)
	expect(selectable.fadeDuration):toBeNear(0.25, 1e-6)
	expect(selectable.navigation):toBe("Explicit")
	expect(selectable.selectOnUp):toBe(target)
	expect(selectable.selectOnDown):toBe(target)
	expect(selectable.selectOnLeft):toBe(target)
	expect(selectable.selectOnRight):toBe(target)
end

describe("UI components", function()
	afterEach(DestroyMade)

	it("Button, Toggle, Slider and ScrollRect read and write every field", function()
		local canvas = Scene.FindEntityByName("HUD Canvas")
		local target = Make("Spare Target", canvas)
		target:AddComponent("RectTransform")
		target:AddComponent("Image")

		CheckSelectableFields(Make("Spare Button", canvas):AddComponent("Button"), target)

		local toggleEntity = Make("Spare Toggle", canvas)
		local toggle = toggleEntity:AddComponent("Toggle")
		CheckSelectableFields(toggle, target)
		toggle.isOn = false
		toggle.graphic = target
		expect(toggle.isOn):toBe(false)
		expect(toggle.graphic):toBe(target)

		local slider = Make("Spare Slider", canvas):AddComponent("Slider")
		CheckSelectableFields(slider, target)
		slider.minValue = 1
		slider.maxValue = 5
		slider.wholeNumbers = true
		slider.value = 3
		slider.direction = "BottomToTop"
		slider.fillRect = target
		slider.handleRect = target
		expect(slider.minValue):toBe(1)
		expect(slider.maxValue):toBe(5)
		expect(slider.wholeNumbers):toBe(true)
		expect(slider.value):toBe(3)
		expect(slider.direction):toBe("BottomToTop")
		expect(slider.fillRect):toBe(target)
		expect(slider.handleRect):toBe(target)

		local scroll = Make("Spare Scroll", canvas):AddComponent("ScrollRect")
		scroll.content = target
		scroll.viewport = target
		scroll.horizontal = false
		scroll.vertical = false
		scroll.inertia = false
		scroll.decelerationRate = 0.5
		scroll.scrollSensitivity = 2
		expect(scroll.content):toBe(target)
		expect(scroll.viewport):toBe(target)
		expect(scroll.horizontal):toBe(false)
		expect(scroll.vertical):toBe(false)
		expect(scroll.inertia):toBe(false)
		expect(scroll.decelerationRate):toBe(0.5)
		expect(scroll.scrollSensitivity):toBe(2)

		local hud = canvas:GetComponent("Canvas")
		expect(hud.firstSelected):toBe(Scene.FindEntityByName("Menu Button"))
		hud.firstSelected = toggleEntity
		expect(hud.firstSelected):toBe(toggleEntity)
		Coroutine.WaitForFrames(1)
		hud.firstSelected = Scene.FindEntityByName("Menu Button")
	end)

	it("Canvas and RectTransform read and write every field", function()
		local entity = Make("Spare Canvas")
		local canvas = entity:AddComponent("Canvas")
		canvas.sortOrder = 7
		canvas.scaleMode = "ConstantPixelSize"
		canvas.referenceResolution = Vec2(1280, 720)
		canvas.screenMatchMode = "Shrink"
		canvas.matchWidthOrHeight = 0.25
		canvas.scaleFactor = 2
		expect(canvas.sortOrder):toBe(7)
		expect(canvas.scaleMode):toBe("ConstantPixelSize")
		expect(canvas.referenceResolution):toEqual(Vec2(1280, 720))
		expect(canvas.screenMatchMode):toBe("Shrink")
		expect(canvas.matchWidthOrHeight):toBe(0.25)
		expect(canvas.scaleFactor):toBe(2)

		local rect = Make("Spare Element", entity):AddComponent("RectTransform")
		rect.anchorMin = Vec2(0, 0.5)
		rect.anchorMax = Vec2(1, 0.5)
		rect.pivot = Vec2(0, 1)
		rect.anchoredPosition = Vec2(10, -20)
		rect.sizeDelta = Vec2(-40, 60)
		rect.rotation = 15
		rect.scale = Vec2(1.5, 0.5)
		expect(rect.anchorMin):toEqual(Vec2(0, 0.5))
		expect(rect.anchorMax):toEqual(Vec2(1, 0.5))
		expect(rect.pivot):toEqual(Vec2(0, 1))
		expect(rect.anchoredPosition):toEqual(Vec2(10, -20))
		expect(rect.sizeDelta):toEqual(Vec2(-40, 60))
		expect(rect.rotation):toBe(15)
		expect(rect.scale):toEqual(Vec2(1.5, 0.5))
		Coroutine.WaitForFrames(1)
	end)

	it("Image and RectMask read and write every field", function()
		local canvas = Scene.FindEntityByName("HUD Canvas")
		local entity = Make("Spare Image", canvas)
		entity:AddComponent("RectTransform")
		local image = entity:AddComponent("Image")
		image.sprite = Assets.Find("Builtin/Circle")
		image.texture = Assets.Find("Assets/Textures/Checker.png")
		image.color = Color(1, 0.5, 0, 0.75)
		image.type = "Filled"
		image.preserveAspect = true
		image.fillCenter = false
		image.fillMethod = "Radial360"
		image.fillOrigin = "Bottom"
		image.fillAmount = 0.4
		image.fillClockwise = false
		image.raycastTarget = false
		expect(image.sprite.path):toBe("Builtin/Circle")
		expect(image.texture.path):toBe("Assets/Textures/Checker.png")
		expect(image.color):toBeNear(Color(1, 0.5, 0, 0.75), 1e-6)
		expect(image.type):toBe("Filled")
		expect(image.preserveAspect):toBe(true)
		expect(image.fillCenter):toBe(false)
		expect(image.fillMethod):toBe("Radial360")
		expect(image.fillOrigin):toBe("Bottom")
		expect(image.fillAmount):toBeNear(0.4, 1e-6)
		expect(image.fillClockwise):toBe(false)
		expect(image.raycastTarget):toBe(false)

		local mask = entity:AddComponent("RectMask")
		mask.padding = Vec4(1, 2, 3, 4)
		expect(mask.padding):toEqual(Vec4(1, 2, 3, 4))
		Coroutine.WaitForFrames(1)
	end)

	it("layout groups and LayoutElement read and write every field", function()
		for _, name in ipairs({ "HorizontalLayoutGroup", "VerticalLayoutGroup" }) do
			local group = Make("Spare " .. name):AddComponent(name)
			group.padding = Vec4(4, 8, 12, 16)
			group.spacing = 6
			group.childAlignment = "LowerCenter"
			group.controlChildWidth = true
			group.controlChildHeight = true
			group.childForceExpandWidth = true
			group.childForceExpandHeight = true
			group.reverseArrangement = true
			expect(group.padding):toEqual(Vec4(4, 8, 12, 16))
			expect(group.spacing):toBe(6)
			expect(group.childAlignment):toBe("LowerCenter")
			expect(group.controlChildWidth):toBe(true)
			expect(group.controlChildHeight):toBe(true)
			expect(group.childForceExpandWidth):toBe(true)
			expect(group.childForceExpandHeight):toBe(true)
			expect(group.reverseArrangement):toBe(true)
		end

		local grid = Make("Spare Grid"):AddComponent("GridLayoutGroup")
		grid.padding = Vec4(2, 2, 2, 2)
		grid.cellSize = Vec2(64, 32)
		grid.spacing = Vec2(4, 6)
		grid.startCorner = "LowerRight"
		grid.startAxis = "Vertical"
		grid.childAlignment = "MiddleCenter"
		grid.constraint = "FixedRowCount"
		grid.constraintCount = 3
		expect(grid.padding):toEqual(Vec4(2, 2, 2, 2))
		expect(grid.cellSize):toEqual(Vec2(64, 32))
		expect(grid.spacing):toEqual(Vec2(4, 6))
		expect(grid.startCorner):toBe("LowerRight")
		expect(grid.startAxis):toBe("Vertical")
		expect(grid.childAlignment):toBe("MiddleCenter")
		expect(grid.constraint):toBe("FixedRowCount")
		expect(grid.constraintCount):toBe(3)

		local element = Make("Spare Layout Element"):AddComponent("LayoutElement")
		element.ignoreLayout = true
		element.minSize = Vec2(10, 20)
		element.preferredSize = Vec2(100, -1)
		element.flexibleSize = Vec2(1, 2)
		expect(element.ignoreLayout):toBe(true)
		expect(element.minSize):toEqual(Vec2(10, 20))
		expect(element.preferredSize):toEqual(Vec2(100, -1))
		expect(element.flexibleSize):toEqual(Vec2(1, 2))
		Coroutine.WaitForFrames(1)
	end)

	it("UI text aligns vertically and wraps in its rect", function()
		local label = Scene.FindEntityByName("HUD Label"):GetComponent("TextRenderer")
		expect(label.verticalAlignment):toBe("Middle")
		expect(label.wrap):toBe(false)
		label.verticalAlignment = "Bottom"
		label.wrap = true
		expect(label.verticalAlignment):toBe("Bottom")
		expect(label.wrap):toBe(true)
		Coroutine.WaitForFrames(1)
		label.verticalAlignment = "Middle"
		label.wrap = false
	end)
end)
