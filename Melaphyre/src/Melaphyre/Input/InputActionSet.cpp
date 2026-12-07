#include "mppch.h"
#include "InputActionSet.h"

#include "Melaphyre/Core/InputState.h"
#include "Melaphyre/Core/KeyCodes.h"
#include "Melaphyre/Core/MouseCodes.h"
#include "Melaphyre/Input/InputBindingOverrides.h"

#include <cmath>

namespace Melaphyre {

	namespace {

		// What a slot's control may report in the project's definitions (and in overrides): composite parts
		// and Button/Value actions take one-dimensional controls, Vector2 actions any control.
		bool FitsDefinition(InputActionType type, InputCompositeType composite, const InputControl& control)
		{
			if (composite == InputCompositeType::None && type == InputActionType::Vector2)
				return true;
			return control.GetValueKind() != InputValueKind::Vector2;
		}

		// What an interactive rebind accepts for a slot: buttons for composite parts and Button actions,
		// buttons and axes for Value actions, sticks for Vector2 actions.
		InputValueKind GetRebindKind(InputActionType type, InputCompositeType composite)
		{
			if (composite != InputCompositeType::None)
				return InputValueKind::Button;
			switch (type)
			{
				case InputActionType::Button: return InputValueKind::Button;
				case InputActionType::Value: return InputValueKind::Axis;
				case InputActionType::Vector2: return InputValueKind::Vector2;
			}
			return InputValueKind::Button;
		}

		bool FitsRebind(InputValueKind slot, const InputControl& control)
		{
			const InputValueKind kind = control.GetValueKind();
			if (slot == InputValueKind::Axis)
				return kind == InputValueKind::Button || kind == InputValueKind::Axis;
			return kind == slot;
		}

		// Mouse motion is unbounded (pixels): dead zones cut it without rescaling.
		bool IsBounded(const InputControl& control)
		{
			return control.GetDevice() != InputDevice::Mouse || control.Type == InputControlType::MouseButton;
		}

		float ApplyDeadZone(float value, float deadZone, bool rescale)
		{
			const float magnitude = std::abs(value);
			if (magnitude < deadZone)
				return 0.0f;
			if (!rescale || deadZone <= 0.0f)
				return value;
			const float scaled = (std::min(magnitude, 1.0f) - deadZone) / (1.0f - deadZone);
			return value < 0.0f ? -scaled : scaled;
		}

		glm::vec2 ApplyDeadZone(const glm::vec2& value, float deadZone, bool rescale)
		{
			const float length = glm::length(value);
			if (length < deadZone || length == 0.0f)
				return glm::vec2(0.0f);
			if (!rescale || deadZone <= 0.0f)
				return value;
			return value / length * ((std::min(length, 1.0f) - deadZone) / (1.0f - deadZone));
		}

		// Composite parts act like buttons: 0 to 1.
		float ReadPart(const InputControl& control, const InputState& state)
		{
			return std::clamp(control.Read(state).x, 0.0f, 1.0f);
		}

		InputControl ParseOrNone(std::string_view path)
		{
			Result<InputControl> control = InputControl::Parse(path);
			return control.IsOk() ? *control : InputControl{};
		}

	}

	std::string_view InputRebindStatusToString(InputRebindStatus status)
	{
		switch (status)
		{
			case InputRebindStatus::None: return "None";
			case InputRebindStatus::Waiting: return "Waiting";
			case InputRebindStatus::Completed: return "Completed";
			case InputRebindStatus::Cancelled: return "Cancelled";
		}
		return "None";
	}

	InputActionSet::InputActionSet()
	{
		Configure(InputActionSettings());
	}

	void InputActionSet::Configure(const InputActionSettings& settings)
	{
		m_Settings = settings;
		m_Actions.clear();
		m_ActionLookup.clear();
		m_MapEnabled.assign(m_Settings.Maps.size(), false);
		m_Rebind = RebindState();
		for (uint32_t map = 0; map < m_Settings.Maps.size(); map++)
		{
			const InputActionMapDefinition& definition = m_Settings.Maps[map];
			m_MapEnabled[map] = definition.Enabled;
			for (uint32_t action = 0; action < definition.Actions.size(); action++)
			{
				const uint32_t index = static_cast<uint32_t>(m_Actions.size());
				CompiledAction& compiled = m_Actions.emplace_back();
				compiled.Map = map;
				compiled.Definition = action;
				const std::string& name = definition.Actions[action].Name;
				m_ActionLookup.emplace(fmt::format("{}/{}", definition.Name, name), index);
				// Plain names resolve to the first map that has the action.
				m_ActionLookup.emplace(name, index);
			}
		}
		Compile();
	}

	void InputActionSet::RefreshOverrides()
	{
		if (InputBindingOverrides::GetVersion() != m_OverridesVersion)
			Compile();
	}

	void InputActionSet::Compile()
	{
		// Loading the overrides counts as a change: load first, then remember the version.
		if (!m_Actions.empty())
			InputBindingOverrides::GetAll();
		m_OverridesVersion = InputBindingOverrides::GetVersion();
		m_DefaultAxes.clear();
		for (CompiledAction& compiled : m_Actions)
		{
			const InputActionMapDefinition& map = m_Settings.Maps[compiled.Map];
			const InputActionDefinition& action = map.Actions[compiled.Definition];
			compiled.Bindings.clear();
			uint32_t slot = 0;
			for (uint32_t binding = 0; binding < action.Bindings.size(); binding++)
			{
				compiled.Bindings.push_back(CompileBinding(map.Name, action, binding, slot));
				slot += action.Bindings[binding].GetPartCount();
			}
		}
	}

	InputActionSet::CompiledBinding InputActionSet::CompileBinding(std::string_view map, const InputActionDefinition& action, uint32_t binding, uint32_t firstSlot)
	{
		const InputBindingDefinition& definition = action.Bindings[binding];
		CompiledBinding compiled;
		compiled.Composite = definition.Composite;
		compiled.PartCount = definition.GetPartCount();
		compiled.DeadZone = definition.DeadZone;
		compiled.Scale = definition.Scale;
		for (uint32_t part = 0; part < definition.GetPartCount(); part++)
		{
			compiled.Parts[part] = ParseOrNone(definition.Paths[part]);
			const uint32_t slot = firstSlot + part;
			const std::optional<InputBindingOverride> entry = InputBindingOverrides::FindEntry(InputBindingOverrides::MakeKey(map, action.Name, slot));
			if (!entry)
				continue;
			// Slots are numbered by position: an override made for another project control is stale.
			if (!entry->Default.empty() && entry->Default != compiled.Parts[part].GetPath())
			{
				MP_CORE_WARN("Input: ignoring the override '{}' of {}/{} slot {}: it replaced '{}', and the slot is now '{}'", entry->Path, map, action.Name, slot, entry->Default,
					compiled.Parts[part].GetPath());
				continue;
			}
			const InputControl control = ParseOrNone(entry->Path);
			if (control.IsValid() && FitsDefinition(action.Type, definition.Composite, control))
				compiled.Parts[part] = control;
			else
				MP_CORE_WARN("Input: ignoring the override '{}' of {}/{} slot {}: it does not fit the slot", entry->Path, map, action.Name, slot);
		}
		if (!definition.Modifier.empty())
		{
			compiled.Modifier = ParseOrNone(definition.Modifier);
			compiled.HasModifier = compiled.Modifier.IsValid();
		}
		return compiled;
	}

	void InputActionSet::Update(const InputState* state)
	{
		if (state)
			UpdateRebind(*state);
		for (CompiledAction& compiled : m_Actions)
		{
			if (!state || !m_MapEnabled[compiled.Map])
			{
				compiled.Current = InputActionValue();
				continue;
			}
			const InputActionType type = m_Settings.Maps[compiled.Map].Actions[compiled.Definition].Type;
			bool tapped = false;
			InputActionValue next = EvaluateBindings(compiled.Bindings, type, *state, tapped);
			if (compiled.Suppressed)
			{
				const bool waiting = m_Rebind.Status == InputRebindStatus::Waiting && m_Rebind.Action && &m_Actions[*m_Rebind.Action] == &compiled;
				if (!waiting && !next.Pressed)
					compiled.Suppressed = false;
				next = InputActionValue();
				tapped = false;
			}
			const bool previous = compiled.Current.Pressed;
			// A press and its release between two frames: both events, never pressed.
			const bool tap = tapped && !previous && !next.Pressed;
			next.PressedThisFrame = (!previous && next.Pressed) || tap;
			next.ReleasedThisFrame = (previous && !next.Pressed) || tap;
			compiled.Current = next;
		}
		if (state)
		{
			for (uint32_t axis = 0; axis < GamepadAxisCount; axis++)
				m_PreviousAxes[axis] = InputControl{ InputControlType::GamepadAxis, static_cast<uint16_t>(axis) }.Read(*state).x;
		}
	}

	InputActionValue InputActionSet::EvaluateBindings(const std::vector<CompiledBinding>& bindings, InputActionType type, const InputState& state, bool& tapped)
	{
		bool pressedEvent = false;
		bool releasedEvent = false;
		glm::vec2 best(0.0f);
		float bestMagnitude = 0.0f;
		for (const CompiledBinding& binding : bindings)
		{
			if (binding.HasModifier && binding.Modifier.Read(state).x < PressPoint)
				continue;
			glm::vec2 value(0.0f);
			switch (binding.Composite)
			{
				case InputCompositeType::None:
				{
					const InputControl& control = binding.Parts[0];
					const glm::vec2 raw = control.Read(state);
					if (control.GetValueKind() == InputValueKind::Vector2)
						value = ApplyDeadZone(raw, binding.DeadZone, IsBounded(control));
					else
						value = glm::vec2(ApplyDeadZone(raw.x, binding.DeadZone, IsBounded(control)), 0.0f);
					break;
				}
				case InputCompositeType::Axis:
				{
					const float axis = ReadPart(binding.Parts[1], state) - ReadPart(binding.Parts[0], state);
					value = glm::vec2(ApplyDeadZone(axis, binding.DeadZone, true), 0.0f);
					break;
				}
				case InputCompositeType::Vector2:
				{
					glm::vec2 vector(ReadPart(binding.Parts[3], state) - ReadPart(binding.Parts[2], state), ReadPart(binding.Parts[0], state) - ReadPart(binding.Parts[1], state));
					const float length = glm::length(vector);
					if (length > 1.0f)
						vector /= length;
					value = ApplyDeadZone(vector, binding.DeadZone, true);
					break;
				}
			}
			value *= binding.Scale;
			const float magnitude = glm::length(value);
			if (magnitude > bestMagnitude)
			{
				best = value;
				bestMagnitude = magnitude;
			}
			for (uint32_t part = 0; part < binding.PartCount; part++)
			{
				pressedEvent = pressedEvent || binding.Parts[part].WasPressedThisFrame(state);
				releasedEvent = releasedEvent || binding.Parts[part].WasReleasedThisFrame(state);
			}
		}
		tapped = pressedEvent && releasedEvent;

		InputActionValue result;
		switch (type)
		{
			case InputActionType::Button:
				result.Value = bestMagnitude;
				result.Vector = glm::vec2(bestMagnitude, 0.0f);
				break;
			case InputActionType::Value:
				result.Value = best.x;
				result.Vector = glm::vec2(best.x, 0.0f);
				break;
			case InputActionType::Vector2:
				result.Value = bestMagnitude;
				result.Vector = best;
				break;
		}
		result.Pressed = bestMagnitude >= PressPoint;
		return result;
	}

	InputActionValue InputActionSet::Evaluate(std::string_view map, const InputActionDefinition& action, const InputState& state)
	{
		std::vector<CompiledBinding> bindings;
		bindings.reserve(action.Bindings.size());
		uint32_t slot = 0;
		for (uint32_t binding = 0; binding < action.Bindings.size(); binding++)
		{
			bindings.push_back(CompileBinding(map, action, binding, slot));
			slot += action.Bindings[binding].GetPartCount();
		}
		bool tapped = false;
		InputActionValue value = EvaluateBindings(bindings, action.Type, state, tapped);
		value.PressedThisFrame = false;
		value.ReleasedThisFrame = false;
		return value;
	}

	std::optional<float> InputActionSet::ReadDefaultAxis(std::string_view name, const InputState& state)
	{
		RefreshOverrides();
		auto it = m_DefaultAxes.find(name);
		if (it == m_DefaultAxes.end())
		{
			// Only default Value actions are kept (a handful): other names are not cached, so scripts asking
			// for many names cannot grow the map.
			const InputActionMapDefinition* map = nullptr;
			const InputActionDefinition* action = InputActionSettings::GetDefault().FindAction(name, &map);
			if (!action || action->Type != InputActionType::Value)
				return std::nullopt;
			std::vector<CompiledBinding> bindings;
			uint32_t slot = 0;
			for (uint32_t binding = 0; binding < action->Bindings.size(); binding++)
			{
				bindings.push_back(CompileBinding(map->Name, *action, binding, slot));
				slot += action->Bindings[binding].GetPartCount();
			}
			it = m_DefaultAxes.emplace(std::string(name), std::move(bindings)).first;
		}
		bool tapped = false;
		return EvaluateBindings(it->second, InputActionType::Value, state, tapped).Value;
	}

	std::optional<uint32_t> InputActionSet::FindAction(std::string_view name) const
	{
		auto it = m_ActionLookup.find(name);
		if (it == m_ActionLookup.end())
			return std::nullopt;
		return it->second;
	}

	const InputActionDefinition& InputActionSet::GetDefinition(uint32_t action) const
	{
		MP_CORE_ASSERT(action < m_Actions.size(), "InputActionSet: action index {} out of range", action);
		const CompiledAction& compiled = m_Actions[action];
		return m_Settings.Maps[compiled.Map].Actions[compiled.Definition];
	}

	const std::string& InputActionSet::GetMapName(uint32_t action) const
	{
		MP_CORE_ASSERT(action < m_Actions.size(), "InputActionSet: action index {} out of range", action);
		return m_Settings.Maps[m_Actions[action].Map].Name;
	}

	const InputActionValue& InputActionSet::GetValue(uint32_t action) const
	{
		MP_CORE_ASSERT(action < m_Actions.size(), "InputActionSet: action index {} out of range", action);
		return m_Actions[action].Current;
	}

	std::optional<uint32_t> InputActionSet::FindMap(std::string_view name) const
	{
		for (uint32_t map = 0; map < m_Settings.Maps.size(); map++)
		{
			if (m_Settings.Maps[map].Name == name)
				return map;
		}
		return std::nullopt;
	}

	bool InputActionSet::IsMapEnabled(uint32_t map) const
	{
		return map < m_MapEnabled.size() && m_MapEnabled[map];
	}

	void InputActionSet::SetMapEnabled(uint32_t map, bool enabled)
	{
		if (map >= m_MapEnabled.size() || m_MapEnabled[map] == enabled)
			return;
		m_MapEnabled[map] = enabled;
		if (enabled)
			return;
		for (CompiledAction& compiled : m_Actions)
		{
			if (compiled.Map == map)
				compiled.Current = InputActionValue();
		}
	}

	std::string InputActionSet::GetOverrideKey(uint32_t action, uint32_t slot) const
	{
		return InputBindingOverrides::MakeKey(GetMapName(action), GetDefinition(action).Name, slot);
	}

	std::optional<std::pair<uint32_t, uint32_t>> InputActionSet::ResolveSlot(uint32_t action, uint32_t slot) const
	{
		const InputActionDefinition& definition = GetDefinition(action);
		uint32_t first = 0;
		for (uint32_t binding = 0; binding < definition.Bindings.size(); binding++)
		{
			const uint32_t parts = definition.Bindings[binding].GetPartCount();
			if (slot < first + parts)
				return std::make_pair(binding, slot - first);
			first += parts;
		}
		return std::nullopt;
	}

	std::vector<InputBindingSlot> InputActionSet::GetBindings(uint32_t action) const
	{
		const InputActionDefinition& definition = GetDefinition(action);
		const CompiledAction& compiled = m_Actions[action];
		std::vector<InputBindingSlot> slots;
		slots.reserve(definition.GetSlotCount());
		for (uint32_t binding = 0; binding < definition.Bindings.size(); binding++)
		{
			const InputBindingDefinition& bindingDefinition = definition.Bindings[binding];
			for (uint32_t part = 0; part < bindingDefinition.GetPartCount(); part++)
			{
				InputBindingSlot& slot = slots.emplace_back();
				slot.Slot = static_cast<uint32_t>(slots.size() - 1);
				slot.Binding = binding;
				slot.Composite = bindingDefinition.Composite;
				slot.Part = std::string(InputBindingDefinition::GetPartName(bindingDefinition.Composite, part));
				const InputControl& control = compiled.Bindings[binding].Parts[part];
				slot.Path = control.GetPath();
				slot.DefaultPath = ParseOrNone(bindingDefinition.Paths[part]).GetPath();
				slot.Overridden = slot.Path != slot.DefaultPath;
				slot.DisplayName = control.GetDisplayName();
				slot.Modifier = bindingDefinition.Modifier;
			}
		}
		return slots;
	}

	Result<void> InputActionSet::SetBindingOverride(uint32_t action, uint32_t slot, std::string_view path)
	{
		const InputActionDefinition& definition = GetDefinition(action);
		const std::optional<std::pair<uint32_t, uint32_t>> resolved = ResolveSlot(action, slot);
		if (!resolved)
			return Error("{}/{} has {} binding slot(s); there is no slot {}", GetMapName(action), definition.Name, definition.GetSlotCount(), slot);
		Result<InputControl> control = InputControl::Parse(path);
		if (control.IsError())
			return Error(control.GetError());
		const InputBindingDefinition& binding = definition.Bindings[resolved->first];
		if (!FitsDefinition(definition.Type, binding.Composite, *control))
			return Error("'{}' is a 2D control and slot {} of {}/{} takes buttons or axes", control->GetPath(), slot, GetMapName(action), definition.Name);
		const std::string key = GetOverrideKey(action, slot);
		if (control->GetPath() == ParseOrNone(binding.Paths[resolved->second]).GetPath())
			InputBindingOverrides::RemoveKey(key);
		else if (Result<void> set = InputBindingOverrides::Set(key, control->GetPath(), ParseOrNone(binding.Paths[resolved->second]).GetPath()); set.IsError())
			return set;
		RefreshOverrides();
		return {};
	}

	Result<void> InputActionSet::RemoveBindingOverride(uint32_t action, uint32_t slot)
	{
		if (!ResolveSlot(action, slot))
			return Error("{}/{} has {} binding slot(s); there is no slot {}", GetMapName(action), GetDefinition(action).Name, GetDefinition(action).GetSlotCount(), slot);
		InputBindingOverrides::RemoveKey(GetOverrideKey(action, slot));
		RefreshOverrides();
		return {};
	}

	void InputActionSet::ResetBindingOverrides(std::optional<uint32_t> action)
	{
		if (action)
			InputBindingOverrides::Remove(fmt::format("{}/{}/", GetMapName(*action), GetDefinition(*action).Name));
		else
		{
			// Only this game's actions: keys of actions the settings do not define stay untouched.
			for (const InputActionMapDefinition& map : m_Settings.Maps)
			{
				for (const InputActionDefinition& definition : map.Actions)
					InputBindingOverrides::Remove(fmt::format("{}/{}/", map.Name, definition.Name));
			}
		}
		RefreshOverrides();
	}

	Result<void> InputActionSet::StartRebind(uint32_t action, uint32_t slot, const InputRebindOptions& options)
	{
		if (!ResolveSlot(action, slot))
			return Error("{}/{} has {} binding slot(s); there is no slot {}", GetMapName(action), GetDefinition(action).Name, GetDefinition(action).GetSlotCount(), slot);
		InputControl cancel;
		if (!options.CancelPath.empty())
		{
			Result<InputControl> parsed = InputControl::Parse(options.CancelPath);
			if (parsed.IsError())
				return Error("the cancel control: {}", parsed.GetError());
			if (parsed->GetValueKind() != InputValueKind::Button)
				return Error("the cancel control '{}' is not a button", options.CancelPath);
			cancel = *parsed;
		}
		CancelRebind();
		m_Rebind.Status = InputRebindStatus::Waiting;
		m_Rebind.Action = action;
		m_Rebind.Slot = slot;
		m_Rebind.Options = options;
		m_Rebind.Cancel = cancel;
		m_Rebind.HasCancel = cancel.IsValid();
		m_Rebind.Path.clear();
		m_Actions[action].Suppressed = true;
		m_Actions[action].Current = InputActionValue();
		return {};
	}

	void InputActionSet::CancelRebind()
	{
		if (m_Rebind.Status == InputRebindStatus::Waiting)
			m_Rebind.Status = InputRebindStatus::Cancelled;
	}

	bool InputActionSet::AcceptsDevice(InputDevice device) const
	{
		const std::vector<InputDevice>& devices = m_Rebind.Options.Devices;
		return devices.empty() || std::find(devices.begin(), devices.end(), device) != devices.end();
	}

	void InputActionSet::UpdateRebind(const InputState& state)
	{
		if (m_Rebind.Status != InputRebindStatus::Waiting || !m_Rebind.Action)
			return;
		if (m_Rebind.HasCancel && m_Rebind.Cancel.WasPressedThisFrame(state))
		{
			m_Rebind.Status = InputRebindStatus::Cancelled;
			return;
		}
		const uint32_t action = *m_Rebind.Action;
		const InputActionDefinition& definition = GetDefinition(action);
		const std::optional<std::pair<uint32_t, uint32_t>> slot = ResolveSlot(action, m_Rebind.Slot);
		if (!slot)
		{
			m_Rebind.Status = InputRebindStatus::Cancelled;
			return;
		}
		const InputValueKind kind = GetRebindKind(definition.Type, definition.Bindings[slot->first].Composite);
		const std::optional<InputControl> candidate = FindRebindCandidate(state, kind);
		if (!candidate)
			return;
		if (Result<void> set = SetBindingOverride(action, m_Rebind.Slot, candidate->GetPath()); set.IsError())
		{
			MP_CORE_WARN("Input: the rebind of {}/{} failed: {}", GetMapName(action), definition.Name, set.GetError());
			m_Rebind.Status = InputRebindStatus::Cancelled;
			return;
		}
		m_Rebind.Status = InputRebindStatus::Completed;
		m_Rebind.Path = candidate->GetPath();
	}

	std::optional<InputControl> InputActionSet::FindRebindCandidate(const InputState& state, InputValueKind kind) const
	{
		auto accept = [&](const InputControl& control) {
			return AcceptsDevice(control.GetDevice()) && !(m_Rebind.HasCancel && control == m_Rebind.Cancel) && FitsRebind(kind, control);
		};
		// A fixed order (keys, mouse buttons, gamepad buttons, axes) keeps simultaneous inputs deterministic.
		for (KeyCode key : AllKeyCodes)
		{
			const InputControl control{ InputControlType::Key, static_cast<uint16_t>(key) };
			if (state.IsKeyPressedThisFrame(key) && accept(control))
				return control;
		}
		for (uint16_t button = 0; button <= MaxMouseCode; button++)
		{
			const InputControl control{ InputControlType::MouseButton, button };
			if (control.WasPressedThisFrame(state) && accept(control))
				return control;
		}
		for (uint16_t button = 0; button < GamepadButtonCount; button++)
		{
			const InputControl control{ InputControlType::GamepadButton, button };
			if (control.WasPressedThisFrame(state) && accept(control))
				return control;
		}
		for (uint16_t axis = 0; axis < GamepadAxisCount; axis++)
		{
			const InputControl axisControl{ InputControlType::GamepadAxis, axis };
			const float now = axisControl.Read(state).x;
			if (std::abs(m_PreviousAxes[axis]) >= PressPoint || std::abs(now) < PressPoint)
				continue;
			const bool trigger = axisControl.GetValueKind() == InputValueKind::Button;
			// Stick axes become the whole stick for Vector2 slots.
			const InputControl control = !trigger && kind == InputValueKind::Vector2 ? InputControl{ InputControlType::GamepadStick, static_cast<uint16_t>(axis < 2 ? 0 : 1) } : axisControl;
			if (accept(control))
				return control;
		}
		return std::nullopt;
	}

}
