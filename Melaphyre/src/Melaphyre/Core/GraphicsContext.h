#pragma once

#include <cstdint>

namespace Melaphyre {

	// The frame hooks the Application drives on the graphics device (implemented by
	// Renderer/GraphicsDevice). Core declares the interface so it never depends on the Renderer
	// (Docs/Architecture.md §4). All functions run on the main thread and never throw.
	class GraphicsContext
	{
	public:
		virtual ~GraphicsContext() = default;

		// Starts a frame: waits until the GPU finished the frame that used the same frame-in-flight
		// slot, releases resources the GPU is done with and acquires a back buffer (windowed). Returns
		// false only when the device is lost.
		virtual bool BeginFrame() = 0;
		// Ends the frame: presents the back buffer (if one was acquired).
		virtual void EndFrame() = 0;
		// The window's framebuffer changed size (pixels); the swapchain is recreated at the next frame.
		virtual void OnFramebufferResize(uint32_t width, uint32_t height) = 0;
		// Blocks until the GPU is idle (before shutdown or before releasing resources in bulk).
		virtual void WaitIdle() = 0;
		// The device was lost (GPU reset or out of memory); the application must shut down.
		virtual bool IsLost() const = 0;
	};

}
