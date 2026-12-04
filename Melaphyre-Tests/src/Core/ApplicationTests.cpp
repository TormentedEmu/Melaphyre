#include <doctest/doctest.h>

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/Window.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace Melaphyre;

namespace {

	class RecordingLayer : public Layer
	{
	public:
		RecordingLayer(std::string name, std::vector<std::string>& log)
			: Layer(std::move(name)), m_Log(log)
		{
		}

		void OnAttach() override { m_Log.push_back(GetName() + ":attach"); }
		void OnDetach() override { m_Log.push_back(GetName() + ":detach"); }
		void OnUpdate(Timestep timestep) override
		{
			CHECK(timestep.GetSeconds() >= 0.0f);
			m_Log.push_back(GetName() + ":update");
		}
	private:
		std::vector<std::string>& m_Log;
	};

	ApplicationSpecification HeadlessSpecification(uint64_t frames)
	{
		ApplicationSpecification specification;
		specification.Name = "Test Application";
		specification.Headless = true;
		specification.FrameLimit = frames;
		return specification;
	}

}

TEST_SUITE("Application")
{
	TEST_CASE("Application: a headless run updates layers bottom-up for the frame limit")
	{
		std::vector<std::string> log;
		{
			Application application(HeadlessSpecification(3));
			CHECK_FALSE(application.HasWindow());
			application.PushLayer<RecordingLayer>("Game", log);
			application.PushOverlay<RecordingLayer>("Overlay", log);
			application.Run();
			CHECK(application.GetFrameCount() == 3);
			CHECK(application.GetExitCode() == 0);
		}

		const std::vector<std::string> expected = {
			"Game:attach",
			"Overlay:attach",
			"Game:update",
			"Overlay:update",
			"Game:update",
			"Overlay:update",
			"Game:update",
			"Overlay:update",
			"Overlay:detach",
			"Game:detach",
		};
		CHECK(log == expected);
	}

	TEST_CASE("Application: Close ends the loop and main-thread work runs once")
	{
		Application application(HeadlessSpecification(100));
		int calls = 0;
		application.SubmitToMainThread([&] {
			calls++;
			Application::Get().Close();
		});
		application.Run();
		CHECK(calls == 1);
		CHECK(application.GetFrameCount() <= 2);
	}

	TEST_CASE("Application: layers pushed during an update start on a later frame")
	{
		std::vector<std::string> log;

		class SpawningLayer : public Layer
		{
		public:
			explicit SpawningLayer(std::vector<std::string>& log)
				: Layer("Spawner"), m_Log(log)
			{
			}

			void OnUpdate(Timestep) override
			{
				if (!m_Spawned)
				{
					Application::Get().PushLayer<RecordingLayer>("Spawned", m_Log);
					m_Spawned = true;
				}
			}
		private:
			std::vector<std::string>& m_Log;
			bool m_Spawned = false;
		};

		{
			Application application(HeadlessSpecification(2));
			application.PushLayer<SpawningLayer>(log);
			application.Run();
		}
		REQUIRE(!log.empty());
		CHECK(log.front() == "Spawned:attach");
		CHECK(std::count(log.begin(), log.end(), "Spawned:update") == 1);
		CHECK(log.back() == "Spawned:detach");
	}

	TEST_CASE("Window: a GLFW window opens and closes" * doctest::skip(true))
	{
		// Opt-in (needs a display): run with --no-skip to include it.
		WindowSpecification specification;
		specification.Title = "Melaphyre window test";
		specification.Width = 320;
		specification.Height = 200;
		Result<Scope<Window>> window = Window::Create(specification);
		REQUIRE_MESSAGE(window.IsOk(), (window.IsOk() ? "" : window.GetError()));
		CHECK((*window)->GetWidth() > 0);
		(*window)->PollEvents();
	}
}
