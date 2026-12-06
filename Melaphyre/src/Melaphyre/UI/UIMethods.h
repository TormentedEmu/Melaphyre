#pragma once

namespace Melaphyre {

	// Adds the scripting/remote-control methods of the UI components to the ComponentRegistry (Docs/Design/
	// UI.md §11). Call after RegisterAllComponents(); calling it again replaces the methods. Layout queries
	// resolve the canvases at UISystem::GetScreenSize() when they are called.
	//
	// RectTransform: GetScreenRect() -> Vec4 (x, y, width, height) or nil, ContainsScreenPoint(point).
	// Canvas: GetScaleFactor(), GetSize() (nil for nested or inactive canvases).
	// Slider: SetValueWithoutNotify(value). Toggle: SetIsOnWithoutNotify(isOn).
	// ScrollRect: GetNormalizedPosition(), SetNormalizedPosition(position).
	void RegisterUIMethods();

}
