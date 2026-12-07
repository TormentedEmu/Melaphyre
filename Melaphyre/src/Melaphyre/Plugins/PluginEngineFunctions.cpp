#include "mppch.h"
#include "PluginEngineFunctions.h"

#include "Melaphyre/Input/InputActionSystem.h"
#include "Melaphyre/Scene/Scene.h"

#include <array>
#include <optional>
#include <string>

namespace Melaphyre {

	namespace {

		// The argument at `index`; null when it is missing or JSON null (the function's default).
		const nlohmann::json* Argument(const nlohmann::json& arguments, size_t index)
		{
			return index < arguments.size() && !arguments[index].is_null() ? &arguments[index] : nullptr;
		}

		Result<std::string> StringArgument(const nlohmann::json& arguments, size_t index, std::string_view name)
		{
			const nlohmann::json* value = Argument(arguments, index);
			if (!value)
				return Error("{} is required", name);
			if (!value->is_string())
				return Error("{} must be a string", name);
			return value->get<std::string>();
		}

		Result<int64_t> IntegerArgument(const nlohmann::json& arguments, size_t index, std::string_view name, int64_t minimum, int64_t maximum)
		{
			const nlohmann::json* value = Argument(arguments, index);
			if (!value)
				return Error("{} is required", name);
			if (!value->is_number_integer())
				return Error("{} must be a whole number", name);
			const int64_t number = value->is_number_unsigned() && value->get<uint64_t>() > static_cast<uint64_t>(INT64_MAX) ? INT64_MAX : value->get<int64_t>();
			if (number < minimum || number > maximum)
				return Error("{} must be {} to {} (got {})", name, minimum, maximum, number);
			return number;
		}

		// --- InputActions -----------------------------------------------------------------------------------

		Result<InputActionSet*> RequireActions(Scene& scene)
		{
			InputActionSystem* system = scene.GetSystem<InputActionSystem>();
			if (!system)
				return Error("scene '{}' is not playing", scene.GetName());
			return &system->GetActions();
		}

		Result<uint32_t> ActionArgument(const InputActionSet& actions, const nlohmann::json& arguments, size_t index)
		{
			Result<std::string> name = StringArgument(arguments, index, "action");
			if (name.IsError())
				return Error(name.GetError());
			std::optional<uint32_t> action = actions.FindAction(*name);
			if (!action)
				return Error("there is no input action '{}'", *name);
			return *action;
		}

		Result<uint32_t> MapArgument(const InputActionSet& actions, const nlohmann::json& arguments, size_t index)
		{
			Result<std::string> name = StringArgument(arguments, index, "map");
			if (name.IsError())
				return Error(name.GetError());
			std::optional<uint32_t> map = actions.FindMap(*name);
			if (!map)
				return Error("there is no action map '{}'", *name);
			return *map;
		}

		Result<uint32_t> SlotArgument(const nlohmann::json& arguments, size_t index)
		{
			constexpr int64_t SlotLimit = static_cast<int64_t>(InputActionSettings::MaxBindingsPerAction * InputBindingDefinition::MaxParts) - 1;
			Result<int64_t> slot = IntegerArgument(arguments, index, "slot", 0, SlotLimit);
			if (slot.IsError())
				return Error(slot.GetError());
			return static_cast<uint32_t>(*slot);
		}

		using ActionFunction = Result<nlohmann::json> (*)(InputActionSet& actions, const nlohmann::json& arguments);

		Result<nlohmann::json> ReadAction(InputActionSet& actions, const nlohmann::json& arguments, const InputActionValue** value)
		{
			Result<uint32_t> action = ActionArgument(actions, arguments, 0);
			if (action.IsError())
				return Error(action.GetError());
			*value = &actions.GetValue(*action);
			return nlohmann::json();
		}

		Result<nlohmann::json> IsPressed(InputActionSet& actions, const nlohmann::json& arguments)
		{
			const InputActionValue* value = nullptr;
			if (Result<nlohmann::json> read = ReadAction(actions, arguments, &value); read.IsError())
				return read;
			return nlohmann::json(value->Pressed);
		}

		Result<nlohmann::json> WasPressedThisFrame(InputActionSet& actions, const nlohmann::json& arguments)
		{
			const InputActionValue* value = nullptr;
			if (Result<nlohmann::json> read = ReadAction(actions, arguments, &value); read.IsError())
				return read;
			return nlohmann::json(value->PressedThisFrame);
		}

		Result<nlohmann::json> WasReleasedThisFrame(InputActionSet& actions, const nlohmann::json& arguments)
		{
			const InputActionValue* value = nullptr;
			if (Result<nlohmann::json> read = ReadAction(actions, arguments, &value); read.IsError())
				return read;
			return nlohmann::json(value->ReleasedThisFrame);
		}

		Result<nlohmann::json> ReadValue(InputActionSet& actions, const nlohmann::json& arguments)
		{
			const InputActionValue* value = nullptr;
			if (Result<nlohmann::json> read = ReadAction(actions, arguments, &value); read.IsError())
				return read;
			return nlohmann::json(value->Value);
		}

		Result<nlohmann::json> ReadVector2(InputActionSet& actions, const nlohmann::json& arguments)
		{
			const InputActionValue* value = nullptr;
			if (Result<nlohmann::json> read = ReadAction(actions, arguments, &value); read.IsError())
				return read;
			return nlohmann::json::array({ value->Vector.x, value->Vector.y });
		}

		Result<nlohmann::json> SetMap(InputActionSet& actions, const nlohmann::json& arguments, bool enabled)
		{
			Result<uint32_t> map = MapArgument(actions, arguments, 0);
			if (map.IsError())
				return Error(map.GetError());
			actions.SetMapEnabled(*map, enabled);
			return nlohmann::json();
		}

		Result<nlohmann::json> EnableMap(InputActionSet& actions, const nlohmann::json& arguments)
		{
			return SetMap(actions, arguments, true);
		}

		Result<nlohmann::json> DisableMap(InputActionSet& actions, const nlohmann::json& arguments)
		{
			return SetMap(actions, arguments, false);
		}

		Result<nlohmann::json> IsMapEnabled(InputActionSet& actions, const nlohmann::json& arguments)
		{
			Result<uint32_t> map = MapArgument(actions, arguments, 0);
			if (map.IsError())
				return Error(map.GetError());
			return nlohmann::json(actions.IsMapEnabled(*map));
		}

		Result<nlohmann::json> GetBindings(InputActionSet& actions, const nlohmann::json& arguments)
		{
			Result<uint32_t> action = ActionArgument(actions, arguments, 0);
			if (action.IsError())
				return Error(action.GetError());
			nlohmann::json slots = nlohmann::json::array();
			for (const InputBindingSlot& slot : actions.GetBindings(*action))
			{
				slots.push_back({ { "Slot", slot.Slot },
					{ "Binding", slot.Binding },
					{ "Composite", InputCompositeTypeToString(slot.Composite) },
					{ "Part", slot.Part },
					{ "Path", slot.Path },
					{ "DefaultPath", slot.DefaultPath },
					{ "Overridden", slot.Overridden },
					{ "DisplayName", slot.DisplayName },
					{ "Modifier", slot.Modifier } });
			}
			return slots;
		}

		Result<nlohmann::json> SetBindingOverride(InputActionSet& actions, const nlohmann::json& arguments)
		{
			Result<uint32_t> action = ActionArgument(actions, arguments, 0);
			if (action.IsError())
				return Error(action.GetError());
			Result<uint32_t> slot = SlotArgument(arguments, 1);
			if (slot.IsError())
				return Error(slot.GetError());
			Result<std::string> path = StringArgument(arguments, 2, "path");
			if (path.IsError())
				return Error(path.GetError());
			if (Result<void> set = actions.SetBindingOverride(*action, *slot, *path); set.IsError())
				return Error(set.GetError());
			return nlohmann::json();
		}

		Result<nlohmann::json> RemoveBindingOverride(InputActionSet& actions, const nlohmann::json& arguments)
		{
			Result<uint32_t> action = ActionArgument(actions, arguments, 0);
			if (action.IsError())
				return Error(action.GetError());
			Result<uint32_t> slot = SlotArgument(arguments, 1);
			if (slot.IsError())
				return Error(slot.GetError());
			if (Result<void> removed = actions.RemoveBindingOverride(*action, *slot); removed.IsError())
				return Error(removed.GetError());
			return nlohmann::json();
		}

		Result<nlohmann::json> ResetBindingOverrides(InputActionSet& actions, const nlohmann::json& arguments)
		{
			std::optional<uint32_t> target;
			if (Argument(arguments, 0))
			{
				Result<uint32_t> action = ActionArgument(actions, arguments, 0);
				if (action.IsError())
					return Error(action.GetError());
				target = *action;
			}
			actions.ResetBindingOverrides(target);
			return nlohmann::json();
		}

		Result<nlohmann::json> StartRebind(InputActionSet& actions, const nlohmann::json& arguments)
		{
			Result<uint32_t> action = ActionArgument(actions, arguments, 0);
			if (action.IsError())
				return Error(action.GetError());
			Result<uint32_t> slot = SlotArgument(arguments, 1);
			if (slot.IsError())
				return Error(slot.GetError());
			InputRebindOptions options;
			// null keeps the default cancel control; "" means none.
			if (const nlohmann::json* cancel = Argument(arguments, 2))
			{
				if (!cancel->is_string())
					return Error("cancelPath must be a control path or \"\"");
				options.CancelPath = cancel->get<std::string>();
			}
			if (const nlohmann::json* devices = Argument(arguments, 3))
			{
				if (!devices->is_array() || devices->size() > 3)
					return Error("devices must be an array of \"Keyboard\", \"Mouse\" or \"Gamepad\"");
				for (const nlohmann::json& device : *devices)
				{
					const std::string name = device.is_string() ? device.get<std::string>() : std::string();
					std::optional<InputDevice> parsed;
					for (InputDevice candidate : { InputDevice::Keyboard, InputDevice::Mouse, InputDevice::Gamepad })
					{
						if (name == InputDeviceToString(candidate))
							parsed = candidate;
					}
					if (!parsed)
						return Error("devices must be an array of \"Keyboard\", \"Mouse\" or \"Gamepad\"");
					options.Devices.push_back(*parsed);
				}
			}
			if (Result<void> started = actions.StartRebind(*action, *slot, options); started.IsError())
				return Error(started.GetError());
			return nlohmann::json();
		}

		Result<nlohmann::json> CancelRebind(InputActionSet& actions, const nlohmann::json&)
		{
			actions.CancelRebind();
			return nlohmann::json();
		}

		Result<nlohmann::json> GetRebindState(InputActionSet& actions, const nlohmann::json&)
		{
			nlohmann::json state = { { "Status", InputRebindStatusToString(actions.GetRebindStatus()) } };
			state["Path"] = actions.GetRebindStatus() == InputRebindStatus::Completed ? nlohmann::json(actions.GetRebindPath()) : nlohmann::json();
			return state;
		}

		Result<nlohmann::json> GetActionType(InputActionSet& actions, const nlohmann::json& arguments)
		{
			Result<uint32_t> action = ActionArgument(actions, arguments, 0);
			if (action.IsError())
				return Error(action.GetError());
			return nlohmann::json(InputActionTypeToString(actions.GetDefinition(*action).Type));
		}

		struct NamedActionFunction
		{
			std::string_view Name;
			ActionFunction Function;
		};

		constexpr std::array<NamedActionFunction, 16> InputActionFunctions = { {
			{ "IsPressed", &IsPressed },
			{ "WasPressedThisFrame", &WasPressedThisFrame },
			{ "WasReleasedThisFrame", &WasReleasedThisFrame },
			{ "ReadValue", &ReadValue },
			{ "ReadVector2", &ReadVector2 },
			{ "EnableMap", &EnableMap },
			{ "DisableMap", &DisableMap },
			{ "IsMapEnabled", &IsMapEnabled },
			{ "GetBindings", &GetBindings },
			{ "SetBindingOverride", &SetBindingOverride },
			{ "RemoveBindingOverride", &RemoveBindingOverride },
			{ "ResetBindingOverrides", &ResetBindingOverrides },
			{ "StartRebind", &StartRebind },
			{ "CancelRebind", &CancelRebind },
			{ "GetRebindState", &GetRebindState },
			{ "GetActionType", &GetActionType },
		} };

		Result<nlohmann::json> InvokeInputActions(Scene& scene, std::string_view function, const nlohmann::json& arguments)
		{
			Result<InputActionSet*> actions = RequireActions(scene);
			if (actions.IsError())
				return Error(actions.GetError());
			for (const NamedActionFunction& entry : InputActionFunctions)
			{
				if (entry.Name == function)
					return entry.Function(**actions, arguments);
			}
			return Error("unknown function 'InputActions.{}'", function);
		}

	}

	Result<nlohmann::json> InvokeEngineFunction(Scene& scene, std::string_view function, const nlohmann::json& arguments)
	{
		const size_t dot = function.find('.');
		if (dot == std::string_view::npos)
			return Error("'{}' is not a function name (<Service>.<Function>)", function);
		const std::string_view service = function.substr(0, dot);
		const std::string_view name = function.substr(dot + 1);
		if (service == "InputActions")
			return InvokeInputActions(scene, name, arguments);
		return Error("unknown service '{}' (InputActions)", service);
	}

}
