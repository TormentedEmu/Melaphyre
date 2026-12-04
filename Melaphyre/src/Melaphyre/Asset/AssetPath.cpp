#include "mppch.h"
#include "AssetPath.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/StringUtils.h"

namespace Melaphyre {

	Result<std::string> AssetPath::Normalize(std::string_view path)
	{
		if (path.empty())
			return Error("the path is empty");

		std::string text(path);
		std::replace(text.begin(), text.end(), '\\', '/');
		if (text.front() == '/')
			return Error("'{}' is absolute; asset paths are relative to the project", path);
		if (text.size() >= 2 && text[1] == ':')
			return Error("'{}' is absolute; asset paths are relative to the project", path);

		std::string result;
		result.reserve(text.size());
		size_t start = 0;
		while (start <= text.size())
		{
			const size_t end = std::min(text.find('/', start), text.size());
			const std::string_view segment = std::string_view(text).substr(start, end - start);
			if (segment == "..")
				return Error("'{}' leaves the project ('..' is not allowed)", path);
			if (!segment.empty() && segment != ".")
			{
				if (!result.empty())
					result.push_back('/');
				result.append(segment);
			}
			start = end + 1;
		}

		if (result.empty())
			return Error("'{}' does not name a file", path);
		return result;
	}

	AssetReferenceParts AssetPath::SplitReference(std::string_view reference)
	{
		AssetReferenceParts parts;
		const size_t hash = reference.find('#');
		parts.FilePart = std::string(reference.substr(0, hash));
		if (hash != std::string_view::npos)
			parts.SubAssetPart = std::string(reference.substr(hash + 1));
		return parts;
	}

	Result<SubAssetSelector> AssetPath::ParseSubAsset(std::string_view text)
	{
		if (text.empty())
			return Error("the sub-asset name after '#' is empty");

		SubAssetSelector selector;
		const size_t colon = text.find(':');
		if (colon == std::string_view::npos)
		{
			selector.Key = std::string(text);
			return selector;
		}

		selector.Kind = std::string(text.substr(0, colon));
		selector.Name = std::string(text.substr(colon + 1));
		if (selector.Kind.empty() || selector.Name.empty())
			return Error("'{}' is not a sub-asset selector (expected 'Kind:Name' or a key such as 'Mesh0')", text);
		return selector;
	}

	std::optional<std::string> AssetPath::MakeRelative(const std::filesystem::path& root, const std::filesystem::path& path)
	{
		auto rootIt = root.begin();
		auto pathIt = path.begin();
		for (; rootIt != root.end(); ++rootIt, ++pathIt)
		{
			// A trailing separator on the root yields an empty last element.
			if (rootIt->empty())
				continue;
			if (pathIt == path.end() || *rootIt != *pathIt)
				return std::nullopt;
		}

		std::filesystem::path relative;
		for (; pathIt != path.end(); ++pathIt)
		{
			if (*pathIt == "..")
				return std::nullopt;
			if (!pathIt->empty() && *pathIt != ".")
				relative /= *pathIt;
		}
		if (relative.empty())
			return std::nullopt;
		return ToGenericUTF8(relative);
	}

	std::filesystem::path AssetPath::ToAbsolute(const std::filesystem::path& root, std::string_view relativePath)
	{
		return root / FileSystem::FromUTF8(relativePath);
	}

	std::string AssetPath::ToGenericUTF8(const std::filesystem::path& path)
	{
		// Element by element through FileSystem::ToUTF8, which never throws (path::generic_u8string()
		// throws on Windows for names with unpaired UTF-16 surrogates).
		std::string result;
		for (const std::filesystem::path& element : path)
		{
			if (path.has_root_directory() && element == path.root_directory())
			{
				result.push_back('/');
				continue;
			}
			if (!result.empty() && result.back() != '/')
				result.push_back('/');
			result += FileSystem::ToUTF8(element);
		}
		return result;
	}

	std::string AssetPath::GetExtension(std::string_view path)
	{
		const std::string fileName = GetFileName(path);
		const size_t dot = fileName.rfind('.');
		if (dot == std::string::npos || dot == 0)
			return {};
		std::string extension = fileName.substr(dot);
		for (char& character : extension)
			character = StringUtils::ToLowerASCII(character);
		return extension;
	}

	std::string AssetPath::GetStem(std::string_view path)
	{
		const std::string fileName = GetFileName(path);
		const size_t dot = fileName.rfind('.');
		return dot == std::string::npos || dot == 0 ? fileName : fileName.substr(0, dot);
	}

	std::string AssetPath::GetFileName(std::string_view path)
	{
		const size_t slash = path.find_last_of("/\\");
		return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
	}

	std::string AssetPath::GetDirectory(std::string_view path)
	{
		const size_t slash = path.find_last_of("/\\");
		return slash == std::string_view::npos ? std::string() : std::string(path.substr(0, slash + 1));
	}

	bool AssetPath::IsIgnoredFileName(std::string_view fileName)
	{
		if (fileName.empty() || fileName.front() == '.' || fileName.front() == '~')
			return true;
		if (EqualsIgnoreCase(fileName, "Thumbs.db") || EqualsIgnoreCase(fileName, "desktop.ini"))
			return true;
		const std::string extension = GetExtension(fileName);
		return extension == ".meta" || extension == ".tmp" || extension == ".corrupt";
	}

	bool AssetPath::IsMetaFile(std::string_view path)
	{
		return GetExtension(path) == ".meta";
	}

	std::string AssetPath::GetMetaPath(std::string_view assetPath)
	{
		return std::string(assetPath) + ".meta";
	}

	bool AssetPath::EqualsIgnoreCase(std::string_view left, std::string_view right)
	{
		return StringUtils::EqualsIgnoreCase(left, right);
	}

}
