#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace Melaphyre {

	// Gamepad buttons in the standard (Xbox-style) layout. The values are GLFW's gamepad button codes.
	enum class GamepadButton : uint8_t
	{
		A = 0,
		B = 1,
		X = 2,
		Y = 3,
		LeftBumper = 4,
		RightBumper = 5,
		Back = 6,
		Start = 7,
		Guide = 8,
		LeftThumb = 9,
		RightThumb = 10,
		DpadUp = 11,
		DpadRight = 12,
		DpadDown = 13,
		DpadLeft = 14
	};

	// Gamepad axes. Sticks range from -1 to 1 (+Y is down, as reported by GLFW); triggers range
	// from -1 (released) to 1 (fully pressed). The values are GLFW's gamepad axis codes.
	enum class GamepadAxis : uint8_t
	{
		LeftX = 0,
		LeftY = 1,
		RightX = 2,
		RightY = 3,
		LeftTrigger = 4,
		RightTrigger = 5
	};

	constexpr uint32_t GamepadButtonCount = 15;
	constexpr uint32_t GamepadAxisCount = 6;
	// GLFW supports up to 16 joysticks.
	constexpr uint32_t MaxGamepads = 16;

	std::string_view GamepadButtonToString(GamepadButton button);
	std::optional<GamepadButton> GamepadButtonFromString(std::string_view name);
	std::string_view GamepadAxisToString(GamepadAxis axis);
	std::optional<GamepadAxis> GamepadAxisFromString(std::string_view name);

}
