#include "mppch.h"
#include "GamepadCodes.h"

#include "Melaphyre/Core/StringUtils.h"

namespace Melaphyre {

	std::string_view GamepadButtonToString(GamepadButton button)
	{
		switch (button)
		{
			case GamepadButton::A: return "A";
			case GamepadButton::B: return "B";
			case GamepadButton::X: return "X";
			case GamepadButton::Y: return "Y";
			case GamepadButton::LeftBumper: return "LeftBumper";
			case GamepadButton::RightBumper: return "RightBumper";
			case GamepadButton::Back: return "Back";
			case GamepadButton::Start: return "Start";
			case GamepadButton::Guide: return "Guide";
			case GamepadButton::LeftThumb: return "LeftThumb";
			case GamepadButton::RightThumb: return "RightThumb";
			case GamepadButton::DpadUp: return "DpadUp";
			case GamepadButton::DpadRight: return "DpadRight";
			case GamepadButton::DpadDown: return "DpadDown";
			case GamepadButton::DpadLeft: return "DpadLeft";
		}
		return "Unknown";
	}

	std::optional<GamepadButton> GamepadButtonFromString(std::string_view name)
	{
		for (uint32_t value = 0; value < GamepadButtonCount; value++)
		{
			const GamepadButton button = static_cast<GamepadButton>(value);
			if (StringUtils::EqualsIgnoreCase(GamepadButtonToString(button), name))
				return button;
		}
		return std::nullopt;
	}

	std::string_view GamepadAxisToString(GamepadAxis axis)
	{
		switch (axis)
		{
			case GamepadAxis::LeftX: return "LeftX";
			case GamepadAxis::LeftY: return "LeftY";
			case GamepadAxis::RightX: return "RightX";
			case GamepadAxis::RightY: return "RightY";
			case GamepadAxis::LeftTrigger: return "LeftTrigger";
			case GamepadAxis::RightTrigger: return "RightTrigger";
		}
		return "Unknown";
	}

	std::optional<GamepadAxis> GamepadAxisFromString(std::string_view name)
	{
		for (uint32_t value = 0; value < GamepadAxisCount; value++)
		{
			const GamepadAxis axis = static_cast<GamepadAxis>(value);
			if (StringUtils::EqualsIgnoreCase(GamepadAxisToString(axis), name))
				return axis;
		}
		return std::nullopt;
	}

}
