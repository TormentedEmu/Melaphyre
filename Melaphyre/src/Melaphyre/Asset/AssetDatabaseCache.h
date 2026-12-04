#pragma once

#include "Melaphyre/Asset/AssetFileWatcher.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	// Library/AssetDatabase.yaml: a machine-local record of each source file's size, time and content
	// hash when its sub-asset table was last built, so opening a project re-parses only the models
	// that changed while the editor was closed (Docs/Design/Assets.md §7.4). A missing or corrupt
	// cache means "everything changed", never an error.
	class AssetDatabaseCache
	{
	public:
		static constexpr int CurrentFileVersion = 1;

		struct Entry
		{
			FileStamp Stamp;
			uint64_t Hash = 0; // FNV-1a 64 of the file's bytes
		};

		void Load(const std::filesystem::path& file);
		Result<void> Save(const std::filesystem::path& file) const;

		const Entry* Find(std::string_view path) const;
		void Set(const std::string& path, const Entry& entry);
		void Remove(std::string_view path);
		void Rename(const std::string& from, const std::string& to);

		// The stamp and hash of a file now; std::nullopt when it cannot be read.
		static std::optional<Entry> Measure(const std::filesystem::path& file);
	private:
		std::map<std::string, Entry, std::less<>> m_Entries;
	};

}
