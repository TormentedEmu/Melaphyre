#include "ProjectLauncherPanel.h"

#include "Commands/CommandRegistry.h"
#include "Editor/EditorContext.h"
#include "UI/EditorUI.h"
#include "UI/FileDialog.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/PlatformDetection.h"

#include <imgui_stdlib.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace Melaphyre {

	ProjectLauncherPanel::ProjectLauncherPanel(EditorUI& ui)
		: m_UI(ui)
	{
#ifdef MP_PLATFORM_WINDOWS
		const std::optional<std::string> home = Platform::GetEnv("USERPROFILE");
#else
		const std::optional<std::string> home = Platform::GetEnv("HOME");
#endif
		m_Location = home ? FileSystem::ToUTF8(FileSystem::FromUTF8(*home) / "Melaphyre Projects") : std::string();
	}

	void ProjectLauncherPanel::OpenProject(const std::string& path)
	{
		const CommandResult result = m_UI.Execute("project.open", Json{ { "path", path }, { "unsavedChanges", "discard" } });
		if (result.IsOk())
		{
			m_Error.clear();
			m_UI.GetPreferences().AddRecentProject(path);
			m_UI.SavePreferences();
		}
		else
		{
			m_Error = result.GetError().Message;
		}
	}

	void ProjectLauncherPanel::CreateProject(const std::string& folder, const std::string& name, const std::string& projectTemplate)
	{
		const std::string path = FileSystem::ToUTF8(FileSystem::FromUTF8(folder) / FileSystem::FromUTF8(name));
		const CommandResult result = m_UI.Execute("project.create", Json{ { "path", path }, { "name", name }, { "template", projectTemplate }, { "unsavedChanges", "discard" } });
		if (result.IsOk())
		{
			m_Error.clear();
			m_UI.GetPreferences().AddRecentProject(path);
			m_UI.SavePreferences();
		}
		else
		{
			m_Error = result.GetError().Message;
		}
	}

	void ProjectLauncherPanel::Draw()
	{
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		ImGui::SetNextWindowPos(viewport->WorkPos);
		ImGui::SetNextWindowSize(viewport->WorkSize);
		ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::AppBg);
		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus;
		ImGui::Begin("##ProjectLauncher", nullptr, flags);
		ImGui::PopStyleColor();

		const float scale = ImGui::GetStyle().FontScaleDpi;
		const ImVec2 cardSize(std::min(860.0f * scale, viewport->WorkSize.x - 40.0f), std::min(520.0f * scale, viewport->WorkSize.y - 40.0f));
		ImGui::SetCursorPos(ImVec2((viewport->WorkSize.x - cardSize.x) * 0.5f, (viewport->WorkSize.y - cardSize.y) * 0.5f));
		ImGui::PushStyleColor(ImGuiCol_ChildBg, Theme::PanelBg);
		ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f * scale);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24.0f * scale, 20.0f * scale));
		ImGui::BeginChild("card", cardSize, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders);

		ImGui::PushFont(m_UI.GetFonts().Bold, ImGui::GetStyle().FontSizeBase * 1.7f);
		ImGui::TextUnformatted("Melaphyre");
		ImGui::PopFont();
		ImGui::TextDisabled("Open a project or create a new one");
		ImGui::Spacing();
		Widgets::Divider();
		ImGui::Spacing();

		// Recent projects on the left, actions on the right.
		ImGui::BeginChild("recent", ImVec2(cardSize.x * 0.55f, -ImGui::GetFrameHeightWithSpacing()), ImGuiChildFlags_None);
		Widgets::SectionTitle("Recent Projects");
		std::vector<std::string> recent = m_UI.GetPreferences().RecentProjects;
		if (recent.empty())
			ImGui::TextDisabled("No recent projects");
		for (const std::string& path : recent)
		{
			ImGui::PushID(path.c_str());
			const std::filesystem::path folder = FileSystem::FromUTF8(path);
			const bool exists = FileSystem::Exists(folder);
			const ImVec2 rowStart = ImGui::GetCursorScreenPos();
			if (ImGui::Selectable("##project", false, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_AllowOverlap, ImVec2(0.0f, ImGui::GetTextLineHeight() * 2.2f)) && exists)
				OpenProject(path);
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			drawList->AddText(ImVec2(rowStart.x + 6.0f, rowStart.y + 2.0f), Theme::ToU32(exists ? Theme::Text : Theme::TextDisabled), fmt::format("{}  {}", Icons::Project, FileSystem::ToUTF8(folder.filename())).c_str());
			drawList->AddText(ImVec2(rowStart.x + 6.0f, rowStart.y + ImGui::GetTextLineHeight() * 1.1f), Theme::ToU32(Theme::TextDisabled), exists ? path.c_str() : fmt::format("{} (missing)", path).c_str());
			if (ImGui::BeginPopupContextItem("RecentMenu"))
			{
				if (ImGui::MenuItem("Remove from List"))
				{
					m_UI.GetPreferences().RemoveRecentProject(path);
					m_UI.SavePreferences();
				}
				ImGui::EndPopup();
			}
			ImGui::PopID();
		}
		ImGui::EndChild();
		ImGui::SameLine();

		ImGui::BeginChild("actions", ImVec2(0.0f, -ImGui::GetFrameHeightWithSpacing()), ImGuiChildFlags_None);
		Widgets::SectionTitle("New Project");
		ImGui::TextUnformatted("Name");
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputText("##name", &m_Name);
		ImGui::TextUnformatted("Location");
		ImGui::SetNextItemWidth(-(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x));
		ImGui::InputText("##location", &m_Location);
		ImGui::SameLine();
		if (Widgets::IconButton("browse", Icons::FolderOpen, false, "Choose a folder"))
		{
			FileDialogSpecification dialog;
			dialog.Mode = FileDialogMode::SelectFolder;
			dialog.Title = "Project Location";
			dialog.InitialDirectory = FileSystem::FromUTF8(m_Location);
			m_UI.GetFileDialog().Open(dialog, [this](const std::filesystem::path& path) { m_Location = FileSystem::ToUTF8(path); });
		}
		ImGui::TextUnformatted("Template");
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::BeginCombo("##template", ProjectTemplates[m_Template].Label))
		{
			for (size_t i = 0; i < ProjectTemplates.size(); i++)
			{
				if (ImGui::Selectable(ProjectTemplates[i].Label, m_Template == i))
					m_Template = i;
			}
			ImGui::EndCombo();
		}
		ImGui::Spacing();
		ImGui::PushStyleColor(ImGuiCol_Button, Theme::Accent);
		const std::string validation = m_Name.empty() ? std::string("Enter a name") : FileDialogModel::ValidateFileName(m_Name);
		ImGui::BeginDisabled(!validation.empty() || m_Location.empty());
		if (ImGui::Button(fmt::format("{}  Create Project", Icons::Add).c_str(), ImVec2(-FLT_MIN, ImGui::GetFrameHeight() * 1.3f)))
			CreateProject(m_Location, m_Name, ProjectTemplates[m_Template].Name);
		ImGui::EndDisabled();
		ImGui::PopStyleColor();
		if (!validation.empty() && !m_Name.empty())
			ImGui::TextColored(Theme::Warning, "%s", validation.c_str());
		ImGui::Spacing();
		Widgets::SectionTitle("Open");
		if (ImGui::Button(fmt::format("{}  Open Project...", Icons::FolderOpen).c_str(), ImVec2(-FLT_MIN, ImGui::GetFrameHeight() * 1.3f)))
			m_UI.OpenProjectDialog();
		ImGui::EndChild();

		if (!m_Error.empty())
			ImGui::TextColored(Theme::Error, "%s %s", Icons::Error, m_Error.c_str());
		ImGui::EndChild();
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor();
		ImGui::End();
	}

}
