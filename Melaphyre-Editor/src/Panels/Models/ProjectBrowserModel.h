#pragma once

#include "Melaphyre/Asset/AssetTypes.h"

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class AssetManagerBase;

	struct BrowserEntry
	{
		std::string Path; // project-relative, '/' separators ("Assets/Materials/Wood.mat")
		std::string Name; // file name ("Wood.mat")
		bool IsFolder = false;
		AssetType Type = AssetType::None;
		AssetHandle Handle = 0; // 0 for folders and unregistered files
	};

	// A Project browser search: words (all must appear in the file name, case-insensitive), "quoted
	// phrases" and t:Type filters (several = any of them; a bare "t:" is ignored while it is typed).
	struct BrowserQuery
	{
		std::vector<std::string> Terms;
		std::vector<AssetType> Types;
		bool InvalidType = false; // a t: filter named no asset type

		static BrowserQuery Parse(std::string_view text);
		bool IsEmpty() const { return Terms.empty() && Types.empty() && !InvalidType; }
		bool Matches(std::string_view fileName, AssetType type) const;
	};

	// One kind of asset the Create menus make. Every Create menu (the Project browser's content and folder
	// tree menus, the main menu's Assets > Create) lists ProjectBrowserModel::GetCreateKinds(), in order.
	struct AssetCreateKind
	{
		std::string_view Id;           // ProjectBrowserPanel::CreateAsset's kind ("UnlitMaterial")
		std::string_view Label;        // the menu's text after the icon ("Unlit Material")
		std::string_view Type;         // asset.create's type ("Material")
		std::string_view Stem;         // the new file's name before a free number is added
		std::string_view Extension;    // with the dot; empty for folders
		std::string_view Template;     // asset.create's template; empty: none
		std::string_view ShadingModel; // materials only
	};

	// The Project browser's data without ImGui (Docs/Design/Editor.md §13.3): folder listings (folders
	// first, natural order so Item2 sorts before Item10), searches over every asset, the folder tree and
	// path helpers. Reads the file system and the asset database; never writes. Pure enough to test with
	// a temporary project.
	class ProjectBrowserModel
	{
	public:
		// Natural, case-insensitive order (digit runs compare by value); < 0, 0 or > 0.
		static int NaturalCompare(std::string_view a, std::string_view b);
		static void Sort(std::vector<BrowserEntry>& entries);

		// The folder's entries (no .meta files, no hidden files); empty for a missing folder.
		static std::vector<BrowserEntry> ListFolder(const std::filesystem::path& projectDirectory, std::string_view folder, const AssetManagerBase* assets);
		// The subfolders of a folder, sorted.
		static std::vector<std::string> ListSubfolders(const std::filesystem::path& projectDirectory, std::string_view folder);
		// Every main asset under `root` matching the query, sorted by name.
		static std::vector<BrowserEntry> Search(const AssetManagerBase& assets, std::string_view root, const BrowserQuery& query);

		// "Assets/Models/Props" -> { "Assets", "Assets/Models", "Assets/Models/Props" }.
		static std::vector<std::string> Breadcrumbs(std::string_view folder);
		static std::string GetParentFolder(std::string_view path);
		static std::string GetFileName(std::string_view path);
		// "Assets" or a folder under it made of plain names ('/' separators; no empty, "." or ".."
		// segments, no '\\' or ':'): folder paths read from files are checked before use.
		static bool IsAssetFolderPath(std::string_view folder);
		// A file name stem made from untrusted text (an entity or sub-asset name): characters no file
		// system takes become '_', a leading dot (hidden file) too, trailing dots and spaces go, at most
		// 100 bytes; `fallback` when no valid name is left (empty, reserved names such as CON).
		static std::string MakeFileStem(std::string_view text, std::string_view fallback);
		// A name that does not exist in `folder` yet: "New Material.mat", "New Material 1.mat", ...; also
		// not one of `taken` (paths chosen earlier in the same batch; compared ignoring case).
		static std::string MakeUniquePath(const std::filesystem::path& projectDirectory, std::string_view folder, std::string_view stem, std::string_view extension, std::span<const std::string> taken = {});

		// What the Create menus offer, in menu order (one list, so the menus cannot drift apart).
		static std::span<const AssetCreateKind> GetCreateKinds();
		static const AssetCreateKind* FindCreateKind(std::string_view id);
	};

}
