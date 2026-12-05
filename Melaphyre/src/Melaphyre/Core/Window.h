#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/InputState.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Events/Event.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace Melaphyre {

	struct WindowSpecification
	{
		std::string Title = "Melaphyre";
		// Size of the content area in screen coordinates, scaled by the monitor's content scale
		// on platforms where screen coordinates are pixels (Windows, X11).
		uint32_t Width = 1600;
		uint32_t Height = 900;
		bool Resizable = true;
		// Start in borderless fullscreen (SetFullscreen); leaving it restores Width x Height.
		bool Fullscreen = false;
	};

	enum class CursorMode
	{
		Normal = 0, // visible, moves freely
		Hidden,     // invisible over the window, moves freely
		Locked,     // invisible and captured (first-person cameras); raw motion where supported
		Confined    // visible, but cannot leave the window
	};

	// A desktop window without a graphics API context (the renderer creates its own Vulkan
	// surface). Created and used on the main thread only.
	class Window
	{
	public:
		using EventCallbackFn = std::function<void(Event&)>;

		virtual ~Window() = default;

		// Processes pending window-system events, delivering them to the event callback.
		virtual void PollEvents() = 0;
		// Like PollEvents(), but sleeps until an event arrives or `timeoutSeconds` passes.
		virtual void WaitEvents(double timeoutSeconds) = 0;
		// Reads the state of every connected gamepad into `input`.
		virtual void PollGamepads(InputState& input) = 0;

		virtual void SetEventCallback(const EventCallbackFn& callback) = 0;

		// Content area size in screen coordinates.
		virtual uint32_t GetWidth() const = 0;
		virtual uint32_t GetHeight() const = 0;
		virtual void SetSize(uint32_t width, uint32_t height) = 0;
		// Content area size in pixels (what a swapchain needs).
		virtual glm::uvec2 GetFramebufferSize() const = 0;
		// Ratio between pixels and screen coordinates the system recommends for UI (DPI scale).
		virtual glm::vec2 GetContentScale() const = 0;

		virtual const std::string& GetTitle() const = 0;
		virtual void SetTitle(std::string_view title) = 0;

		virtual CursorMode GetCursorMode() const = 0;
		virtual void SetCursorMode(CursorMode mode) = 0;

		// Borderless fullscreen on the monitor the window is mostly on; leaving fullscreen
		// restores the previous position and size.
		virtual bool IsFullscreen() const = 0;
		virtual void SetFullscreen(bool fullscreen) = 0;
		void ToggleFullscreen() { SetFullscreen(!IsFullscreen()); }

		virtual bool IsMinimized() const = 0;
		virtual bool IsFocused() const = 0;

		// The underlying GLFWwindow*.
		virtual void* GetNativeWindow() const = 0;

		// Creates the platform window. Fails when no display is available or the window system
		// refuses (the error says why).
		static Result<Scope<Window>> Create(const WindowSpecification& specification = {});
	};

}
