#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Input/InputActionSystem.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"

// InputActions: named actions of the project's Input settings (Docs/Design/InputActions.md §6), read by
// name ("Map/Action" or "Action"), map enable flags and the player's binding overrides, with interactive
// rebinding. Each running scene evaluates the actions at the start of every frame.

namespace Melaphyre {

	namespace {

		InputActionSet& RequireActions(lua_State* L, std::string_view what)
		{
			Scene& scene = LuaContext::RequireScene(L, what);
			InputActionSystem* system = scene.GetSystem<InputActionSystem>();
			if (!system)
				ScriptRaise(L, "{}: the scene runs no input actions", what);
			return system->GetActions();
		}

		size_t EditDistance(std::string_view a, std::string_view b)
		{
			std::vector<size_t> row(b.size() + 1);
			for (size_t j = 0; j <= b.size(); j++)
				row[j] = j;
			for (size_t i = 1; i <= a.size(); i++)
			{
				size_t diagonal = row[0];
				row[0] = i;
				for (size_t j = 1; j <= b.size(); j++)
				{
					const size_t above = row[j];
					row[j] = std::min({ row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0u : 1u) });
					diagonal = above;
				}
			}
			return row[b.size()];
		}

		// " (did you mean 'Player/Jump'?)" for a close action name, else "".
		std::string SuggestAction(const InputActionSet& actions, std::string_view name)
		{
			std::string best;
			size_t bestDistance = 3;
			for (uint32_t action = 0; action < actions.GetActionCount(); action++)
			{
				const std::string fullName = fmt::format("{}/{}", actions.GetMapName(action), actions.GetDefinition(action).Name);
				for (const std::string& candidate : { fullName, actions.GetDefinition(action).Name })
				{
					const size_t distance = EditDistance(name, candidate);
					if (distance < bestDistance)
					{
						best = fullName;
						bestDistance = distance;
					}
				}
			}
			return best.empty() ? std::string() : fmt::format(" (did you mean '{}'?)", best);
		}

		uint32_t ToAction(lua_State* L, const InputActionSet& actions, std::string_view name, std::string_view what)
		{
			if (std::optional<uint32_t> action = actions.FindAction(name))
				return *action;
			ScriptRaise(L, "{}: there is no input action '{}'{}", what, name, SuggestAction(actions, name));
		}

		uint32_t ToMap(lua_State* L, const InputActionSet& actions, std::string_view name, std::string_view what)
		{
			if (std::optional<uint32_t> map = actions.FindMap(name))
				return *map;
			ScriptRaise(L, "{}: there is no action map '{}'", what, name);
		}

		// Lua slots count from 1.
		uint32_t ToSlot(lua_State* L, const InputActionSet& actions, uint32_t action, int64_t slot, std::string_view what)
		{
			const int64_t count = actions.GetDefinition(action).GetSlotCount();
			if (slot < 1 || slot > count)
				ScriptRaise(L, "{}: {}/{} has {} slot(s), 1 to {} (got {})", what, actions.GetMapName(action), actions.GetDefinition(action).Name, count, count, slot);
			return static_cast<uint32_t>(slot - 1);
		}

		const InputActionValue& ReadAction(lua_State* L, std::string_view name, std::string_view what)
		{
			InputActionSet& actions = RequireActions(L, what);
			return actions.GetValue(ToAction(L, actions, name, what));
		}

		bool IsPressed(std::string_view action, sol::this_state state)
		{
			return ReadAction(state, action, "InputActions.IsPressed").Pressed;
		}

		bool WasPressedThisFrame(std::string_view action, sol::this_state state)
		{
			return ReadAction(state, action, "InputActions.WasPressedThisFrame").PressedThisFrame;
		}

		bool WasReleasedThisFrame(std::string_view action, sol::this_state state)
		{
			return ReadAction(state, action, "InputActions.WasReleasedThisFrame").ReleasedThisFrame;
		}

		double ReadValue(std::string_view action, sol::this_state state)
		{
			return ReadAction(state, action, "InputActions.ReadValue").Value;
		}

		glm::vec2 ReadVector2(std::string_view action, sol::this_state state)
		{
			return ReadAction(state, action, "InputActions.ReadVector2").Vector;
		}

		void EnableMap(std::string_view map, sol::this_state state)
		{
			InputActionSet& actions = RequireActions(state, "InputActions.EnableMap");
			actions.SetMapEnabled(ToMap(state, actions, map, "InputActions.EnableMap"), true);
		}

		void DisableMap(std::string_view map, sol::this_state state)
		{
			InputActionSet& actions = RequireActions(state, "InputActions.DisableMap");
			actions.SetMapEnabled(ToMap(state, actions, map, "InputActions.DisableMap"), false);
		}

		bool IsMapEnabled(std::string_view map, sol::this_state state)
		{
			InputActionSet& actions = RequireActions(state, "InputActions.IsMapEnabled");
			return actions.IsMapEnabled(ToMap(state, actions, map, "InputActions.IsMapEnabled"));
		}

		sol::stack_count GetMaps(sol::this_state state)
		{
			const InputActionSet& actions = RequireActions(state, "InputActions.GetMaps");
			const std::vector<InputActionMapDefinition>& maps = actions.GetSettings().Maps;
			lua_createtable(state, static_cast<int>(maps.size()), 0);
			for (size_t i = 0; i < maps.size(); i++)
			{
				lua_pushlstring(state, maps[i].Name.data(), maps[i].Name.size());
				lua_rawseti(state, -2, static_cast<lua_Integer>(i + 1));
			}
			return sol::stack_count(1);
		}

		sol::stack_count GetActions(sol::optional<std::string_view> map, sol::this_state state)
		{
			constexpr std::string_view what = "InputActions.GetActions";
			const InputActionSet& actions = RequireActions(state, what);
			std::optional<uint32_t> onlyMap;
			if (map)
				onlyMap = ToMap(state, actions, *map, what);
			lua_createtable(state, static_cast<int>(actions.GetActionCount()), 0);
			lua_Integer index = 1;
			for (uint32_t action = 0; action < actions.GetActionCount(); action++)
			{
				if (onlyMap && actions.GetMapName(action) != actions.GetSettings().Maps[*onlyMap].Name)
					continue;
				const std::string name = fmt::format("{}/{}", actions.GetMapName(action), actions.GetDefinition(action).Name);
				lua_pushlstring(state, name.data(), name.size());
				lua_rawseti(state, -2, index++);
			}
			return sol::stack_count(1);
		}

		std::string GetActionType(std::string_view action, sol::this_state state)
		{
			constexpr std::string_view what = "InputActions.GetActionType";
			const InputActionSet& actions = RequireActions(state, what);
			return std::string(InputActionTypeToString(actions.GetDefinition(ToAction(state, actions, action, what)).Type));
		}

		void SetStringField(lua_State* L, const char* key, std::string_view value)
		{
			lua_pushlstring(L, value.data(), value.size());
			lua_setfield(L, -2, key);
		}

		sol::stack_count GetBindings(std::string_view action, sol::this_state state)
		{
			constexpr std::string_view what = "InputActions.GetBindings";
			const InputActionSet& actions = RequireActions(state, what);
			const std::vector<InputBindingSlot> slots = actions.GetBindings(ToAction(state, actions, action, what));
			lua_createtable(state, static_cast<int>(slots.size()), 0);
			for (size_t i = 0; i < slots.size(); i++)
			{
				const InputBindingSlot& slot = slots[i];
				lua_createtable(state, 0, 9);
				lua_pushinteger(state, static_cast<lua_Integer>(slot.Slot + 1));
				lua_setfield(state, -2, "slot");
				lua_pushinteger(state, static_cast<lua_Integer>(slot.Binding + 1));
				lua_setfield(state, -2, "binding");
				SetStringField(state, "composite", InputCompositeTypeToString(slot.Composite));
				SetStringField(state, "part", slot.Part);
				SetStringField(state, "path", slot.Path);
				SetStringField(state, "defaultPath", slot.DefaultPath);
				lua_pushboolean(state, slot.Overridden);
				lua_setfield(state, -2, "overridden");
				SetStringField(state, "displayName", slot.DisplayName);
				SetStringField(state, "modifier", slot.Modifier);
				lua_rawseti(state, -2, static_cast<lua_Integer>(i + 1));
			}
			return sol::stack_count(1);
		}

		void SetBindingOverride(std::string_view action, int64_t slot, std::string_view path, sol::this_state state)
		{
			constexpr std::string_view what = "InputActions.SetBindingOverride";
			InputActionSet& actions = RequireActions(state, what);
			const uint32_t index = ToAction(state, actions, action, what);
			if (Result<void> set = actions.SetBindingOverride(index, ToSlot(state, actions, index, slot, what), path); set.IsError())
				ScriptRaise(state, "{}: {}", what, set.GetError());
		}

		void RemoveBindingOverride(std::string_view action, int64_t slot, sol::this_state state)
		{
			constexpr std::string_view what = "InputActions.RemoveBindingOverride";
			InputActionSet& actions = RequireActions(state, what);
			const uint32_t index = ToAction(state, actions, action, what);
			if (Result<void> removed = actions.RemoveBindingOverride(index, ToSlot(state, actions, index, slot, what)); removed.IsError())
				ScriptRaise(state, "{}: {}", what, removed.GetError());
		}

		void ResetBindingOverrides(sol::optional<std::string_view> action, sol::this_state state)
		{
			constexpr std::string_view what = "InputActions.ResetBindingOverrides";
			InputActionSet& actions = RequireActions(state, what);
			std::optional<uint32_t> target;
			if (action)
				target = ToAction(state, actions, *action, what);
			actions.ResetBindingOverrides(target);
		}

		InputRebindOptions ToRebindOptions(lua_State* L, const sol::stack_object& options, std::string_view what)
		{
			InputRebindOptions result;
			if (options.get_type() == sol::type::lua_nil || options.get_type() == sol::type::none)
				return result;
			if (options.get_type() != sol::type::table)
				ScriptRaise(L, "{}: options must be a table (got {})", what, LuaTypeName(L, options.stack_index()));
			const int index = lua_absindex(L, options.stack_index());
			lua_getfield(L, index, "cancel");
			if (lua_type(L, -1) == LUA_TSTRING)
				result.CancelPath = std::string(LuaStringView(L, -1));
			else if (lua_type(L, -1) == LUA_TBOOLEAN && !lua_toboolean(L, -1))
				result.CancelPath.clear();
			else if (!lua_isnil(L, -1))
				ScriptRaise(L, "{}: options.cancel must be a control path or false (got {})", what, LuaTypeName(L, -1));
			lua_pop(L, 1);
			lua_getfield(L, index, "devices");
			if (lua_type(L, -1) == LUA_TTABLE)
			{
				const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, -1));
				for (lua_Integer i = 1; i <= count; i++)
				{
					lua_rawgeti(L, -1, i);
					const std::string_view device = lua_type(L, -1) == LUA_TSTRING ? LuaStringView(L, -1) : std::string_view();
					bool found = false;
					for (InputDevice candidate : { InputDevice::Keyboard, InputDevice::Mouse, InputDevice::Gamepad })
					{
						if (device == InputDeviceToString(candidate))
						{
							result.Devices.push_back(candidate);
							found = true;
						}
					}
					if (!found)
						ScriptRaise(L, "{}: options.devices[{}] must be \"Keyboard\", \"Mouse\" or \"Gamepad\"", what, i);
					lua_pop(L, 1);
				}
			}
			else if (!lua_isnil(L, -1))
				ScriptRaise(L, "{}: options.devices must be an array of device names (got {})", what, LuaTypeName(L, -1));
			lua_pop(L, 1);
			return result;
		}

		void StartRebind(std::string_view action, int64_t slot, sol::stack_object options, sol::this_state state)
		{
			constexpr std::string_view what = "InputActions.StartRebind";
			InputActionSet& actions = RequireActions(state, what);
			const uint32_t index = ToAction(state, actions, action, what);
			const uint32_t slotIndex = ToSlot(state, actions, index, slot, what);
			if (Result<void> started = actions.StartRebind(index, slotIndex, ToRebindOptions(state, options, what)); started.IsError())
				ScriptRaise(state, "{}: {}", what, started.GetError());
		}

		void CancelRebind(sol::this_state state)
		{
			RequireActions(state, "InputActions.CancelRebind").CancelRebind();
		}

		std::string GetRebindStatus(sol::this_state state)
		{
			return std::string(InputRebindStatusToString(RequireActions(state, "InputActions.rebindStatus").GetRebindStatus()));
		}

		sol::optional<std::string> GetRebindPath(sol::this_state state)
		{
			const InputActionSet& actions = RequireActions(state, "InputActions.rebindPath");
			if (actions.GetRebindStatus() != InputRebindStatus::Completed)
				return sol::nullopt;
			return actions.GetRebindPath();
		}

	}

	void RegisterInputActionBindings(LuaApiBinder& binder)
	{
		binder.GetRegistry().AddType("InputBinding", LuaApiTypeKind::Table, "One rebindable control of an input action (a new table per call).");
		binder.RecordMember("InputBinding", "slot", LuaApiKind::Field, {}, "integer", "The slot (1 = the first): the bindings' parts in order; pass it to SetBindingOverride and StartRebind.", true);
		binder.RecordMember("InputBinding", "binding", LuaApiKind::Field, {}, "integer", "The binding the slot belongs to (1 = the first).", true);
		binder.RecordMember("InputBinding", "composite", LuaApiKind::Field, {}, "\"None\"|\"Axis\"|\"Vector2\"", "The binding's kind: one control, or a composite of buttons.", true);
		binder.RecordMember("InputBinding", "part", LuaApiKind::Field, {}, "string", "The composite part (\"Negative\", \"Positive\", \"Up\", \"Down\", \"Left\", \"Right\"), or \"\".", true);
		binder.RecordMember("InputBinding", "path", LuaApiKind::Field, {}, "string", "The control the slot reads: the player's override when there is one (\"Keyboard/Space\").", true);
		binder.RecordMember("InputBinding", "defaultPath", LuaApiKind::Field, {}, "string", "The control the project's settings give the slot.", true);
		binder.RecordMember("InputBinding", "overridden", LuaApiKind::Field, {}, "boolean", "True when the player rebound the slot.", true);
		binder.RecordMember("InputBinding", "displayName", LuaApiKind::Field, {}, "string", "A label for menus (\"Space\", \"Mouse Left\", \"Gamepad A\").", true);
		binder.RecordMember("InputBinding", "modifier", LuaApiKind::Field, {}, "string", "A button that must be held for the binding to act, or \"\".", true);

		binder.Namespace("InputActions", "Named input actions from the project's Input settings, read by name (\"Map/Action\", or \"Action\" for the first map that has it). Values are the same for the whole frame; actions of disabled maps read nothing.")
			.Function("IsPressed", "(action: string): boolean", "True while the action is held: a button, or an axis or stick moved at least halfway.", &IsPressed)
			.Function("WasPressedThisFrame", "(action: string): boolean", "True in the frame the action became pressed (also for a tap between two frames).", &WasPressedThisFrame)
			.Function("WasReleasedThisFrame", "(action: string): boolean", "True in the frame the action stopped being pressed.", &WasReleasedThisFrame)
			.Function("ReadValue", "(action: string): number", "Button actions: how far the strongest control is pressed (0 to 1); Value actions: the axis; Vector2 actions: the vector's length.", &ReadValue)
			.Function("ReadVector2", "(action: string): Vec2", "Vector2 actions: the vector (+Y up, at most length 1 for composites); other actions: (ReadValue, 0).", &ReadVector2)
			.Function("EnableMap", "(map: string)", "Enables an action map; its actions read input from the next frame.", &EnableMap)
			.Function("DisableMap", "(map: string)", "Disables an action map: its actions read nothing at once (no release events).", &DisableMap)
			.Function("IsMapEnabled", "(map: string): boolean", "True when the action map is enabled (maps start as the project's settings say).", &IsMapEnabled)
			.Function("GetMaps", "(): string[]", "The names of the action maps, in the settings' order.", &GetMaps)
			.Function("GetActions", "(map?: string): string[]", "The actions as \"Map/Action\" names, of one map or of every map.", &GetActions)
			.Function("GetActionType", "(action: string): \"Button\"|\"Value\"|\"Vector2\"", "What the action reports.", &GetActionType)
			.Function("GetBindings", "(action: string): InputBinding[]", "The action's rebindable slots with their current and default controls.", &GetBindings)
			.Function("SetBindingOverride", "(action: string, slot: integer, path: string)", "Rebinds a slot to a control path (\"Keyboard/J\", \"Gamepad/X\"), saved for the player; the project's own path removes the override.", &SetBindingOverride)
			.Function("RemoveBindingOverride", "(action: string, slot: integer)", "Gives a slot its project control back.", &RemoveBindingOverride)
			.Function("ResetBindingOverrides", "(action?: string)", "Removes the player's overrides of one action, or of every action.", &ResetBindingOverrides)
			.Function("StartRebind", "(action: string, slot: integer, options?: { cancel?: string|false, devices?: string[] })",
				"Waits for the next button (or axis or stick, as the slot takes) the player presses and makes it the slot's override. options.cancel: the control that cancels (default \"Keyboard/Escape\"; false = none); options.devices: accepted devices (\"Keyboard\", \"Mouse\", \"Gamepad\"). Poll rebindStatus.",
				&StartRebind)
			.Function("CancelRebind", "()", "Cancels a waiting rebind (rebindStatus becomes \"Cancelled\").", &CancelRebind)
			.Property("rebindStatus", "\"None\"|\"Waiting\"|\"Completed\"|\"Cancelled\"", "The state of the last StartRebind of this scene.", &GetRebindStatus)
			.Property("rebindPath", "string|nil", "The control the last rebind chose (when rebindStatus is \"Completed\").", &GetRebindPath);
	}

}
