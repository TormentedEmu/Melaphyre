#pragma once

#include "Melaphyre/Core/KeyCodes.h"
#include "Melaphyre/Events/Event.h"

#include <cstdint>

namespace Melaphyre {

	class KeyEvent : public Event
	{
	public:
		KeyCode GetKeyCode() const { return m_KeyCode; }

		MP_EVENT_CLASS_CATEGORY(EventCategory::Keyboard | EventCategory::Input)
	protected:
		explicit KeyEvent(KeyCode keyCode)
			: m_KeyCode(keyCode)
		{
		}

		KeyCode m_KeyCode;
	};

	class KeyPressedEvent : public KeyEvent
	{
	public:
		// isRepeat: the key is held down and the system sent a repeat.
		KeyPressedEvent(KeyCode keyCode, bool isRepeat = false)
			: KeyEvent(keyCode), m_IsRepeat(isRepeat)
		{
		}

		bool IsRepeat() const { return m_IsRepeat; }

		std::string ToString() const override { return fmt::format("KeyPressedEvent: {} (repeat = {})", KeyCodeToString(m_KeyCode), m_IsRepeat); }

		MP_EVENT_CLASS_TYPE(KeyPressed)
	private:
		bool m_IsRepeat;
	};

	class KeyReleasedEvent : public KeyEvent
	{
	public:
		explicit KeyReleasedEvent(KeyCode keyCode)
			: KeyEvent(keyCode)
		{
		}

		std::string ToString() const override { return fmt::format("KeyReleasedEvent: {}", KeyCodeToString(m_KeyCode)); }

		MP_EVENT_CLASS_TYPE(KeyReleased)
	};

	// Text input: one Unicode code point, after keyboard layout and dead-key processing.
	class KeyTypedEvent : public Event
	{
	public:
		explicit KeyTypedEvent(uint32_t codePoint)
			: m_CodePoint(codePoint)
		{
		}

		uint32_t GetCodePoint() const { return m_CodePoint; }

		std::string ToString() const override { return fmt::format("KeyTypedEvent: U+{:04X}", m_CodePoint); }

		MP_EVENT_CLASS_TYPE(KeyTyped)
		MP_EVENT_CLASS_CATEGORY(EventCategory::Keyboard | EventCategory::Input)
	private:
		uint32_t m_CodePoint;
	};

}
