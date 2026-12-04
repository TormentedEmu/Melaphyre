#include "EditorLayer.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Debug/Instrumentor.h"

#include <IconsFontAwesome6.h>
#include <imgui.h>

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

	void EditorLayer::OnImGuiRender()
	{
		MP_PROFILE_FUNCTION();

		DrawMenuBar();
		ImGui::DockSpaceOverViewport();
		if (m_ShowDemoWindow)
			ImGui::ShowDemoWindow(&m_ShowDemoWindow);
	}

	void EditorLayer::OnEvent([[maybe_unused]] Event& event)
	{
	}

	void EditorLayer::DrawMenuBar()
	{
		if (!ImGui::BeginMainMenuBar())
			return;

		if (ImGui::BeginMenu("File"))
		{
			if (ImGui::MenuItem(ICON_FA_RIGHT_FROM_BRACKET "  Exit"))
				Application::Get().Close();
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("View"))
		{
			ImGui::MenuItem(ICON_FA_BOOK "  ImGui Demo", nullptr, &m_ShowDemoWindow);
			ImGui::EndMenu();
		}
		ImGui::EndMainMenuBar();
	}

}
