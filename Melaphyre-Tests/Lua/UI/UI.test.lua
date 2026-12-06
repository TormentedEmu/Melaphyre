-- The UI namespace, the UI events behaviours and listeners receive, the UI component methods and
-- Screen.fullScreen. The screen is 800 x 600 pixels; the canvases use a constant pixel size, so a
-- standard button (320 x 72, centred) covers x 240 to 560 and y 264 to 336.
local Shared = require("Scripts.Shared")

local made = {}

local function Track(entity)
	made[#made + 1] = entity
	return entity
end

local function MakeCanvas(scaleFactor)
	local canvas = Track(UI.CreateCanvas())
	local settings = canvas:GetComponent("Canvas")
	settings.scaleMode = "ConstantPixelSize"
	settings.scaleFactor = scaleFactor or 1
	return canvas
end

-- Moves the mouse away first: the pointer counts once it moves.
local function PointAt(x, y)
	Test.InjectMousePosition(1, 1)
	Test.StepFrames(1)
	Test.InjectMousePosition(x, y)
	Test.StepFrames(1)
end

local function Child(entity, name)
	for _, child in ipairs(entity:GetChildren()) do
		if child.name == name then
			return child
		end
	end
	return nil
end

local function Click()
	Test.InjectMouseButton(MouseButton.Left, true)
	Test.StepFrames(1)
	Test.InjectMouseButton(MouseButton.Left, false)
	Test.StepFrames(1)
end

local function Press(key)
	Test.InjectKey(key, true)
	Test.StepFrames(1)
	Test.InjectKey(key, false)
	Test.StepFrames(1)
end

describe("UI", function()
	beforeEach(function()
		Shared.Clear()
	end)

	afterEach(function()
		UI.focused = nil
		for _, entity in ipairs(made) do
			if entity.isValid then
				entity:Destroy()
			end
		end
		made = {}
		-- The pointer rests in a corner, over nothing the next test makes.
		Test.InjectMousePosition(1, 1)
		Test.StepFrames(1)
	end)

	it("creates the standard elements under canvases and UI elements only", function()
		local canvas = MakeCanvas()
		expect(canvas:GetComponent("Canvas").sortOrder):toBe(0)
		expect(Track(UI.CreateCanvas(3)):GetComponent("Canvas").sortOrder):toBe(3)

		local panel = UI.CreatePanel(canvas)
		expect(panel:GetComponent("Image").type):toBe("Sliced")
		local image = UI.CreateImage(panel, "Builtin/Circle")
		expect(image:GetComponent("Image").sprite.path):toBe("Builtin/Circle")
		expect(UI.CreateImage(panel):GetComponent("Image").sprite):toBeNil()
		expect(UI.CreateText(panel, "Score"):GetComponent("TextRenderer").text):toBe("Score")
		local button = UI.CreateButton(panel, "Play")
		expect(button:HasComponent("Button")):toBe(true)
		expect(Child(button, "Label"):GetComponent("TextRenderer").text):toBe("Play")
		expect(UI.CreateToggle(panel, "Sound", false):GetComponent("Toggle").isOn):toBe(false)
		expect(UI.CreateToggle(panel):GetComponent("Toggle").isOn):toBe(true)
		local slider = UI.CreateSlider(panel, 10, 20):GetComponent("Slider")
		expect(slider.minValue):toBe(10)
		expect(slider.maxValue):toBe(20)
		expect(slider.value):toBe(10)
		expect(UI.CreateSlider(panel, 0, 1, 5):GetComponent("Slider").value):toBe(1)
		local view = UI.CreateScrollView(panel)
		expect(view:GetComponent("ScrollRect").content):toBe(Child(Child(view, "Viewport"), "Content"))

		expect(function() UI.CreateButton(nil) end):toFail("UI.CreateButton: a Button needs a parent: a canvas or a UI element")
		local plain = Track(Scene.CreateEntity("Plain"))
		expect(function() UI.CreateText(plain) end):toFail("'Plain' is neither a canvas nor a UI element")
		expect(function() UI.CreatePanel(42) end):toFail("parent must be an Entity (got number)")
		expect(function() UI.CreateImage(canvas, "Builtin/Cube") end):toFail("UI.CreateImage expects a Sprite (got a StaticMesh)")
		expect(function() UI.CreateImage(canvas, "Assets/Nothing.png") end):toFail("no sprite at 'Assets/Nothing.png'")
		expect(function() UI.CreateText(canvas, "\255") end):toFail("the text is not valid UTF-8")
		expect(function() UI.CreateSlider(canvas, 0 / 0) end):toFail("minValue must be a finite number")
		expect(function() Track(UI.CreateCanvas(1 << 40)) end):toFail("sortOrder must fit in 32 bits")
	end)

	it("reports the hovered element and sends pointer events to the behaviours", function()
		local canvas = MakeCanvas()
		local button = UI.CreateButton(canvas)
		button:AddScript("Assets/Scripts/UIRecorder.lua", { label = "B" })

		PointAt(400, 300)
		expect(UI.hovered):toBe(button)
		expect(UI.IsPointerOverUI()):toBe(true)
		Click()
		expect(Shared.Joined("B:")):toBe("B:PointerEnter B:PointerDown B:Select B:PointerUp B:Click")
		expect(UI.focused):toBe(button)

		Shared.Clear()
		PointAt(20, 20)
		expect(UI.hovered):toBeNil()
		expect(UI.IsPointerOverUI()):toBe(false)
		expect(Shared.Joined("B:")):toBe("B:PointerExit")
	end)

	it("moves the focus from scripts and sends submit, cancel and value events", function()
		local canvas = MakeCanvas()
		canvas:AddScript("Assets/Scripts/UIRecorder.lua", { label = "C" })
		local toggle = UI.CreateToggle(canvas)
		toggle:AddScript("Assets/Scripts/UIRecorder.lua", { label = "T" })

		UI.focused = toggle
		Test.StepFrames(1)
		expect(UI.focused):toBe(toggle)
		Press(Key.Enter)
		Press(Key.Escape)
		expect(Shared.Joined("T:")):toBe("T:Select T:Submit T:ValueChanged=false T:Cancel")
		-- Cancel also reaches the ancestors, so a menu panel can close itself.
		expect(Shared.Joined("C:")):toBe("C:Cancel")

		UI.focused = nil
		Test.StepFrames(1)
		expect(UI.focused):toBeNil()
		expect(Shared.Joined("T:Deselect")):toBe("T:Deselect")
		expect(function() UI.focused = canvas end):toFail("UI.focused: 'Canvas' is not a Button, Toggle or Slider")
		expect(function() UI.focused = "Play" end):toFail("the value must be an Entity (got string)")
	end)

	it("calls listeners with the entity and the value until they are removed", function()
		local canvas = MakeCanvas()
		local button = UI.CreateButton(canvas)
		-- Below the button: x 160 to 640, y 476 to 524.
		local slider = UI.CreateSlider(canvas)
		slider:GetComponent("RectTransform").anchoredPosition = Vec2(0, 200)
		local clicks, values = {}, {}
		local clickId = UI.AddListener(button, "Click", function(entity, value)
			clicks[#clicks + 1] = { entity = entity, value = value }
		end)
		UI.AddListener(slider, "ValueChanged", function(_, value)
			values[#values + 1] = value
		end)

		PointAt(400, 300)
		Click()
		expect(#clicks):toBe(1)
		expect(clicks[1].entity):toBe(button)
		expect(clicks[1].value):toBeNil()

		UI.focused = slider
		Test.StepFrames(1)
		Press(Key.Right)
		expect(#values):toBe(1)
		expect(values[1]):toBeNear(0.1, 1e-6)

		expect(UI.RemoveListener(clickId)):toBe(true)
		expect(UI.RemoveListener(clickId)):toBe(false)
		Click()
		expect(#clicks):toBe(1)

		expect(function() UI.AddListener(button, "Clik", print) end):toFail("'Clik' is not a UI event (did you mean 'Click'?)")
		expect(function() UI.AddListener(button, "Click", 1) end):toFail("listener must be a function (got number)")
		expect(function() UI.AddListener("Play", "Click", print) end):toFail("entity must be an Entity (got string)")
	end)

	it("removes listeners that fail and the listeners of destroyed entities", function()
		local canvas = MakeCanvas()
		local button = UI.CreateButton(canvas)
		local calls = 0
		UI.AddListener(button, "Submit", function()
			calls = calls + 1
			error("listener boom")
		end)
		UI.focused = button
		Test.StepFrames(1)
		Press(Key.Enter)
		Press(Key.Enter)
		expect(calls):toBe(1)
		expect(Test.LogContains("listener boom")):toBe(true)
		expect(Test.LogContains("removed")):toBe(true)

		local other = UI.CreateButton(canvas)
		local id = UI.AddListener(other, "Click", print)
		other:Destroy()
		Test.StepFrames(1)
		expect(UI.RemoveListener(id)):toBe(false)
	end)

	it("answers layout questions through the component methods", function()
		local canvas = MakeCanvas()
		local button = UI.CreateButton(canvas)
		local rect = button:GetComponent("RectTransform")
		expect(rect:GetScreenRect()):toBeNear(Vec4(240, 264, 320, 72), 1e-4)
		expect(rect:ContainsScreenPoint(Vec2(400, 300))):toBe(true)
		expect(rect:ContainsScreenPoint(Vec2(100, 300))):toBe(false)
		local settings = canvas:GetComponent("Canvas")
		expect(settings:GetScaleFactor()):toBe(1)
		expect(settings:GetSize()):toEqual(Vec2(800, 600))
		settings.scaleFactor = 2
		expect(settings:GetScaleFactor()):toBe(2)
		expect(settings:GetSize()):toEqual(Vec2(400, 300))
		expect(rect:GetScreenRect()):toBeNear(Vec4(80, 228, 640, 144), 1e-4)
		-- Elements outside every canvas have no screen rectangle.
		local loose = Track(Scene.CreateEntity("Loose")):AddComponent("RectTransform")
		expect(loose:GetScreenRect()):toBeNil()
		expect(function() rect:ContainsScreenPoint("middle") end):toFail("ContainsScreenPoint")
	end)

	it("changes values without notifying and scrolls to normalized positions", function()
		local canvas = MakeCanvas()
		local slider = UI.CreateSlider(canvas)
		local toggle = UI.CreateToggle(canvas)
		slider:AddScript("Assets/Scripts/UIRecorder.lua", { label = "S" })
		toggle:AddScript("Assets/Scripts/UIRecorder.lua", { label = "T" })
		slider:GetComponent("Slider"):SetValueWithoutNotify(0.5)
		toggle:GetComponent("Toggle"):SetIsOnWithoutNotify(false)
		Test.StepFrames(2)
		expect(slider:GetComponent("Slider").value):toBe(0.5)
		expect(toggle:GetComponent("Toggle").isOn):toBe(false)
		expect(Shared.Joined("S:")):toBe("")
		expect(Shared.Joined("T:")):toBe("")
		-- Changing the fields directly does notify, like Unity's setters.
		slider:GetComponent("Slider").value = 0.25
		Test.StepFrames(1)
		expect(Shared.Joined("S:")):toBe("S:ValueChanged=0.25")
		expect(function() slider:GetComponent("Slider"):SetValueWithoutNotify(0 / 0) end):toFail("finite")

		local view = UI.CreateScrollView(canvas)
		local scroll = view:GetComponent("ScrollRect")
		expect(scroll:GetNormalizedPosition()):toBeNear(Vec2(0, 0), 1e-5)
		scroll:SetNormalizedPosition(Vec2(0, 1))
		expect(scroll:GetNormalizedPosition()):toBeNear(Vec2(0, 1), 1e-5)
		scroll:SetNormalizedPosition(Vec2(0, 0.5))
		expect(scroll:GetNormalizedPosition()):toBeNear(Vec2(0, 0.5), 1e-5)
	end)

	it("lets listeners destroy their element, its canvas or the focused element while events are delivered", function()
		-- Its own element: the listener and the element's other listeners are dropped with it.
		local canvas = MakeCanvas()
		local button = UI.CreateButton(canvas)
		local after = 0
		UI.AddListener(button, "Click", function(entity)
			entity:Destroy()
		end)
		local laterId = UI.AddListener(button, "Click", function()
			after = after + 1
		end)
		PointAt(400, 300)
		Click()
		expect(button.isValid):toBe(false)
		expect(after):toBe(1)
		expect(UI.RemoveListener(laterId)):toBe(false)
		expect(UI.hovered):toBeNil()
		expect(UI.focused):toBeNil()

		-- The whole canvas, from the element's own behaviour while it has the focus.
		local other = MakeCanvas()
		local ok = UI.CreateButton(other)
		ok:AddScript("Assets/Scripts/UIRecorder.lua", { label = "K" })
		UI.AddListener(ok, "Submit", function()
			other:Destroy()
		end)
		UI.focused = ok
		Test.StepFrames(1)
		Press(Key.Enter)
		expect(other.isValid):toBe(false)
		expect(ok.isValid):toBe(false)
		expect(UI.focused):toBeNil()
		expect(string.find(Shared.Joined("K:"), "K:Submit", 1, true) ~= nil):toBe(true)

		-- Another element, the one with the focus (hovering the first destroys the focused second).
		local third = MakeCanvas()
		local first = UI.CreateButton(third)
		local second = UI.CreateButton(third)
		second:GetComponent("RectTransform").anchoredPosition = Vec2(0, 150)
		UI.focused = second
		Test.StepFrames(1)
		UI.AddListener(first, "PointerEnter", function()
			second:Destroy()
		end)
		PointAt(400, 300)
		Test.StepFrames(1)
		expect(second.isValid):toBe(false)
		expect(UI.focused):toBeNil()
	end)

	it("lets listeners add and remove listeners of the same event, focus destroyed elements and load scenes", function()
		local canvas = MakeCanvas()
		local button = UI.CreateButton(canvas)
		local calls = {}
		local secondId
		-- The first adds a listener (it hears the next event, not this one) and removes the second, which
		-- then hears nothing; the third still hears this event.
		UI.AddListener(button, "Click", function()
			calls[#calls + 1] = "first"
			UI.AddListener(button, "Click", function()
				calls[#calls + 1] = "added"
			end)
			if secondId then
				UI.RemoveListener(secondId)
				secondId = nil
			end
		end)
		secondId = UI.AddListener(button, "Click", function()
			calls[#calls + 1] = "second"
		end)
		UI.AddListener(button, "Click", function()
			calls[#calls + 1] = "third"
		end)
		PointAt(400, 300)
		Click()
		expect(table.concat(calls, " ")):toBe("first third")
		calls = {}
		Click()
		expect(table.concat(calls, " ")):toBe("first third added")

		-- Focusing an element destroyed in the same frame focuses nothing.
		local doomed = UI.CreateButton(canvas)
		doomed:GetComponent("RectTransform").anchoredPosition = Vec2(0, 150)
		UI.AddListener(button, "PointerDown", function()
			doomed:Destroy()
			UI.focused = doomed
		end)
		Click()
		Test.StepFrames(1)
		expect(doomed.isValid):toBe(false)
		expect(UI.focused ~= doomed):toBe(true)

		-- Scene.Load from a listener asks the host after the frame, like from any script.
		local level = Test.MakeScene()
		Test.SetSceneHost(true)
		local loads = Test.SceneLoads()
		local loadButton = UI.CreateButton(MakeCanvas())
		UI.AddListener(loadButton, "Submit", function()
			Scene.Load(level)
		end)
		UI.focused = loadButton
		Test.StepFrames(1)
		Press(Key.Enter)
		expect(Test.SceneLoads()):toBe(loads + 1)
		Test.SetSceneHost(false)
	end)

	it("records fullscreen requests without a window", function()
		expect(Screen.fullScreen):toBe(false)
		Screen.fullScreen = true
		expect(Screen.fullScreen):toBe(true)
		Screen.fullScreen = false
		expect(Screen.fullScreen):toBe(false)
	end)
end)
