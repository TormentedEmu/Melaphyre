#include "BuildPanel.h"

#include "Commands/CommandRegistry.h"
#include "Editor/EditorContext.h"
#include "Export/GameExporter.h"
#include "UI/EditorUI.h"
#include "UI/FileDialog.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"

#include <imgui_stdlib.h>
#include <spdlog/fmt/fmt.h>

#include <utility>

namespace Melaphyre {

	BuildPanel::BuildPanel(EditorUI& ui)
		: EditorPanel(ui, "Build", "Build", Icons::Build, false)
	{
	}

	std::string BuildPanel::GetDefaultOutputDirectory(const std::filesystem::path& projectDirectory)
	{
		std::filesystem::path project = projectDirectory;
		if (!project.has_filename())
			project = project.parent_path();
		return FileSystem::ToUTF8(project.parent_path() / FileSystem::FromUTF8(FileSystem::ToUTF8(project.filename()) + " Build"));
	}

	void BuildPanel::SyncProject()
	{
		const EditorContext& editor = GetUI().GetEditor();
		const std::filesystem::path project = editor.HasProject() ? editor.GetProjectDirectory() : std::filesystem::path();
		if (project == m_Project)
			return;
		m_Project = project;
		if (const auto chosen = m_ChosenOutputs.find(project); chosen != m_ChosenOutputs.end())
			m_OutputDirectory = chosen->second;
		else if (!project.empty())
			m_OutputDirectory = GetDefaultOutputDirectory(project);
		else
			m_OutputDirectory.clear();
		m_LastResult = Json();
		m_LastError.clear();
		m_LastErrorData = Json();
	}

	void BuildPanel::SetOutputDirectory(std::string directory)
	{
		SyncProject();
		m_OutputDirectory = std::move(directory);
		if (!m_Project.empty())
			m_ChosenOutputs[m_Project] = m_OutputDirectory;
	}

	const std::string& BuildPanel::GetOutputDirectory()
	{
		SyncProject();
		return m_OutputDirectory;
	}

	void BuildPanel::Build(bool run)
	{
		// Also from the menu and Ctrl+B while the window is closed: the folder must be this project's.
		SyncProject();
		Json params = Json{ { "outputDir", m_OutputDirectory }, { "configuration", m_Configuration == 0 ? "Dist" : "Release" }, { "clean", m_Clean }, { "bundleDotNet", m_BundleDotNet }, { "verify", m_Verify }, { "verifyFrames", m_VerifyFrames } };
		// The registry answers for commands it does not know yet with a clear error, shown below.
		const CommandResult result = GetUI().Execute("build.export", params);
		m_LastResult = Json();
		m_LastError.clear();
		m_LastErrorData = Json();
		if (!result.IsOk())
		{
			m_LastError = result.GetError().Message;
			m_LastErrorData = result.GetError().Data;
			GetUI().GetEditor().GetNotifications().Post({ NotificationSeverity::Error, "Build failed", m_LastError, 0.0f, {}, false });
			return;
		}
		m_LastResult = result.GetValue();
		GetUI().GetEditor().GetNotifications().Post({ NotificationSeverity::Success, "Build finished", m_LastResult.value("outputDir", std::string()), 0.0f, {}, false });
		if (run)
			GetUI().Run("build.run", Json{ { "executable", m_LastResult.value("executable", std::string()) } });
	}

	void BuildPanel::OnDraw()
	{
		EditorContext& editor = GetUI().GetEditor();
		if (!editor.HasProject())
		{
			Widgets::EmptyState(Icons::Build, "No project", "Open a project to build it");
			return;
		}
		SyncProject();

		Widgets::SectionTitle("Export");
		if (Widgets::BeginProperties("build"))
		{
			Widgets::PropertyLabel("Output Folder", "Outside the project: missing, empty, or an earlier export");
			ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
			std::string output = m_OutputDirectory;
			if (ImGui::InputText("##output", &output))
				SetOutputDirectory(std::move(output));
			ImGui::SameLine();
			if (Widgets::IconButton("browse", Icons::FolderOpen, false, "Choose a folder"))
			{
				FileDialogSpecification dialog;
				dialog.Mode = FileDialogMode::SelectFolder;
				dialog.Title = "Build Output Folder";
				dialog.InitialDirectory = editor.GetProjectDirectory().parent_path();
				// The project may change before the dialog closes: the choice belongs to the one it was made for.
				const std::filesystem::path project = m_Project;
				auto onChosen = [this, project](const std::filesystem::path& path) {
					m_ChosenOutputs[project] = FileSystem::ToUTF8(path);
					if (project == m_Project)
						m_OutputDirectory = FileSystem::ToUTF8(path);
				};
				GetUI().GetFileDialog().Open(dialog, onChosen);
			}
			Widgets::PropertyLabel("Configuration", "Dist: optimized, logs to a file only. Release: optimized with logs");
			ImGui::Combo("##configuration", &m_Configuration, "Dist\0Release\0");
			Widgets::PropertyLabel("Clean Output Folder", "Empty an earlier export first");
			ImGui::Checkbox("##clean", &m_Clean);
			Widgets::PropertyLabel("Bundle .NET Runtime", "For games with C# plugins: ship the runtime (about 80 MB), so players need not install it");
			ImGui::Checkbox("##bundleDotNet", &m_BundleDotNet);
			Widgets::PropertyLabel("Verify After Build", "Run the game headless and report failures");
			ImGui::Checkbox("##verify", &m_Verify);
			Widgets::PropertyLabel("Verification Frames");
			ImGui::BeginDisabled(!m_Verify);
			// Every count the export accepts; a long run is a few clicks away on a logarithmic slider.
			Widgets::SliderField("##frames", &m_VerifyFrames, 1, static_cast<int>(GameExporter::MaxVerifyFrames), "%d", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
			m_VerifyFramesRect = std::pair<ImVec2, ImVec2>(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
			ImGui::EndDisabled();
			Widgets::EndProperties();
		}
		ImGui::Spacing();
		const float width = 140.0f * ImGui::GetStyle().FontScaleDpi;
		ImGui::BeginDisabled(editor.IsPlaying() || m_OutputDirectory.empty());
		ImGui::PushStyleColor(ImGuiCol_Button, Theme::Accent);
		if (ImGui::Button(fmt::format("{}  Build", Icons::Build).c_str(), ImVec2(width, 0.0f)))
			Build(false);
		ImGui::PopStyleColor();
		ImGui::SameLine();
		if (ImGui::Button(fmt::format("{}  Build And Run", Icons::Play).c_str(), ImVec2(width, 0.0f)))
			Build(true);
		ImGui::EndDisabled();
		if (editor.IsPlaying())
			ImGui::TextDisabled("Stop play mode to build.");
		if (editor.IsSceneDirty())
			ImGui::TextColored(Theme::Warning, "%s The open scene has unsaved changes; the build uses the saved files.", Icons::Warning);

		if (!m_LastError.empty())
		{
			Widgets::SectionTitle("Last Build");
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::Error);
			ImGui::TextWrapped("%s %s", Icons::Error, m_LastError.c_str());
			ImGui::PopStyleColor();
			if (const std::optional<std::string> hint = JsonUtils::GetString(m_LastErrorData, "hint"))
				ImGui::TextWrapped("%s", hint->c_str());
			if (const Json* log = JsonUtils::Find(m_LastErrorData, "log"); log && log->is_array())
			{
				std::string text;
				for (const Json& line : *log)
					text += (line.is_string() ? line.get<std::string>() : JsonUtils::Dump(line)) + "\n";
				ImGui::PushFont(GetUI().GetFonts().Mono, 0.0f);
				ImGui::InputTextMultiline("##log", &text, ImVec2(-FLT_MIN, 200.0f * ImGui::GetStyle().FontScaleDpi), ImGuiInputTextFlags_ReadOnly);
				ImGui::PopFont();
			}
		}
		else if (m_LastResult.is_object())
		{
			Widgets::SectionTitle("Last Build");
			ImGui::TextColored(Theme::Success, "%s Exported %s", Icons::Success, m_LastResult.value("executable", std::string()).c_str());
			ImGui::TextDisabled("%.1f MB, %d files, %.1f s", static_cast<double>(m_LastResult.value("sizeBytes", 0ull)) / (1024.0 * 1024.0), m_LastResult.value("fileCount", 0), m_LastResult.value("durationSeconds", 0.0));
			if (const Json* assets = JsonUtils::Find(m_LastResult, "assets"); assets && assets->contains("largest"))
			{
				if (ImGui::TreeNode("Largest assets"))
				{
					for (const Json& asset : (*assets)["largest"])
						ImGui::Text("%8.2f MB  %s", static_cast<double>(asset.value("bytes", 0ull)) / (1024.0 * 1024.0), asset.value("path", std::string()).c_str());
					ImGui::TreePop();
				}
			}
			if (ImGui::Button(fmt::format("{}  Show in Explorer", Icons::External).c_str()))
			{
				if (Result<void> revealed = Platform::RevealInFileBrowser(FileSystem::FromUTF8(m_LastResult.value("executable", std::string()))); revealed.IsError())
					GetUI().GetEditor().GetNotifications().Post({ NotificationSeverity::Warning, "Cannot show the build", revealed.GetError(), 0.0f, {}, true });
			}
		}
	}

}
