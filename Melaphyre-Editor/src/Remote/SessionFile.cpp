#include "SessionFile.h"

#include "Melaphyre/Core/FileSystem.h"

#include <spdlog/fmt/fmt.h>

#include <array>

namespace Melaphyre {

	Json EditorSession::ToJson() const
	{
		Json json = Json::object();
		json["fileVersion"] = SessionFile::FileVersion;
		json["protocolVersion"] = ProtocolVersion;
		json["pid"] = Pid;
		json["host"] = Host;
		json["port"] = Port;
		json["token"] = Token;
		json["mode"] = Mode;
		json["project"] = Project;
		json["editorVersion"] = EditorVersion;
		json["startedAt"] = StartedAt;
		return json;
	}

	Result<EditorSession> EditorSession::FromJson(const Json& json)
	{
		if (!json.is_object())
			return Error("the session file is not a JSON object");
		const std::optional<int64_t> version = JsonUtils::GetInteger(json, "fileVersion");
		if (version && *version > SessionFile::FileVersion)
			return Error("the session file was written by a newer editor (fileVersion {})", *version);

		EditorSession session;
		const std::optional<int64_t> pid = JsonUtils::GetInteger(json, "pid");
		const std::optional<int64_t> port = JsonUtils::GetInteger(json, "port");
		const std::optional<std::string> token = JsonUtils::GetString(json, "token");
		if (!pid || *pid <= 0 || *pid > static_cast<int64_t>(UINT32_MAX))
			return Error("the session file has no valid \"pid\"");
		if (!port || *port <= 0 || *port > 65535)
			return Error("the session file has no valid \"port\"");
		if (!token || token->empty())
			return Error("the session file has no \"token\"");
		session.Pid = static_cast<ProcessID>(*pid);
		session.Port = static_cast<uint16_t>(*port);
		session.Token = *token;
		session.ProtocolVersion = static_cast<int>(JsonUtils::GetInteger(json, "protocolVersion").value_or(1));
		session.Host = JsonUtils::GetString(json, "host").value_or("127.0.0.1");
		session.Mode = JsonUtils::GetString(json, "mode").value_or("");
		session.Project = JsonUtils::GetString(json, "project").value_or("");
		session.EditorVersion = JsonUtils::GetString(json, "editorVersion").value_or("");
		session.StartedAt = JsonUtils::GetString(json, "startedAt").value_or("");
		return session;
	}

	std::filesystem::path SessionFile::GetPath(const std::filesystem::path& projectDirectory)
	{
		return projectDirectory / "Library" / "EditorSession.json";
	}

	std::filesystem::path SessionFile::GetLockPath(const std::filesystem::path& projectDirectory)
	{
		return projectDirectory / "Library" / "EditorLock";
	}

	Result<void> SessionFile::Write(const std::filesystem::path& file, const EditorSession& session)
	{
		if (Result<void> folder = FileSystem::CreateDirectories(file.parent_path()); folder.IsError())
			return folder;
		return FileSystem::WriteTextAtomicPrivate(file, JsonUtils::DumpPretty(session.ToJson()) + "\n");
	}

	Result<EditorSession> SessionFile::Read(const std::filesystem::path& file)
	{
		Result<std::string> text = FileSystem::ReadText(file);
		if (text.IsError())
			return Error(text.GetError());
		Result<Json> json = JsonUtils::Parse(*text);
		if (json.IsError())
			return Error("'{}' is not valid JSON: {}", FileSystem::ToUTF8(file), json.GetError());
		Result<EditorSession> session = EditorSession::FromJson(*json);
		if (session.IsError())
			return Error("'{}': {}", FileSystem::ToUTF8(file), session.GetError());
		return session;
	}

	Result<std::string> SessionFile::GenerateToken()
	{
		std::array<uint8_t, 32> bytes{};
		if (Result<void> random = Platform::GetSecureRandomBytes(bytes); random.IsError())
			return Error(random.GetError());
		std::string token;
		token.reserve(bytes.size() * 2);
		for (uint8_t byte : bytes)
			token += fmt::format("{:02x}", byte);
		return token;
	}

	bool SessionFile::TokensMatch(std::string_view expected, std::string_view given)
	{
		// Every byte of the expected token is compared, whatever the given one contains.
		uint8_t difference = expected.size() == given.size() ? 0 : 1;
		for (size_t i = 0; i < expected.size(); i++)
		{
			const char other = i < given.size() ? given[i] : '\0';
			difference |= static_cast<uint8_t>(expected[i] ^ other);
		}
		return difference == 0;
	}

}
