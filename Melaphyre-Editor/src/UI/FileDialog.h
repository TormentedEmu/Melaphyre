#pragma once

#include "Melaphyre/Core/Result.h"

#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Melaphyre {

	enum class FileDialogMode : uint8_t
	{
		OpenFile = 0,
		SaveFile,
		SelectFolder
	};

	struct FileFilter
	{
		std::string Name;                    // "Scenes"
		std::vector<std::string> Extensions; // { ".scene" }; empty: every file
	};

	struct FileDialogSpecification
	{
		FileDialogMode Mode = FileDialogMode::OpenFile;
		std::string Title;
		std::filesystem::path InitialDirectory;
		std::string DefaultFileName; // SaveFile
		std::vector<FileFilter> Filters;
		std::optional<std::filesystem::path> RootLock; // navigation and results stay inside it
		bool ConfirmOverwrite = true;
	};

	struct FileDialogEntry
	{
		std::string Name; // UTF-8
		bool IsFolder = false;
		uint64_t Size = 0;
	};

	struct FileDialogPlace
	{
		std::string Label;
		std::filesystem::path Path;
		const char* Icon = nullptr;
		bool FileSystemRoot = false; // a drive or "/": never touched until chosen (offline drives block)
	};

	// The file dialog's rules without ImGui (Docs/Design/Editor.md §18): listing, filters, file name
	// validation (portable names, reserved Windows names), extension completion and the root lock.
	namespace FileDialogModel {

		// Folders first, natural order; errors are returned (an unreadable folder is not "empty").
		Result<std::vector<FileDialogEntry>> List(const std::filesystem::path& directory, const FileFilter* filter, bool showHidden);
		// Empty when the name is valid; else why not ("contains '?'", "CON is reserved").
		std::string ValidateFileName(std::string_view name);
		// Appends the filter's first extension when the name has none of its extensions.
		std::string WithExtension(std::string_view name, const FileFilter* filter);
		bool MatchesFilter(std::string_view name, const FileFilter* filter);
		// Whether `path` is inside `root` (or equal), compared on canonical paths.
		bool IsInside(const std::filesystem::path& path, const std::filesystem::path& root);
		// Project, Assets, Home, Desktop (when they exist) and the file system roots
		// (Platform::GetFileSystemRoots, which never touches the drives).
		std::vector<FileDialogPlace> GetPlaces(const std::filesystem::path& projectDirectory);

	}

	// The ImGui file dialog: a modal with places, a breadcrumb/path field, a sortable listing, a file name
	// field and a filter combo. No OS dialogs. Main thread only.
	class FileDialog
	{
	public:
		using AcceptCallback = std::function<void(const std::filesystem::path& path)>;

		void Open(FileDialogSpecification specification, AcceptCallback onAccept);
		void Draw(const std::filesystem::path& projectDirectory);
		bool IsOpen() const { return m_Open; }
		void Close() { m_Open = false; }
		// The folder listed (canonical).
		const std::filesystem::path& GetDirectory() const { return m_Directory; }
		// Lists the folder again (the Refresh button); the selection follows its entry's name.
		void Refresh();
		// Screen rectangles drawn in the last frame (tests click them): the controls "up", "refresh",
		// "path", "accept" and "cancel", and listing rows by entry name.
		std::optional<std::pair<ImVec2, ImVec2>> GetItemRect(std::string_view control) const;
		std::optional<std::pair<ImVec2, ImVec2>> GetRowRect(std::string_view entry) const;
	private:
		void Navigate(const std::filesystem::path& directory);
		bool Accept(const std::filesystem::path& path);
		void BuildPlaces(const std::filesystem::path& projectDirectory);
		void RecordItem(std::string name);
	private:
		struct Place
		{
			FileDialogPlace Info;
			std::filesystem::path Key; // compared with m_Directory to mark the current place
		};

		FileDialogSpecification m_Specification;
		AcceptCallback m_OnAccept;
		bool m_Open = false;
		bool m_PopupRequested = false;
		// Built once per Open() (on its first frame, which knows the project): looking for drives and
		// canonical paths every frame stalled on offline network drives.
		std::vector<Place> m_Places;
		bool m_PlacesBuilt = false;
		std::filesystem::path m_Directory;
		std::vector<FileDialogEntry> m_Entries;
		std::string m_ListError;
		std::string m_FileName;
		std::string m_PathField;
		std::string m_Error;
		int m_Filter = 0;
		int m_Selected = -1;
		std::optional<std::filesystem::path> m_ConfirmOverwrite;
		std::map<std::string, std::pair<ImVec2, ImVec2>, std::less<>> m_ItemRects; // controls; rows as "row:<name>"
	};

}
