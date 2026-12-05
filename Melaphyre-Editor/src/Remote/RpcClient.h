#pragma once

#include "Commands/CommandError.h"

#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Result.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	// The answer to a call: a result object, or the editor's error.
	struct RpcResponse
	{
		Json Result;
		std::optional<CommandError> Error;

		bool IsOk() const { return !Error.has_value(); }
	};

	// Why a call got no answer.
	enum class RpcFailure
	{
		None = 0,
		Timeout,
		Disconnected,
		Protocol // the editor sent something that is not a JSON-RPC response
	};

	struct RpcCallResult
	{
		RpcFailure Failure = RpcFailure::None;
		std::string Message; // when Failure is not None
		RpcResponse Response;
	};

	// A blocking JSON-RPC client for the editor's server (the CLI, the MCP bridge and the tests). One
	// call at a time; notifications the editor sends in between are skipped.
	class RpcClient
	{
	public:
		RpcClient() = default;

		// Connects to 127.0.0.1:port and authenticates with the token.
		static Result<RpcClient> Connect(uint16_t port, std::string_view token, std::string_view clientName, std::chrono::milliseconds timeout);

		// Sends a request and waits for its response. A zero timeout waits without limit.
		RpcCallResult Call(std::string_view method, const Json& params, std::chrono::milliseconds timeout);
		Result<void> Notify(std::string_view method, const Json& params);

		bool IsConnected() const { return m_Stream.IsOpen(); }
		void Close() { m_Stream.Close(); }
		// What session.authenticate returned (protocol and editor versions, mode, project).
		const Json& GetSessionInfo() const { return m_SessionInfo; }
	private:
		TcpStream m_Stream;
		int64_t m_NextID = 1;
		Json m_SessionInfo = Json::object();
	};

}
