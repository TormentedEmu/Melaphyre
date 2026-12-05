#include "RuntimeLayer.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Debug/Instrumentor.h"
#include "Melaphyre/Renderer/DemoScene.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

namespace Melaphyre {

	RuntimeLayer::RuntimeLayer(bool demoScene)
		: Layer("RuntimeLayer"), m_ClearColor(CameraComponent().BackgroundColor), m_DemoScene(demoScene)
	{
	}

	RuntimeLayer::~RuntimeLayer() = default;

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
		if (m_DemoScene)
			SetScene(CreateRendererDemoScene());
	}

	void RuntimeLayer::OnDetach()
	{
		m_Renderer.reset();
		m_Scene.reset();
		m_CommandList = nullptr;
		MP_INFO("Runtime shutting down");
	}

	void RuntimeLayer::SetScene(Ref<Scene> scene)
	{
		m_Scene = std::move(scene);
		if (m_Scene && !m_Renderer && Renderer::IsInitialized())
		{
			SceneRendererSpecification specification;
			specification.DebugName = "Runtime";
			m_Renderer = CreateScope<SceneRenderer>(specification);
		}
	}

	void RuntimeLayer::OnUpdate(Timestep timestep)
	{
		MP_PROFILE_FUNCTION();

		m_Time += timestep;
		if (m_Scene)
		{
			if (m_Scene->IsRunning())
				m_Scene->OnUpdateRuntime(timestep);
			else
				m_Scene->OnUpdateEditor(timestep);
		}
		if (!m_CommandList || !GraphicsDevice::Exists())
			return;

		GraphicsDevice& device = GraphicsDevice::Get();
		// A minimized window has no back buffer: nothing would be shown.
		const bool visible = !Application::Get().HasWindow() || device.HasBackBuffer();
		if (m_Scene && m_Renderer && m_Renderer->IsReady() && visible)
		{
			// Windowed: the swapchain's size; headless: the renderer keeps its own (offscreen).
			if (device.HasBackBuffer())
				m_Renderer->SetViewportSize(device.GetBackBufferWidth(), device.GetBackBufferHeight());
			SceneRendererOptions options;
			options.Time = m_Time;
			options.DeltaTime = timestep;
			options.ContentScale = Application::Get().HasWindow() ? Application::Get().GetWindow().GetContentScale().x : 1.0f;
			m_Renderer->Render(*m_Scene, options);
		}
		Present();
	}

	void RuntimeLayer::Present()
	{
		GraphicsDevice& device = GraphicsDevice::Get();
		if (!device.HasBackBuffer())
			return;

		// The display is UNORM (display-encoded), like the camera background colour and the renderer's output.
		const bool recorded = RunGpuWork(device, "RuntimeLayer::Present", [&]() {
			m_CommandList->open();
			if (m_Renderer && m_Renderer->GetOutputTexture() && m_Scene)
				m_Renderer->BlitOutput(m_CommandList, device.GetBackBufferFramebuffer());
			else
				m_CommandList->clearTextureFloat(device.GetBackBuffer(), nvrhi::AllSubresources, nvrhi::Color(m_ClearColor.r, m_ClearColor.g, m_ClearColor.b, m_ClearColor.a));
			m_CommandList->close();
		});
		if (recorded)
			device.ExecuteCommandList(m_CommandList);
	}

}
