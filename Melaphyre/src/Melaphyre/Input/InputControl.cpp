#include "mppch.h"
#include "InputControl.h"

#include "Melaphyre/Core/GamepadCodes.h"
#include "Melaphyre/Core/InputState.h"
#include "Melaphyre/Core/KeyCodes.h"
#include "Melaphyre/Core/MouseCodes.h"
#include "Melaphyre/Core/StringUtils.h"

#include <array>
#include <cmath>

namespace Melaphyre {

	namespace {

		struct NamedControl
		{
			std::string_view Name;
			InputControlType Type;
		};

		constexpr std::array<NamedControl, 4> KeyboardModifiers = { {
			{ "Shift", InputControlType::AnyShift },
			{ "Control", InputControlType::AnyControl },
			{ "Alt", InputControlType::AnyAlt },
			{ "Super", InputControlType::AnySuper },
		} };

		constexpr std::array<NamedControl, 6> MouseMotions = { {
			{ "Delta", InputControlType::MouseDelta },
			{ "DeltaX", InputControlType::MouseDeltaX },
			{ "DeltaY", InputControlType::MouseDeltaY },
			{ "Scroll", InputControlType::MouseScroll },
			{ "ScrollX", InputControlType::MouseScrollX },
			{ "ScrollY", InputControlType::MouseScrollY },
		} };

		constexpr std::array<std::string_view, 2> StickNames = { "LeftStick", "RightStick" };

		// "LeftShift" -> "Left Shift", "DpadUp" -> "Dpad Up"; digits keep to their word ("Button3" -> "Button 3").
		std::string SplitWords(std::string_view name)
		{
			std::string text;
			text.reserve(name.size() + 4);
			for (size_t i = 0; i < name.size(); i++)
			{
				const char character = name[i];
				const bool upper = character >= 'A' && character <= 'Z';
				const bool digit = character >= '0' && character <= '9';
				const char previous = i > 0 ? name[i - 1] : '\0';
				const bool previousLower = previous >= 'a' && previous <= 'z';
				const bool previousDigit = previous >= '0' && previous <= '9';
				if (i > 0 && ((upper && (previousLower || previousDigit)) || (digit && previousLower)))
					text.push_back(' ');
				text.push_back(character);
			}
			return text;
		}

		std::string KeyDisplayName(KeyCode key)
		{
			const std::string_view name = KeyCodeToString(key);
			// D0 ... D9 are the digit keys of the main block.
			if (name.size() == 2 && name[0] == 'D' && name[1] >= '0' && name[1] <= '9')
				return std::string(1, name[1]);
			if (name.size() > 2 && name.substr(0, 2) == "KP")
				return "Numpad " + SplitWords(name.substr(2));
			return SplitWords(name);
		}

		bool IsDown(const InputState& state, KeyCode left, KeyCode right)
		{
			return state.IsKeyDown(left) || state.IsKeyDown(right);
		}

		// Stick axes report +Y up (GLFW reports down); triggers 0 (released) to 1.
		float ReadAxis(const InputState& state, uint32_t gamepad, GamepadAxis axis)
		{
			const float raw = state.GetGamepadAxis(gamepad, axis);
			switch (axis)
			{
				case GamepadAxis::LeftY:
				case GamepadAxis::RightY:
					return -raw;
				case GamepadAxis::LeftTrigger:
				case GamepadAxis::RightTrigger:
					return std::clamp((raw + 1.0f) * 0.5f, 0.0f, 1.0f);
				case GamepadAxis::LeftX:
				case GamepadAxis::RightX:
					break;
			}
			return raw;
		}

		// The axis of the gamepad with the largest deflection (the first such pad on ties).
		float ReadAnyGamepadAxis(const InputState& state, GamepadAxis axis)
		{
			float best = 0.0f;
			for (uint32_t gamepad = 0; gamepad < MaxGamepads; gamepad++)
			{
				if (!state.IsGamepadConnected(gamepad))
					continue;
				const float value = ReadAxis(state, gamepad, axis);
				if (std::abs(value) > std::abs(best))
					best = value;
			}
			return best;
		}

		glm::vec2 ReadAnyGamepadStick(const InputState& state, uint16_t stick)
		{
			const GamepadAxis x = stick == 0 ? GamepadAxis::LeftX : GamepadAxis::RightX;
			const GamepadAxis y = stick == 0 ? GamepadAxis::LeftY : GamepadAxis::RightY;
			glm::vec2 best(0.0f);
			float bestLength = 0.0f;
			for (uint32_t gamepad = 0; gamepad < MaxGamepads; gamepad++)
			{
				if (!state.IsGamepadConnected(gamepad))
					continue;
				const glm::vec2 value(ReadAxis(state, gamepad, x), ReadAxis(state, gamepad, y));
				const float length = glm::dot(value, value);
				if (length > bestLength)
				{
					best = value;
					bestLength = length;
				}
			}
			return best;
		}

		template<typename Query>
		bool AnyGamepad(const InputState& state, Query query)
		{
			for (uint32_t gamepad = 0; gamepad < MaxGamepads; gamepad++)
			{
				if (state.IsGamepadConnected(gamepad) && query(gamepad))
					return true;
			}
			return false;
		}

		Result<InputControl> ParseKeyboard(std::string_view control)
		{
			for (const NamedControl& modifier : KeyboardModifiers)
			{
				if (StringUtils::EqualsIgnoreCase(modifier.Name, control))
					return InputControl{ modifier.Type, 0 };
			}
			if (std::optional<KeyCode> key = KeyCodeFromString(control))
				return InputControl{ InputControlType::Key, static_cast<uint16_t>(*key) };
			return Error("unknown key '{}' (use a Key name such as W, Space or LeftShift, or Shift, Control, Alt, Super)", control);
		}

		Result<InputControl> ParseMouse(std::string_view control)
		{
			for (const NamedControl& motion : MouseMotions)
			{
				if (StringUtils::EqualsIgnoreCase(motion.Name, control))
					return InputControl{ motion.Type, 0 };
			}
			if (std::optional<MouseCode> button = MouseCodeFromString(control))
				return InputControl{ InputControlType::MouseButton, static_cast<uint16_t>(*button) };
			return Error("unknown mouse control '{}' (use Left, Right, Middle, Button3 to Button7, Delta, DeltaX, DeltaY, Scroll, ScrollX or ScrollY)", control);
		}

		Result<InputControl> ParseGamepad(std::string_view control)
		{
			for (uint16_t stick = 0; stick < StickNames.size(); stick++)
			{
				if (StringUtils::EqualsIgnoreCase(StickNames[stick], control))
					return InputControl{ InputControlType::GamepadStick, stick };
			}
			if (std::optional<GamepadButton> button = GamepadButtonFromString(control))
				return InputControl{ InputControlType::GamepadButton, static_cast<uint16_t>(*button) };
			if (std::optional<GamepadAxis> axis = GamepadAxisFromString(control))
				return InputControl{ InputControlType::GamepadAxis, static_cast<uint16_t>(*axis) };
			return Error("unknown gamepad control '{}' (use a GamepadButton name such as A or DpadUp, LeftX, LeftY, RightX, RightY, LeftTrigger, RightTrigger, LeftStick or RightStick)", control);
		}

	}

	std::string_view InputDeviceToString(InputDevice device)
	{
		switch (device)
		{
			case InputDevice::Keyboard: return "Keyboard";
			case InputDevice::Mouse: return "Mouse";
			case InputDevice::Gamepad: return "Gamepad";
			case InputDevice::None: break;
		}
		return "None";
	}

	Result<InputControl> InputControl::Parse(std::string_view path)
	{
		if (path.empty())
			return Error("the control path is empty (use a path such as Keyboard/Space)");
		if (path.size() > MaxPathLength)
			return Error("the control path is longer than {} characters", MaxPathLength);
		const size_t slash = path.find('/');
		if (slash == std::string_view::npos)
			return Error("'{}' is not a control path (use <Device>/<Control>, for example Keyboard/Space, Mouse/Left or Gamepad/A)", path);
		const std::string_view device = path.substr(0, slash);
		const std::string_view control = path.substr(slash + 1);
		Result<InputControl> parsed = Error("unknown device '{}' in '{}' (use Keyboard, Mouse or Gamepad)", device, path);
		if (StringUtils::EqualsIgnoreCase(device, "Keyboard"))
			parsed = ParseKeyboard(control);
		else if (StringUtils::EqualsIgnoreCase(device, "Mouse"))
			parsed = ParseMouse(control);
		else if (StringUtils::EqualsIgnoreCase(device, "Gamepad"))
			parsed = ParseGamepad(control);
		return parsed;
	}

	InputDevice InputControl::GetDevice() const
	{
		switch (Type)
		{
			case InputControlType::Key:
			case InputControlType::AnyShift:
			case InputControlType::AnyControl:
			case InputControlType::AnyAlt:
			case InputControlType::AnySuper:
				return InputDevice::Keyboard;
			case InputControlType::MouseButton:
			case InputControlType::MouseDelta:
			case InputControlType::MouseDeltaX:
			case InputControlType::MouseDeltaY:
			case InputControlType::MouseScroll:
			case InputControlType::MouseScrollX:
			case InputControlType::MouseScrollY:
				return InputDevice::Mouse;
			case InputControlType::GamepadButton:
			case InputControlType::GamepadAxis:
			case InputControlType::GamepadStick:
				return InputDevice::Gamepad;
			case InputControlType::None:
				break;
		}
		return InputDevice::None;
	}

	InputValueKind InputControl::GetValueKind() const
	{
		switch (Type)
		{
			case InputControlType::MouseDelta:
			case InputControlType::MouseScroll:
			case InputControlType::GamepadStick:
				return InputValueKind::Vector2;
			case InputControlType::MouseDeltaX:
			case InputControlType::MouseDeltaY:
			case InputControlType::MouseScrollX:
			case InputControlType::MouseScrollY:
				return InputValueKind::Axis;
			case InputControlType::GamepadAxis:
			{
				const auto axis = static_cast<GamepadAxis>(Code);
				return axis == GamepadAxis::LeftTrigger || axis == GamepadAxis::RightTrigger ? InputValueKind::Button : InputValueKind::Axis;
			}
			case InputControlType::None:
			case InputControlType::Key:
			case InputControlType::AnyShift:
			case InputControlType::AnyControl:
			case InputControlType::AnyAlt:
			case InputControlType::AnySuper:
			case InputControlType::MouseButton:
			case InputControlType::GamepadButton:
				break;
		}
		return InputValueKind::Button;
	}

	std::string InputControl::GetPath() const
	{
		switch (Type)
		{
			case InputControlType::Key: return fmt::format("Keyboard/{}", KeyCodeToString(static_cast<KeyCode>(Code)));
			case InputControlType::AnyShift:
			case InputControlType::AnyControl:
			case InputControlType::AnyAlt:
			case InputControlType::AnySuper:
			{
				for (const NamedControl& modifier : KeyboardModifiers)
				{
					if (modifier.Type == Type)
						return fmt::format("Keyboard/{}", modifier.Name);
				}
				break;
			}
			case InputControlType::MouseButton: return fmt::format("Mouse/{}", MouseCodeToString(static_cast<MouseCode>(Code)));
			case InputControlType::MouseDelta:
			case InputControlType::MouseDeltaX:
			case InputControlType::MouseDeltaY:
			case InputControlType::MouseScroll:
			case InputControlType::MouseScrollX:
			case InputControlType::MouseScrollY:
			{
				for (const NamedControl& motion : MouseMotions)
				{
					if (motion.Type == Type)
						return fmt::format("Mouse/{}", motion.Name);
				}
				break;
			}
			case InputControlType::GamepadButton: return fmt::format("Gamepad/{}", GamepadButtonToString(static_cast<GamepadButton>(Code)));
			case InputControlType::GamepadAxis: return fmt::format("Gamepad/{}", GamepadAxisToString(static_cast<GamepadAxis>(Code)));
			case InputControlType::GamepadStick: return fmt::format("Gamepad/{}", StickNames[Code < StickNames.size() ? Code : 0]);
			case InputControlType::None: break;
		}
		return std::string();
	}

	std::string InputControl::GetDisplayName() const
	{
		switch (Type)
		{
			case InputControlType::Key: return KeyDisplayName(static_cast<KeyCode>(Code));
			case InputControlType::AnyShift: return "Shift";
			case InputControlType::AnyControl: return "Control";
			case InputControlType::AnyAlt: return "Alt";
			case InputControlType::AnySuper: return "Super";
			case InputControlType::MouseButton: return "Mouse " + SplitWords(MouseCodeToString(static_cast<MouseCode>(Code)));
			case InputControlType::MouseDelta:
			case InputControlType::MouseDeltaX:
			case InputControlType::MouseDeltaY:
			case InputControlType::MouseScroll:
			case InputControlType::MouseScrollX:
			case InputControlType::MouseScrollY:
				return "Mouse " + SplitWords(GetPath().substr(6));
			case InputControlType::GamepadButton:
			case InputControlType::GamepadAxis:
			case InputControlType::GamepadStick:
				return "Gamepad " + SplitWords(GetPath().substr(8));
			case InputControlType::None: break;
		}
		return std::string();
	}

	glm::vec2 InputControl::Read(const InputState& state) const
	{
		switch (Type)
		{
			case InputControlType::Key: return glm::vec2(state.IsKeyDown(static_cast<KeyCode>(Code)) ? 1.0f : 0.0f, 0.0f);
			case InputControlType::AnyShift: return glm::vec2(IsDown(state, KeyCode::LeftShift, KeyCode::RightShift) ? 1.0f : 0.0f, 0.0f);
			case InputControlType::AnyControl: return glm::vec2(IsDown(state, KeyCode::LeftControl, KeyCode::RightControl) ? 1.0f : 0.0f, 0.0f);
			case InputControlType::AnyAlt: return glm::vec2(IsDown(state, KeyCode::LeftAlt, KeyCode::RightAlt) ? 1.0f : 0.0f, 0.0f);
			case InputControlType::AnySuper: return glm::vec2(IsDown(state, KeyCode::LeftSuper, KeyCode::RightSuper) ? 1.0f : 0.0f, 0.0f);
			case InputControlType::MouseButton: return glm::vec2(state.IsMouseButtonDown(static_cast<MouseCode>(Code)) ? 1.0f : 0.0f, 0.0f);
			// Screen coordinates grow downwards; actions report +Y up like the sticks.
			case InputControlType::MouseDelta: return glm::vec2(state.GetMouseDelta().x, -state.GetMouseDelta().y);
			case InputControlType::MouseDeltaX: return glm::vec2(state.GetMouseDelta().x, 0.0f);
			case InputControlType::MouseDeltaY: return glm::vec2(-state.GetMouseDelta().y, 0.0f);
			case InputControlType::MouseScroll: return state.GetMouseScroll();
			case InputControlType::MouseScrollX: return glm::vec2(state.GetMouseScroll().x, 0.0f);
			case InputControlType::MouseScrollY: return glm::vec2(state.GetMouseScroll().y, 0.0f);
			case InputControlType::GamepadButton:
			{
				const auto button = static_cast<GamepadButton>(Code);
				auto down = [&](uint32_t gamepad) {
					return state.IsGamepadButtonDown(gamepad, button);
				};
				return glm::vec2(AnyGamepad(state, down) ? 1.0f : 0.0f, 0.0f);
			}
			case InputControlType::GamepadAxis: return glm::vec2(ReadAnyGamepadAxis(state, static_cast<GamepadAxis>(Code)), 0.0f);
			case InputControlType::GamepadStick: return ReadAnyGamepadStick(state, Code);
			case InputControlType::None: break;
		}
		return glm::vec2(0.0f);
	}

	bool InputControl::WasPressedThisFrame(const InputState& state) const
	{
		switch (Type)
		{
			case InputControlType::Key: return state.IsKeyPressedThisFrame(static_cast<KeyCode>(Code));
			case InputControlType::AnyShift: return state.IsKeyPressedThisFrame(KeyCode::LeftShift) || state.IsKeyPressedThisFrame(KeyCode::RightShift);
			case InputControlType::AnyControl: return state.IsKeyPressedThisFrame(KeyCode::LeftControl) || state.IsKeyPressedThisFrame(KeyCode::RightControl);
			case InputControlType::AnyAlt: return state.IsKeyPressedThisFrame(KeyCode::LeftAlt) || state.IsKeyPressedThisFrame(KeyCode::RightAlt);
			case InputControlType::AnySuper: return state.IsKeyPressedThisFrame(KeyCode::LeftSuper) || state.IsKeyPressedThisFrame(KeyCode::RightSuper);
			case InputControlType::MouseButton: return state.IsMouseButtonPressedThisFrame(static_cast<MouseCode>(Code));
			case InputControlType::GamepadButton:
			{
				const auto button = static_cast<GamepadButton>(Code);
				auto pressed = [&](uint32_t gamepad) {
					return state.IsGamepadButtonPressedThisFrame(gamepad, button);
				};
				return AnyGamepad(state, pressed);
			}
			default: break;
		}
		return false;
	}

	bool InputControl::WasReleasedThisFrame(const InputState& state) const
	{
		switch (Type)
		{
			case InputControlType::Key: return state.IsKeyReleasedThisFrame(static_cast<KeyCode>(Code));
			case InputControlType::AnyShift: return state.IsKeyReleasedThisFrame(KeyCode::LeftShift) || state.IsKeyReleasedThisFrame(KeyCode::RightShift);
			case InputControlType::AnyControl: return state.IsKeyReleasedThisFrame(KeyCode::LeftControl) || state.IsKeyReleasedThisFrame(KeyCode::RightControl);
			case InputControlType::AnyAlt: return state.IsKeyReleasedThisFrame(KeyCode::LeftAlt) || state.IsKeyReleasedThisFrame(KeyCode::RightAlt);
			case InputControlType::AnySuper: return state.IsKeyReleasedThisFrame(KeyCode::LeftSuper) || state.IsKeyReleasedThisFrame(KeyCode::RightSuper);
			case InputControlType::MouseButton: return state.IsMouseButtonReleasedThisFrame(static_cast<MouseCode>(Code));
			case InputControlType::GamepadButton:
			{
				const auto button = static_cast<GamepadButton>(Code);
				auto released = [&](uint32_t gamepad) {
					return state.IsGamepadButtonReleasedThisFrame(gamepad, button);
				};
				return AnyGamepad(state, released);
			}
			default: break;
		}
		return false;
	}

}
