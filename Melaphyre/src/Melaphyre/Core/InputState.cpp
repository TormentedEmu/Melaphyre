#include "mppch.h"
#include "InputState.h"

#include "Melaphyre/Events/KeyEvent.h"
#include "Melaphyre/Events/MouseEvent.h"

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	// Text typed between two frames rarely exceeds this; reserving it keeps the frame loop free of
	// allocations in the common case.
	static constexpr size_t TypicalCharactersPerFrame = 32;

	InputState::InputState()
	{
		m_PendingCharacters.reserve(TypicalCharactersPerFrame);
		m_Frame.Characters.reserve(TypicalCharactersPerFrame);
	}

	void InputState::BeginFrame()
	{
		m_Frame.KeysDown = m_KeysDown;
		m_Frame.KeysPressed = m_PendingKeysPressed;
		m_Frame.KeysReleased = m_PendingKeysReleased;
		m_PendingKeysPressed.reset();
		m_PendingKeysReleased.reset();

		m_Frame.ButtonsDown = m_ButtonsDown;
		m_Frame.ButtonsPressed = m_PendingButtonsPressed;
		m_Frame.ButtonsReleased = m_PendingButtonsReleased;
		m_PendingButtonsPressed.reset();
		m_PendingButtonsReleased.reset();

		m_Frame.MousePosition = m_MousePosition;
		m_Frame.MouseDelta = m_HasPreviousFrame ? m_MousePosition - m_PreviousFrameMousePosition : glm::vec2(0.0f);
		m_PreviousFrameMousePosition = m_MousePosition;
		m_HasPreviousFrame = true;

		m_Frame.Scroll = m_PendingScroll;
		m_PendingScroll = glm::vec2(0.0f);

		m_Frame.Characters.assign(m_PendingCharacters.begin(), m_PendingCharacters.end());
		m_PendingCharacters.clear();

		m_Frame.Gamepads = m_Gamepads;
		m_Frame.GamepadPressed = m_PendingGamepadPressed;
		m_Frame.GamepadReleased = m_PendingGamepadReleased;
		for (uint32_t gamepad = 0; gamepad < MaxGamepads; gamepad++)
		{
			m_PendingGamepadPressed[gamepad].reset();
			m_PendingGamepadReleased[gamepad].reset();
		}
	}

	void InputState::EndFrame()
	{
		m_Frame.KeysPressed.reset();
		m_Frame.KeysReleased.reset();
		m_Frame.ButtonsPressed.reset();
		m_Frame.ButtonsReleased.reset();
		m_Frame.MouseDelta = glm::vec2(0.0f);
		m_Frame.Scroll = glm::vec2(0.0f);
		m_Frame.Characters.clear();
		for (uint32_t gamepad = 0; gamepad < MaxGamepads; gamepad++)
		{
			m_Frame.GamepadPressed[gamepad].reset();
			m_Frame.GamepadReleased[gamepad].reset();
		}
	}

	void InputState::Reset()
	{
		m_KeysDown.reset();
		m_PendingKeysPressed.reset();
		m_PendingKeysReleased.reset();
		m_ButtonsDown.reset();
		m_PendingButtonsPressed.reset();
		m_PendingButtonsReleased.reset();
		m_MousePosition = glm::vec2(0.0f);
		m_PendingScroll = glm::vec2(0.0f);
		m_PendingCharacters.clear();
		m_Gamepads = {};
		m_PendingGamepadPressed = {};
		m_PendingGamepadReleased = {};
		m_InjectedGamepads.reset();

		m_Frame.KeysDown.reset();
		m_Frame.ButtonsDown.reset();
		m_Frame.MousePosition = glm::vec2(0.0f);
		m_Frame.Gamepads = {};
		EndFrame();
		m_PreviousFrameMousePosition = glm::vec2(0.0f);
		m_HasPreviousFrame = false;
	}

	void InputState::OnEvent(Event& event)
	{
		switch (event.GetEventType())
		{
			case EventType::KeyPressed:
			{
				const auto& keyPressed = static_cast<const KeyPressedEvent&>(event);
				if (!keyPressed.IsRepeat())
					SetKey(keyPressed.GetKeyCode(), true);
				break;
			}
			case EventType::KeyReleased:
				SetKey(static_cast<const KeyReleasedEvent&>(event).GetKeyCode(), false);
				break;
			case EventType::KeyTyped:
				InjectCharacter(static_cast<const KeyTypedEvent&>(event).GetCodePoint());
				break;
			case EventType::MouseButtonPressed:
				SetMouseButton(static_cast<const MouseButtonPressedEvent&>(event).GetMouseButton(), true);
				break;
			case EventType::MouseButtonReleased:
				SetMouseButton(static_cast<const MouseButtonReleasedEvent&>(event).GetMouseButton(), false);
				break;
			case EventType::MouseMoved:
			{
				const auto& mouseMoved = static_cast<const MouseMovedEvent&>(event);
				InjectMousePosition({ mouseMoved.GetX(), mouseMoved.GetY() });
				break;
			}
			case EventType::MouseScrolled:
			{
				const auto& mouseScrolled = static_cast<const MouseScrolledEvent&>(event);
				InjectMouseScroll({ mouseScrolled.GetXOffset(), mouseScrolled.GetYOffset() });
				break;
			}
			default:
				break;
		}
	}

	void InputState::SetGamepadState(uint32_t gamepad, const GamepadState& state)
	{
		if (gamepad >= MaxGamepads || m_InjectedGamepads.test(gamepad))
			return;

		ApplyGamepadState(gamepad, state);
	}

	void InputState::InjectKey(KeyCode key, bool pressed)
	{
		SetKey(key, pressed);
	}

	void InputState::InjectCharacter(uint32_t codePoint)
	{
		m_PendingCharacters.push_back(codePoint);
	}

	void InputState::InjectMouseButton(MouseCode button, bool pressed)
	{
		SetMouseButton(button, pressed);
	}

	void InputState::InjectMousePosition(const glm::vec2& position)
	{
		if (std::isfinite(position.x) && std::isfinite(position.y))
			m_MousePosition = position;
	}

	void InputState::InjectMouseScroll(const glm::vec2& offset)
	{
		if (std::isfinite(offset.x) && std::isfinite(offset.y))
			m_PendingScroll += offset;
	}

	void InputState::InjectGamepadButton(uint32_t gamepad, GamepadButton button, bool pressed)
	{
		const size_t buttonIndex = static_cast<size_t>(button);
		if (gamepad >= MaxGamepads || buttonIndex >= GamepadButtonCount)
			return;

		TakeOverGamepad(gamepad);
		SetGamepadButton(gamepad, buttonIndex, pressed);
	}

	void InputState::InjectGamepadAxis(uint32_t gamepad, GamepadAxis axis, float value)
	{
		const size_t axisIndex = static_cast<size_t>(axis);
		if (gamepad >= MaxGamepads || axisIndex >= GamepadAxisCount)
			return;

		TakeOverGamepad(gamepad);
		m_Gamepads[gamepad].Axes[axisIndex] = std::isfinite(value) ? std::clamp(value, -1.0f, 1.0f) : 0.0f;
	}

	void InputState::TakeOverGamepad(uint32_t gamepad)
	{
		if (m_InjectedGamepads.test(gamepad))
			return;
		// A freshly injected pad starts at rest: sticks centred, triggers released (-1 by convention).
		m_InjectedGamepads.set(gamepad);
		m_Gamepads[gamepad].Connected = true;
		m_Gamepads[gamepad].Axes.fill(0.0f);
		m_Gamepads[gamepad].Axes[static_cast<size_t>(GamepadAxis::LeftTrigger)] = -1.0f;
		m_Gamepads[gamepad].Axes[static_cast<size_t>(GamepadAxis::RightTrigger)] = -1.0f;
	}

	void InputState::ReleaseInjectedGamepad(uint32_t gamepad)
	{
		if (gamepad >= MaxGamepads || !m_InjectedGamepads.test(gamepad))
			return;

		ApplyGamepadState(gamepad, GamepadState{});
		m_InjectedGamepads.reset(gamepad);
	}

	bool InputState::IsGamepadInjected(uint32_t gamepad) const
	{
		return gamepad < MaxGamepads && m_InjectedGamepads.test(gamepad);
	}

	bool InputState::IsKeyDown(KeyCode key) const
	{
		const size_t index = static_cast<size_t>(key);
		return index < KeyCount && m_Frame.KeysDown.test(index);
	}

	bool InputState::IsKeyPressedThisFrame(KeyCode key) const
	{
		const size_t index = static_cast<size_t>(key);
		return index < KeyCount && m_Frame.KeysPressed.test(index);
	}

	bool InputState::IsKeyReleasedThisFrame(KeyCode key) const
	{
		const size_t index = static_cast<size_t>(key);
		return index < KeyCount && m_Frame.KeysReleased.test(index);
	}

	bool InputState::IsMouseButtonDown(MouseCode button) const
	{
		const size_t index = static_cast<size_t>(button);
		return index < MouseButtonCount && m_Frame.ButtonsDown.test(index);
	}

	bool InputState::IsMouseButtonPressedThisFrame(MouseCode button) const
	{
		const size_t index = static_cast<size_t>(button);
		return index < MouseButtonCount && m_Frame.ButtonsPressed.test(index);
	}

	bool InputState::IsMouseButtonReleasedThisFrame(MouseCode button) const
	{
		const size_t index = static_cast<size_t>(button);
		return index < MouseButtonCount && m_Frame.ButtonsReleased.test(index);
	}

	bool InputState::IsGamepadConnected(uint32_t gamepad) const
	{
		return gamepad < MaxGamepads && m_Frame.Gamepads[gamepad].Connected;
	}

	bool InputState::IsGamepadButtonDown(uint32_t gamepad, GamepadButton button) const
	{
		const size_t index = static_cast<size_t>(button);
		return gamepad < MaxGamepads && index < GamepadButtonCount && m_Frame.Gamepads[gamepad].Buttons[index];
	}

	bool InputState::IsGamepadButtonPressedThisFrame(uint32_t gamepad, GamepadButton button) const
	{
		const size_t index = static_cast<size_t>(button);
		return gamepad < MaxGamepads && index < GamepadButtonCount && m_Frame.GamepadPressed[gamepad].test(index);
	}

	bool InputState::IsGamepadButtonReleasedThisFrame(uint32_t gamepad, GamepadButton button) const
	{
		const size_t index = static_cast<size_t>(button);
		return gamepad < MaxGamepads && index < GamepadButtonCount && m_Frame.GamepadReleased[gamepad].test(index);
	}

	float InputState::GetGamepadAxis(uint32_t gamepad, GamepadAxis axis) const
	{
		const size_t index = static_cast<size_t>(axis);
		if (gamepad >= MaxGamepads || index >= GamepadAxisCount)
			return 0.0f;
		return m_Frame.Gamepads[gamepad].Axes[index];
	}

	void InputState::SetKey(KeyCode key, bool pressed)
	{
		const size_t index = static_cast<size_t>(key);
		if (index >= KeyCount || m_KeysDown.test(index) == pressed)
			return;

		m_KeysDown.set(index, pressed);
		if (pressed)
			m_PendingKeysPressed.set(index);
		else
			m_PendingKeysReleased.set(index);
	}

	void InputState::SetMouseButton(MouseCode button, bool pressed)
	{
		const size_t index = static_cast<size_t>(button);
		if (index >= MouseButtonCount || m_ButtonsDown.test(index) == pressed)
			return;

		m_ButtonsDown.set(index, pressed);
		if (pressed)
			m_PendingButtonsPressed.set(index);
		else
			m_PendingButtonsReleased.set(index);
	}

	void InputState::SetGamepadButton(uint32_t gamepad, size_t button, bool pressed)
	{
		GamepadState& state = m_Gamepads[gamepad];
		if (state.Buttons[button] == pressed)
			return;

		state.Buttons[button] = pressed;
		if (pressed)
			m_PendingGamepadPressed[gamepad].set(button);
		else
			m_PendingGamepadReleased[gamepad].set(button);
	}

	void InputState::ApplyGamepadState(uint32_t gamepad, const GamepadState& state)
	{
		for (size_t button = 0; button < GamepadButtonCount; button++)
			SetGamepadButton(gamepad, button, state.Connected && state.Buttons[button]);

		GamepadState& current = m_Gamepads[gamepad];
		current.Connected = state.Connected;
		for (size_t axis = 0; axis < GamepadAxisCount; axis++)
		{
			const float value = state.Axes[axis];
			current.Axes[axis] = state.Connected && std::isfinite(value) ? std::clamp(value, -1.0f, 1.0f) : 0.0f;
		}
	}

}
