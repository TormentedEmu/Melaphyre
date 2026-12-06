#include "LayoutManager.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"

#include <imgui_internal.h>

#include <algorithm>

namespace Melaphyre {

	namespace {

		// Dock-node flags are split into public and private enums: combine them as integers (C++20
		// deprecates mixing enumeration types, Docs/Design/Editor.md §24).
		ImGuiDockNodeFlags DockSpaceNodeFlags()
		{
			return static_cast<ImGuiDockNodeFlags>(ImGuiDockNodeFlags_DockSpace);
		}

		// Marks the layout format in the ini, so a file written by another version builds Default.
		constexpr const char* LayoutSectionVersion = "Version=1";

		// Where utility windows open, as a fraction of the work area's height: the top of the first one.
		constexpr float CascadeTop = 0.1f;

		// Whether windows are docked in a dock node: the live ones, or the loaded settings of windows
		// that were not created yet (windows dock into their saved node when they first begin).
		bool HasDockedWindows(const ImGuiDockNode& node)
		{
			if (!node.Windows.empty())
				return true;
			ImGuiContext& context = *ImGui::GetCurrentContext();
			for (ImGuiWindowSettings* settings = context.SettingsWindows.begin(); settings; settings = context.SettingsWindows.next_chunk(settings))
			{
				if (!settings->WantDelete && settings->DockId == node.ID)
					return true;
			}
			return false;
		}

	}

	LayoutManager::LayoutManager(WindowNameResolver resolver)
		: m_Resolver(std::move(resolver))
	{
	}

	ImGuiID LayoutManager::GetDockSpaceId()
	{
		return ImHashStr("MelaphyreDockSpace");
	}

	const std::vector<std::string>& LayoutManager::GetPresetNames()
	{
		static const std::vector<std::string> s_Presets = { "Default", "Tall", "Wide", "2 by 3" };
		return s_Presets;
	}

	std::vector<std::string> LayoutManager::GetPresetPanels(std::string_view preset)
	{
		if (preset == "2 by 3")
			return { "Scene", "Game", "Hierarchy", "Project", "Inspector", "Console" };
		return { "Scene", "Game", "Hierarchy", "Inspector", "Project", "Console" };
	}

	FloatingWindowRect LayoutManager::GetCascadeRect(ImVec2 workPos, ImVec2 workSize, ImVec2 size, int slot, float step)
	{
		// The work area is zero-sized on a window's first frames: every size stays at least a pixel.
		const ImVec2 area(std::max(workSize.x, 1.0f), std::max(workSize.y, 1.0f));
		FloatingWindowRect rect;
		rect.Size = ImVec2(std::min(std::max(size.x, 1.0f), area.x), std::min(std::max(size.y, 1.0f), area.y));
		const float offset = std::max(step, 0.0f) * static_cast<float>(std::max(slot, 0));
		const ImVec2 last(workPos.x + area.x - rect.Size.x, workPos.y + area.y - rect.Size.y);
		// Centred across; down, every window starts on the same line whatever its height, so each step of
		// the cascade leaves the title bars above it in view.
		rect.Position.x = std::min(workPos.x + (area.x - rect.Size.x) * 0.5f + offset, last.x);
		rect.Position.y = std::min(workPos.y + area.y * CascadeTop + offset, last.y);
		return rect;
	}

	Result<void> LayoutManager::RequestPreset(std::string_view name)
	{
		const std::vector<std::string>& presets = GetPresetNames();
		if (std::find(presets.begin(), presets.end(), name) == presets.end())
			return Error("there is no layout named '{}'", name);
		m_Pending = std::string(name);
		return {};
	}

	std::optional<std::string> LayoutManager::ApplyPending(ImVec2 workSize)
	{
		if (!m_Pending || workSize.x < 64.0f || workSize.y < 64.0f)
			return std::nullopt;
		const std::string preset = *m_Pending;
		m_Pending.reset();
		Build(preset, workSize);
		return preset;
	}

	void LayoutManager::Dock(std::string_view panelId, ImGuiID node)
	{
		const std::string name = m_Resolver(panelId);
		if (!name.empty())
			ImGui::DockBuilderDockWindow(name.c_str(), node);
	}

	void LayoutManager::Build(std::string_view preset, ImVec2 workSize)
	{
		const ImGuiID dockspace = GetDockSpaceId();
		ImGui::DockBuilderRemoveNode(dockspace);
		ImGui::DockBuilderAddNode(dockspace, DockSpaceNodeFlags());
		ImGui::DockBuilderSetNodeSize(dockspace, workSize);

		ImGuiID first = 0;
		ImGuiID second = 0;
		ImGuiID third = 0;
		ImGuiID fourth = 0;
		ImGuiID fifth = 0;
		ImGuiID sixth = 0;
		if (preset == "Tall")
		{
			// Hierarchy + Project + Console tabbed left, Scene/Game full height centre, Inspector right.
			ImGui::DockBuilderSplitNode(dockspace, ImGuiDir_Right, 0.24f, &first, &second);
			ImGui::DockBuilderSplitNode(second, ImGuiDir_Left, 0.26f, &third, &fourth);
			ImGui::DockBuilderSplitNode(third, ImGuiDir_Down, 0.5f, &fifth, &sixth);
			Dock("Inspector", first);
			Dock("Scene", fourth);
			Dock("Game", fourth);
			Dock("Hierarchy", sixth);
			Dock("Project", fifth);
			Dock("Console", fifth);
		}
		else if (preset == "Wide")
		{
			// Project/Console across the bottom, Hierarchy and Inspector tabbed right.
			ImGui::DockBuilderSplitNode(dockspace, ImGuiDir_Down, 0.3f, &first, &second);
			ImGui::DockBuilderSplitNode(second, ImGuiDir_Right, 0.25f, &third, &fourth);
			Dock("Project", first);
			Dock("Console", first);
			Dock("Hierarchy", third);
			Dock("Inspector", third);
			Dock("Scene", fourth);
			Dock("Game", fourth);
		}
		else if (preset == "2 by 3")
		{
			// Scene above Game on the left, Hierarchy above Project in the middle, Inspector right.
			ImGui::DockBuilderSplitNode(dockspace, ImGuiDir_Right, 0.24f, &first, &second);
			ImGui::DockBuilderSplitNode(second, ImGuiDir_Right, 0.3f, &third, &fourth);
			ImGui::DockBuilderSplitNode(fourth, ImGuiDir_Down, 0.5f, &fifth, &sixth);
			ImGuiID hierarchy = 0;
			ImGuiID project = 0;
			ImGui::DockBuilderSplitNode(third, ImGuiDir_Down, 0.5f, &project, &hierarchy);
			Dock("Inspector", first);
			Dock("Scene", sixth);
			Dock("Game", fifth);
			Dock("Hierarchy", hierarchy);
			Dock("Project", project);
			Dock("Console", project);
		}
		else
		{
			// Default (Unity 6): Inspector right over the full height, Project/Console under Hierarchy
			// and Scene, Hierarchy left of Scene/Game.
			ImGui::DockBuilderSplitNode(dockspace, ImGuiDir_Right, 0.24f, &first, &second);
			ImGui::DockBuilderSplitNode(second, ImGuiDir_Down, 0.32f, &third, &fourth);
			ImGui::DockBuilderSplitNode(fourth, ImGuiDir_Left, 0.22f, &fifth, &sixth);
			Dock("Inspector", first);
			Dock("Project", third);
			Dock("Console", third);
			Dock("Hierarchy", fifth);
			Dock("Scene", sixth);
			Dock("Game", sixth);
		}
		ImGui::DockBuilderFinish(dockspace);
	}

	void LayoutManager::LoadIni(const std::filesystem::path& file)
	{
		bool loaded = false;
		if (!file.empty() && FileSystem::Exists(file))
		{
			Result<std::string> text = FileSystem::ReadText(file);
			if (text.IsOk() && text->find(LayoutSectionVersion) != std::string::npos)
			{
				ImGui::LoadIniSettingsFromMemory(text->data(), text->size());
				loaded = true;
			}
			else
			{
				MP_WARN("The editor layout '{}' is from another version or unreadable; using the default layout", FileSystem::ToUTF8(file));
			}
		}
		// Without a saved dock tree, lay the windows out like Unity. A dock space without splits is a
		// layout too when windows are docked in it (every panel tabbed together).
		ImGuiDockNode* node = ImGui::DockBuilderGetNode(GetDockSpaceId());
		if (!loaded || !node || (node->IsLeafNode() && !HasDockedWindows(*node)))
			m_Pending = std::string("Default");
	}

	void LayoutManager::SaveIni(const std::filesystem::path& file, bool force)
	{
		ImGuiIO& io = ImGui::GetIO();
		if (file.empty() || (!force && !io.WantSaveIniSettings))
			return;
		size_t size = 0;
		const char* data = ImGui::SaveIniSettingsToMemory(&size);
		std::string text = "; Melaphyre editor layout\n[Melaphyre][Layout]\n";
		text += LayoutSectionVersion;
		text += "\n\n";
		text.append(data, size);
		if (Result<void> folder = FileSystem::CreateDirectories(file.parent_path()); folder.IsError())
			MP_WARN("The editor layout was not saved: {}", folder.GetError());
		else if (Result<void> written = FileSystem::WriteTextAtomic(file, text); written.IsError())
			MP_WARN("The editor layout was not saved: {}", written.GetError());
		io.WantSaveIniSettings = false;
	}

	std::filesystem::path LayoutManager::GetIniFile(const std::filesystem::path& projectDirectory)
	{
		return projectDirectory / "Library" / "EditorLayout.ini";
	}

}
