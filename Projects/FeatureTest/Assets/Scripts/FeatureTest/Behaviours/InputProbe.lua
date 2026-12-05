-- Samples every input query during OnUpdate (per-frame input is cleared when the frame ends). The
-- FeatureTest injects no input: every query reports nothing pressed and nothing connected.
local InputProbe = {}

function InputProbe:OnUpdate()
	self.samples = (self.samples or 0) + 1
	self.key = Input.GetKey(Key.Space)
	self.keyDown = Input.GetKeyDown(Key.Space)
	self.keyUp = Input.GetKeyUp("Space")
	self.mouse = Input.GetMouseButton(MouseButton.Left)
	self.mouseDown = Input.GetMouseButtonDown(MouseButton.Left)
	self.mouseUp = Input.GetMouseButtonUp("Left")
	self.mouseDelta = Input.mouseDelta
	self.scroll = Input.mouseScrollDelta
	self.horizontal = Input.GetAxis("Horizontal")
	self.vertical = Input.GetAxis("Vertical")
	self.connected = Input.IsGamepadConnected(0)
	self.padButton = Input.GetGamepadButton(0, GamepadButton.A)
	self.padButtonDown = Input.GetGamepadButtonDown(0, GamepadButton.A)
	self.padButtonUp = Input.GetGamepadButtonUp(0, "A")
	self.padAxis = Input.GetGamepadAxis(0, GamepadAxis.RightX)
end

return InputProbe
