#include "FileDialog.h"

#include "Panels/Models/ProjectBrowserModel.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"

#include <imgui_stdlib.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <array>
#include <cctype>

namespace Melaphyre {

	namespace {

		std::string Lower(std::string_view text)
		{
			std::string lower(text);
			std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return lower;
		}

		std::string FormatSize(uint64_t bytes)
		{
			if (bytes < 1024)
				return fmt::format("{} B", bytes);
			if (bytes < 1024ull * 1024)
				return fmt::format("{:.1f} KB", static_cast<double>(bytes) / 1024.0);
			if (bytes < 1024ull * 1024 * 1024)
				return fmt::format("{:.1f} MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
			return fmt::format("{:.1f} GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
		}

		std::filesystem::path Canonical(const std::filesystem::path& path)
		{
			std::error_code error;
			std::filesystem::path canonical = std::filesystem::weakly_canonical(path, error);
			return error ? path.lexically_normal() : canonical;
		}

	}

	namespace FileDialogModel {

		Result<std::vector<FileDialogEntry>> List(const std::filesystem::path& directory, const FileFilter* filter, bool showHidden)
		{
			std::error_code error;
			if (!std::filesystem::is_directory(directory, error))
				return Error("'{}' is not a folder", FileSystem::ToUTF8(directory));
			std::vector<FileDialogEntry> entries;
			std::filesystem::directory_iterator it(directory, std::filesystem::directory_options::skip_permission_denied, error);
			if (error)
				return Error("cannot list '{}': {}", FileSystem::ToUTF8(directory), error.message());
			for (std::filesystem::directory_iterator end; it != end; it.increment(error))
			{
				if (error)
					return Error("cannot list '{}': {}", FileSystem::ToUTF8(directory), error.message());
				FileDialogEntry entry;
				entry.Name = FileSystem::ToUTF8(it->path().filename());
				if (entry.Name.empty() || (!showHidden && entry.Name.front() == '.'))
					continue;
				std::error_code entryError;
				entry.IsFolder = it->is_directory(entryError);
				if (!entry.IsFolder)
				{
					if (!MatchesFilter(entry.Name, filter))
						continue;
					entry.Size = it->file_size(entryError);
					if (entryError)
						entry.Size = 0;
				}
				entries.push_back(std::move(entry));
			}
			auto isBefore = [](const FileDialogEntry& left, const FileDialogEntry& right) {
				if (left.IsFolder != right.IsFolder)
					return left.IsFolder;
				return ProjectBrowserModel::NaturalCompare(left.Name, right.Name) < 0;
			};
			std::sort(entries.begin(), entries.end(), isBefore);
			return entries;
		}

		std::string ValidateFileName(std::string_view name)
		{
			if (name.empty())
				return "Enter a file name";
			if (name == "." || name == "..")
				return "Not a file name";
			for (char c : name)
			{
				const unsigned char u = static_cast<unsigned char>(c);
				if (u < 0x20)
					return "The name contains a control character";
				// Rejected on every OS so projects stay portable.
				if (std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos)
					return fmt::format("The name contains '{}'", c);
			}
			if (name.back() == ' ' || name.back() == '.')
				return "The name ends with a space or a dot";
			std::string stem = Lower(name.substr(0, name.find('.')));
			static constexpr std::array<std::string_view, 22> Reserved = { "con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9" };
			if (std::find(Reserved.begin(), Reserved.end(), stem) != Reserved.end())
				return fmt::format("'{}' is a reserved name on Windows", std::string(name.substr(0, name.find('.'))));
			return {};
		}

		bool MatchesFilter(std::string_view name, const FileFilter* filter)
		{
			if (!filter || filter->Extensions.empty())
				return true;
			const std::string lower = Lower(name);
			return std::any_of(filter->Extensions.begin(), filter->Extensions.end(), [&lower](const std::string& extension) { return lower.ends_with(Lower(extension)); });
		}

		std::string WithExtension(std::string_view name, const FileFilter* filter)
		{
			if (!filter || filter->Extensions.empty() || MatchesFilter(name, filter))
				return std::string(name);
			return std::string(name) + filter->Extensions.front();
		}

		bool IsInside(const std::filesystem::path& path, const std::filesystem::path& root)
		{
			const std::filesystem::path relative = Canonical(path).lexically_relative(Canonical(root));
			return !relative.empty() && (relative == "." || (*relative.begin() != ".." && !relative.has_root_path()));
		}

		std::vector<FileDialogPlace> GetPlaces(const std::filesystem::path& projectDirectory)
		{
			std::vector<FileDialogPlace> places;
			std::error_code error;
			if (!projectDirectory.empty())
			{
				places.push_back({ "Project", projectDirectory, Icons::Project });
				if (std::filesystem::is_directory(projectDirectory / "Assets", error))
					places.push_back({ "Assets", projectDirectory / "Assets", Icons::Folder });
			}
			if (Result<std::filesystem::path> home = Platform::GetHomeDirectory(); home.IsOk())
				places.push_back({ "Home", *home, Icons::Home });
			// The real desktop folder (redirected by OneDrive, localized by xdg-user-dirs).
			if (Result<std::filesystem::path> desktop = Platform::GetDesktopDirectory(); desktop.IsOk() && std::filesystem::is_directory(*desktop, error))
				places.push_back({ "Desktop", *desktop, Icons::Desktop });
			for (const std::filesystem::path& root : Platform::GetFileSystemRoots())
			{
				// "C:" for "C:\", "/" stays.
				std::string label = FileSystem::ToUTF8(root);
				if (label.size() > 1 && (label.back() == '\\' || label.back() == '/'))
					label.pop_back();
				places.push_back({ std::move(label), root, Icons::Drive, true });
			}
			return places;
		}

	}

	void FileDialog::Open(FileDialogSpecification specification, AcceptCallback onAccept)
	{
		m_Specification = std::move(specification);
		m_OnAccept = std::move(onAccept);
		m_Open = true;
		m_PopupRequested = true;
		m_FileName = m_Specification.DefaultFileName;
		m_Error.clear();
		m_Filter = 0;
		m_Selected = -1;
		m_ConfirmOverwrite.reset();
		m_Places.clear();
		m_PlacesBuilt = false;
		std::error_code error;
		std::filesystem::path start = m_Specification.InitialDirectory;
		if (start.empty() || !std::filesystem::is_directory(start, error))
			start = std::filesystem::current_path(error);
		Navigate(start);
	}

	void FileDialog::BuildPlaces(const std::filesystem::path& projectDirectory)
	{
		m_Places.clear();
		for (FileDialogPlace& place : FileDialogModel::GetPlaces(projectDirectory))
		{
			// Roots compare as written: making them canonical would touch the drive.
			std::filesystem::path key = place.FileSystemRoot ? place.Path.lexically_normal() : Canonical(place.Path);
			m_Places.push_back({ std::move(place), std::move(key) });
		}
		m_PlacesBuilt = true;
	}

	void FileDialog::Navigate(const std::filesystem::path& directory)
	{
		std::filesystem::path target = Canonical(directory);
		if (m_Specification.RootLock && !FileDialogModel::IsInside(target, *m_Specification.RootLock))
			target = Canonical(*m_Specification.RootLock);
		m_Directory = target;
		m_PathField = FileSystem::ToUTF8(m_Directory);
		m_Selected = -1;
		Refresh();
	}

	void FileDialog::Refresh()
	{
		// The selection follows its entry by name: a refresh may add, remove or reorder entries.
		const bool hasSelection = m_Selected >= 0 && m_Selected < static_cast<int>(m_Entries.size());
		const std::string selected = hasSelection ? m_Entries[static_cast<size_t>(m_Selected)].Name : std::string();
		m_Selected = -1;

		const FileFilter* filter = m_Filter >= 0 && m_Filter < static_cast<int>(m_Specification.Filters.size()) ? &m_Specification.Filters[static_cast<size_t>(m_Filter)] : nullptr;
		if (m_Specification.Mode == FileDialogMode::SelectFolder)
			filter = nullptr;
		Result<std::vector<FileDialogEntry>> entries = FileDialogModel::List(m_Directory, filter, false); // hidden files stay hidden
		m_ListError.clear();
		m_Entries.clear();
		if (entries.IsError())
			m_ListError = entries.GetError();
		else
			m_Entries = std::move(*entries);
		if (m_Specification.Mode == FileDialogMode::SelectFolder)
			std::erase_if(m_Entries, [](const FileDialogEntry& entry) { return !entry.IsFolder; });

		if (selected.empty())
			return;
		const auto found = std::find_if(m_Entries.begin(), m_Entries.end(), [&selected](const FileDialogEntry& entry) { return entry.Name == selected; });
		if (found != m_Entries.end())
			m_Selected = static_cast<int>(found - m_Entries.begin());
	}

	std::optional<std::pair<ImVec2, ImVec2>> FileDialog::GetItemRect(std::string_view control) const
	{
		const auto it = m_ItemRects.find(control);
		if (it == m_ItemRects.end())
			return std::nullopt;
		return it->second;
	}

	std::optional<std::pair<ImVec2, ImVec2>> FileDialog::GetRowRect(std::string_view entry) const
	{
		return GetItemRect(fmt::format("row:{}", entry));
	}

	void FileDialog::RecordItem(std::string name)
	{
		m_ItemRects[std::move(name)] = { ImGui::GetItemRectMin(), ImGui::GetItemRectMax() };
	}

	bool FileDialog::Accept(const std::filesystem::path& path)
	{
		if (m_Specification.RootLock && !FileDialogModel::IsInside(path, *m_Specification.RootLock))
		{
			m_Error = fmt::format("Choose a location inside {}", FileSystem::ToUTF8(*m_Specification.RootLock));
			return false;
		}
		AcceptCallback callback = m_OnAccept;
		m_Open = false;
		ImGui::CloseCurrentPopup();
		if (callback)
			callback(path);
		return true;
	}

	void FileDialog::Draw(const std::filesystem::path& projectDirectory)
	{
		m_ItemRects.clear();
		if (!m_Open)
			return;
		const char* popupId = "##MelaphyreFileDialog";
		if (m_PopupRequested)
		{
			ImGui::OpenPopup(popupId);
			m_PopupRequested = false;
		}
		const float scale = ImGui::GetStyle().FontScaleDpi;
		ImGui::SetNextWindowSize(ImVec2(780.0f * scale, 500.0f * scale), ImGuiCond_Appearing);
		ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
		bool open = true;
		const std::string title = fmt::format("{}###{}", m_Specification.Title.empty() ? std::string("Choose") : m_Specification.Title, popupId);
		if (!ImGui::BeginPopupModal(title.c_str(), &open, ImGuiWindowFlags_NoSavedSettings))
		{
			if (!open)
				m_Open = false;
			return;
		}
		if (!open || ImGui::IsKeyPressed(ImGuiKey_Escape))
		{
			m_Open = false;
			ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
			return;
		}

		// Path bar.
		const bool up = Widgets::IconButton("up", Icons::Up, false, "Parent folder (Backspace)");
		RecordItem("up");
		if (up || (ImGui::IsKeyPressed(ImGuiKey_Backspace) && !ImGui::GetIO().WantTextInput))
			Navigate(m_Directory.parent_path());
		ImGui::SameLine();
		const bool refresh = Widgets::IconButton("refresh", Icons::Refresh, false, "Refresh");
		RecordItem("refresh");
		if (refresh)
			Refresh();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(-FLT_MIN);
		// Enter in the path field navigates. The field deactivates in the same call, so the accept check
		// below must not take this Enter for its own.
		const bool pathEntered = ImGui::InputText("##path", &m_PathField, ImGuiInputTextFlags_EnterReturnsTrue);
		RecordItem("path");
		if (pathEntered)
			Navigate(FileSystem::FromUTF8(m_PathField));

		const float footer = ImGui::GetFrameHeightWithSpacing() * 2.0f + ImGui::GetStyle().ItemSpacing.y * 2.0f;
		// Places.
		if (!m_PlacesBuilt)
			BuildPlaces(projectDirectory);
		std::optional<std::filesystem::path> chosenPlace;
		ImGui::BeginChild("places", ImVec2(150.0f * scale, -footer), ImGuiChildFlags_Borders);
		for (const Place& place : m_Places)
		{
			const std::string label = fmt::format("{}  {}", place.Info.Icon, place.Info.Label);
			if (ImGui::Selectable(label.c_str(), place.Key == m_Directory))
				chosenPlace = place.Info.Path;
		}
		ImGui::EndChild();
		if (chosenPlace)
			Navigate(*chosenPlace);
		ImGui::SameLine();

		// Listing.
		ImGui::BeginChild("listing", ImVec2(0.0f, -footer), ImGuiChildFlags_Borders);
		if (!m_ListError.empty())
			ImGui::TextColored(Theme::Error, "%s %s", Icons::Error, m_ListError.c_str());
		else if (ImGui::BeginTable("files", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp))
		{
			ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 4.0f);
			ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthStretch, 1.0f);
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableHeadersRow();
			std::optional<std::filesystem::path> enter;
			for (int i = 0; i < static_cast<int>(m_Entries.size()); i++)
			{
				const FileDialogEntry& entry = m_Entries[static_cast<size_t>(i)];
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::PushID(i);
				ImGui::PushStyleColor(ImGuiCol_Text, entry.IsFolder ? Theme::Warning : Theme::TextLabel);
				ImGui::TextUnformatted(entry.IsFolder ? Icons::Folder : Icons::File);
				ImGui::PopStyleColor();
				ImGui::SameLine();
				const bool clicked = ImGui::Selectable(entry.Name.c_str(), m_Selected == i, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick);
				if (ImGui::IsItemVisible())
					RecordItem(fmt::format("row:{}", entry.Name));
				if (clicked)
				{
					m_Selected = i;
					if (!entry.IsFolder)
						m_FileName = entry.Name;
					if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
					{
						if (entry.IsFolder)
							enter = m_Directory / FileSystem::FromUTF8(entry.Name);
						else if (m_Specification.Mode == FileDialogMode::OpenFile)
							Accept(m_Directory / FileSystem::FromUTF8(entry.Name));
					}
				}
				ImGui::PopID();
				ImGui::TableSetColumnIndex(1);
				if (!entry.IsFolder)
					ImGui::TextDisabled("%s", FormatSize(entry.Size).c_str());
			}
			ImGui::EndTable();
			if (enter)
				Navigate(*enter);
		}
		ImGui::EndChild();
		if (!m_Open)
		{
			ImGui::EndPopup();
			return;
		}

		// Footer: name, filter, buttons.
		const float buttonWidth = 96.0f * scale;
		if (m_Specification.Mode != FileDialogMode::SelectFolder)
		{
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted("File name");
			ImGui::SameLine();
			const float filterWidth = m_Specification.Filters.empty() ? 0.0f : 180.0f * scale;
			ImGui::SetNextItemWidth(-(filterWidth + ImGui::GetStyle().ItemSpacing.x));
			ImGui::InputText("##name", &m_FileName);
			if (!m_Specification.Filters.empty())
			{
				ImGui::SameLine();
				ImGui::SetNextItemWidth(-FLT_MIN);
				const FileFilter& current = m_Specification.Filters[static_cast<size_t>(std::clamp(m_Filter, 0, static_cast<int>(m_Specification.Filters.size()) - 1))];
				if (ImGui::BeginCombo("##filter", current.Name.c_str()))
				{
					for (int i = 0; i < static_cast<int>(m_Specification.Filters.size()); i++)
					{
						if (ImGui::Selectable(m_Specification.Filters[static_cast<size_t>(i)].Name.c_str(), i == m_Filter))
						{
							m_Filter = i;
							Refresh();
						}
					}
					ImGui::EndCombo();
				}
			}
		}
		else
		{
			ImGui::TextDisabled("%s", FileSystem::ToUTF8(m_Directory).c_str());
		}

		if (!m_Error.empty())
		{
			ImGui::AlignTextToFramePadding();
			ImGui::TextColored(Theme::Error, "%s %s", Icons::Warning, m_Error.c_str());
			ImGui::SameLine();
		}
		const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
		ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), right - buttonWidth * 2.0f - ImGui::GetStyle().ItemSpacing.x));
		const bool cancel = ImGui::Button("Cancel", ImVec2(buttonWidth, 0.0f));
		RecordItem("cancel");
		if (cancel)
		{
			m_Open = false;
			ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
			return;
		}
		ImGui::SameLine();
		const char* acceptLabel = m_Specification.Mode == FileDialogMode::SaveFile ? "Save" : (m_Specification.Mode == FileDialogMode::SelectFolder ? "Select" : "Open");
		ImGui::PushStyleColor(ImGuiCol_Button, Theme::Accent);
		const bool acceptClicked = ImGui::Button(acceptLabel, ImVec2(buttonWidth, 0.0f));
		RecordItem("accept");
		const bool accept = acceptClicked || (!pathEntered && ImGui::IsKeyPressed(ImGuiKey_Enter) && !ImGui::IsAnyItemActive());
		ImGui::PopStyleColor();
		if (accept)
		{
			if (m_Specification.Mode == FileDialogMode::SelectFolder)
			{
				const bool selectedFolder = m_Selected >= 0 && m_Selected < static_cast<int>(m_Entries.size()) && m_Entries[static_cast<size_t>(m_Selected)].IsFolder;
				Accept(selectedFolder ? m_Directory / FileSystem::FromUTF8(m_Entries[static_cast<size_t>(m_Selected)].Name) : m_Directory);
			}
			else
			{
				const FileFilter* filter = m_Specification.Filters.empty() ? nullptr : &m_Specification.Filters[static_cast<size_t>(std::clamp(m_Filter, 0, static_cast<int>(m_Specification.Filters.size()) - 1))];
				m_Error = FileDialogModel::ValidateFileName(m_FileName);
				if (m_Error.empty())
				{
					const std::string name = m_Specification.Mode == FileDialogMode::SaveFile ? FileDialogModel::WithExtension(m_FileName, filter) : m_FileName;
					const std::filesystem::path path = m_Directory / FileSystem::FromUTF8(name);
					std::error_code error;
					if (m_Specification.Mode == FileDialogMode::OpenFile && !std::filesystem::is_regular_file(path, error))
						m_Error = fmt::format("'{}' does not exist", name);
					else if (m_Specification.Mode == FileDialogMode::SaveFile && m_Specification.ConfirmOverwrite && std::filesystem::exists(path, error) && m_ConfirmOverwrite != path)
						m_ConfirmOverwrite = path;
					else
						Accept(path);
				}
			}
		}
		if (m_Open && m_ConfirmOverwrite)
		{
			ImGui::TextColored(Theme::Warning, "%s '%s' exists. Press Save again to replace it.", Icons::Warning, FileSystem::ToUTF8(m_ConfirmOverwrite->filename()).c_str());
		}
		ImGui::EndPopup();
	}

}
