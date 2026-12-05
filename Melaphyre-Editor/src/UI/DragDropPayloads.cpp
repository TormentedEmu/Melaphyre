#include "DragDropPayloads.h"

#include <cstring>

namespace Melaphyre::DragDropPayloads {

	namespace {

		constexpr size_t MaxItems = 100000;

		void Append(std::vector<uint8_t>& bytes, uint64_t value)
		{
			uint8_t buffer[sizeof(uint64_t)];
			std::memcpy(buffer, &value, sizeof(value));
			bytes.insert(bytes.end(), buffer, buffer + sizeof(value));
		}

		uint64_t ReadAt(const uint8_t* bytes, size_t index)
		{
			uint64_t value = 0;
			std::memcpy(&value, bytes + index * sizeof(uint64_t), sizeof(value));
			return value;
		}

		std::optional<std::vector<UUID>> ReadIds(const uint8_t* bytes, size_t count, size_t first)
		{
			std::vector<UUID> ids;
			ids.reserve(count - first);
			for (size_t i = first; i < count; i++)
			{
				const uint64_t id = ReadAt(bytes, i);
				if (id == 0)
					return std::nullopt;
				ids.emplace_back(id);
			}
			return ids;
		}

	}

	std::vector<uint8_t> EncodeEntities(uint64_t sceneGeneration, std::span<const UUID> entities)
	{
		std::vector<uint8_t> bytes;
		bytes.reserve((entities.size() + 1) * sizeof(uint64_t));
		Append(bytes, sceneGeneration);
		for (UUID entity : entities)
			Append(bytes, entity);
		return bytes;
	}

	std::optional<std::vector<UUID>> DecodeEntities(const void* data, size_t size, uint64_t sceneGeneration)
	{
		if (!data || size < 2 * sizeof(uint64_t) || size % sizeof(uint64_t) != 0 || size / sizeof(uint64_t) > MaxItems + 1)
			return std::nullopt;
		const auto* bytes = static_cast<const uint8_t*>(data);
		if (ReadAt(bytes, 0) != sceneGeneration)
			return std::nullopt;
		return ReadIds(bytes, size / sizeof(uint64_t), 1);
	}

	std::vector<uint8_t> EncodeAssets(std::span<const UUID> assets)
	{
		std::vector<uint8_t> bytes;
		bytes.reserve(assets.size() * sizeof(uint64_t));
		for (UUID asset : assets)
			Append(bytes, asset);
		return bytes;
	}

	std::optional<std::vector<UUID>> DecodeAssets(const void* data, size_t size)
	{
		if (!data || size < sizeof(uint64_t) || size % sizeof(uint64_t) != 0 || size / sizeof(uint64_t) > MaxItems)
			return std::nullopt;
		return ReadIds(static_cast<const uint8_t*>(data), size / sizeof(uint64_t), 0);
	}

	std::vector<uint8_t> EncodeFolders(std::span<const std::string> folders)
	{
		std::vector<uint8_t> bytes;
		for (size_t i = 0; i < folders.size(); i++)
		{
			if (i > 0)
				bytes.push_back(0);
			bytes.insert(bytes.end(), folders[i].begin(), folders[i].end());
		}
		return bytes;
	}

	std::optional<std::vector<std::string>> DecodeFolders(const void* data, size_t size)
	{
		if (!data || size == 0)
			return std::nullopt;
		const auto* bytes = static_cast<const char*>(data);
		std::vector<std::string> folders;
		std::string current;
		for (size_t i = 0; i < size; i++)
		{
			if (bytes[i] == '\0')
			{
				if (current.empty())
					return std::nullopt;
				folders.push_back(std::move(current));
				current.clear();
				if (folders.size() > MaxItems)
					return std::nullopt;
			}
			else
			{
				current.push_back(bytes[i]);
			}
		}
		if (current.empty())
			return std::nullopt;
		folders.push_back(std::move(current));
		return folders;
	}

}
