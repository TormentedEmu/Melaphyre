#include "mppch.h"
#include "Input.h"

#include "Melaphyre/Core/Assert.h"

namespace Melaphyre {

	InputState* Input::s_ActiveState = nullptr;

	InputState& Input::GetState()
	{
		MP_CORE_ASSERT(s_ActiveState, "Input used without an active InputState (no Application is running)");
		return *s_ActiveState;
	}

	bool Input::IsKeyDown(KeyCode key)
	{
		return GetState().IsKeyDown(key);
	}

	bool Input::IsKeyPressedThisFrame(KeyCode key)
	{
		return GetState().IsKeyPressedThisFrame(key);
	}

	bool Input::IsKeyReleasedThisFrame(KeyCode key)
	{
		return GetState().IsKeyReleasedThisFrame(key);
	}

	bool Input::IsMouseButtonDown(MouseCode button)
	{
		return GetState().IsMouseButtonDown(button);
	}

	bool Input::IsMouseButtonPressedThisFrame(MouseCode button)
	{
		return GetState().IsMouseButtonPressedThisFrame(button);
	}

	bool Input::IsMouseButtonReleasedThisFrame(MouseCode button)
	{
		return GetState().IsMouseButtonReleasedThisFrame(button);
	}

	glm::vec2 Input::GetMousePosition()
	{
		return GetState().GetMousePosition();
	}

	glm::vec2 Input::GetMouseDelta()
	{
		return GetState().GetMouseDelta();
	}

	glm::vec2 Input::GetMouseScroll()
	{
		return GetState().GetMouseScroll();
	}

	bool Input::IsGamepadConnected(uint32_t gamepad)
	{
		return GetState().IsGamepadConnected(gamepad);
	}

	bool Input::IsGamepadButtonDown(uint32_t gamepad, GamepadButton button)
	{
		return GetState().IsGamepadButtonDown(gamepad, button);
	}

	bool Input::IsGamepadButtonPressedThisFrame(uint32_t gamepad, GamepadButton button)
	{
		return GetState().IsGamepadButtonPressedThisFrame(gamepad, button);
	}

	bool Input::IsGamepadButtonReleasedThisFrame(uint32_t gamepad, GamepadButton button)
	{
		return GetState().IsGamepadButtonReleasedThisFrame(gamepad, button);
	}

	float Input::GetGamepadAxis(uint32_t gamepad, GamepadAxis axis)
	{
		return GetState().GetGamepadAxis(gamepad, axis);
	}

	void Input::InjectKey(KeyCode key, bool pressed)
	{
		GetState().InjectKey(key, pressed);
	}

	void Input::InjectCharacter(uint32_t codePoint)
	{
		GetState().InjectCharacter(codePoint);
	}

	void Input::InjectMouseButton(MouseCode button, bool pressed)
	{
		GetState().InjectMouseButton(button, pressed);
	}

	void Input::InjectMousePosition(const glm::vec2& position)
	{
		GetState().InjectMousePosition(position);
	}

	void Input::InjectMouseScroll(const glm::vec2& offset)
	{
		GetState().InjectMouseScroll(offset);
	}

	void Input::InjectGamepadButton(uint32_t gamepad, GamepadButton button, bool pressed)
	{
		GetState().InjectGamepadButton(gamepad, button, pressed);
	}

	void Input::InjectGamepadAxis(uint32_t gamepad, GamepadAxis axis, float value)
	{
		GetState().InjectGamepadAxis(gamepad, axis, value);
	}

	void Input::ReleaseInjectedGamepad(uint32_t gamepad)
	{
		GetState().ReleaseInjectedGamepad(gamepad);
	}

}
