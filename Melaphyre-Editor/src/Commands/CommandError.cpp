#include "CommandError.h"

#include <spdlog/fmt/fmt.h>

#include <array>

namespace Melaphyre {

	namespace {

		struct ErrorCodeInfo
		{
			ErrorCode Code;
			std::string_view Name;
			std::string_view Description;
		};

		constexpr std::array ErrorCodeTable = {
			ErrorCodeInfo{ ErrorCode::ParseError, "ParseError", "The message is not valid JSON." },
			ErrorCodeInfo{ ErrorCode::InvalidRequest, "InvalidRequest", "Not a valid JSON-RPC request (bad `jsonrpc`/`id`, too large, too deep, empty batch)." },
			ErrorCodeInfo{ ErrorCode::MethodNotFound, "MethodNotFound", "Unknown command; `data.suggestions` lists close names." },
			ErrorCodeInfo{ ErrorCode::InvalidParams, "InvalidParams", "The parameters do not match the command's schema; `data.errors` lists `{pointer, message}`." },
			ErrorCodeInfo{ ErrorCode::InternalError, "InternalError", "An editor bug; logged with context." },
			ErrorCodeInfo{ ErrorCode::Unauthorized, "Unauthorized", "The connection has not authenticated with the session token." },
			ErrorCodeInfo{ ErrorCode::NoProject, "NoProject", "The command needs an open project." },
			ErrorCodeInfo{ ErrorCode::WrongPlayMode, "WrongPlayMode", "Not allowed in the current play state (`data.state`, `data.allowed`)." },
			ErrorCodeInfo{ ErrorCode::Busy, "Busy", "The editor cannot take the request now (`data.reason`)." },
			ErrorCodeInfo{ ErrorCode::Cancelled, "Cancelled", "The request was cancelled." },
			ErrorCodeInfo{ ErrorCode::Timeout, "Timeout", "A documented wait timed out." },
			ErrorCodeInfo{ ErrorCode::Unsupported, "Unsupported", "Not available in this build, mode or platform." },
			ErrorCodeInfo{ ErrorCode::EntityNotFound, "EntityNotFound", "An entity reference resolves to nothing; `data.suggestions` lists close entities." },
			ErrorCodeInfo{ ErrorCode::ComponentTypeNotFound, "ComponentTypeNotFound", "Unknown component type name." },
			ErrorCodeInfo{ ErrorCode::ComponentMissing, "ComponentMissing", "The entity lacks the component." },
			ErrorCodeInfo{ ErrorCode::FieldNotFound, "FieldNotFound", "Unknown field, script property, setting or import key." },
			ErrorCodeInfo{ ErrorCode::AssetNotFound, "AssetNotFound", "An asset reference resolves to nothing." },
			ErrorCodeInfo{ ErrorCode::NotFound, "NotFound", "Another named thing (method, tag, file, HDRI id) was not found." },
			ErrorCodeInfo{ ErrorCode::AlreadyExists, "AlreadyExists", "The target path exists." },
			ErrorCodeInfo{ ErrorCode::ComponentAlreadyPresent, "ComponentAlreadyPresent", "The entity already has the component." },
			ErrorCodeInfo{ ErrorCode::InvalidHierarchy, "InvalidHierarchy", "The change would make an entity its own ancestor." },
			ErrorCodeInfo{ ErrorCode::AmbiguousReference, "AmbiguousReference", "A name or path matches several entities; `data.candidates` lists them." },
			ErrorCodeInfo{ ErrorCode::TypeMismatch, "TypeMismatch", "A value or asset of the wrong type." },
			ErrorCodeInfo{ ErrorCode::ReadOnly, "ReadOnly", "Read-only field, built-in asset or model sub-asset." },
			ErrorCodeInfo{ ErrorCode::InvalidValue, "InvalidValue", "Out of range, not finite, bad enum name, malformed color or index." },
			ErrorCodeInfo{ ErrorCode::UnsavedChanges, "UnsavedChanges", "The command would discard unsaved changes; pass `unsavedChanges`." },
			ErrorCodeInfo{ ErrorCode::NotAllowed, "NotAllowed", "The operation is not permitted on this target." },
			ErrorCodeInfo{ ErrorCode::Locked, "Locked", "The project is open in another editor process." },
			ErrorCodeInfo{ ErrorCode::IoError, "IoError", "A file-system operation failed." },
			ErrorCodeInfo{ ErrorCode::ImportFailed, "ImportFailed", "An importer failed." },
			ErrorCodeInfo{ ErrorCode::InvalidFile, "InvalidFile", "Malformed content (YAML, JSON, not UTF-8)." },
			ErrorCodeInfo{ ErrorCode::PathOutsideProject, "PathOutsideProject", "A path leaves the project (absolute, or with `..`)." },
			ErrorCodeInfo{ ErrorCode::ProtectedPath, "ProtectedPath", "A file the editor manages: `Library/` (caches, session, lock) or the project file (`data.reason`)." },
			ErrorCodeInfo{ ErrorCode::PathOutsideAssets, "PathOutsideAssets", "The command makes assets, which live in the asset folder (`Assets/`)." },
			ErrorCodeInfo{ ErrorCode::LuaError, "LuaError", "A Lua syntax or runtime error." },
			ErrorCodeInfo{ ErrorCode::LuaTimeout, "LuaTimeout", "Lua code exceeded its instruction budget." },
			ErrorCodeInfo{ ErrorCode::DebuggerStopped, "DebuggerStopped", "The game is stopped in the Lua debugger: the command cannot run now, or it was running when the game stopped and ends once the game continues (`data.stop`). Use the debug.* commands." },
			ErrorCodeInfo{ ErrorCode::BuildFailed, "BuildFailed", "An export step failed, or the runtime is not built from the editor's sources (`data.step`, `data.detail`, `data.log`, `data.hint`)." },
			ErrorCodeInfo{ ErrorCode::BuildVerificationFailed, "BuildVerificationFailed", "The exported game failed its headless run or did not prove it ran (`data.problems`, `data.report`, `data.log`, `data.exitCode`)." },
			ErrorCodeInfo{ ErrorCode::NetworkError, "NetworkError", "Connection failure, offline, or `curl` missing." },
			ErrorCodeInfo{ ErrorCode::HttpError, "HttpError", "The server answered with an HTTP error status." },
			ErrorCodeInfo{ ErrorCode::IntegrityError, "IntegrityError", "A download's size or MD5 does not match." },
			ErrorCodeInfo{ ErrorCode::GpuUnavailable, "GpuUnavailable", "The command needs a GPU device." },
			ErrorCodeInfo{ ErrorCode::ViewUnavailable, "ViewUnavailable", "No viewport service (scene renderer) is available, or the command needs the windowed editor." },
			ErrorCodeInfo{ ErrorCode::PluginError, "PluginError", "A C# plugin command failed (`data.exception` names the managed exception)." },
		};

		const ErrorCodeInfo* FindInfo(ErrorCode code)
		{
			for (const ErrorCodeInfo& info : ErrorCodeTable)
			{
				if (info.Code == code)
					return &info;
			}
			return nullptr;
		}

	}

	std::string_view ErrorCodeName(ErrorCode code)
	{
		const ErrorCodeInfo* info = FindInfo(code);
		return info ? info->Name : std::string_view("Unknown");
	}

	const std::vector<ErrorCode>& GetAllErrorCodes()
	{
		static const std::vector<ErrorCode> s_Codes = [] {
			std::vector<ErrorCode> codes;
			for (const ErrorCodeInfo& info : ErrorCodeTable)
				codes.push_back(info.Code);
			return codes;
		}();
		return s_Codes;
	}

	std::string_view ErrorCodeDescription(ErrorCode code)
	{
		const ErrorCodeInfo* info = FindInfo(code);
		return info ? info->Description : std::string_view();
	}

	CommandError CommandError::Make(ErrorCode code, std::string message, std::string hint)
	{
		CommandError error;
		error.Code = code;
		error.Message = std::move(message);
		error.Data = Json::object();
		error.Data["name"] = std::string(ErrorCodeName(code));
		if (!hint.empty())
			error.Data["hint"] = std::move(hint);
		return error;
	}

	CommandError& CommandError::WithData(std::string_view key, Json value)
	{
		if (!Data.is_object())
			Data = Json::object();
		Data[std::string(key)] = std::move(value);
		return *this;
	}

	Json CommandError::ToJson() const
	{
		Json data = Data.is_object() ? Data : Json::object();
		if (!data.contains("name"))
			data["name"] = std::string(ErrorCodeName(Code));
		Json error = Json::object();
		error["code"] = static_cast<int32_t>(Code);
		error["message"] = Message;
		error["data"] = std::move(data);
		return error;
	}

	CommandError CommandError::FromJson(const Json& error)
	{
		CommandError result;
		const std::optional<int64_t> code = JsonUtils::GetInteger(error, "code");
		const std::optional<std::string> message = JsonUtils::GetString(error, "message");
		if (!code || !message)
			return Make(ErrorCode::InternalError, fmt::format("malformed error object: {}", JsonUtils::Dump(error)));
		result.Code = static_cast<ErrorCode>(*code);
		result.Message = *message;
		const Json* data = JsonUtils::Find(error, "data");
		result.Data = data && data->is_object() ? *data : Json::object();
		return result;
	}

	std::string CommandError::Describe() const
	{
		const std::optional<std::string> name = JsonUtils::GetString(Data, "name");
		std::string text = fmt::format("{} ({}): {}", name ? *name : std::string(ErrorCodeName(Code)), static_cast<int32_t>(Code), Message);
		if (const std::optional<std::string> hint = JsonUtils::GetString(Data, "hint"))
			text += "\nHint: " + *hint;
		if (const Json* errors = JsonUtils::Find(Data, "errors"); errors && errors->is_array())
		{
			for (const Json& violation : *errors)
			{
				const std::optional<std::string> pointer = JsonUtils::GetString(violation, "pointer");
				const std::optional<std::string> detail = JsonUtils::GetString(violation, "message");
				if (detail)
					text += fmt::format("\n  {}: {}", pointer && !pointer->empty() ? *pointer : std::string("(params)"), *detail);
			}
		}
		return text;
	}

}
