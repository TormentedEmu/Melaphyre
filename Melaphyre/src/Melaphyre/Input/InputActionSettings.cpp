#include "mppch.h"
#include "InputActionSettings.h"

#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Input/InputControl.h"
#include "Melaphyre/Math/Math.h"

#include <cmath>

namespace Melaphyre {

	namespace {

		constexpr std::array<std::string_view, 2> AxisParts = { "Negative", "Positive" };
		constexpr std::array<std::string_view, 4> VectorParts = { "Up", "Down", "Left", "Right" };

		bool IsControlCharacter(char character)
		{
			const auto byte = static_cast<unsigned char>(character);
			return byte < 0x20 || byte == 0x7F;
		}

		bool IsForbiddenNameCharacter(char character)
		{
			return character == '/' || IsControlCharacter(character);
		}

		InputBindingDefinition Single(std::string path, float deadZone = 0.0f)
		{
			InputBindingDefinition binding;
			binding.Paths[0] = std::move(path);
			binding.DeadZone = deadZone;
			return binding;
		}

		InputBindingDefinition Axis(std::string negative, std::string positive)
		{
			InputBindingDefinition binding;
			binding.Composite = InputCompositeType::Axis;
			binding.Paths[0] = std::move(negative);
			binding.Paths[1] = std::move(positive);
			return binding;
		}

		InputBindingDefinition Vector(std::string up, std::string down, std::string left, std::string right)
		{
			InputBindingDefinition binding;
			binding.Composite = InputCompositeType::Vector2;
			binding.Paths = { std::move(up), std::move(down), std::move(left), std::move(right) };
			return binding;
		}

		InputActionDefinition Action(std::string name, InputActionType type, std::vector<InputBindingDefinition> bindings)
		{
			InputActionDefinition action;
			action.Name = std::move(name);
			action.Type = type;
			action.Bindings = std::move(bindings);
			return action;
		}

		// --- Reading --------------------------------------------------------------------------------------

		// Where a value sits in the tree, for error messages: "Maps[0] 'Player'.Actions[2] 'Jump'.Bindings[1]".
		std::string Element(std::string_view parent, std::string_view member, size_t index, std::string_view name)
		{
			std::string text = parent.empty() ? std::string(member) : fmt::format("{}.{}", parent, member);
			text += fmt::format("[{}]", index);
			if (!name.empty())
				text += fmt::format(" '{}'", name);
			return text;
		}

		std::string Field(std::string_view parent, std::string_view key)
		{
			return parent.empty() ? std::string(key) : fmt::format("{}.{}", parent, key);
		}

		Result<void> CheckKeys(const Value& map, std::string_view where, std::initializer_list<std::string_view> allowed)
		{
			for (const auto& [key, value] : map.GetMap())
			{
				if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
				{
					std::string list;
					for (std::string_view name : allowed)
						list += list.empty() ? std::string(name) : fmt::format(", {}", name);
					return Error("{}: unknown key '{}' (expected {})", where, key, list);
				}
			}
			return {};
		}

		Result<std::string> ReadString(const Value& map, std::string_view key, std::string_view where, bool required)
		{
			const Value* value = map.Find(key);
			if (!value)
			{
				if (required)
					return Error("{}: '{}' is missing", where, key);
				return std::string();
			}
			if (value->GetType() != ValueType::String)
				return Error("{}: expected a string (got {})", Field(where, key), ValueTypeToString(value->GetType()));
			return value->GetString();
		}

		Result<double> ReadNumber(const Value& map, std::string_view key, std::string_view where, double fallback)
		{
			const Value* value = map.Find(key);
			if (!value)
				return fallback;
			if (!value->IsNumber())
				return Error("{}: expected a number (got {})", Field(where, key), ValueTypeToString(value->GetType()));
			const double number = value->GetType() == ValueType::Int ? static_cast<double>(value->GetInt()) : value->GetFloat();
			if (!std::isfinite(number))
				return Error("{}: the number is not finite", Field(where, key));
			return number;
		}

		Result<const ValueArray*> ReadArray(const Value& map, std::string_view key, std::string_view where, size_t maximum)
		{
			static const ValueArray s_Empty;
			const Value* value = map.Find(key);
			if (!value)
				return &s_Empty;
			if (value->GetType() != ValueType::Array)
				return Error("{}: expected a list (got {})", Field(where, key), ValueTypeToString(value->GetType()));
			if (value->GetArray().size() > maximum)
				return Error("{}: at most {} entries are allowed (got {})", Field(where, key), maximum, value->GetArray().size());
			return &value->GetArray();
		}

		Result<InputBindingDefinition> ReadBinding(const Value& value, std::string_view where)
		{
			if (value.GetType() != ValueType::Map)
				return Error("{}: expected a map with Path, or Composite and its parts", where);
			InputBindingDefinition binding;
			Result<std::string> composite = ReadString(value, "Composite", where, false);
			if (composite.IsError())
				return Error(composite.GetError());
			if (!composite->empty())
			{
				std::optional<InputCompositeType> type = InputCompositeTypeFromString(*composite);
				if (!type || *type == InputCompositeType::None)
					return Error("{}: unknown composite '{}' (use Axis or Vector2)", Field(where, "Composite"), *composite);
				binding.Composite = *type;
			}

			if (binding.Composite == InputCompositeType::None)
			{
				if (Result<void> keys = CheckKeys(value, where, { "Path", "Modifier", "DeadZone", "Scale" }); keys.IsError())
					return Error(keys.GetError());
				Result<std::string> path = ReadString(value, "Path", where, true);
				if (path.IsError())
					return Error(path.GetError());
				binding.Paths[0] = std::move(*path);
			}
			else if (binding.Composite == InputCompositeType::Axis)
			{
				if (Result<void> keys = CheckKeys(value, where, { "Composite", "Negative", "Positive", "Modifier", "DeadZone", "Scale" }); keys.IsError())
					return Error(keys.GetError());
			}
			else if (Result<void> keys = CheckKeys(value, where, { "Composite", "Up", "Down", "Left", "Right", "Modifier", "DeadZone", "Scale" }); keys.IsError())
				return Error(keys.GetError());

			if (binding.Composite != InputCompositeType::None)
			{
				for (uint32_t part = 0; part < binding.GetPartCount(); part++)
				{
					Result<std::string> path = ReadString(value, InputBindingDefinition::GetPartName(binding.Composite, part), where, true);
					if (path.IsError())
						return Error(path.GetError());
					binding.Paths[part] = std::move(*path);
				}
			}

			Result<std::string> modifier = ReadString(value, "Modifier", where, false);
			if (modifier.IsError())
				return Error(modifier.GetError());
			binding.Modifier = std::move(*modifier);
			Result<double> deadZone = ReadNumber(value, "DeadZone", where, 0.0);
			if (deadZone.IsError())
				return Error(deadZone.GetError());
			binding.DeadZone = Math::SaturateToFloat(*deadZone); // ValidateBinding reports values out of range
			Result<double> scale = ReadNumber(value, "Scale", where, 1.0);
			if (scale.IsError())
				return Error(scale.GetError());
			binding.Scale = Math::SaturateToFloat(*scale);
			return binding;
		}

		Result<void> ValidateBinding(const InputBindingDefinition& binding, InputActionType type, std::string_view where)
		{
			for (uint32_t part = 0; part < binding.GetPartCount(); part++)
			{
				const std::string_view name = InputBindingDefinition::GetPartName(binding.Composite, part);
				const std::string field = Field(where, name.empty() ? std::string_view("Path") : name);
				Result<InputControl> control = InputControl::Parse(binding.Paths[part]);
				if (control.IsError())
					return Error("{}: {}", field, control.GetError());
				// Composite parts are buttons; a 2D control cannot drive a button or an axis.
				if (binding.Composite != InputCompositeType::None && control->GetValueKind() == InputValueKind::Vector2)
					return Error("{}: '{}' is a 2D control; composite parts are buttons or axes", field, binding.Paths[part]);
				if (binding.Composite == InputCompositeType::None && type != InputActionType::Vector2 && control->GetValueKind() == InputValueKind::Vector2)
					return Error("{}: '{}' is a 2D control; bind it to a Vector2 action", field, binding.Paths[part]);
			}
			for (uint32_t part = binding.GetPartCount(); part < InputBindingDefinition::MaxParts; part++)
			{
				if (!binding.Paths[part].empty())
					return Error("{}: a {} binding has {} part(s)", where, InputCompositeTypeToString(binding.Composite), binding.GetPartCount());
			}
			if (binding.Composite == InputCompositeType::Vector2 && type != InputActionType::Vector2)
				return Error("{}: a Vector2 composite needs a Vector2 action", where);
			if (!binding.Modifier.empty())
			{
				Result<InputControl> modifier = InputControl::Parse(binding.Modifier);
				if (modifier.IsError())
					return Error("{}: {}", Field(where, "Modifier"), modifier.GetError());
				if (modifier->GetValueKind() != InputValueKind::Button)
					return Error("{}: '{}' is not a button", Field(where, "Modifier"), binding.Modifier);
			}
			if (!(binding.DeadZone >= 0.0f && binding.DeadZone <= InputActionSettings::MaxDeadZone))
				return Error("{}: must be 0 to {} (got {})", Field(where, "DeadZone"), InputActionSettings::MaxDeadZone, binding.DeadZone);
			if (!std::isfinite(binding.Scale) || std::abs(binding.Scale) > InputActionSettings::MaxScale)
				return Error("{}: must be a finite number from -{} to {} (got {})", Field(where, "Scale"), InputActionSettings::MaxScale, InputActionSettings::MaxScale, binding.Scale);
			return {};
		}

		Value BindingToValue(const InputBindingDefinition& binding)
		{
			Value value = Value::Map();
			if (binding.Composite == InputCompositeType::None)
				value.Set("Path", Value::String(binding.Paths[0]));
			else
			{
				value.Set("Composite", Value::String(std::string(InputCompositeTypeToString(binding.Composite))));
				for (uint32_t part = 0; part < binding.GetPartCount(); part++)
					value.Set(std::string(InputBindingDefinition::GetPartName(binding.Composite, part)), Value::String(binding.Paths[part]));
			}
			if (!binding.Modifier.empty())
				value.Set("Modifier", Value::String(binding.Modifier));
			if (binding.DeadZone != 0.0f)
				value.Set("DeadZone", Value::Float(binding.DeadZone));
			if (binding.Scale != 1.0f)
				value.Set("Scale", Value::Float(binding.Scale));
			return value;
		}

	}

	std::string_view InputActionTypeToString(InputActionType type)
	{
		switch (type)
		{
			case InputActionType::Button: return "Button";
			case InputActionType::Value: return "Value";
			case InputActionType::Vector2: return "Vector2";
		}
		return "Button";
	}

	std::optional<InputActionType> InputActionTypeFromString(std::string_view name)
	{
		for (InputActionType type : { InputActionType::Button, InputActionType::Value, InputActionType::Vector2 })
		{
			if (StringUtils::EqualsIgnoreCase(InputActionTypeToString(type), name))
				return type;
		}
		return std::nullopt;
	}

	std::string_view InputCompositeTypeToString(InputCompositeType type)
	{
		switch (type)
		{
			case InputCompositeType::None: return "None";
			case InputCompositeType::Axis: return "Axis";
			case InputCompositeType::Vector2: return "Vector2";
		}
		return "None";
	}

	std::optional<InputCompositeType> InputCompositeTypeFromString(std::string_view name)
	{
		for (InputCompositeType type : { InputCompositeType::None, InputCompositeType::Axis, InputCompositeType::Vector2 })
		{
			if (StringUtils::EqualsIgnoreCase(InputCompositeTypeToString(type), name))
				return type;
		}
		return std::nullopt;
	}

	uint32_t InputBindingDefinition::GetPartCount() const
	{
		switch (Composite)
		{
			case InputCompositeType::None: return 1;
			case InputCompositeType::Axis: return static_cast<uint32_t>(AxisParts.size());
			case InputCompositeType::Vector2: return static_cast<uint32_t>(VectorParts.size());
		}
		return 1;
	}

	std::string_view InputBindingDefinition::GetPartName(InputCompositeType composite, uint32_t part)
	{
		if (composite == InputCompositeType::Axis && part < AxisParts.size())
			return AxisParts[part];
		if (composite == InputCompositeType::Vector2 && part < VectorParts.size())
			return VectorParts[part];
		return {};
	}

	uint32_t InputActionDefinition::GetSlotCount() const
	{
		uint32_t count = 0;
		for (const InputBindingDefinition& binding : Bindings)
			count += binding.GetPartCount();
		return count;
	}

	const InputActionDefinition* InputActionMapDefinition::FindAction(std::string_view name) const
	{
		for (const InputActionDefinition& action : Actions)
		{
			if (action.Name == name)
				return &action;
		}
		return nullptr;
	}

	InputActionDefinition* InputActionMapDefinition::FindAction(std::string_view name)
	{
		for (InputActionDefinition& action : Actions)
		{
			if (action.Name == name)
				return &action;
		}
		return nullptr;
	}

	InputActionSettings InputActionSettings::MakeDefault()
	{
		InputActionMapDefinition player;
		player.Name = "Player";
		player.Actions.push_back(Action("Move", InputActionType::Vector2,
			{ Vector("Keyboard/W", "Keyboard/S", "Keyboard/A", "Keyboard/D"), Vector("Keyboard/Up", "Keyboard/Down", "Keyboard/Left", "Keyboard/Right"), Single("Gamepad/LeftStick", 0.125f) }));
		player.Actions.push_back(Action("Look", InputActionType::Vector2, { Single("Mouse/Delta"), Single("Gamepad/RightStick", 0.125f) }));
		player.Actions.push_back(Action("Jump", InputActionType::Button, { Single("Keyboard/Space"), Single("Gamepad/A") }));
		player.Actions.push_back(Action("Fire", InputActionType::Button, { Single("Mouse/Left"), Single("Gamepad/RightTrigger") }));
		// Input.GetAxis("Horizontal"/"Vertical") read these (Unity's default axes, without a dead zone).
		player.Actions.push_back(Action("Horizontal", InputActionType::Value, { Axis("Keyboard/A", "Keyboard/D"), Axis("Keyboard/Left", "Keyboard/Right"), Single("Gamepad/LeftX") }));
		player.Actions.push_back(Action("Vertical", InputActionType::Value, { Axis("Keyboard/S", "Keyboard/W"), Axis("Keyboard/Down", "Keyboard/Up"), Single("Gamepad/LeftY") }));

		InputActionSettings settings;
		settings.Maps.push_back(std::move(player));
		return settings;
	}

	const InputActionSettings& InputActionSettings::GetDefault()
	{
		static const InputActionSettings s_Default = MakeDefault();
		return s_Default;
	}

	bool InputActionSettings::IsValidName(std::string_view name)
	{
		if (name.empty() || name.size() > MaxNameLength)
			return false;
		return std::none_of(name.begin(), name.end(), IsForbiddenNameCharacter);
	}

	Result<void> InputActionSettings::Validate() const
	{
		if (Maps.size() > MaxMaps)
			return Error("Input.Maps: at most {} action maps are allowed (got {})", MaxMaps, Maps.size());
		for (size_t m = 0; m < Maps.size(); m++)
		{
			const InputActionMapDefinition& map = Maps[m];
			const std::string mapWhere = Element("Input", "Maps", m, map.Name);
			if (!IsValidName(map.Name))
				return Error("{}: the name must be 1 to {} characters without '/' or control characters", mapWhere, MaxNameLength);
			for (size_t other = 0; other < m; other++)
			{
				if (Maps[other].Name == map.Name)
					return Error("{}: another map has the same name", mapWhere);
			}
			if (map.Actions.size() > MaxActionsPerMap)
				return Error("{}.Actions: at most {} actions are allowed (got {})", mapWhere, MaxActionsPerMap, map.Actions.size());
			for (size_t a = 0; a < map.Actions.size(); a++)
			{
				const InputActionDefinition& action = map.Actions[a];
				const std::string actionWhere = Element(mapWhere, "Actions", a, action.Name);
				if (!IsValidName(action.Name))
					return Error("{}: the name must be 1 to {} characters without '/' or control characters", actionWhere, MaxNameLength);
				for (size_t other = 0; other < a; other++)
				{
					if (map.Actions[other].Name == action.Name)
						return Error("{}: another action of '{}' has the same name", actionWhere, map.Name);
				}
				if (action.Bindings.size() > MaxBindingsPerAction)
					return Error("{}.Bindings: at most {} bindings are allowed (got {})", actionWhere, MaxBindingsPerAction, action.Bindings.size());
				for (size_t b = 0; b < action.Bindings.size(); b++)
				{
					if (Result<void> valid = ValidateBinding(action.Bindings[b], action.Type, Element(actionWhere, "Bindings", b, "")); valid.IsError())
						return valid;
				}
			}
		}
		return {};
	}

	const InputActionMapDefinition* InputActionSettings::FindMap(std::string_view name) const
	{
		for (const InputActionMapDefinition& map : Maps)
		{
			if (map.Name == name)
				return &map;
		}
		return nullptr;
	}

	InputActionMapDefinition* InputActionSettings::FindMap(std::string_view name)
	{
		for (InputActionMapDefinition& map : Maps)
		{
			if (map.Name == name)
				return &map;
		}
		return nullptr;
	}

	const InputActionDefinition* InputActionSettings::FindAction(std::string_view name, const InputActionMapDefinition** map) const
	{
		const size_t slash = name.find('/');
		for (const InputActionMapDefinition& candidate : Maps)
		{
			if (slash != std::string_view::npos && candidate.Name != name.substr(0, slash))
				continue;
			if (const InputActionDefinition* action = candidate.FindAction(slash == std::string_view::npos ? name : name.substr(slash + 1)))
			{
				if (map)
					*map = &candidate;
				return action;
			}
		}
		return nullptr;
	}

	Value InputActionSettings::ToValue() const
	{
		ValueArray maps;
		maps.reserve(Maps.size());
		for (const InputActionMapDefinition& map : Maps)
		{
			ValueArray actions;
			actions.reserve(map.Actions.size());
			for (const InputActionDefinition& action : map.Actions)
			{
				ValueArray bindings;
				bindings.reserve(action.Bindings.size());
				for (const InputBindingDefinition& binding : action.Bindings)
					bindings.push_back(BindingToValue(binding));
				Value entry = Value::Map();
				entry.Set("Name", Value::String(action.Name));
				entry.Set("Type", Value::String(std::string(InputActionTypeToString(action.Type))));
				entry.Set("Bindings", Value::Array(std::move(bindings)));
				actions.push_back(std::move(entry));
			}
			Value entry = Value::Map();
			entry.Set("Name", Value::String(map.Name));
			entry.Set("Enabled", Value::Bool(map.Enabled));
			entry.Set("Actions", Value::Array(std::move(actions)));
			maps.push_back(std::move(entry));
		}
		Value value = Value::Map();
		value.Set("Maps", Value::Array(std::move(maps)));
		return value;
	}

	Result<InputActionSettings> InputActionSettings::FromValue(const Value& value)
	{
		if (value.GetType() != ValueType::Map)
			return Error("Input: expected a map with 'Maps'");
		if (Result<void> keys = CheckKeys(value, "Input", { "Maps" }); keys.IsError())
			return Error(keys.GetError());
		Result<const ValueArray*> maps = ReadArray(value, "Maps", "Input", MaxMaps);
		if (maps.IsError())
			return Error(maps.GetError());

		InputActionSettings settings;
		for (size_t m = 0; m < (*maps)->size(); m++)
		{
			const Value& mapValue = (**maps)[m];
			std::string where = Element("Input", "Maps", m, "");
			if (mapValue.GetType() != ValueType::Map)
				return Error("{}: expected a map with Name, Enabled and Actions", where);
			if (Result<void> keys = CheckKeys(mapValue, where, { "Name", "Enabled", "Actions" }); keys.IsError())
				return Error(keys.GetError());
			InputActionMapDefinition map;
			Result<std::string> name = ReadString(mapValue, "Name", where, true);
			if (name.IsError())
				return Error(name.GetError());
			map.Name = std::move(*name);
			where = Element("Input", "Maps", m, map.Name);
			if (const Value* enabled = mapValue.Find("Enabled"))
			{
				if (enabled->GetType() != ValueType::Bool)
					return Error("{}: expected true or false", Field(where, "Enabled"));
				map.Enabled = enabled->GetBool();
			}
			Result<const ValueArray*> actions = ReadArray(mapValue, "Actions", where, MaxActionsPerMap);
			if (actions.IsError())
				return Error(actions.GetError());
			for (size_t a = 0; a < (*actions)->size(); a++)
			{
				const Value& actionValue = (**actions)[a];
				std::string actionWhere = Element(where, "Actions", a, "");
				if (actionValue.GetType() != ValueType::Map)
					return Error("{}: expected a map with Name, Type and Bindings", actionWhere);
				if (Result<void> keys = CheckKeys(actionValue, actionWhere, { "Name", "Type", "Bindings" }); keys.IsError())
					return Error(keys.GetError());
				InputActionDefinition action;
				Result<std::string> actionName = ReadString(actionValue, "Name", actionWhere, true);
				if (actionName.IsError())
					return Error(actionName.GetError());
				action.Name = std::move(*actionName);
				actionWhere = Element(where, "Actions", a, action.Name);
				Result<std::string> type = ReadString(actionValue, "Type", actionWhere, false);
				if (type.IsError())
					return Error(type.GetError());
				if (!type->empty())
				{
					std::optional<InputActionType> parsed = InputActionTypeFromString(*type);
					if (!parsed)
						return Error("{}: unknown action type '{}' (use Button, Value or Vector2)", Field(actionWhere, "Type"), *type);
					action.Type = *parsed;
				}
				Result<const ValueArray*> bindings = ReadArray(actionValue, "Bindings", actionWhere, MaxBindingsPerAction);
				if (bindings.IsError())
					return Error(bindings.GetError());
				for (size_t b = 0; b < (*bindings)->size(); b++)
				{
					Result<InputBindingDefinition> binding = ReadBinding((**bindings)[b], Element(actionWhere, "Bindings", b, ""));
					if (binding.IsError())
						return Error(binding.GetError());
					action.Bindings.push_back(std::move(*binding));
				}
				map.Actions.push_back(std::move(action));
			}
			settings.Maps.push_back(std::move(map));
		}
		if (Result<void> valid = settings.Validate(); valid.IsError())
			return Error(valid.GetError());
		return settings;
	}

}
