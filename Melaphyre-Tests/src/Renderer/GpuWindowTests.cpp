#include <doctest/doctest.h>

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Engine/Engine.h"
#include "Melaphyre/ImGui/ImGuiLayer.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Renderer/GpuTestEnvironment.h"

#include <imgui.h>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	struct WindowRunResults
	{
		uint64_t Presents = 0;
		uint64_t SwapchainRecreations = 0;
		uint64_t ValidationMessages = 0;
		bool SawBackBuffer = false;
	};

	// Drives a windowed run: the ImGui demo every frame, two resizes and a VSync round trip.
	class WindowStressLayer : public Layer
	{
	public:
		explicit WindowStressLayer(WindowRunResults& results)
			: Layer("WindowStressLayer"), m_Results(results)
		{
		}

		void OnUpdate(Timestep) override
		{
			Application& application = Application::Get();
			GraphicsDevice& device = GraphicsDevice::Get();
			m_Results.SawBackBuffer = m_Results.SawBackBuffer || device.HasBackBuffer();
			switch (m_Frame++)
			{
				case 30:
					// Swapchain images have no TRANSFER_SRC usage: refused instead of a validation error.
					if (device.HasBackBuffer())
						CHECK_FALSE(device.ReadbackTexture(device.GetBackBuffer()));
					break;
				case 60: application.GetWindow().SetSize(800, 450); break;
				case 90: device.SetVSync(false); break;
				case 120: application.GetWindow().SetSize(500, 300); break;
				case 150: device.SetVSync(true); break;
				default: break;
			}
		}

		void OnImGuiRender() override
		{
			ImGui::DockSpaceOverViewport();
			ImGui::ShowDemoWindow();
		}

		void OnDetach() override
		{
			// The ImGui layer (an overlay) has detached already; the device still exists.
			GraphicsDevice& device = GraphicsDevice::Get();
			device.WaitIdle();
			m_Results.Presents = device.GetPresentCount();
			m_Results.SwapchainRecreations = device.GetSwapchainRecreateCount();
			m_Results.ValidationMessages = device.GetValidationStats().GetTotal();
		}
	private:
		WindowRunResults& m_Results;
		uint32_t m_Frame = 0;
	};

	// The test process runs the engine without graphics; this test restarts it with a window and
	// restores it afterwards, whatever happens.
	class EngineRestart
	{
	public:
		EngineRestart() { Engine::Shutdown(); }

		~EngineRestart()
		{
			EngineSpecification engine;
			engine.Headless = true;
			engine.Graphics = false;
			const Result<void> restarted = Engine::Initialize(engine);
			CHECK(restarted.IsOk());
		}
	};

}

// Opt-in (needs a desktop session): Melaphyre-Tests --test-suite=GPU-Window --no-skip
TEST_SUITE("GPU-Window")
{
	TEST_CASE("GPU window: the swapchain presents through resizes and VSync changes" * doctest::skip(true) * doctest::timeout(120))
	{
		REQUIRE(GpuTestEnvironment::SuspendDevice());
		WindowRunResults results;
		{
			EngineRestart restart;

			ApplicationSpecification specification;
			specification.Name = "Melaphyre GPU Window Test";
			specification.WindowWidth = 640;
			specification.WindowHeight = 360;
			specification.FrameLimit = 180;
			Application application(specification);
			REQUIRE(application.HasWindow());

			EngineSpecification engine;
			engine.Headless = true; // no audio device; the window still gets a swapchain
			engine.GraphicsValidation = true;
			application.PushLayer<EngineLayer>(engine);
			REQUIRE(GraphicsDevice::Exists());
			CHECK_FALSE(GraphicsDevice::Get().IsHeadless());

			application.PushOverlay<ImGuiLayer>(ImGuiLayerSpecification());
			application.PushLayer<WindowStressLayer>(results);
			application.Run();
			CHECK(application.GetExitCode() == 0);
		}

		CHECK(results.SawBackBuffer);
		CHECK(results.Presents >= 100);
		CHECK(results.SwapchainRecreations >= 2);
		CHECK(results.ValidationMessages == 0);
	}
}
