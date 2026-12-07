#include "mppch.h"
#include "PluginEngineFunctions.h"

#include "Melaphyre/Audio/AudioMixer.h"
#include "Melaphyre/Input/InputActionSystem.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Navigation/NavigationSystem.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <array>
#include <charconv>
#include <cmath>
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

		Result<float> FloatArgument(const nlohmann::json& arguments, size_t index, std::string_view name, std::optional<float> fallback = std::nullopt)
		{
			const nlohmann::json* value = Argument(arguments, index);
			if (!value)
			{
				if (fallback)
					return *fallback;
				return Error("{} is required", name);
			}
			if (!value->is_number())
				return Error("{} must be a number", name);
			const double number = value->get<double>();
			if (!std::isfinite(number))
				return Error("{} must be finite", name);
			if (!Math::IsFiniteFloat(number))
				return Error("{} is out of the float range (got {})", name, number);
			return static_cast<float>(number);
		}

		Result<bool> BoolArgument(const nlohmann::json& arguments, size_t index, std::string_view name)
		{
			const nlohmann::json* value = Argument(arguments, index);
			if (!value)
				return Error("{} is required", name);
			if (!value->is_boolean())
				return Error("{} must be true or false", name);
			return value->get<bool>();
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

		// --- AudioMixer -------------------------------------------------------------------------------------
		// Process-wide like the engine: no scene needed. Effect indices count from 0 (C#).

		Result<uint32_t> BusArgument(const nlohmann::json& arguments, size_t index)
		{
			Result<std::string> name = StringArgument(arguments, index, "bus");
			if (name.IsError())
				return Error(name.GetError());
			if (std::optional<uint32_t> bus = AudioMixer::FindBus(*name))
				return *bus;
			std::string names;
			for (uint32_t bus = 0; bus < AudioMixer::GetBusCount(); bus++)
				names += fmt::format("{}{}", bus == 0 ? "" : ", ", AudioMixer::GetBusName(bus));
			return Error("there is no audio bus '{}' (buses: {})", *name, names);
		}

		Result<nlohmann::json> InvokeAudioMixer(std::string_view function, const nlohmann::json& arguments)
		{
			if (function == "GetBuses")
			{
				nlohmann::json buses = nlohmann::json::array();
				for (uint32_t bus = 0; bus < AudioMixer::GetBusCount(); bus++)
					buses.push_back(AudioMixer::GetBusName(bus));
				return buses;
			}
			if (function == "HasBus")
			{
				Result<std::string> name = StringArgument(arguments, 0, "bus");
				if (name.IsError())
					return Error(name.GetError());
				return nlohmann::json(AudioMixer::FindBus(*name).has_value());
			}
			Result<uint32_t> bus = BusArgument(arguments, 0);
			if (bus.IsError())
				return Error(bus.GetError());
			if (function == "GetVolume")
				return nlohmann::json(AudioMixer::GetVolume(*bus));
			if (function == "SetVolume")
			{
				Result<float> decibels = FloatArgument(arguments, 1, "decibels");
				Result<float> fade = FloatArgument(arguments, 2, "fadeSeconds", 0.0f);
				if (decibels.IsError() || fade.IsError())
					return Error(decibels.IsError() ? decibels.GetError() : fade.GetError());
				if (Result<void> set = AudioMixer::SetVolume(*bus, *decibels, *fade); set.IsError())
					return Error(set.GetError());
				return nlohmann::json();
			}
			if (function == "IsMuted")
				return nlohmann::json(AudioMixer::IsMuted(*bus));
			if (function == "IsSoloed")
				return nlohmann::json(AudioMixer::IsSoloed(*bus));
			if (function == "SetMuted" || function == "SetSoloed")
			{
				Result<bool> value = BoolArgument(arguments, 1, function == "SetMuted" ? "muted" : "soloed");
				if (value.IsError())
					return Error(value.GetError());
				if (function == "SetMuted")
					AudioMixer::SetMuted(*bus, *value);
				else
					AudioMixer::SetSoloed(*bus, *value);
				return nlohmann::json();
			}
			if (function == "GetEffectiveGain")
				return nlohmann::json(AudioMixer::GetEffectiveGain(*bus));
			if (function == "GetEffectCount")
				return nlohmann::json(AudioMixer::GetEffectCount(*bus));
			if (function == "GetEffectParameter" || function == "SetEffectParameter")
			{
				const uint32_t count = AudioMixer::GetEffectCount(*bus);
				Result<int64_t> effect = IntegerArgument(arguments, 1, "effect", 0, std::max<int64_t>(0, static_cast<int64_t>(count) - 1));
				if (effect.IsError() || count == 0)
					return Error("bus '{}' has {} effect(s){}", AudioMixer::GetBusName(*bus), count, effect.IsError() ? fmt::format(": {}", effect.GetError()) : std::string());
				Result<std::string> name = StringArgument(arguments, 2, "parameter");
				if (name.IsError())
					return Error(name.GetError());
				const std::optional<AudioEffectParameter> parameter = AudioEffectParameterFromString(*name);
				if (!parameter)
					return Error("unknown effect parameter '{}' (Enabled, Cutoff, Feedback, Wet or Dry)", *name);
				if (function == "GetEffectParameter")
					return nlohmann::json(AudioMixer::GetEffectParameter(*bus, static_cast<uint32_t>(*effect), *parameter));
				Result<float> value = FloatArgument(arguments, 3, "value");
				if (value.IsError())
					return Error(value.GetError());
				if (Result<void> set = AudioMixer::SetEffectParameter(*bus, static_cast<uint32_t>(*effect), *parameter, *value); set.IsError())
					return Error(set.GetError());
				return nlohmann::json();
			}
			return Error("unknown function 'AudioMixer.{}'", function);
		}

		// --- NavMesh ----------------------------------------------------------------------------------------

		Result<glm::vec3> VectorArgument(const nlohmann::json& arguments, size_t index, std::string_view name)
		{
			const nlohmann::json* value = Argument(arguments, index);
			if (!value)
				return Error("{} is required", name);
			if (!value->is_array() || value->size() != 3)
				return Error("{} must be [x, y, z]", name);
			glm::vec3 result(0.0f);
			for (size_t i = 0; i < 3; i++)
			{
				if (!(*value)[i].is_number() || !Math::IsFiniteFloat((*value)[i].get<double>()))
					return Error("{} must be three finite numbers in the float range", name);
				result[static_cast<glm::length_t>(i)] = static_cast<float>((*value)[i].get<double>());
			}
			return result;
		}

		nlohmann::json VectorJson(const glm::vec3& value)
		{
			return nlohmann::json::array({ value.x, value.y, value.z });
		}

		Result<nlohmann::json> InvokeNavMesh(Scene& scene, std::string_view function, const nlohmann::json& arguments)
		{
			NavigationSystem* navigation = NavigationSystem::Get(scene);
			if (!navigation)
				return Error("scene '{}' is not playing", scene.GetName());
			const NavMeshQuery* query = navigation->GetQuery();
			if (function == "HasNavMesh")
				return nlohmann::json(query != nullptr);
			if (function == "FindPath" || function == "Raycast")
			{
				Result<glm::vec3> from = VectorArgument(arguments, 0, "from");
				Result<glm::vec3> to = VectorArgument(arguments, 1, "to");
				if (from.IsError() || to.IsError())
					return Error(from.IsError() ? from.GetError() : to.GetError());
				if (function == "FindPath")
				{
					const std::optional<NavMeshPath> path = query ? query->FindPath(*from, *to) : std::nullopt;
					if (!path)
						return nlohmann::json();
					nlohmann::json points = nlohmann::json::array();
					for (const glm::vec3& point : path->Points)
						points.push_back(VectorJson(point));
					return nlohmann::json{ { "Points", std::move(points) }, { "Complete", path->Complete } };
				}
				const std::optional<NavMeshRaycastHit> hit = query ? query->Raycast(*from, *to) : std::nullopt;
				if (!hit)
					return nlohmann::json();
				return nlohmann::json{ { "Hit", hit->Hit }, { "Position", VectorJson(hit->Position) }, { "Normal", VectorJson(hit->Normal) }, { "Distance", hit->Distance } };
			}
			if (function == "GetAgent" || function == "SetStopped" || function == "SetDestination" || function == "Stop" || function == "Warp")
			{
				Result<std::string> id = StringArgument(arguments, 0, "entity");
				if (id.IsError())
					return Error(id.GetError());
				uint64_t value = 0;
				const auto [end, error] = std::from_chars(id->data(), id->data() + id->size(), value);
				Entity entity = error == std::errc() && end == id->data() + id->size() ? scene.GetEntityByUUID(UUID(value)) : Entity();
				if (!entity)
					return Error("there is no entity {}", *id);
				if (!entity.HasComponent<NavMeshAgentComponent>())
					return Error("'{}' has no NavMeshAgent", entity.GetName());
				NavMeshAgentComponent& agent = entity.GetComponent<NavMeshAgentComponent>();
				if (function == "GetAgent")
					return nlohmann::json{ { "HasPath", agent.HasPath }, { "RemainingDistance", std::isfinite(agent.RemainingDistance) ? agent.RemainingDistance : -1.0f }, { "Velocity", VectorJson(agent.Velocity) },
						{ "Destination", VectorJson(agent.Destination) }, { "IsStopped", agent.IsStopped } };
				if (function == "SetStopped")
				{
					Result<bool> stopped = BoolArgument(arguments, 1, "stopped");
					if (stopped.IsError())
						return Error(stopped.GetError());
					agent.IsStopped = *stopped;
					return nlohmann::json();
				}
				if (function == "Stop")
				{
					if (Result<void> stopped = navigation->Stop(entity); stopped.IsError())
						return Error(stopped.GetError());
					return nlohmann::json();
				}
				Result<glm::vec3> point = VectorArgument(arguments, 1, function == "Warp" ? "position" : "destination");
				if (point.IsError())
					return Error(point.GetError());
				Result<bool> done = function == "Warp" ? navigation->Warp(entity, *point) : navigation->SetDestination(entity, *point);
				if (done.IsError())
					return Error(done.GetError());
				return nlohmann::json(*done);
			}
			if (function == "SamplePosition")
			{
				Result<glm::vec3> position = VectorArgument(arguments, 0, "position");
				Result<float> maxDistance = FloatArgument(arguments, 1, "maxDistance");
				if (position.IsError() || maxDistance.IsError())
					return Error(position.IsError() ? position.GetError() : maxDistance.GetError());
				if (*maxDistance <= 0.0f)
					return Error("maxDistance must be positive (got {})", *maxDistance);
				const std::optional<glm::vec3> point = query ? query->SamplePosition(*position, *maxDistance) : std::nullopt;
				return point ? VectorJson(*point) : nlohmann::json();
			}
			return Error("unknown function 'NavMesh.{}'", function);
		}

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
		if (service == "AudioMixer")
			return InvokeAudioMixer(name, arguments);
		if (service == "NavMesh")
			return InvokeNavMesh(scene, name, arguments);
		return Error("unknown service '{}' (InputActions, AudioMixer, NavMesh)", service);
	}

}
