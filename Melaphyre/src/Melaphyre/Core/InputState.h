#pragma once

#include "Melaphyre/Core/GamepadCodes.h"
#include "Melaphyre/Core/KeyCodes.h"
#include "Melaphyre/Core/MouseCodes.h"
#include "Melaphyre/Events/Event.h"

#include <glm/glm.hpp>

#include <array>
#include <bitset>
#include <cstdint>
#include <span>
#include <vector>

namespace Melaphyre {

	struct GamepadState
	{
		bool Connected = false;
		std::array<bool, GamepadButtonCount> Buttons{};
		std::array<float, GamepadAxisCount> Axes{};
	};

	// Keyboard, mouse and gamepad state of an application, fed by window events, gamepad polling
	// and injection, read through the query functions (directly or through the Input facade).
	//
	// Input that arrives during a frame becomes visible at the next BeginFrame(), and every query
	// gives the same answer until EndFrame(), so frame logic is deterministic. The ...ThisFrame
	// queries report the transitions that happened since the previous BeginFrame(); a key pressed
	// and released between two frames reports both.
	//
	// Injection (tests, AI agents, remote control) takes the same path as hardware input. An
	// injected gamepad slot ignores hardware polling until ReleaseInjectedGamepad(). Out-of-range
	// codes and indices are ignored by every function, so values from scripts or remote requests
	// can be passed through unchecked.
	class InputState
	{
	public:
		InputState();

		// Frame lifecycle, driven by the Application.
		void BeginFrame();
		void EndFrame();
		// Forgets everything: keys and buttons up, no gamepads, no injected gamepads.
		void Reset();

		// Feeds an input event (key, character, mouse button, cursor, scroll); others are ignored.
		void OnEvent(Event& event);
		// Feeds the polled state of a hardware gamepad slot.
		void SetGamepadState(uint32_t gamepad, const GamepadState& state);

		void InjectKey(KeyCode key, bool pressed);
		void InjectCharacter(uint32_t codePoint);
		void InjectMouseButton(MouseCode button, bool pressed);
		void InjectMousePosition(const glm::vec2& position);
		void InjectMouseScroll(const glm::vec2& offset);
		// Gamepad injection connects the slot and takes it over from hardware polling.
		void InjectGamepadButton(uint32_t gamepad, GamepadButton button, bool pressed);
		// Axis values are clamped to [-1, 1]; values that are not finite count as 0.
		void InjectGamepadAxis(uint32_t gamepad, GamepadAxis axis, float value);
		// Disconnects an injected gamepad slot and hands it back to hardware polling.
		void ReleaseInjectedGamepad(uint32_t gamepad);
		bool IsGamepadInjected(uint32_t gamepad) const;

		bool IsKeyDown(KeyCode key) const;
		bool IsKeyPressedThisFrame(KeyCode key) const;
		bool IsKeyReleasedThisFrame(KeyCode key) const;

		bool IsMouseButtonDown(MouseCode button) const;
		bool IsMouseButtonPressedThisFrame(MouseCode button) const;
		bool IsMouseButtonReleasedThisFrame(MouseCode button) const;
		// Cursor position relative to the window's content area, in screen coordinates.
		glm::vec2 GetMousePosition() const { return m_Frame.MousePosition; }
		// Cursor movement since the previous frame.
		glm::vec2 GetMouseDelta() const { return m_Frame.MouseDelta; }
		// Scrolling since the previous frame; positive Y scrolls up.
		glm::vec2 GetMouseScroll() const { return m_Frame.Scroll; }
		// Text typed since the previous frame, as Unicode code points.
		std::span<const uint32_t> GetTypedCharacters() const { return m_Frame.Characters; }

		bool IsGamepadConnected(uint32_t gamepad) const;
		bool IsGamepadButtonDown(uint32_t gamepad, GamepadButton button) const;
		bool IsGamepadButtonPressedThisFrame(uint32_t gamepad, GamepadButton button) const;
		bool IsGamepadButtonReleasedThisFrame(uint32_t gamepad, GamepadButton button) const;
		float GetGamepadAxis(uint32_t gamepad, GamepadAxis axis) const;
	private:
		void SetKey(KeyCode key, bool pressed);
		void SetMouseButton(MouseCode button, bool pressed);
		void SetGamepadButton(uint32_t gamepad, size_t button, bool pressed);
		void ApplyGamepadState(uint32_t gamepad, const GamepadState& state);
		void TakeOverGamepad(uint32_t gamepad);
	private:
		static constexpr size_t KeyCount = static_cast<size_t>(MaxKeyCode) + 1;
		static constexpr size_t MouseButtonCount = static_cast<size_t>(MaxMouseCode) + 1;

		using KeySet = std::bitset<KeyCount>;
		using MouseButtonSet = std::bitset<MouseButtonCount>;
		using GamepadButtonSet = std::bitset<GamepadButtonCount>;

		struct FrameState
		{
			KeySet KeysDown;
			KeySet KeysPressed;
			KeySet KeysReleased;
			MouseButtonSet ButtonsDown;
			MouseButtonSet ButtonsPressed;
			MouseButtonSet ButtonsReleased;
			glm::vec2 MousePosition = glm::vec2(0.0f);
			glm::vec2 MouseDelta = glm::vec2(0.0f);
			glm::vec2 Scroll = glm::vec2(0.0f);
			std::vector<uint32_t> Characters;
			std::array<GamepadState, MaxGamepads> Gamepads{};
			std::array<GamepadButtonSet, MaxGamepads> GamepadPressed{};
			std::array<GamepadButtonSet, MaxGamepads> GamepadReleased{};
		};

		// Live state: changed by events, polling and injection the moment they happen.
		KeySet m_KeysDown;
		KeySet m_PendingKeysPressed;
		KeySet m_PendingKeysReleased;
		MouseButtonSet m_ButtonsDown;
		MouseButtonSet m_PendingButtonsPressed;
		MouseButtonSet m_PendingButtonsReleased;
		glm::vec2 m_MousePosition = glm::vec2(0.0f);
		glm::vec2 m_PendingScroll = glm::vec2(0.0f);
		std::vector<uint32_t> m_PendingCharacters;
		std::array<GamepadState, MaxGamepads> m_Gamepads{};
		std::array<GamepadButtonSet, MaxGamepads> m_PendingGamepadPressed{};
		std::array<GamepadButtonSet, MaxGamepads> m_PendingGamepadReleased{};
		std::bitset<MaxGamepads> m_InjectedGamepads;

		// Frame state: latched by BeginFrame(), read by the queries.
		FrameState m_Frame;
		glm::vec2 m_PreviousFrameMousePosition = glm::vec2(0.0f);
		bool m_HasPreviousFrame = false;
	};

}
