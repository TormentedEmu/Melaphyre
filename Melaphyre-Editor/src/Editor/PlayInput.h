#pragma once

#include "Melaphyre/Core/GamepadCodes.h"
#include "Melaphyre/Core/InputState.h"
#include "Melaphyre/Core/KeyCodes.h"
#include "Melaphyre/Core/MouseCodes.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace Melaphyre {

	enum class InjectedInputType
	{
		Key = 0,
		MouseButton,
		MousePosition,
		MouseScroll,
		GamepadButton,
		GamepadAxis
	};

	// One input event injected by a command (input.*), applied to the game's input state before the
	// frame it is scheduled for.
	struct InjectedInput
	{
		InjectedInputType Type = InjectedInputType::Key;
		KeyCode Key = KeyCode::Space;
		MouseCode Button = MouseCode::Left;
		GamepadButton PadButton = GamepadButton::A;
		GamepadAxis PadAxis = GamepadAxis::LeftX;
		uint32_t Gamepad = 0;
		bool Pressed = false;
		glm::vec2 Vector = glm::vec2(0.0f); // mouse position, mouse delta or scroll
		bool Relative = false;              // MousePosition: Vector is a delta
		float Value = 0.0f;                 // GamepadAxis

		void ApplyTo(InputState& state) const;
	};

	// The game's input during play mode: its own InputState (so editor UI input never reaches the
	// game unless it is routed there) and a schedule of injected events by play frame.
	class PlayInput
	{
	public:
		// Queues `input` for frame `frame` (frames already run are applied at the next frame).
		void Schedule(uint64_t frame, const InjectedInput& input);
		// Applies the events due at `frame` and latches the state for the frame.
		void BeginFrame(uint64_t frame);
		void EndFrame();
		// Forgets every pending event and releases every key, button and injected gamepad.
		void Reset();

		InputState& GetState() { return m_State; }
		const InputState& GetState() const { return m_State; }
		size_t GetPendingCount() const { return m_Pending.size(); }
		// The mouse position the game sees (injected positions, relative moves included).
		glm::vec2 GetMousePosition() const { return m_MousePosition; }
	private:
		struct Pending
		{
			uint64_t Frame = 0;
			uint64_t Order = 0; // stable order of events in the same frame
			InjectedInput Input;
		};

		InputState m_State;
		std::vector<Pending> m_Pending;
		uint64_t m_NextOrder = 0;
		glm::vec2 m_MousePosition = glm::vec2(0.0f);
	};

}
