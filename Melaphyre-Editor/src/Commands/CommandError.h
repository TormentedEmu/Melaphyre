#pragma once

#include "Commands/Json.h"

#include "Melaphyre/Core/Assert.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Melaphyre {

	// Error codes of the command layer and the remote protocol (Docs/Design/RemoteControl.md §4).
	// Negative codes are JSON-RPC's own; positive codes are the editor's application errors.
	enum class ErrorCode : int32_t
	{
		ParseError = -32700,
		InvalidRequest = -32600,
		MethodNotFound = -32601,
		InvalidParams = -32602,
		InternalError = -32603,

		Unauthorized = 1001,
		NoProject = 1002,
		WrongPlayMode = 1003,
		Busy = 1004,
		Cancelled = 1005,
		Timeout = 1006,
		Unsupported = 1007,

		EntityNotFound = 1101,
		ComponentTypeNotFound = 1102,
		ComponentMissing = 1103,
		FieldNotFound = 1104,
		AssetNotFound = 1105,
		NotFound = 1106,

		AlreadyExists = 1201,
		ComponentAlreadyPresent = 1202,
		InvalidHierarchy = 1203,
		AmbiguousReference = 1204,
		TypeMismatch = 1205,
		ReadOnly = 1206,
		InvalidValue = 1207,
		UnsavedChanges = 1208,
		NotAllowed = 1209,
		Locked = 1210,

		IoError = 1301,
		ImportFailed = 1302,
		InvalidFile = 1303,
		PathOutsideProject = 1304,
		ProtectedPath = 1305,
		PathOutsideAssets = 1306,

		LuaError = 1401,
		LuaTimeout = 1402,
		DebuggerStopped = 1403,

		BuildFailed = 1501,
		BuildVerificationFailed = 1502,

		NetworkError = 1601,
		HttpError = 1602,
		IntegrityError = 1603,

		GpuUnavailable = 1701,
		ViewUnavailable = 1702,

		PluginError = 1801
	};

	// "EntityNotFound"; "Unknown" for codes outside the table.
	std::string_view ErrorCodeName(ErrorCode code);
	// Every code, in table order (the generated documentation lists them).
	const std::vector<ErrorCode>& GetAllErrorCodes();
	// One-line meaning of a code for the documentation.
	std::string_view ErrorCodeDescription(ErrorCode code);

	// A failed command: the message names the thing that failed ("Entity 'Plyer' not found"), Data
	// always carries "name" (the code's name) and usually a "hint" that tells the caller what to do.
	struct CommandError
	{
		ErrorCode Code = ErrorCode::InternalError;
		std::string Message;
		Json Data = Json::object();

		static CommandError Make(ErrorCode code, std::string message, std::string hint = {});
		CommandError& WithData(std::string_view key, Json value);

		// The JSON-RPC error object: { "code", "message", "data": { "name", ... } }.
		Json ToJson() const;
		// Reads an error object received over the wire; malformed objects become InternalError.
		static CommandError FromJson(const Json& error);
		// "EntityNotFound (1101): Entity 'Plyer' not found" plus the hint on a second line.
		std::string Describe() const;
	};

	// A value or a CommandError, for helpers that resolve references or convert values.
	template<typename T>
	class [[nodiscard]] Expected
	{
	public:
		Expected(T value)
			: m_Storage(std::in_place_index<0>, std::move(value))
		{
		}

		Expected(CommandError error)
			: m_Storage(std::in_place_index<1>, std::move(error))
		{
		}

		bool IsOk() const { return m_Storage.index() == 0; }
		bool IsError() const { return !IsOk(); }
		explicit operator bool() const { return IsOk(); }

		T& operator*()
		{
			MP_CORE_ASSERT(IsOk(), "Expected: no value");
			return std::get<0>(m_Storage);
		}

		const T& operator*() const
		{
			MP_CORE_ASSERT(IsOk(), "Expected: no value");
			return std::get<0>(m_Storage);
		}

		T* operator->() { return &**this; }
		const T* operator->() const { return &**this; }

		const CommandError& GetError() const
		{
			MP_CORE_ASSERT(!IsOk(), "Expected: no error");
			return std::get<1>(m_Storage);
		}
	private:
		std::variant<T, CommandError> m_Storage;
	};

	// What a command handler returns: a JSON object or an error.
	class [[nodiscard]] CommandResult
	{
	public:
		CommandResult(Json value)
			: m_Value(std::move(value))
		{
		}

		CommandResult(CommandError error)
			: m_Error(std::move(error))
		{
		}

		static CommandResult Ok(Json value = Json::object()) { return CommandResult(std::move(value)); }

		bool IsOk() const { return !m_Error.has_value(); }
		explicit operator bool() const { return IsOk(); }

		const Json& GetValue() const
		{
			MP_CORE_ASSERT(IsOk(), "CommandResult::GetValue() on an error");
			return m_Value;
		}

		Json& GetValue()
		{
			MP_CORE_ASSERT(IsOk(), "CommandResult::GetValue() on an error");
			return m_Value;
		}

		const CommandError& GetError() const
		{
			MP_CORE_ASSERT(!IsOk(), "CommandResult::GetError() on a success");
			return *m_Error;
		}
	private:
		Json m_Value;
		std::optional<CommandError> m_Error;
	};

}
