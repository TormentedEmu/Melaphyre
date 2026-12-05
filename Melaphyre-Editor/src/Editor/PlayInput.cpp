#include "PlayInput.h"

#include <algorithm>

namespace Melaphyre {

	void InjectedInput::ApplyTo(InputState& state) const
	{
		switch (Type)
		{
			case InjectedInputType::Key: state.InjectKey(Key, Pressed); break;
			case InjectedInputType::MouseButton: state.InjectMouseButton(Button, Pressed); break;
			case InjectedInputType::MousePosition: state.InjectMousePosition(Vector); break;
			case InjectedInputType::MouseScroll: state.InjectMouseScroll(Vector); break;
			case InjectedInputType::GamepadButton: state.InjectGamepadButton(Gamepad, PadButton, Pressed); break;
			case InjectedInputType::GamepadAxis: state.InjectGamepadAxis(Gamepad, PadAxis, Value); break;
		}
	}

	void PlayInput::Schedule(uint64_t frame, const InjectedInput& input)
	{
		m_Pending.push_back({ frame, m_NextOrder++, input });
	}

	void PlayInput::BeginFrame(uint64_t frame)
	{
		// Events due now, in the order they were scheduled.
		std::vector<Pending> due;
		std::erase_if(m_Pending, [&](const Pending& pending) {
			if (pending.Frame > frame)
				return false;
			due.push_back(pending);
			return true;
		});
		std::sort(due.begin(), due.end(), [](const Pending& left, const Pending& right) {
			return left.Frame != right.Frame ? left.Frame < right.Frame : left.Order < right.Order;
		});
		for (const Pending& pending : due)
		{
			InjectedInput input = pending.Input;
			if (input.Type == InjectedInputType::MousePosition)
			{
				if (input.Relative)
					input.Vector += m_MousePosition;
				input.Relative = false;
				m_MousePosition = input.Vector;
			}
			input.ApplyTo(m_State);
		}
		m_State.BeginFrame();
	}

	void PlayInput::EndFrame()
	{
		m_State.EndFrame();
	}

	void PlayInput::Reset()
	{
		m_Pending.clear();
		m_State.Reset();
		m_MousePosition = glm::vec2(0.0f);
	}

}
