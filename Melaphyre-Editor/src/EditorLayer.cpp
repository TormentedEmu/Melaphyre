#include "EditorLayer.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Debug/Instrumentor.h"

namespace Melaphyre {

	EditorLayer::EditorLayer()
		: Layer("EditorLayer")
	{
	}

	void EditorLayer::OnAttach()
	{
		MP_PROFILE_FUNCTION();

		const Application& application = Application::Get();
		MP_INFO("Editor started ({})", application.HasWindow() ? "windowed" : "headless");
	}

	void EditorLayer::OnDetach()
	{
		MP_INFO("Editor shutting down");
	}

	void EditorLayer::OnUpdate([[maybe_unused]] Timestep timestep)
	{
		MP_PROFILE_FUNCTION();
	}

	void EditorLayer::OnEvent([[maybe_unused]] Event& event)
	{
	}

}
