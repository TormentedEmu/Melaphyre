#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Core/Input.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"

// Input: keyboard, mouse and gamepads of the application (Core/InputState). Every query answers for
// the current frame, so frame logic is deterministic; tests and agents drive it by injection. Without
// an active input state (headless tools) every query reports "nothing pressed".

namespace Melaphyre {

	namespace {

		const InputState* GetState()
		{
			return Input::GetActiveState();
		}

		KeyCode ToKey(lua_State* L, const sol::stack_object& key, std::string_view what)
		{
			if (key.get_type() == sol::type::number && lua_isinteger(L, key.stack_index()))
			{
				const lua_Integer code = lua_tointeger(L, key.stack_index());
				if (code >= 0 && code <= MaxKeyCode && KeyCodeToString(static_cast<KeyCode>(code)) != "Unknown")
					return static_cast<KeyCode>(code);
				ScriptRaise(L, "{}: {} is not a key code (use Key.A, Key.Space, ...)", what, code);
			}
			if (key.get_type() == sol::type::string)
			{
				if (std::optional<KeyCode> code = KeyCodeFromString(LuaStringView(L, key.stack_index())))
					return *code;
				ScriptRaise(L, "{}: unknown key '{}'", what, LuaStringView(L, key.stack_index()));
			}
			ScriptRaise(L, "{} expects a Key value or a key name (got {})", what, LuaTypeName(L, key.stack_index()));
		}

		MouseCode ToMouseButton(lua_State* L, const sol::stack_object& button, std::string_view what)
		{
			if (button.get_type() == sol::type::number && lua_isinteger(L, button.stack_index()))
			{
				const lua_Integer code = lua_tointeger(L, button.stack_index());
				if (code >= 0 && code <= MaxMouseCode)
					return static_cast<MouseCode>(code);
				ScriptRaise(L, "{}: {} is not a mouse button (0 to {})", what, code, static_cast<int>(MaxMouseCode));
			}
			if (button.get_type() == sol::type::string)
			{
				if (std::optional<MouseCode> code = MouseCodeFromString(LuaStringView(L, button.stack_index())))
					return *code;
				ScriptRaise(L, "{}: unknown mouse button '{}'", what, LuaStringView(L, button.stack_index()));
			}
			ScriptRaise(L, "{} expects a MouseButton value or name (got {})", what, LuaTypeName(L, button.stack_index()));
		}

		uint32_t ToGamepad(lua_State* L, int64_t index, std::string_view what)
		{
			if (index < 0 || index >= static_cast<int64_t>(MaxGamepads))
				ScriptRaise(L, "{}: gamepad index must be between 0 and {} (got {})", what, MaxGamepads - 1, index);
			return static_cast<uint32_t>(index);
		}

		GamepadButton ToGamepadButton(lua_State* L, const sol::stack_object& button, std::string_view what)
		{
			if (button.get_type() == sol::type::number && lua_isinteger(L, button.stack_index()))
			{
				const lua_Integer code = lua_tointeger(L, button.stack_index());
				if (code >= 0 && code < static_cast<lua_Integer>(GamepadButtonCount))
					return static_cast<GamepadButton>(code);
				ScriptRaise(L, "{}: {} is not a gamepad button", what, code);
			}
			if (button.get_type() == sol::type::string)
			{
				if (std::optional<GamepadButton> code = GamepadButtonFromString(LuaStringView(L, button.stack_index())))
					return *code;
				ScriptRaise(L, "{}: unknown gamepad button '{}'", what, LuaStringView(L, button.stack_index()));
			}
			ScriptRaise(L, "{} expects a GamepadButton value or name (got {})", what, LuaTypeName(L, button.stack_index()));
		}

		GamepadAxis ToGamepadAxis(lua_State* L, const sol::stack_object& axis, std::string_view what)
		{
			if (axis.get_type() == sol::type::number && lua_isinteger(L, axis.stack_index()))
			{
				const lua_Integer code = lua_tointeger(L, axis.stack_index());
				if (code >= 0 && code < static_cast<lua_Integer>(GamepadAxisCount))
					return static_cast<GamepadAxis>(code);
				ScriptRaise(L, "{}: {} is not a gamepad axis", what, code);
			}
			if (axis.get_type() == sol::type::string)
			{
				if (std::optional<GamepadAxis> code = GamepadAxisFromString(LuaStringView(L, axis.stack_index())))
					return *code;
				ScriptRaise(L, "{}: unknown gamepad axis '{}'", what, LuaStringView(L, axis.stack_index()));
			}
			ScriptRaise(L, "{} expects a GamepadAxis value or name (got {})", what, LuaTypeName(L, axis.stack_index()));
		}

		bool GetKey(sol::this_state state, sol::stack_object key)
		{
			const KeyCode code = ToKey(state, key, "Input.GetKey");
			return GetState() && GetState()->IsKeyDown(code);
		}

		bool GetKeyDown(sol::this_state state, sol::stack_object key)
		{
			const KeyCode code = ToKey(state, key, "Input.GetKeyDown");
			return GetState() && GetState()->IsKeyPressedThisFrame(code);
		}

		bool GetKeyUp(sol::this_state state, sol::stack_object key)
		{
			const KeyCode code = ToKey(state, key, "Input.GetKeyUp");
			return GetState() && GetState()->IsKeyReleasedThisFrame(code);
		}

		bool GetMouseButton(sol::this_state state, sol::stack_object button)
		{
			const MouseCode code = ToMouseButton(state, button, "Input.GetMouseButton");
			return GetState() && GetState()->IsMouseButtonDown(code);
		}

		bool GetMouseButtonDown(sol::this_state state, sol::stack_object button)
		{
			const MouseCode code = ToMouseButton(state, button, "Input.GetMouseButtonDown");
			return GetState() && GetState()->IsMouseButtonPressedThisFrame(code);
		}

		bool GetMouseButtonUp(sol::this_state state, sol::stack_object button)
		{
			const MouseCode code = ToMouseButton(state, button, "Input.GetMouseButtonUp");
			return GetState() && GetState()->IsMouseButtonReleasedThisFrame(code);
		}

		glm::vec2 MousePosition()
		{
			return GetState() ? GetState()->GetMousePosition() : glm::vec2(0.0f);
		}

		glm::vec2 MouseDelta()
		{
			return GetState() ? GetState()->GetMouseDelta() : glm::vec2(0.0f);
		}

		glm::vec2 MouseScrollDelta()
		{
			return GetState() ? GetState()->GetMouseScroll() : glm::vec2(0.0f);
		}

		bool IsGamepadConnected(sol::this_state state, int64_t index)
		{
			const uint32_t gamepad = ToGamepad(state, index, "Input.IsGamepadConnected");
			return GetState() && GetState()->IsGamepadConnected(gamepad);
		}

		bool GetGamepadButton(sol::this_state state, int64_t index, sol::stack_object button)
		{
			const uint32_t gamepad = ToGamepad(state, index, "Input.GetGamepadButton");
			const GamepadButton code = ToGamepadButton(state, button, "Input.GetGamepadButton");
			return GetState() && GetState()->IsGamepadButtonDown(gamepad, code);
		}

		bool GetGamepadButtonDown(sol::this_state state, int64_t index, sol::stack_object button)
		{
			const uint32_t gamepad = ToGamepad(state, index, "Input.GetGamepadButtonDown");
			const GamepadButton code = ToGamepadButton(state, button, "Input.GetGamepadButtonDown");
			return GetState() && GetState()->IsGamepadButtonPressedThisFrame(gamepad, code);
		}

		bool GetGamepadButtonUp(sol::this_state state, int64_t index, sol::stack_object button)
		{
			const uint32_t gamepad = ToGamepad(state, index, "Input.GetGamepadButtonUp");
			const GamepadButton code = ToGamepadButton(state, button, "Input.GetGamepadButtonUp");
			return GetState() && GetState()->IsGamepadButtonReleasedThisFrame(gamepad, code);
		}

		double GetGamepadAxis(sol::this_state state, int64_t index, sol::stack_object axis)
		{
			const uint32_t gamepad = ToGamepad(state, index, "Input.GetGamepadAxis");
			const GamepadAxis code = ToGamepadAxis(state, axis, "Input.GetGamepadAxis");
			return GetState() ? GetState()->GetGamepadAxis(gamepad, code) : 0.0;
		}

		// Unity's default "Horizontal"/"Vertical" axes: keys plus the first gamepad's left stick.
		double GetAxis(sol::this_state state, std::string_view name)
		{
			const bool horizontal = name == "Horizontal";
			if (!horizontal && name != "Vertical")
				ScriptRaise(state, "Input.GetAxis: unknown axis '{}' (use \"Horizontal\" or \"Vertical\")", name);
			const InputState* input = GetState();
			if (!input)
				return 0.0;
			const KeyCode positive[] = { horizontal ? KeyCode::D : KeyCode::W, horizontal ? KeyCode::Right : KeyCode::Up };
			const KeyCode negative[] = { horizontal ? KeyCode::A : KeyCode::S, horizontal ? KeyCode::Left : KeyCode::Down };
			double value = 0.0;
			if (input->IsKeyDown(positive[0]) || input->IsKeyDown(positive[1]))
				value += 1.0;
			if (input->IsKeyDown(negative[0]) || input->IsKeyDown(negative[1]))
				value -= 1.0;
			if (input->IsGamepadConnected(0))
			{
				// Stick +Y points down (GLFW); "Vertical" is positive up.
				const double stick = horizontal ? input->GetGamepadAxis(0, GamepadAxis::LeftX) : -input->GetGamepadAxis(0, GamepadAxis::LeftY);
				value += stick;
			}
			return std::clamp(value, -1.0, 1.0);
		}

		template<typename Code, size_t N>
		void BindEnum(LuaApiBinder& binder, std::string_view name, std::string_view description, const Code (&codes)[N], std::string_view (*toString)(Code))
		{
			std::vector<std::pair<std::string_view, int64_t>> values;
			values.reserve(N);
			for (Code code : codes)
				values.emplace_back(toString(code), static_cast<int64_t>(code));
			binder.Enum(name, description, values);
		}

	}

	void RegisterInputBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Input", "Keyboard, mouse and gamepad state of the current frame. Keys and buttons accept enum values (Key.Space) or names (\"Space\").")
			.Function("GetKey", "(key: integer|string): boolean", "True while the key is held down.", &GetKey)
			.Function("GetKeyDown", "(key: integer|string): boolean", "True in the frame the key was pressed.", &GetKeyDown)
			.Function("GetKeyUp", "(key: integer|string): boolean", "True in the frame the key was released.", &GetKeyUp)
			.Function("GetMouseButton", "(button: integer|string): boolean", "True while the mouse button is held down (MouseButton.Left, ...).", &GetMouseButton)
			.Function("GetMouseButtonDown", "(button: integer|string): boolean", "True in the frame the mouse button was pressed.", &GetMouseButtonDown)
			.Function("GetMouseButtonUp", "(button: integer|string): boolean", "True in the frame the mouse button was released.", &GetMouseButtonUp)
			.Property("mousePosition", "Vec2", "Cursor position in window pixels from the top-left corner.", &MousePosition)
			.Property("mouseDelta", "Vec2", "Cursor movement since the last frame.", &MouseDelta)
			.Property("mouseScrollDelta", "Vec2", "Scrolling since the last frame (positive Y scrolls up).", &MouseScrollDelta)
			.Function("GetAxis", "(name: \"Horizontal\"|\"Vertical\"): number", "-1 to 1 from WASD, the arrow keys and the first gamepad's left stick (up and right are positive).", &GetAxis)
			.Function("IsGamepadConnected", "(index: integer): boolean", "True when gamepad index (0 to 15) is connected.", &IsGamepadConnected)
			.Function("GetGamepadButton", "(index: integer, button: integer|string): boolean", "True while the gamepad button is held down.", &GetGamepadButton)
			.Function("GetGamepadButtonDown", "(index: integer, button: integer|string): boolean", "True in the frame the gamepad button was pressed.", &GetGamepadButtonDown)
			.Function("GetGamepadButtonUp", "(index: integer, button: integer|string): boolean", "True in the frame the gamepad button was released.", &GetGamepadButtonUp)
			.Function("GetGamepadAxis", "(index: integer, axis: integer|string): number", "Stick axes -1 to 1 (+Y is down); triggers -1 (released) to 1.", &GetGamepadAxis);

		BindEnum(binder, "Key", "Keyboard keys (values are GLFW key codes).", AllKeyCodes, &KeyCodeToString);

		constexpr MouseCode MouseButtons[] = { MouseCode::Button0, MouseCode::Button1, MouseCode::Button2, MouseCode::Button3, MouseCode::Button4, MouseCode::Button5, MouseCode::Button6, MouseCode::Button7 };
		BindEnum(binder, "MouseButton", "Mouse buttons: Left, Right, Middle, Button3 to Button7.", MouseButtons, &MouseCodeToString);

		GamepadButton gamepadButtons[GamepadButtonCount];
		for (uint32_t i = 0; i < GamepadButtonCount; i++)
			gamepadButtons[i] = static_cast<GamepadButton>(i);
		BindEnum(binder, "GamepadButton", "Gamepad buttons in the standard (Xbox-style) layout.", gamepadButtons, &GamepadButtonToString);

		GamepadAxis gamepadAxes[GamepadAxisCount];
		for (uint32_t i = 0; i < GamepadAxisCount; i++)
			gamepadAxes[i] = static_cast<GamepadAxis>(i);
		BindEnum(binder, "GamepadAxis", "Gamepad axes: the sticks and the triggers.", gamepadAxes, &GamepadAxisToString);
	}

}
