#pragma once

#include "Melaphyre/Core/Result.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	// A text asset reference split at its first '#': "Assets/Models/Helmet.glb#Mesh0" has the file
	// part "Assets/Models/Helmet.glb" and the sub-asset part "Mesh0" (empty for main assets).
	struct AssetReferenceParts
	{
		std::string FilePart;
		std::string SubAssetPart;
	};

	// A sub-asset selector: by key ("Mesh0", "Texture2@sRGB") or by kind and name ("Mesh:Visor").
	struct SubAssetSelector
	{
		std::string Key;  // set for key selectors
		std::string Kind; // set for name selectors: "Mesh", "Material", "Texture"
		std::string Name;
	};

	// Project-relative asset paths ("Assets/Textures/a.png"): '/' separators, no "." or ".."
	// segments, never absolute. They are compared byte-wise (case-sensitive), so projects behave the
	// same on every operating system.
	class AssetPath
	{
	public:
		// Normalizes a project-relative path: '\' becomes '/', "./" prefixes and "." segments and
		// duplicate separators are removed. Absolute paths, drive letters, ".." segments and empty
		// paths are errors.
		static Result<std::string> Normalize(std::string_view path);

		static AssetReferenceParts SplitReference(std::string_view reference);
		// "Mesh0" or "Mesh:Visor"; an empty or malformed selector is an error.
		static Result<SubAssetSelector> ParseSubAsset(std::string_view text);

		// The UTF-8 project-relative path of `path` under `root` with '/' separators, or std::nullopt
		// when `path` is not inside `root`. Both paths must be absolute and lexically normal.
		static std::optional<std::string> MakeRelative(const std::filesystem::path& root, const std::filesystem::path& path);
		// The absolute path of a project-relative path.
		static std::filesystem::path ToAbsolute(const std::filesystem::path& root, std::string_view relativePath);
		// UTF-8 with '/' separators on every platform.
		static std::string ToGenericUTF8(const std::filesystem::path& path);

		// The lower-case extension including the dot (".png"), or "" when there is none.
		static std::string GetExtension(std::string_view path);
		// The file name without directories and extension.
		static std::string GetStem(std::string_view path);
		static std::string GetFileName(std::string_view path);
		// The directory part with a trailing '/', or "" for a bare file name.
		static std::string GetDirectory(std::string_view path);

		// Files the asset database never imports and never gives a .meta file: names starting with
		// '.' or '~', "*.meta", "*.tmp", "*.corrupt", ".#*", Thumbs.db, desktop.ini, .DS_Store.
		static bool IsIgnoredFileName(std::string_view fileName);
		static bool IsMetaFile(std::string_view path);
		// "a/b.png" -> "a/b.png.meta".
		static std::string GetMetaPath(std::string_view assetPath);

		// ASCII-case-insensitive comparison for the "path case mismatch" fallback.
		static bool EqualsIgnoreCase(std::string_view left, std::string_view right);
	};

}
