#pragma once

#include "Melaphyre/Core/UUID.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Melaphyre {

	// Drag-and-drop payloads between panels (Docs/Design/Editor.md §14). ImGui copies payload bytes and
	// they may outlive the source widget, so they hold IDs only and are validated on delivery. Type names
	// are at most 32 characters and never start with '_'.
	namespace DragDropPayloads {

		inline constexpr const char* Entities = "MP_ENTITIES"; // uint64 scene generation, then uint64 UUIDs
		inline constexpr const char* Assets = "MP_ASSETS";     // uint64 asset handles
		inline constexpr const char* Folders = "MP_FOLDERS";   // UTF-8 project paths separated by '\0'

		std::vector<uint8_t> EncodeEntities(uint64_t sceneGeneration, std::span<const UUID> entities);
		// Nullopt for malformed bytes or a payload from another scene (the scene changed mid-drag).
		std::optional<std::vector<UUID>> DecodeEntities(const void* data, size_t size, uint64_t sceneGeneration);

		std::vector<uint8_t> EncodeAssets(std::span<const UUID> assets);
		std::optional<std::vector<UUID>> DecodeAssets(const void* data, size_t size);

		std::vector<uint8_t> EncodeFolders(std::span<const std::string> folders);
		std::optional<std::vector<std::string>> DecodeFolders(const void* data, size_t size);

	}

}
