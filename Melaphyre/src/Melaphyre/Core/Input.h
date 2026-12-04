#pragma once

#include "Melaphyre/Core/GamepadCodes.h"
#include "Melaphyre/Core/InputState.h"
#include "Melaphyre/Core/KeyCodes.h"
#include "Melaphyre/Core/MouseCodes.h"

#include <glm/glm.hpp>

#include <cstdint>

namespace Melaphyre {

	// Static access to the running application's InputState (see InputState for the semantics).
	// The Application registers its state on construction; using Input while no state is active
	// is a programmer error and asserts.
	class Input
	{
	public:
		static bool IsKeyDown(KeyCode key);
		static bool IsKeyPressedThisFrame(KeyCode key);
		static bool IsKeyReleasedThisFrame(KeyCode key);

		static bool IsMouseButtonDown(MouseCode button);
		static bool IsMouseButtonPressedThisFrame(MouseCode button);
		static bool IsMouseButtonReleasedThisFrame(MouseCode button);
		static glm::vec2 GetMousePosition();
		static glm::vec2 GetMouseDelta();
		static glm::vec2 GetMouseScroll();

		static bool IsGamepadConnected(uint32_t gamepad);
		static bool IsGamepadButtonDown(uint32_t gamepad, GamepadButton button);
		static bool IsGamepadButtonPressedThisFrame(uint32_t gamepad, GamepadButton button);
		static bool IsGamepadButtonReleasedThisFrame(uint32_t gamepad, GamepadButton button);
		static float GetGamepadAxis(uint32_t gamepad, GamepadAxis axis);

		// Injection for tests and AI agents; takes effect at the next frame.
		static void InjectKey(KeyCode key, bool pressed);
		static void InjectCharacter(uint32_t codePoint);
		static void InjectMouseButton(MouseCode button, bool pressed);
		static void InjectMousePosition(const glm::vec2& position);
		static void InjectMouseScroll(const glm::vec2& offset);
		static void InjectGamepadButton(uint32_t gamepad, GamepadButton button, bool pressed);
		static void InjectGamepadAxis(uint32_t gamepad, GamepadAxis axis, float value);
		static void ReleaseInjectedGamepad(uint32_t gamepad);

		// The state the facade reads and writes; null when none is active.
		static void SetActiveState(InputState* state) { s_ActiveState = state; }
		static InputState* GetActiveState() { return s_ActiveState; }
	private:
		static InputState& GetState();
	private:
		static InputState* s_ActiveState;
	};

}
