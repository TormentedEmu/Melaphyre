#include "RpcClient.h"

#include "Remote/JsonRpc.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre {

	namespace {

		constexpr size_t MaxResponseBytes = 256ull * 1024 * 1024;
		constexpr uint32_t MaxResponseDepth = 1024;
		// "Without limit" in practice; Platform::ClampTimeout caps it anyway.
		constexpr std::chrono::milliseconds Forever = std::chrono::hours(24);

	}

	Result<RpcClient> RpcClient::Connect(uint16_t port, std::string_view token, std::string_view clientName, std::chrono::milliseconds timeout)
	{
		Result<TcpStream> stream = TcpStream::Connect(port, timeout);
		if (stream.IsError())
			return Error(stream.GetError());
		RpcClient client;
		client.m_Stream = std::move(*stream);
		client.m_Stream.SetMaxLineLength(MaxResponseBytes);

		Json params = Json::object();
		params["token"] = std::string(token);
		params["client"] = Json{ { "name", std::string(clientName) } };
		RpcCallResult authenticated = client.Call("session.authenticate", params, timeout);
		if (authenticated.Failure != RpcFailure::None)
			return Error("the editor did not answer the authentication: {}", authenticated.Message);
		if (!authenticated.Response.IsOk())
		{
			// "authentication failed" only for a refused token: the CLI maps it to its own exit code.
			if (authenticated.Response.Error->Code == ErrorCode::Unauthorized)
				return Error("authentication failed: {}", authenticated.Response.Error->Message);
			return Error("the editor refused the connection: {}", authenticated.Response.Error->Message);
		}
		client.m_SessionInfo = std::move(authenticated.Response.Result);
		return client;
	}

	RpcCallResult RpcClient::Call(std::string_view method, const Json& params, std::chrono::milliseconds timeout)
	{
		RpcCallResult result;
		if (!m_Stream.IsOpen())
		{
			result.Failure = RpcFailure::Disconnected;
			result.Message = "not connected to the editor";
			return result;
		}
		const int64_t id = m_NextID++;
		if (Result<void> sent = m_Stream.SendLine(JsonUtils::Dump(JsonRpc::MakeRequest(id, method, params)), std::chrono::seconds(30)); sent.IsError())
		{
			result.Failure = RpcFailure::Disconnected;
			result.Message = sent.GetError();
			return result;
		}

		const auto deadline = std::chrono::steady_clock::now() + (timeout.count() == 0 ? Forever : timeout);
		for (;;)
		{
			const auto now = std::chrono::steady_clock::now();
			if (now >= deadline)
			{
				result.Failure = RpcFailure::Timeout;
				result.Message = fmt::format("no answer to {} within {} s", method, std::chrono::duration_cast<std::chrono::seconds>(timeout).count());
				return result;
			}
			Result<std::optional<std::string>> line = m_Stream.ReceiveLine(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now));
			if (line.IsError())
			{
				result.Failure = RpcFailure::Disconnected;
				result.Message = fmt::format("the connection to the editor was lost: {}", line.GetError());
				return result;
			}
			if (!line->has_value())
				continue;

			// Results can nest deeper than requests may (scene.get of a deep hierarchy); the parser
			// is not recursive, so the editor's own messages get a generous limit.
			Result<Json> message = JsonUtils::Parse(**line, nullptr, MaxResponseDepth);
			if (message.IsError() || !message->is_object())
			{
				result.Failure = RpcFailure::Protocol;
				result.Message = fmt::format("the editor sent an invalid message: {}", message.IsError() ? message.GetError() : std::string("not an object"));
				return result;
			}
			const Json* responseID = JsonUtils::Find(*message, "id");
			if (!responseID || responseID->is_null())
			{
				// A notification, or an error the server could not attribute to a request.
				if (const Json* error = JsonUtils::Find(*message, "error"))
				{
					result.Response.Error = CommandError::FromJson(*error);
					return result;
				}
				continue;
			}
			if (*responseID != id)
				continue;
			if (const Json* error = JsonUtils::Find(*message, "error"))
				result.Response.Error = CommandError::FromJson(*error);
			else if (const Json* value = JsonUtils::Find(*message, "result"))
				result.Response.Result = *value;
			else
			{
				result.Failure = RpcFailure::Protocol;
				result.Message = "the response has neither a result nor an error";
			}
			return result;
		}
	}

	Result<void> RpcClient::Notify(std::string_view method, const Json& params)
	{
		if (!m_Stream.IsOpen())
			return Error("not connected to the editor");
		return m_Stream.SendLine(JsonUtils::Dump(JsonRpc::MakeNotification(method, params)), std::chrono::seconds(30));
	}

}
