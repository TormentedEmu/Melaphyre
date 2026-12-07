#pragma once

#include "Melaphyre/Core/Result.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <string_view>

namespace Melaphyre {

	class InputState;

	// The device an input control belongs to.
	enum class InputDevice : uint8_t
	{
		None = 0,
		Keyboard,
		Mouse,
		Gamepad
	};

	// One readable thing on a device (Docs/Design/InputActions.md §2.1). Paths are "<Device>/<Control>":
	//   Keyboard/<Key>         a key by its KeyCode name (Keyboard/W, Keyboard/Space, Keyboard/LeftShift)
	//   Keyboard/Shift ...     either Shift, Control, Alt or Super key
	//   Mouse/Left ...         a mouse button (Left, Right, Middle, Button3 to Button7)
	//   Mouse/Delta, Mouse/DeltaX, Mouse/DeltaY       cursor movement since the last frame (pixels, +Y up)
	//   Mouse/Scroll, Mouse/ScrollX, Mouse/ScrollY    scrolling since the last frame (+Y up)
	//   Gamepad/<Button>       a gamepad button by its GamepadButton name (Gamepad/A, Gamepad/DpadUp)
	//   Gamepad/LeftX ...      a stick axis (LeftX, LeftY, RightX, RightY: -1 to 1, +Y up) or a trigger
	//                          (LeftTrigger, RightTrigger: 0 released to 1)
	//   Gamepad/LeftStick, Gamepad/RightStick         a whole stick (+Y up)
	// Gamepad controls read every connected gamepad: buttons count when any pad holds them, axes and
	// sticks take the pad with the largest deflection. Names ignore case when parsed.
	enum class InputControlType : uint8_t
	{
		None = 0,
		Key,
		AnyShift,
		AnyControl,
		AnyAlt,
		AnySuper,
		MouseButton,
		MouseDelta,
		MouseDeltaX,
		MouseDeltaY,
		MouseScroll,
		MouseScrollX,
		MouseScrollY,
		GamepadButton,
		GamepadAxis,
		GamepadStick
	};

	// What a control reports: a button (0 or 1; triggers 0 to 1), an axis (one signed number) or a
	// two-dimensional vector.
	enum class InputValueKind : uint8_t
	{
		Button = 0,
		Axis,
		Vector2
	};

	struct InputControl
	{
		static constexpr size_t MaxPathLength = 64;

		InputControlType Type = InputControlType::None;
		// KeyCode, MouseCode, GamepadButton or GamepadAxis value; the stick index (0 left, 1 right).
		uint16_t Code = 0;

		// Fails with a message naming the unknown device or control.
		static Result<InputControl> Parse(std::string_view path);

		bool IsValid() const { return Type != InputControlType::None; }
		InputDevice GetDevice() const;
		InputValueKind GetValueKind() const;
		// The canonical path ("Keyboard/LeftShift", "Gamepad/LeftStick").
		std::string GetPath() const;
		// A label for menus: "W", "Left Shift", "Mouse Left", "Gamepad A", "Gamepad Left Stick".
		std::string GetDisplayName() const;

		// The control's value in the current frame: x for buttons and axes, (x, y) for vectors.
		glm::vec2 Read(const InputState& state) const;
		// Transitions of keys and buttons since the previous frame; false for analog controls.
		bool WasPressedThisFrame(const InputState& state) const;
		bool WasReleasedThisFrame(const InputState& state) const;

		bool operator==(const InputControl&) const = default;
	};

	std::string_view InputDeviceToString(InputDevice device);

}
