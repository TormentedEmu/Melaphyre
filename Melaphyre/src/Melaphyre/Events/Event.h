#pragma once

#include "Melaphyre/Core/Base.h"

#include <spdlog/fmt/fmt.h>

#include <concepts>
#include <cstdint>
#include <string>
#include <string_view>

namespace Melaphyre {

	// Events are blocking: they are dispatched to the application and its layers the moment they
	// occur (from Window::PollEvents() on the main thread), not queued.

	enum class EventType
	{
		None = 0,
		WindowClose,
		WindowResize,
		WindowFocus,
		WindowLostFocus,
		WindowMoved,
		WindowDrop,
		AppTick,
		AppUpdate,
		AppRender,
		KeyPressed,
		KeyReleased,
		KeyTyped,
		MouseButtonPressed,
		MouseButtonReleased,
		MouseMoved,
		MouseScrolled
	};

	enum class EventCategory : uint32_t
	{
		None = 0,
		Application = BIT(0),
		Input = BIT(1),
		Keyboard = BIT(2),
		Mouse = BIT(3),
		MouseButton = BIT(4)
	};

	constexpr EventCategory operator|(EventCategory left, EventCategory right)
	{
		return static_cast<EventCategory>(static_cast<uint32_t>(left) | static_cast<uint32_t>(right));
	}

	constexpr EventCategory operator&(EventCategory left, EventCategory right)
	{
		return static_cast<EventCategory>(static_cast<uint32_t>(left) & static_cast<uint32_t>(right));
	}

// clang-format off: macro bodies keep their hand-written layout
#define MP_EVENT_CLASS_TYPE(type) \
	static EventType GetStaticType() { return EventType::type; } \
	EventType GetEventType() const override { return GetStaticType(); } \
	const char* GetName() const override { return #type; }

#define MP_EVENT_CLASS_CATEGORY(category) \
	EventCategory GetCategoryFlags() const override { return category; }
// clang-format on

	class Event
	{
	public:
		virtual ~Event() = default;

		bool Handled = false;

		virtual EventType GetEventType() const = 0;
		virtual const char* GetName() const = 0;
		virtual EventCategory GetCategoryFlags() const = 0;
		virtual std::string ToString() const { return GetName(); }

		bool IsInCategory(EventCategory category) const { return (GetCategoryFlags() & category) != EventCategory::None; }
	};

	// Calls a handler when the event has the handler's type:
	//
	//   EventDispatcher dispatcher(event);
	//   dispatcher.Dispatch<WindowResizeEvent>(MP_BIND_EVENT_FN(OnWindowResize));
	//
	// The handler returns true when it handled the event, which stops its propagation.
	class EventDispatcher
	{
	public:
		explicit EventDispatcher(Event& event)
			: m_Event(event)
		{
		}

		template<typename T, typename F>
		bool Dispatch(const F& function)
		{
			if (m_Event.GetEventType() != T::GetStaticType())
				return false;

			m_Event.Handled |= function(static_cast<T&>(m_Event));
			return true;
		}
	private:
		Event& m_Event;
	};

}

template<typename T>
	requires std::derived_from<T, Melaphyre::Event>
struct fmt::formatter<T> : fmt::formatter<std::string_view>
{
	template<typename FormatContext>
	auto format(const T& event, FormatContext& context) const
	{
		return fmt::formatter<std::string_view>::format(event.ToString(), context);
	}
};
