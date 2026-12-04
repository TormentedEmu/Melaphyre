#pragma once

#include "Melaphyre/Core/MouseCodes.h"
#include "Melaphyre/Events/Event.h"

namespace Melaphyre {

	// The cursor moved. The position is relative to the window's content area, in screen coordinates.
	class MouseMovedEvent : public Event
	{
	public:
		MouseMovedEvent(float x, float y)
			: m_MouseX(x), m_MouseY(y)
		{
		}

		float GetX() const { return m_MouseX; }
		float GetY() const { return m_MouseY; }

		std::string ToString() const override { return fmt::format("MouseMovedEvent: {}, {}", m_MouseX, m_MouseY); }

		MP_EVENT_CLASS_TYPE(MouseMoved)
		MP_EVENT_CLASS_CATEGORY(EventCategory::Mouse | EventCategory::Input)
	private:
		float m_MouseX;
		float m_MouseY;
	};

	// Scroll wheel or touchpad scrolling; positive Y scrolls up (away from the user).
	class MouseScrolledEvent : public Event
	{
	public:
		MouseScrolledEvent(float xOffset, float yOffset)
			: m_XOffset(xOffset), m_YOffset(yOffset)
		{
		}

		float GetXOffset() const { return m_XOffset; }
		float GetYOffset() const { return m_YOffset; }

		std::string ToString() const override { return fmt::format("MouseScrolledEvent: {}, {}", m_XOffset, m_YOffset); }

		MP_EVENT_CLASS_TYPE(MouseScrolled)
		MP_EVENT_CLASS_CATEGORY(EventCategory::Mouse | EventCategory::Input)
	private:
		float m_XOffset;
		float m_YOffset;
	};

	class MouseButtonEvent : public Event
	{
	public:
		MouseCode GetMouseButton() const { return m_Button; }

		MP_EVENT_CLASS_CATEGORY(EventCategory::Mouse | EventCategory::Input | EventCategory::MouseButton)
	protected:
		explicit MouseButtonEvent(MouseCode button)
			: m_Button(button)
		{
		}

		MouseCode m_Button;
	};

	class MouseButtonPressedEvent : public MouseButtonEvent
	{
	public:
		explicit MouseButtonPressedEvent(MouseCode button)
			: MouseButtonEvent(button)
		{
		}

		std::string ToString() const override { return fmt::format("MouseButtonPressedEvent: {}", MouseCodeToString(m_Button)); }

		MP_EVENT_CLASS_TYPE(MouseButtonPressed)
	};

	class MouseButtonReleasedEvent : public MouseButtonEvent
	{
	public:
		explicit MouseButtonReleasedEvent(MouseCode button)
			: MouseButtonEvent(button)
		{
		}

		std::string ToString() const override { return fmt::format("MouseButtonReleasedEvent: {}", MouseCodeToString(m_Button)); }

		MP_EVENT_CLASS_TYPE(MouseButtonReleased)
	};

}
