#pragma once

#include "Melaphyre/Core/Result.h"

#include <imgui.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// The dock layout (Docs/Design/Editor.md §10): one dock space over the main viewport below the
	// toolbar and above the status bar, presets built with the DockBuilder API (Default, Tall, Wide,
	// 2 by 3), and the current layout persisted per project in Library/EditorLayout.ini (ImGui's ini,
	// read and written by us: io.IniFilename stays null).
	class LayoutManager
	{
	public:
		// Window names of the panels a preset places, by panel ID ("Scene" -> "<icon>  Scene###Scene").
		using WindowNameResolver = std::function<std::string(std::string_view panelId)>;

		explicit LayoutManager(WindowNameResolver resolver);

		static ImGuiID GetDockSpaceId();
		static const std::vector<std::string>& GetPresetNames();
		// The panels a preset shows (others keep their state).
		static std::vector<std::string> GetPresetPanels(std::string_view preset);

		// Builds the preset at the next ApplyPending(); NotFound-style error for unknown names.
		Result<void> RequestPreset(std::string_view name);
		// Builds a pending preset (call after DockSpaceOverViewport, before the panels draw); returns the
		// preset built, if any. Waits while the work area is under 64 px (the first frames).
		std::optional<std::string> ApplyPending(ImVec2 workSize);

		// Loads a project's layout (between frames); a missing or foreign file, or one whose dock space
		// holds no window, builds Default.
		void LoadIni(const std::filesystem::path& file);
		// Writes the layout when ImGui asks (io.WantSaveIniSettings) or when forced.
		void SaveIni(const std::filesystem::path& file, bool force = false);
		static std::filesystem::path GetIniFile(const std::filesystem::path& projectDirectory);
	private:
		void Build(std::string_view preset, ImVec2 workSize);
		void Dock(std::string_view panelId, ImGuiID node);
	private:
		WindowNameResolver m_Resolver;
		std::optional<std::string> m_Pending;
	};

}
