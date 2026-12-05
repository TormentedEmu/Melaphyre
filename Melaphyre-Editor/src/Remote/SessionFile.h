#pragma once

#include "Commands/Json.h"

#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace Melaphyre {

	// How clients find a running editor (Docs/Design/RemoteControl.md §6.3): written atomically to
	// <project>/Library/EditorSession.json, readable by the current user only, deleted on exit.
	struct EditorSession
	{
		int ProtocolVersion = 1;
		ProcessID Pid = 0;
		std::string Host = "127.0.0.1";
		uint16_t Port = 0;
		std::string Token;   // 64 hex digits, new for every start
		std::string Mode;    // "gui" | "headless"
		std::string Project; // absolute project folder, '/' separators
		std::string EditorVersion;
		std::string StartedAt; // ISO 8601

		Json ToJson() const;
		static Result<EditorSession> FromJson(const Json& json);
	};

	class SessionFile
	{
	public:
		static constexpr int FileVersion = 1;

		static std::filesystem::path GetPath(const std::filesystem::path& projectDirectory);
		static std::filesystem::path GetLockPath(const std::filesystem::path& projectDirectory);

		static Result<void> Write(const std::filesystem::path& file, const EditorSession& session);
		static Result<EditorSession> Read(const std::filesystem::path& file);

		// A new random token: 32 bytes from the OS generator as lowercase hex.
		static Result<std::string> GenerateToken();
		// Compares in time independent of where the strings differ.
		static bool TokensMatch(std::string_view expected, std::string_view given);
	};

}
