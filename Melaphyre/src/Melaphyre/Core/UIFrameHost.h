#pragma once

namespace Melaphyre {

	// The immediate-mode UI frame the Application wraps around Layer::OnImGuiRender() (implemented by
	// ImGui/ImGuiLayer). Core declares the interface so it never depends on the ImGui module.
	class UIFrameHost
	{
	public:
		virtual ~UIFrameHost() = default;

		// Starts a UI frame (input, display size, NewFrame).
		virtual void BeginUIFrame() = 0;
		// Finishes the UI frame: updates UI textures on the GPU (every frame) and draws the UI into
		// the back buffer when one was acquired.
		virtual void EndUIFrame() = 0;
	};

}
