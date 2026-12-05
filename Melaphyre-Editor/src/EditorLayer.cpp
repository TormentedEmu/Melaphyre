#include "EditorLayer.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Debug/Instrumentor.h"
#include "Melaphyre/ImGui/ImGuiLayer.h"
#include "Melaphyre/Renderer/DemoScene.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <IconsFontAwesome6.h>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>

namespace Melaphyre {

	EditorLayer::EditorLayer()
		: Layer("EditorLayer")
	{
	}

	EditorLayer::~EditorLayer() = default;

	void EditorLayer::OnAttach()
	{
		MP_PROFILE_FUNCTION();

		const Application& application = Application::Get();
		MP_INFO("Editor started ({})", application.HasWindow() ? "windowed" : "headless");

		if (application.HasWindow() && Renderer::IsInitialized())
		{
			m_Scene = CreateRendererDemoScene();
			SceneRendererSpecification specification;
			specification.EditorView = true;
			specification.DebugName = "Editor Scene View";
			m_SceneRenderer = CreateScope<SceneRenderer>(specification);
		}
	}

	void EditorLayer::OnDetach()
	{
		m_SceneRenderer.reset();
		m_Scene.reset();
		MP_INFO("Editor shutting down");
	}

	void EditorLayer::OnUpdate(Timestep timestep)
	{
		MP_PROFILE_FUNCTION();

		m_Time += timestep;
		m_DeltaTime = timestep;
		if (m_Scene)
			m_Scene->OnUpdateEditor(timestep);
	}

	void EditorLayer::OnImGuiRender()
	{
		MP_PROFILE_FUNCTION();

		DrawMenuBar();
		ImGui::DockSpaceOverViewport();
		if (m_ShowDemoWindow)
			ImGui::ShowDemoWindow(&m_ShowDemoWindow);
		if (m_ShowSceneWindow)
			DrawSceneWindow();
	}

	void EditorLayer::OnEvent([[maybe_unused]] Event& event)
	{
	}

	glm::mat4 EditorLayer::GetOrbitViewMatrix() const
	{
		const float yaw = glm::radians(m_OrbitYaw);
		const float pitch = glm::radians(m_OrbitPitch);
		const glm::vec3 offset(std::sin(yaw) * std::cos(pitch), -std::sin(pitch), std::cos(yaw) * std::cos(pitch));
		return glm::lookAtRH(m_OrbitTarget + offset * m_OrbitDistance, m_OrbitTarget, glm::vec3(0.0f, 1.0f, 0.0f));
	}

	void EditorLayer::DrawSceneWindow()
	{
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
		const bool open = ImGui::Begin(ICON_FA_CUBES "  Scene", &m_ShowSceneWindow);
		ImGui::PopStyleVar();
		auto* imguiLayer = dynamic_cast<ImGuiLayer*>(Application::Get().GetUIFrameHost());
		if (!open || !m_Scene || !m_SceneRenderer || !m_SceneRenderer->IsReady() || !imguiLayer)
		{
			if (open && (!m_SceneRenderer || !m_SceneRenderer->IsReady()))
				ImGui::TextUnformatted("The scene renderer is unavailable (see the log).");
			ImGui::End();
			return;
		}

		const ImGuiIO& io = ImGui::GetIO();
		const ImVec2 size = ImGui::GetContentRegionAvail();
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const uint32_t width = static_cast<uint32_t>(std::max(size.x * io.DisplayFramebufferScale.x, 0.0f));
		const uint32_t height = static_cast<uint32_t>(std::max(size.y * io.DisplayFramebufferScale.y, 0.0f));

		if (ImGui::IsWindowHovered())
		{
			if (ImGui::IsMouseDragging(ImGuiMouseButton_Right))
			{
				m_OrbitYaw -= io.MouseDelta.x * 0.3f;
				m_OrbitPitch = std::clamp(m_OrbitPitch - io.MouseDelta.y * 0.3f, -89.0f, 89.0f);
			}
			if (io.MouseWheel != 0.0f)
				m_OrbitDistance = std::clamp(m_OrbitDistance * std::pow(0.9f, io.MouseWheel), 1.0f, 200.0f);
			if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			{
				const uint32_t x = static_cast<uint32_t>(std::max(io.MousePos.x - origin.x, 0.0f) * io.DisplayFramebufferScale.x);
				const uint32_t y = static_cast<uint32_t>(std::max(io.MousePos.y - origin.y, 0.0f) * io.DisplayFramebufferScale.y);
				m_SceneRenderer->RequestPick(x, y, [this](std::optional<UUID> entity) {
					m_Selection.clear();
					if (entity && m_Scene && m_Scene->GetEntityByUUID(*entity))
						m_Selection.push_back(*entity);
				});
			}
		}

		if (width > 0 && height > 0)
		{
			m_SceneRenderer->SetViewportSize(width, height);
			const float aspect = static_cast<float>(width) / static_cast<float>(height);
			const RenderCamera camera = RenderCamera::Perspective(GetOrbitViewMatrix(), glm::radians(55.0f), aspect, 0.05f, 1000.0f);
			SceneRendererOptions options;
			options.ScreenText = false;
			options.Grid = true;
			options.Icons = true;
			options.Selection = m_Selection;
			options.ContentScale = imguiLayer->GetContentScale();
			options.Time = m_Time;
			options.DeltaTime = m_DeltaTime;
			m_SceneRenderer->Render(*m_Scene, camera, options);
			if (nvrhi::ITexture* output = m_SceneRenderer->GetOutputTexture())
				ImGui::Image(imguiLayer->GetRenderer().RegisterTexture(output), size);
		}

		if (!m_Selection.empty())
		{
			if (const Entity selected = m_Scene->GetEntityByUUID(m_Selection.front()))
			{
				ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f, origin.y + 8.0f));
				ImGui::Text("Selected: %s", selected.GetName().c_str());
			}
		}
		ImGui::End();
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
			ImGui::MenuItem(ICON_FA_CUBES "  Scene", nullptr, &m_ShowSceneWindow);
			ImGui::MenuItem(ICON_FA_BOOK "  ImGui Demo", nullptr, &m_ShowDemoWindow);
			ImGui::EndMenu();
		}
		ImGui::EndMainMenuBar();
	}

}
