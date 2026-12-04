#include <doctest/doctest.h>

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/GraphicsContext.h"
#include "Melaphyre/Core/UIFrameHost.h"

#include <string>
#include <vector>

using namespace Melaphyre;

namespace {

	// Records the frame hooks the application calls, in order.
	class RecordingGraphicsContext : public GraphicsContext
	{
	public:
		explicit RecordingGraphicsContext(std::vector<std::string>& log)
			: m_Log(log)
		{
		}

		bool BeginFrame() override
		{
			m_Log.push_back("BeginFrame");
			if (LoseDeviceInBeginFrame)
				Lost = true;
			return !Lost;
		}

		void EndFrame() override { m_Log.push_back("EndFrame"); }
		void OnFramebufferResize(uint32_t, uint32_t) override { m_Log.push_back("Resize"); }
		void WaitIdle() override { m_Log.push_back("WaitIdle"); }
		bool IsLost() const override { return Lost; }

		bool Lost = false;
		bool LoseDeviceInBeginFrame = false;
	private:
		std::vector<std::string>& m_Log;
	};

	class RecordingUIFrameHost : public UIFrameHost
	{
	public:
		explicit RecordingUIFrameHost(std::vector<std::string>& log)
			: m_Log(log)
		{
		}

		void BeginUIFrame() override { m_Log.push_back("BeginUIFrame"); }
		void EndUIFrame() override { m_Log.push_back("EndUIFrame"); }
	private:
		std::vector<std::string>& m_Log;
	};

	class FrameLayer : public Layer
	{
	public:
		FrameLayer(std::string name, std::vector<std::string>& log)
			: Layer(std::move(name)), m_Log(log)
		{
		}

		void OnUpdate(Timestep) override { m_Log.push_back(GetName() + ":update"); }
		void OnImGuiRender() override { m_Log.push_back(GetName() + ":ui"); }
	private:
		std::vector<std::string>& m_Log;
	};

	ApplicationSpecification HeadlessFrames(uint64_t frames)
	{
		ApplicationSpecification specification;
		specification.Name = "Frame Test";
		specification.Headless = true;
		specification.FrameLimit = frames;
		return specification;
	}

}

TEST_SUITE("Application")
{
	TEST_CASE("Application: the graphics context and the UI host wrap the layers every frame")
	{
		std::vector<std::string> log;
		RecordingGraphicsContext graphics(log);
		RecordingUIFrameHost ui(log);
		{
			Application application(HeadlessFrames(1));
			application.SetGraphicsContext(&graphics);
			application.SetUIFrameHost(&ui);
			CHECK(application.GetGraphicsContext() == &graphics);
			CHECK(application.GetUIFrameHost() == &ui);
			application.PushLayer<FrameLayer>("Game", log);
			application.PushOverlay<FrameLayer>("Overlay", log);
			application.Run();
			CHECK(application.GetExitCode() == 0);
			log.push_back("destroy");
		}

		const std::vector<std::string> expected = {
			"BeginFrame",
			"Game:update",
			"Overlay:update",
			"BeginUIFrame",
			"Game:ui",
			"Overlay:ui",
			"EndUIFrame",
			"EndFrame",
			"WaitIdle", // after the loop, before layers detach
			"destroy",
			"WaitIdle", // the destructor waits again before detaching the layers
		};
		CHECK(log == expected);
	}

	TEST_CASE("Application: without a UI host OnImGuiRender is not called")
	{
		std::vector<std::string> log;
		RecordingGraphicsContext graphics(log);
		{
			Application application(HeadlessFrames(2));
			application.SetGraphicsContext(&graphics);
			application.PushLayer<FrameLayer>("Game", log);
			application.Run();
			application.SetGraphicsContext(nullptr);
		}

		const std::vector<std::string> expected = { "BeginFrame", "Game:update", "EndFrame", "BeginFrame", "Game:update", "EndFrame", "WaitIdle" };
		CHECK(log == expected);
	}

	TEST_CASE("Application: a lost device ends the loop with exit code 1")
	{
		std::vector<std::string> log;
		RecordingGraphicsContext graphics(log);
		graphics.LoseDeviceInBeginFrame = true;
		{
			Application application(HeadlessFrames(10));
			application.SetGraphicsContext(&graphics);
			application.PushLayer<FrameLayer>("Game", log);
			application.Run();
			CHECK(application.GetExitCode() == 1);
			CHECK_FALSE(application.IsRunning());
			CHECK(application.GetFrameCount() == 1);
			application.SetGraphicsContext(nullptr);
		}

		// The frame whose BeginFrame lost the device records nothing and presents nothing.
		const std::vector<std::string> expected = { "BeginFrame", "WaitIdle" };
		CHECK(log == expected);
	}

	TEST_CASE("Application: layers run without a graphics context")
	{
		std::vector<std::string> log;
		{
			Application application(HeadlessFrames(1));
			CHECK(application.GetGraphicsContext() == nullptr);
			application.PushLayer<FrameLayer>("Game", log);
			application.Run();
		}
		CHECK(log == std::vector<std::string>{ "Game:update" });
	}
}
