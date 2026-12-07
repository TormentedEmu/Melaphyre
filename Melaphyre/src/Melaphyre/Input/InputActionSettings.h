#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Reflection/Value.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// What an action reports (Docs/Design/InputActions.md §2.2).
	enum class InputActionType : uint8_t
	{
		Button = 0, // pressed or not (analog controls count past the press point)
		Value,      // one signed number (an axis)
		Vector2     // two numbers (a stick, WASD)
	};

	// Bindings made of several buttons.
	enum class InputCompositeType : uint8_t
	{
		None = 0, // one control path
		Axis,     // Negative and Positive buttons: -1 to 1
		Vector2   // Up, Down, Left and Right buttons: a vector of length at most 1
	};

	std::string_view InputActionTypeToString(InputActionType type);
	std::optional<InputActionType> InputActionTypeFromString(std::string_view name);
	std::string_view InputCompositeTypeToString(InputCompositeType type);
	std::optional<InputCompositeType> InputCompositeTypeFromString(std::string_view name);

	struct InputBindingDefinition
	{
		static constexpr size_t MaxParts = 4;

		InputCompositeType Composite = InputCompositeType::None;
		// Control paths (InputControl): None uses Paths[0]; Axis [Negative, Positive]; Vector2 [Up, Down,
		// Left, Right]. Every part is a slot that can be rebound.
		std::array<std::string, MaxParts> Paths;
		// A button that must be held for the binding to act ("" = none): Keyboard/Shift + Keyboard/S.
		std::string Modifier;
		// Values whose magnitude is below the dead zone read 0; the rest is rescaled to start at 0. 0 to 0.95.
		float DeadZone = 0.0f;
		// Multiplies the value after the dead zone (-1 inverts an axis); finite, -1000 to 1000.
		float Scale = 1.0f;

		uint32_t GetPartCount() const;
		// "" for single controls; "Negative", "Positive", "Up", "Down", "Left", "Right" for composite parts.
		static std::string_view GetPartName(InputCompositeType composite, uint32_t part);

		bool operator==(const InputBindingDefinition&) const = default;
	};

	struct InputActionDefinition
	{
		std::string Name;
		InputActionType Type = InputActionType::Button;
		std::vector<InputBindingDefinition> Bindings;

		// The bindings' parts in order: the rebindable slots of the action.
		uint32_t GetSlotCount() const;

		bool operator==(const InputActionDefinition&) const = default;
	};

	struct InputActionMapDefinition
	{
		std::string Name;
		// Whether the map is enabled when a scene starts (scripts enable and disable maps while it plays).
		bool Enabled = true;
		std::vector<InputActionDefinition> Actions;

		const InputActionDefinition* FindAction(std::string_view name) const;
		InputActionDefinition* FindAction(std::string_view name);

		bool operator==(const InputActionMapDefinition&) const = default;
	};

	// The named actions of a game (the project's Input settings). Scripts read actions instead of keys, so
	// players can rebind controls and gamepads work without extra code.
	struct InputActionSettings
	{
		static constexpr size_t MaxMaps = 64;
		static constexpr size_t MaxActionsPerMap = 256;
		static constexpr size_t MaxBindingsPerAction = 32;
		static constexpr size_t MaxNameLength = 64;
		static constexpr float MaxDeadZone = 0.95f;
		static constexpr float MaxScale = 1000.0f;

		std::vector<InputActionMapDefinition> Maps;

		// The actions a project starts with: a "Player" map with Move, Look, Jump, Fire, and the Horizontal
		// and Vertical axes behind Input.GetAxis.
		static InputActionSettings MakeDefault();
		// One shared copy of MakeDefault() (immutable).
		static const InputActionSettings& GetDefault();

		// Names are 1 to MaxNameLength characters without '/' or control characters, unique per level.
		static bool IsValidName(std::string_view name);
		// Fails with a message naming the map, action, binding and field of the first problem.
		Result<void> Validate() const;

		const InputActionMapDefinition* FindMap(std::string_view name) const;
		InputActionMapDefinition* FindMap(std::string_view name);
		// "Map/Action", or "Action" (the first map that has it, in map order).
		const InputActionDefinition* FindAction(std::string_view name, const InputActionMapDefinition** map = nullptr) const;

		// The settings as a tree of maps and arrays with PascalCase keys (project files and commands), and
		// back. FromValue validates everything; errors name the element ("Input.Maps[0] 'Player'.Actions[1]...").
		Value ToValue() const;
		static Result<InputActionSettings> FromValue(const Value& value);

		bool operator==(const InputActionSettings&) const = default;
	};

}
