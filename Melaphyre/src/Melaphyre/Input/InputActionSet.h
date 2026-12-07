#pragma once

#include "Melaphyre/Core/GamepadCodes.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Input/InputActionSettings.h"
#include "Melaphyre/Input/InputControl.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class InputState;

	// What an action reads in the current frame.
	struct InputActionValue
	{
		// Button: the strongest binding's actuation (0 to 1); Value: the axis; Vector2: the vector's length.
		float Value = 0.0f;
		// Vector2: the vector; Value and Button: (Value, 0).
		glm::vec2 Vector = glm::vec2(0.0f);
		bool Pressed = false;           // the actuation is at least the press point
		bool PressedThisFrame = false;  // became pressed since the previous frame (or was tapped)
		bool ReleasedThisFrame = false; // stopped being pressed since the previous frame (or was tapped)
	};

	// One rebindable control of an action, as menus show it.
	struct InputBindingSlot
	{
		uint32_t Slot = 0;    // index among the action's slots (bindings' parts in order)
		uint32_t Binding = 0; // index of the binding
		InputCompositeType Composite = InputCompositeType::None;
		std::string Part;        // "" for single controls, else "Up", "Negative", ...
		std::string Path;        // the effective path (the override when there is one)
		std::string DefaultPath; // the project's path
		bool Overridden = false;
		std::string DisplayName; // the effective control's label ("W", "Gamepad A")
		std::string Modifier;    // the binding's modifier path ("" = none)
	};

	enum class InputRebindStatus : uint8_t
	{
		None = 0,  // no rebind was started
		Waiting,   // waiting for the next input
		Completed, // the slot was rebound (and saved)
		Cancelled  // the cancel control was pressed, or CancelRebind() was called
	};

	std::string_view InputRebindStatusToString(InputRebindStatus status);

	struct InputRebindOptions
	{
		// Pressing it cancels the rebind ("" = only CancelRebind() cancels); it cannot become the binding.
		std::string CancelPath = "Keyboard/Escape";
		// Devices whose controls are accepted; empty = every device.
		std::vector<InputDevice> Devices;
	};

	// The running form of a game's input actions (Docs/Design/InputActions.md §3): bindings compiled with the
	// player's overrides (InputBindingOverrides), map enable flags, the per-frame values of every action and
	// interactive rebinding. Update() once per frame after the input state latched it; every query then
	// answers for that frame. Deterministic: values depend only on the input state and the call order.
	class InputActionSet
	{
	public:
		static constexpr float PressPoint = 0.5f;

		InputActionSet();

		// Compiles the actions (map enable flags reset to the settings' defaults, values to zero). Overrides
		// whose path is invalid for their slot are ignored.
		void Configure(const InputActionSettings& settings);
		// Applies the overrides again when InputBindingOverrides changed since the last call.
		void RefreshOverrides();

		// Reads the frame: runs a waiting rebind, then evaluates every action of the enabled maps. Without an
		// input state every action reads zero.
		void Update(const InputState* state);

		// "Map/Action" or "Action" (the first map that has it); std::nullopt when unknown.
		std::optional<uint32_t> FindAction(std::string_view name) const;
		uint32_t GetActionCount() const { return static_cast<uint32_t>(m_Actions.size()); }
		const InputActionDefinition& GetDefinition(uint32_t action) const;
		const std::string& GetMapName(uint32_t action) const;
		const InputActionValue& GetValue(uint32_t action) const;

		const InputActionSettings& GetSettings() const { return m_Settings; }
		std::optional<uint32_t> FindMap(std::string_view name) const;
		bool IsMapEnabled(uint32_t map) const;
		// Disabling a map zeroes its actions at once (no release events); enabling one reads its actions
		// from the next Update().
		void SetMapEnabled(uint32_t map, bool enabled);

		std::vector<InputBindingSlot> GetBindings(uint32_t action) const;
		// Overrides a slot's control (saved for the player); a path equal to the project's removes the
		// override. Errors name the action, the slot and the path.
		Result<void> SetBindingOverride(uint32_t action, uint32_t slot, std::string_view path);
		Result<void> RemoveBindingOverride(uint32_t action, uint32_t slot);
		// Removes every override of the action, or of every action.
		void ResetBindingOverrides(std::optional<uint32_t> action);

		// Waits for the next control the slot accepts (buttons for composite parts and Button actions, also
		// axes for Value actions, sticks for Vector2 actions; mouse motion never) and makes it the slot's
		// override. One rebind at a time: starting another cancels the first. The action reads nothing while
		// it waits, and after it until its controls are released.
		Result<void> StartRebind(uint32_t action, uint32_t slot, const InputRebindOptions& options);
		void CancelRebind();
		InputRebindStatus GetRebindStatus() const { return m_Rebind.Status; }
		// The action and slot of the last rebind, and the path it chose (Completed).
		std::optional<uint32_t> GetRebindAction() const { return m_Rebind.Action; }
		uint32_t GetRebindSlot() const { return m_Rebind.Slot; }
		const std::string& GetRebindPath() const { return m_Rebind.Path; }

		// The value of an action of map `map` evaluated now from `state`, without per-frame bookkeeping
		// (Input.GetAxis without a running scene). Overrides apply; map enable flags do not.
		static InputActionValue Evaluate(std::string_view map, const InputActionDefinition& action, const InputState& state);
		// Input.GetAxis for an axis the settings do not define as a Value action: the default action of that
		// name ("Horizontal", "Vertical"), compiled once (again after override changes) and read from `state`;
		// std::nullopt when the defaults have no such Value action either.
		std::optional<float> ReadDefaultAxis(std::string_view name, const InputState& state);
	private:
		struct CompiledBinding
		{
			InputCompositeType Composite = InputCompositeType::None;
			uint32_t PartCount = 1;
			std::array<InputControl, InputBindingDefinition::MaxParts> Parts{};
			InputControl Modifier;
			bool HasModifier = false;
			float DeadZone = 0.0f;
			float Scale = 1.0f;
		};

		struct CompiledAction
		{
			uint32_t Map = 0;
			uint32_t Definition = 0; // index in the map's actions
			std::vector<CompiledBinding> Bindings;
			InputActionValue Current;
			bool Suppressed = false; // rebinding: reads nothing until its controls are released
		};

		struct RebindState
		{
			InputRebindStatus Status = InputRebindStatus::None;
			std::optional<uint32_t> Action;
			uint32_t Slot = 0;
			InputRebindOptions Options;
			InputControl Cancel;
			bool HasCancel = false;
			std::string Path;
		};

		void Compile();
		std::string GetOverrideKey(uint32_t action, uint32_t slot) const;
		// The binding and part of a slot; std::nullopt when the slot does not exist.
		std::optional<std::pair<uint32_t, uint32_t>> ResolveSlot(uint32_t action, uint32_t slot) const;
		void UpdateRebind(const InputState& state);
		std::optional<InputControl> FindRebindCandidate(const InputState& state, InputValueKind kind) const;
		bool AcceptsDevice(InputDevice device) const;
		static InputActionValue EvaluateBindings(const std::vector<CompiledBinding>& bindings, InputActionType type, const InputState& state, bool& tapped);
		// The binding with the overrides of its slots (`firstSlot` = the slot of its first part); overrides
		// that do not fit the slot are ignored with a warning.
		static CompiledBinding CompileBinding(std::string_view map, const InputActionDefinition& action, uint32_t binding, uint32_t firstSlot);
	private:
		InputActionSettings m_Settings;
		std::vector<CompiledAction> m_Actions;
		std::vector<bool> m_MapEnabled;
		// "Map/Action" and "Action" (first map wins); transparent, so lookups by string_view never allocate.
		std::map<std::string, uint32_t, std::less<>> m_ActionLookup;
		uint64_t m_OverridesVersion = 0;
		// ReadDefaultAxis's compiled default Value actions, by name.
		std::map<std::string, std::vector<CompiledBinding>, std::less<>> m_DefaultAxes;
		RebindState m_Rebind;
		// Rebinding needs crossings: the axis deflections of the previous frame.
		std::array<float, GamepadAxisCount> m_PreviousAxes{};
	};

}
