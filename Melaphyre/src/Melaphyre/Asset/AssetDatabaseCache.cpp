#include "mppch.h"
#include "AssetDatabaseCache.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"

#include <yaml-cpp/yaml.h>

#include <charconv>

namespace Melaphyre {

	namespace {

		template<typename T>
		std::optional<T> ParseNumber(const YAML::Node& node, int base = 10)
		{
			if (!node || !node.IsScalar())
				return std::nullopt;
			const std::string& text = node.Scalar();
			T value = 0;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, base);
			if (error != std::errc() || end != text.data() + text.size())
				return std::nullopt;
			return value;
		}

	}

	void AssetDatabaseCache::Load(const std::filesystem::path& file)
	{
		m_Entries.clear();
		Result<std::string> text = FileSystem::ReadText(file);
		if (text.IsError())
			return;

		try
		{
			const YAML::Node root = YAML::Load(*text);
			if (!root.IsMap() || ParseNumber<int>(root["FileVersion"]).value_or(0) != CurrentFileVersion || !root["Files"].IsSequence())
				return;
			for (const YAML::Node& node : root["Files"])
			{
				const std::optional<uint64_t> size = ParseNumber<uint64_t>(node["Size"]);
				const std::optional<int64_t> time = ParseNumber<int64_t>(node["Time"]);
				const std::optional<uint64_t> hash = ParseNumber<uint64_t>(node["Hash"], 16);
				if (!node["Path"] || !node["Path"].IsScalar() || !size || !time || !hash)
					continue;
				m_Entries[node["Path"].Scalar()] = { { *size, *time }, *hash };
			}
		}
		catch (const YAML::Exception&)
		{
			// A corrupt cache is rebuilt from scratch.
			m_Entries.clear();
		}
	}

	Result<void> AssetDatabaseCache::Save(const std::filesystem::path& file) const
	{
		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "FileVersion" << YAML::Value << CurrentFileVersion;
		out << YAML::Key << "Files" << YAML::Value << YAML::BeginSeq;
		for (const auto& [path, entry] : m_Entries)
		{
			out << YAML::Flow << YAML::BeginMap;
			out << YAML::Key << "Path" << YAML::Value << YAML::DoubleQuoted << path;
			out << YAML::Key << "Size" << YAML::Value << entry.Stamp.Size;
			out << YAML::Key << "Time" << YAML::Value << entry.Stamp.Time;
			out << YAML::Key << "Hash" << YAML::Value << fmt::format("{:016x}", entry.Hash);
			out << YAML::EndMap;
		}
		out << YAML::EndSeq;
		out << YAML::EndMap;

		std::string text = out.c_str();
		text.push_back('\n');
		if (Result<void> created = FileSystem::CreateDirectories(file.parent_path()); created.IsError())
			return created;
		return FileSystem::WriteTextAtomic(file, text);
	}

	const AssetDatabaseCache::Entry* AssetDatabaseCache::Find(std::string_view path) const
	{
		const auto it = m_Entries.find(path);
		return it != m_Entries.end() ? &it->second : nullptr;
	}

	void AssetDatabaseCache::Set(const std::string& path, const Entry& entry)
	{
		m_Entries[path] = entry;
	}

	void AssetDatabaseCache::Remove(std::string_view path)
	{
		const auto it = m_Entries.find(path);
		if (it != m_Entries.end())
			m_Entries.erase(it);
	}

	void AssetDatabaseCache::Rename(const std::string& from, const std::string& to)
	{
		const auto it = m_Entries.find(from);
		if (it == m_Entries.end())
			return;
		const Entry entry = it->second;
		m_Entries.erase(it);
		m_Entries[to] = entry;
	}

	std::optional<AssetDatabaseCache::Entry> AssetDatabaseCache::Measure(const std::filesystem::path& file)
	{
		std::error_code error;
		Entry entry;
		entry.Stamp.Size = std::filesystem::file_size(file, error);
		if (error)
			return std::nullopt;
		const auto time = std::filesystem::last_write_time(file, error);
		if (error)
			return std::nullopt;
		entry.Stamp.Time = static_cast<int64_t>(time.time_since_epoch().count());
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(file);
		if (bytes.IsError())
			return std::nullopt;
		entry.Hash = Hash::FNV1a64(std::span<const uint8_t>(bytes->GetSpan()));
		return entry;
	}

}
