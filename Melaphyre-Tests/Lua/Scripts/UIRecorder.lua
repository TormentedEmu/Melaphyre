-- Records every UI event its entity receives as "<label>:<event>" (with the value when there is one)
-- in Scripts.Shared.
local Shared = require("Scripts.Shared")

local UIRecorder = {}

UIRecorder.Properties = {
	label = "U",
}

local function Record(self, name, value)
	if value == nil then
		Shared.Record(self.label .. ":" .. name)
	else
		Shared.Record(self.label .. ":" .. name .. "=" .. tostring(value))
	end
end

function UIRecorder:OnPointerEnter()
	Record(self, "PointerEnter")
end

function UIRecorder:OnPointerExit()
	Record(self, "PointerExit")
end

function UIRecorder:OnPointerDown()
	Record(self, "PointerDown")
end

function UIRecorder:OnPointerUp()
	Record(self, "PointerUp")
end

function UIRecorder:OnClick()
	Record(self, "Click")
end

function UIRecorder:OnSelect()
	Record(self, "Select")
end

function UIRecorder:OnDeselect()
	Record(self, "Deselect")
end

function UIRecorder:OnSubmit()
	Record(self, "Submit")
end

function UIRecorder:OnCancel()
	Record(self, "Cancel")
end

function UIRecorder:OnValueChanged(value)
	Record(self, "ValueChanged", value)
end

return UIRecorder
