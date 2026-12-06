#include "mppch.h"
#include "GLFWWindow.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Events/ApplicationEvent.h"
#include "Melaphyre/Events/KeyEvent.h"
#include "Melaphyre/Events/MouseEvent.h"
#include "Platform/Vulkan/VulkanLoader.h"

// glfwInitVulkanLoader() is declared only after vulkan.h (included by VulkanLoader.h).
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <climits>
#include <vector>

namespace Melaphyre {

	namespace {

		uint32_t s_GLFWWindowCount = 0;

		std::string GetLastGLFWError()
		{
			const char* description = nullptr;
			const int code = glfwGetError(&description);
			if (code == GLFW_NO_ERROR)
				return "no error reported by GLFW";
			return fmt::format("{} (GLFW error 0x{:X})", description ? description : "unknown error", code);
		}

		Result<void> AcquireGLFW()
		{
			if (s_GLFWWindowCount == 0)
			{
				glfwSetErrorCallback([](int code, const char* description) {
					MP_CORE_ERROR("GLFW error 0x{:X}: {}", code, description ? description : "unknown error");
				});

				// GLFW uses the engine's Vulkan loader, so both see the same loader instance. Without a
				// Vulkan loader windows still open; the graphics device reports the missing loader.
				if (VulkanLoader::Load().IsOk())
					glfwInitVulkanLoader(VulkanLoader::GetInstanceProcAddr());

				if (glfwInit() != GLFW_TRUE)
					return Error("Cannot initialize GLFW (is a display available?): {}", GetLastGLFWError());

				int major = 0;
				int minor = 0;
				int revision = 0;
				glfwGetVersion(&major, &minor, &revision);
				MP_CORE_INFO("GLFW {}.{}.{} initialized ({})", major, minor, revision, glfwGetVersionString());
			}
			s_GLFWWindowCount++;
			return {};
		}

		void ReleaseGLFW()
		{
			MP_CORE_ASSERT(s_GLFWWindowCount > 0);
			if (--s_GLFWWindowCount == 0)
			{
				glfwTerminate();
				MP_CORE_INFO("GLFW terminated");
			}
		}

		GLFWWindow& GetWindow(GLFWwindow* window)
		{
			return *static_cast<GLFWWindow*>(glfwGetWindowUserPointer(window));
		}

		bool IsValidKey(int key)
		{
			return key >= 0 && key <= GLFW_KEY_LAST;
		}

		bool IsValidMouseButton(int button)
		{
			return button >= 0 && button <= GLFW_MOUSE_BUTTON_LAST;
		}

		// The monitor that contains the largest part of the window.
		GLFWmonitor* FindBestMonitor(GLFWwindow* window)
		{
			int windowX = 0;
			int windowY = 0;
			int windowWidth = 0;
			int windowHeight = 0;
			glfwGetWindowPos(window, &windowX, &windowY);
			glfwGetWindowSize(window, &windowWidth, &windowHeight);

			int monitorCount = 0;
			GLFWmonitor** monitors = glfwGetMonitors(&monitorCount);
			GLFWmonitor* bestMonitor = glfwGetPrimaryMonitor();
			int64_t bestOverlap = -1;
			for (int i = 0; i < monitorCount; i++)
			{
				const GLFWvidmode* mode = glfwGetVideoMode(monitors[i]);
				if (!mode)
					continue;

				int monitorX = 0;
				int monitorY = 0;
				glfwGetMonitorPos(monitors[i], &monitorX, &monitorY);
				const int64_t overlapWidth = std::max(0, std::min(windowX + windowWidth, monitorX + mode->width) - std::max(windowX, monitorX));
				const int64_t overlapHeight = std::max(0, std::min(windowY + windowHeight, monitorY + mode->height) - std::max(windowY, monitorY));
				if (overlapWidth * overlapHeight > bestOverlap)
				{
					bestOverlap = overlapWidth * overlapHeight;
					bestMonitor = monitors[i];
				}
			}
			return bestMonitor;
		}

	}

	Result<Scope<GLFWWindow>> GLFWWindow::Create(const WindowSpecification& specification)
	{
		if (specification.Width == 0 || specification.Height == 0 || specification.Width > INT_MAX || specification.Height > INT_MAX)
			return Error("Invalid window size {}x{}", specification.Width, specification.Height);

		if (Result<void> acquired = AcquireGLFW(); !acquired)
			return Error(acquired.GetError());

		glfwDefaultWindowHints();
		glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
		glfwWindowHint(GLFW_RESIZABLE, specification.Resizable ? GLFW_TRUE : GLFW_FALSE);
		glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);

		GLFWwindow* window = glfwCreateWindow(static_cast<int>(specification.Width), static_cast<int>(specification.Height), specification.Title.c_str(), nullptr, nullptr);
		if (!window)
		{
			std::string error = GetLastGLFWError();
			ReleaseGLFW();
			return Error("Cannot create the window '{}': {}", specification.Title, error);
		}

		return CreateScope<GLFWWindow>(ConstructorKey(), window, specification);
	}

	GLFWWindow::GLFWWindow(ConstructorKey, GLFWwindow* window, const WindowSpecification& specification)
		: m_Window(window), m_Title(specification.Title)
	{
		glfwSetWindowUserPointer(m_Window, this);
		InstallCallbacks();
		// Created windowed first, so leaving fullscreen restores the requested size.
		if (specification.Fullscreen)
			SetFullscreen(true);
		MP_CORE_INFO("Created window '{}' ({}x{}{})", m_Title, GetWidth(), GetHeight(), m_Fullscreen ? ", fullscreen" : "");
	}

	GLFWWindow::~GLFWWindow()
	{
		glfwDestroyWindow(m_Window);
		ReleaseGLFW();
	}

	void GLFWWindow::PollEvents()
	{
		glfwPollEvents();
	}

	void GLFWWindow::WaitEvents(double timeoutSeconds)
	{
		glfwWaitEventsTimeout(timeoutSeconds);
	}

	void GLFWWindow::PollGamepads(InputState& input)
	{
		for (int joystick = GLFW_JOYSTICK_1; joystick <= GLFW_JOYSTICK_LAST && joystick < static_cast<int>(MaxGamepads); joystick++)
		{
			GamepadState state;
			GLFWgamepadstate glfwState;
			if (glfwJoystickIsGamepad(joystick) == GLFW_TRUE && glfwGetGamepadState(joystick, &glfwState) == GLFW_TRUE)
			{
				state.Connected = true;
				for (size_t button = 0; button < GamepadButtonCount; button++)
					state.Buttons[button] = glfwState.buttons[button] == GLFW_PRESS;
				for (size_t axis = 0; axis < GamepadAxisCount; axis++)
					state.Axes[axis] = glfwState.axes[axis];
			}
			input.SetGamepadState(static_cast<uint32_t>(joystick), state);
		}
	}

	uint32_t GLFWWindow::GetWidth() const
	{
		int width = 0;
		int height = 0;
		glfwGetWindowSize(m_Window, &width, &height);
		return static_cast<uint32_t>(std::max(width, 0));
	}

	uint32_t GLFWWindow::GetHeight() const
	{
		int width = 0;
		int height = 0;
		glfwGetWindowSize(m_Window, &width, &height);
		return static_cast<uint32_t>(std::max(height, 0));
	}

	void GLFWWindow::SetSize(uint32_t width, uint32_t height)
	{
		if (width == 0 || height == 0 || width > INT_MAX || height > INT_MAX)
		{
			MP_CORE_WARN("Ignoring invalid size {}x{} for window '{}'", width, height, m_Title);
			return;
		}
		glfwSetWindowSize(m_Window, static_cast<int>(width), static_cast<int>(height));
	}

	glm::uvec2 GLFWWindow::GetFramebufferSize() const
	{
		int width = 0;
		int height = 0;
		glfwGetFramebufferSize(m_Window, &width, &height);
		return { static_cast<uint32_t>(std::max(width, 0)), static_cast<uint32_t>(std::max(height, 0)) };
	}

	glm::vec2 GLFWWindow::GetContentScale() const
	{
		glm::vec2 scale(1.0f);
		glfwGetWindowContentScale(m_Window, &scale.x, &scale.y);
		return scale;
	}

	void GLFWWindow::SetTitle(std::string_view title)
	{
		m_Title = title;
		glfwSetWindowTitle(m_Window, m_Title.c_str());
	}

	void GLFWWindow::SetCursorMode(CursorMode mode)
	{
		int glfwMode = GLFW_CURSOR_NORMAL;
		switch (mode)
		{
			case CursorMode::Normal: glfwMode = GLFW_CURSOR_NORMAL; break;
			case CursorMode::Hidden: glfwMode = GLFW_CURSOR_HIDDEN; break;
			case CursorMode::Locked: glfwMode = GLFW_CURSOR_DISABLED; break;
			case CursorMode::Confined: glfwMode = GLFW_CURSOR_CAPTURED; break;
		}

		glfwSetInputMode(m_Window, GLFW_CURSOR, glfwMode);
		if (glfwRawMouseMotionSupported() == GLFW_TRUE)
			glfwSetInputMode(m_Window, GLFW_RAW_MOUSE_MOTION, mode == CursorMode::Locked ? GLFW_TRUE : GLFW_FALSE);
		m_CursorMode = mode;
	}

	void GLFWWindow::SetFullscreen(bool fullscreen)
	{
		if (fullscreen == m_Fullscreen)
			return;

		if (fullscreen)
		{
			GLFWmonitor* monitor = FindBestMonitor(m_Window);
			const GLFWvidmode* mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
			if (!mode)
			{
				MP_CORE_ERROR("Cannot make window '{}' fullscreen: no monitor video mode available", m_Title);
				return;
			}

			glfwGetWindowPos(m_Window, &m_WindowedPosition.x, &m_WindowedPosition.y);
			glfwGetWindowSize(m_Window, &m_WindowedSize.x, &m_WindowedSize.y);
			// Using the monitor's current video mode gives a borderless fullscreen window without a
			// display mode change.
			glfwSetWindowMonitor(m_Window, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
		}
		else
		{
			glfwSetWindowMonitor(m_Window, nullptr, m_WindowedPosition.x, m_WindowedPosition.y, m_WindowedSize.x, m_WindowedSize.y, GLFW_DONT_CARE);
		}
		m_Fullscreen = fullscreen;
	}

	bool GLFWWindow::IsMinimized() const
	{
		if (glfwGetWindowAttrib(m_Window, GLFW_ICONIFIED) == GLFW_TRUE)
			return true;

		const glm::uvec2 framebufferSize = GetFramebufferSize();
		return framebufferSize.x == 0 || framebufferSize.y == 0;
	}

	bool GLFWWindow::IsFocused() const
	{
		return glfwGetWindowAttrib(m_Window, GLFW_FOCUSED) == GLFW_TRUE;
	}

	void GLFWWindow::DispatchEvent(Event& event)
	{
		if (m_EventCallback)
			m_EventCallback(event);
	}

	void GLFWWindow::InstallCallbacks()
	{
		glfwSetWindowSizeCallback(m_Window, [](GLFWwindow* window, int width, int height) {
			WindowResizeEvent event(static_cast<uint32_t>(std::max(width, 0)), static_cast<uint32_t>(std::max(height, 0)));
			GetWindow(window).DispatchEvent(event);
		});

		glfwSetWindowCloseCallback(m_Window, [](GLFWwindow* window) {
			WindowCloseEvent event;
			GetWindow(window).DispatchEvent(event);
		});

		glfwSetWindowFocusCallback(m_Window, [](GLFWwindow* window, int focused) {
			if (focused == GLFW_TRUE)
			{
				WindowFocusEvent event;
				GetWindow(window).DispatchEvent(event);
			}
			else
			{
				WindowLostFocusEvent event;
				GetWindow(window).DispatchEvent(event);
			}
		});

		glfwSetWindowPosCallback(m_Window, [](GLFWwindow* window, int x, int y) {
			WindowMovedEvent event(x, y);
			GetWindow(window).DispatchEvent(event);
		});

		glfwSetDropCallback(m_Window, [](GLFWwindow* window, int count, const char** paths) {
			std::vector<std::filesystem::path> droppedPaths;
			droppedPaths.reserve(static_cast<size_t>(std::max(count, 0)));
			for (int i = 0; i < count; i++)
				droppedPaths.push_back(FileSystem::FromUTF8(paths[i]));

			WindowDropEvent event(std::move(droppedPaths));
			GetWindow(window).DispatchEvent(event);
		});

		glfwSetKeyCallback(m_Window, [](GLFWwindow* window, int key, int, int action, int) {
			if (!IsValidKey(key))
				return;

			const KeyCode keyCode = static_cast<KeyCode>(key);
			if (action == GLFW_RELEASE)
			{
				KeyReleasedEvent event(keyCode);
				GetWindow(window).DispatchEvent(event);
			}
			else
			{
				KeyPressedEvent event(keyCode, action == GLFW_REPEAT);
				GetWindow(window).DispatchEvent(event);
			}
		});

		glfwSetCharCallback(m_Window, [](GLFWwindow* window, unsigned int codePoint) {
			KeyTypedEvent event(codePoint);
			GetWindow(window).DispatchEvent(event);
		});

		glfwSetMouseButtonCallback(m_Window, [](GLFWwindow* window, int button, int action, int) {
			if (!IsValidMouseButton(button))
				return;

			const MouseCode mouseCode = static_cast<MouseCode>(button);
			if (action == GLFW_PRESS)
			{
				MouseButtonPressedEvent event(mouseCode);
				GetWindow(window).DispatchEvent(event);
			}
			else
			{
				MouseButtonReleasedEvent event(mouseCode);
				GetWindow(window).DispatchEvent(event);
			}
		});

		glfwSetScrollCallback(m_Window, [](GLFWwindow* window, double xOffset, double yOffset) {
			MouseScrolledEvent event(static_cast<float>(xOffset), static_cast<float>(yOffset));
			GetWindow(window).DispatchEvent(event);
		});

		glfwSetCursorPosCallback(m_Window, [](GLFWwindow* window, double x, double y) {
			MouseMovedEvent event(static_cast<float>(x), static_cast<float>(y));
			GetWindow(window).DispatchEvent(event);
		});
	}

}
