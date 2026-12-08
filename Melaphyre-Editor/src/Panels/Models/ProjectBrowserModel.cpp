#include "ProjectBrowserModel.h"

#include "UI/FileDialog.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cctype>
#include <unordered_set>

namespace Melaphyre {

	namespace {

		std::string Lower(std::string_view text)
		{
			std::string lower(text);
			std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return lower;
		}

		std::optional<AssetType> ParseTypeName(std::string_view name)
		{
			const std::string lower = Lower(name);
			for (uint16_t value = 1; value <= static_cast<uint16_t>(LastAssetType); value++)
			{
				const AssetType type = static_cast<AssetType>(value);
				if (Lower(AssetTypeToString(type)) == lower)
					return type;
			}
			// Common short forms.
			if (lower == "texture")
				return AssetType::Texture2D;
			if (lower == "mesh")
				return AssetType::StaticMesh;
			if (lower == "script" || lower == "lua")
				return AssetType::LuaScript;
			if (lower == "audio")
				return AssetType::AudioClip;
			if (lower == "hdri" || lower == "environment")
				return AssetType::EnvironmentMap;
			return std::nullopt;
		}

		std::string Join(std::string_view folder, std::string_view name)
		{
			return folder.empty() ? std::string(name) : fmt::format("{}/{}", folder, name);
		}

	}

	BrowserQuery BrowserQuery::Parse(std::string_view text)
	{
		BrowserQuery query;
		size_t i = 0;
		while (i < text.size())
		{
			if (std::isspace(static_cast<unsigned char>(text[i])))
			{
				i++;
				continue;
			}
			if (text[i] == '"')
			{
				const size_t end = text.find('"', i + 1);
				const std::string phrase = Lower(text.substr(i + 1, end == std::string_view::npos ? std::string_view::npos : end - i - 1));
				if (!phrase.empty())
					query.Terms.push_back(phrase);
				i = end == std::string_view::npos ? text.size() : end + 1;
				continue;
			}
			size_t end = i;
			while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end])))
				end++;
			const std::string_view word = text.substr(i, end - i);
			const bool typeFilter = word.starts_with("t:") || word.starts_with("T:");
			if (typeFilter && word.size() > 2)
			{
				if (std::optional<AssetType> type = ParseTypeName(word.substr(2)))
					query.Types.push_back(*type);
				else
					query.InvalidType = true;
			}
			else if (!typeFilter)
			{
				query.Terms.push_back(Lower(word));
			}
			i = end;
		}
		return query;
	}

	bool BrowserQuery::Matches(std::string_view fileName, AssetType type) const
	{
		if (InvalidType)
			return false;
		if (!Types.empty() && std::find(Types.begin(), Types.end(), type) == Types.end())
			return false;
		const std::string name = Lower(fileName);
		return std::all_of(Terms.begin(), Terms.end(), [&name](const std::string& term) { return name.find(term) != std::string::npos; });
	}

	int ProjectBrowserModel::NaturalCompare(std::string_view a, std::string_view b)
	{
		size_t i = 0;
		size_t j = 0;
		while (i < a.size() && j < b.size())
		{
			const unsigned char ca = static_cast<unsigned char>(a[i]);
			const unsigned char cb = static_cast<unsigned char>(b[j]);
			if (std::isdigit(ca) && std::isdigit(cb))
			{
				size_t endA = i;
				size_t endB = j;
				while (endA < a.size() && std::isdigit(static_cast<unsigned char>(a[endA])))
					endA++;
				while (endB < b.size() && std::isdigit(static_cast<unsigned char>(b[endB])))
					endB++;
				// Compare the runs by value: skip leading zeros, then the longer run is larger.
				size_t startA = i;
				size_t startB = j;
				while (startA + 1 < endA && a[startA] == '0')
					startA++;
				while (startB + 1 < endB && b[startB] == '0')
					startB++;
				const size_t lengthA = endA - startA;
				const size_t lengthB = endB - startB;
				if (lengthA != lengthB)
					return lengthA < lengthB ? -1 : 1;
				if (const int digits = a.substr(startA, lengthA).compare(b.substr(startB, lengthB)); digits != 0)
					return digits < 0 ? -1 : 1;
				i = endA;
				j = endB;
				continue;
			}
			const int la = std::tolower(ca);
			const int lb = std::tolower(cb);
			if (la != lb)
				return la < lb ? -1 : 1;
			i++;
			j++;
		}
		if (i < a.size())
			return 1;
		if (j < b.size())
			return -1;
		// Equal ignoring case: a stable order by the raw text.
		return a.compare(b) < 0 ? -1 : (a == b ? 0 : 1);
	}

	void ProjectBrowserModel::Sort(std::vector<BrowserEntry>& entries)
	{
		auto isBefore = [](const BrowserEntry& left, const BrowserEntry& right) {
			if (left.IsFolder != right.IsFolder)
				return left.IsFolder;
			return NaturalCompare(left.Name, right.Name) < 0;
		};
		std::stable_sort(entries.begin(), entries.end(), isBefore);
	}

	std::vector<BrowserEntry> ProjectBrowserModel::ListFolder(const std::filesystem::path& projectDirectory, std::string_view folder, const AssetManagerBase* assets)
	{
		std::vector<BrowserEntry> entries;
		const std::filesystem::path directory = AssetPath::ToAbsolute(projectDirectory, folder);
		std::error_code error;
		if (!std::filesystem::is_directory(directory, error))
			return entries;
		for (std::filesystem::directory_iterator it(directory, std::filesystem::directory_options::skip_permission_denied, error), end; !error && it != end; it.increment(error))
		{
			const std::string name = FileSystem::ToUTF8(it->path().filename());
			if (name.empty() || name.front() == '.' || it->path().extension() == ".meta")
				continue;
			BrowserEntry entry;
			entry.Name = name;
			entry.Path = Join(folder, name);
			entry.IsFolder = it->is_directory(error);
			if (!entry.IsFolder && assets)
			{
				if (Result<AssetHandle> handle = assets->ResolveReference(entry.Path); handle.IsOk())
				{
					entry.Handle = *handle;
					entry.Type = assets->GetAssetType(*handle);
				}
			}
			entries.push_back(std::move(entry));
		}
		Sort(entries);
		return entries;
	}

	std::vector<std::string> ProjectBrowserModel::ListSubfolders(const std::filesystem::path& projectDirectory, std::string_view folder)
	{
		std::vector<std::string> folders;
		for (const BrowserEntry& entry : ListFolder(projectDirectory, folder, nullptr))
		{
			if (entry.IsFolder)
				folders.push_back(entry.Path);
		}
		return folders;
	}

	std::vector<BrowserEntry> ProjectBrowserModel::Search(const AssetManagerBase& assets, std::string_view root, const BrowserQuery& query)
	{
		std::vector<BrowserEntry> results;
		const std::string prefix = root.empty() ? std::string() : std::string(root) + "/";
		for (AssetHandle handle : assets.GetAllAssets())
		{
			const std::optional<AssetMetadata> metadata = assets.GetMetadata(handle);
			if (!metadata || metadata->IsSubAsset() || metadata->Path.empty() || (!prefix.empty() && !metadata->Path.starts_with(prefix)))
				continue;
			const std::string name = GetFileName(metadata->Path);
			if (!query.Matches(name, metadata->Type))
				continue;
			results.push_back({ metadata->Path, name, false, metadata->Type, handle });
		}
		Sort(results);
		return results;
	}

	std::vector<std::string> ProjectBrowserModel::Breadcrumbs(std::string_view folder)
	{
		std::vector<std::string> crumbs;
		size_t start = 0;
		while (start <= folder.size() && !folder.empty())
		{
			const size_t slash = folder.find('/', start);
			crumbs.emplace_back(folder.substr(0, slash));
			if (slash == std::string_view::npos)
				break;
			start = slash + 1;
		}
		return crumbs;
	}

	std::string ProjectBrowserModel::GetParentFolder(std::string_view path)
	{
		const size_t slash = path.rfind('/');
		return slash == std::string_view::npos ? std::string() : std::string(path.substr(0, slash));
	}

	std::string ProjectBrowserModel::GetFileName(std::string_view path)
	{
		const size_t slash = path.rfind('/');
		return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
	}

	bool ProjectBrowserModel::IsAssetFolderPath(std::string_view folder)
	{
		if (folder != "Assets" && !folder.starts_with("Assets/"))
			return false;
		size_t start = 0;
		while (true)
		{
			const size_t slash = folder.find('/', start);
			const std::string_view segment = folder.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
			if (segment.empty() || segment == "." || segment == ".." || segment.find_first_of("\\:") != std::string_view::npos)
				return false;
			if (slash == std::string_view::npos)
				return true;
			start = slash + 1;
		}
	}

	std::string ProjectBrowserModel::MakeFileStem(std::string_view text, std::string_view fallback)
	{
		constexpr size_t MaxStemBytes = 100;
		std::string stem;
		stem.reserve(std::min(text.size(), MaxStemBytes));
		for (char character : text)
		{
			// The characters FileDialogModel::ValidateFileName refuses on every OS.
			const bool invalid = static_cast<unsigned char>(character) < 0x20 || std::string_view("<>:\"/\\|?*").find(character) != std::string_view::npos;
			stem += invalid ? '_' : character;
		}
		if (!stem.empty() && stem.front() == '.')
			stem.front() = '_'; // dot files are hidden in the browser
		if (stem.size() > MaxStemBytes)
		{
			// Cut before a UTF-8 continuation byte, never inside a character.
			size_t cut = MaxStemBytes;
			while (cut > 0 && (static_cast<unsigned char>(stem[cut]) & 0xC0) == 0x80)
				cut--;
			stem.resize(cut);
		}
		while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.'))
			stem.pop_back();
		return FileDialogModel::ValidateFileName(stem).empty() ? stem : std::string(fallback);
	}

	std::string ProjectBrowserModel::MakeUniquePath(const std::filesystem::path& projectDirectory, std::string_view folder, std::string_view stem, std::string_view extension, std::span<const std::string> taken)
	{
		// Lower-cased once: a drop of thousands of same-named entities asks for thousands of paths.
		std::unordered_set<std::string> takenLower;
		takenLower.reserve(taken.size());
		for (const std::string& path : taken)
			takenLower.insert(Lower(path));
		auto isTaken = [&takenLower](const std::string& path) { return takenLower.contains(Lower(path)); };
		for (int index = 0; index < 10000; index++)
		{
			const std::string name = index == 0 ? fmt::format("{}{}", stem, extension) : fmt::format("{} {}{}", stem, index, extension);
			const std::string path = Join(folder, name);
			if (!isTaken(path) && !FileSystem::Exists(AssetPath::ToAbsolute(projectDirectory, path)))
				return path;
		}
		return Join(folder, fmt::format("{} {}{}", stem, UUID(), extension));
	}

	std::span<const AssetCreateKind> ProjectBrowserModel::GetCreateKinds()
	{
		static constexpr AssetCreateKind Kinds[] = {
			{ "Folder", "Folder", "Folder", "New Folder", "", "", "" },
			{ "Scene", "Scene", "Scene", "New Scene", ".scene", "Basic", "" },
			{ "Material", "Material", "Material", "New Material", ".mat", "", "" },
			{ "UnlitMaterial", "Unlit Material", "Material", "New Unlit Material", ".mat", "", "Unlit" },
			{ "SurfaceShader", "Surface Shader", "SurfaceShader", "NewSurfaceShader", ".hlsl", "Surface", "" },
			{ "LuaScript", "Lua Script", "LuaScript", "NewBehaviour", ".lua", "Behaviour", "" },
			{ "AnimatorController", "Animator Controller", "AnimatorController", "New Animator Controller", ".controller", "", "" },
		};
		return Kinds;
	}

	const AssetCreateKind* ProjectBrowserModel::FindCreateKind(std::string_view id)
	{
		const std::span<const AssetCreateKind> kinds = GetCreateKinds();
		const auto it = std::find_if(kinds.begin(), kinds.end(), [id](const AssetCreateKind& kind) { return kind.Id == id; });
		return it == kinds.end() ? nullptr : &*it;
	}

}
