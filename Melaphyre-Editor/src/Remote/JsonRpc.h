#pragma once

#include "Commands/CommandError.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// One JSON-RPC 2.0 request or notification (Docs/Design/RemoteControl.md §6.5): params are by
	// name (an object), ids are strings or integers.
	struct RpcRequest
	{
		Json Id;              // null for notifications
		bool HasId = false;   // false: a notification, never answered
		std::string Method;
		Json Params = Json::object();
	};

	// One entry of a received message: a valid request, or the error response an invalid one gets.
	struct RpcItem
	{
		std::optional<RpcRequest> Request;
		Json ErrorResponse; // set when Request is empty (null when nothing must be answered)
	};

	// A received line: a single message or a batch (array), in order.
	struct RpcMessage
	{
		bool IsBatch = false;
		std::vector<RpcItem> Items;
	};

	class JsonRpc
	{
	public:
		// Parses one line. Never fails: malformed input becomes items carrying error responses
		// (ParseError for bad JSON, InvalidRequest for bad envelopes; ids echoed when readable).
		static RpcMessage Parse(std::string_view line);
		// Validates one request object.
		static RpcItem ParseRequest(const Json& message);

		static Json MakeRequest(const Json& id, std::string_view method, const Json& params);
		static Json MakeNotification(std::string_view method, const Json& params);
		static Json MakeResult(const Json& id, Json result);
		static Json MakeError(const Json& id, const CommandError& error);
		static bool IsValidId(const Json& id);
	};

}
