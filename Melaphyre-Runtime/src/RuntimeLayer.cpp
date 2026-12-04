#include "RuntimeLayer.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Debug/Instrumentor.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Scene/Components.h"

namespace Melaphyre {

	RuntimeLayer::RuntimeLayer()
		: Layer("RuntimeLayer"), m_ClearColor(CameraComponent().BackgroundColor)
	{
	}

	void RuntimeLayer::OnAttach()
	{
		MP_INFO("Runtime started ({}, {})", Application::Get().HasWindow() ? "windowed" : "headless", GraphicsDevice::Exists() ? "graphics" : "no graphics");

		if (GraphicsDevice::Exists())
		{
			GraphicsDevice& device = GraphicsDevice::Get();
			RunGpuWork(device, "RuntimeLayer::OnAttach", [&]() {
				m_CommandList = device.GetDevice()->createCommandList();
			});
		}
	}

	void RuntimeLayer::OnDetach()
	{
		m_CommandList = nullptr;
		MP_INFO("Runtime shutting down");
	}

	void RuntimeLayer::OnUpdate([[maybe_unused]] Timestep timestep)
	{
		MP_PROFILE_FUNCTION();

		if (!m_CommandList || !GraphicsDevice::Exists())
			return;
		GraphicsDevice& device = GraphicsDevice::Get();
		if (!device.HasBackBuffer())
			return;

		// The display is UNORM (display-encoded), like the camera background color.
		const bool recorded = RunGpuWork(device, "RuntimeLayer::OnUpdate", [&]() {
			m_CommandList->open();
			m_CommandList->clearTextureFloat(device.GetBackBuffer(), nvrhi::AllSubresources, nvrhi::Color(m_ClearColor.r, m_ClearColor.g, m_ClearColor.b, m_ClearColor.a));
			m_CommandList->close();
		});
		if (recorded)
			device.ExecuteCommandList(m_CommandList);
	}

}
