#pragma once

#include "Melaphyre/Events/Event.h"

#include <cstdint>
#include <filesystem>
#include <utility>
#include <vector>

namespace Melaphyre {

	// The window was resized. Width and height are in screen coordinates; both are 0 while the
	// window is minimized on platforms that report it that way.
	class WindowResizeEvent : public Event
	{
	public:
		WindowResizeEvent(uint32_t width, uint32_t height)
			: m_Width(width), m_Height(height)
		{
		}

		uint32_t GetWidth() const { return m_Width; }
		uint32_t GetHeight() const { return m_Height; }

		std::string ToString() const override { return fmt::format("WindowResizeEvent: {}, {}", m_Width, m_Height); }

		MP_EVENT_CLASS_TYPE(WindowResize)
		MP_EVENT_CLASS_CATEGORY(EventCategory::Application)
	private:
		uint32_t m_Width;
		uint32_t m_Height;
	};

	// The user asked to close the window (close button, Alt+F4, ...).
	class WindowCloseEvent : public Event
	{
	public:
		WindowCloseEvent() = default;

		MP_EVENT_CLASS_TYPE(WindowClose)
		MP_EVENT_CLASS_CATEGORY(EventCategory::Application)
	};

	class WindowFocusEvent : public Event
	{
	public:
		WindowFocusEvent() = default;

		MP_EVENT_CLASS_TYPE(WindowFocus)
		MP_EVENT_CLASS_CATEGORY(EventCategory::Application)
	};

	class WindowLostFocusEvent : public Event
	{
	public:
		WindowLostFocusEvent() = default;

		MP_EVENT_CLASS_TYPE(WindowLostFocus)
		MP_EVENT_CLASS_CATEGORY(EventCategory::Application)
	};

	// The window moved. The position of its content area's top-left corner, in screen coordinates.
	class WindowMovedEvent : public Event
	{
	public:
		WindowMovedEvent(int32_t x, int32_t y)
			: m_X(x), m_Y(y)
		{
		}

		int32_t GetX() const { return m_X; }
		int32_t GetY() const { return m_Y; }

		std::string ToString() const override { return fmt::format("WindowMovedEvent: {}, {}", m_X, m_Y); }

		MP_EVENT_CLASS_TYPE(WindowMoved)
		MP_EVENT_CLASS_CATEGORY(EventCategory::Application)
	private:
		int32_t m_X;
		int32_t m_Y;
	};

	// Files or directories were dropped onto the window.
	class WindowDropEvent : public Event
	{
	public:
		explicit WindowDropEvent(std::vector<std::filesystem::path> paths)
			: m_Paths(std::move(paths))
		{
		}

		const std::vector<std::filesystem::path>& GetPaths() const { return m_Paths; }

		std::string ToString() const override { return fmt::format("WindowDropEvent: {} path(s)", m_Paths.size()); }

		MP_EVENT_CLASS_TYPE(WindowDrop)
		MP_EVENT_CLASS_CATEGORY(EventCategory::Application)
	private:
		std::vector<std::filesystem::path> m_Paths;
	};

	class AppTickEvent : public Event
	{
	public:
		AppTickEvent() = default;

		MP_EVENT_CLASS_TYPE(AppTick)
		MP_EVENT_CLASS_CATEGORY(EventCategory::Application)
	};

	class AppUpdateEvent : public Event
	{
	public:
		AppUpdateEvent() = default;

		MP_EVENT_CLASS_TYPE(AppUpdate)
		MP_EVENT_CLASS_CATEGORY(EventCategory::Application)
	};

	class AppRenderEvent : public Event
	{
	public:
		AppRenderEvent() = default;

		MP_EVENT_CLASS_TYPE(AppRender)
		MP_EVENT_CLASS_CATEGORY(EventCategory::Application)
	};

}
