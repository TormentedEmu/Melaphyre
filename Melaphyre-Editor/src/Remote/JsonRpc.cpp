#include "JsonRpc.h"

#include <spdlog/fmt/fmt.h>


namespace Melaphyre {

	namespace {

		RpcItem Invalid(const Json& id, std::string reason)
		{
			RpcItem item;
			CommandError error = CommandError::Make(ErrorCode::InvalidRequest, fmt::format("Invalid request: {}", reason));
			error.WithData("reason", std::move(reason));
			item.ErrorResponse = JsonRpc::MakeError(id, error);
			return item;
		}

	}

	bool JsonRpc::IsValidId(const Json& id)
	{
		return id.is_string() || id.is_number_integer();
	}

	RpcItem JsonRpc::ParseRequest(const Json& message)
	{
		if (!message.is_object())
			return Invalid(nullptr, "a request must be a JSON object");

		const Json* id = JsonUtils::Find(message, "id");
		const bool hasId = id != nullptr;
		const Json echoedId = hasId && IsValidId(*id) ? *id : Json(nullptr);
		if (hasId && !IsValidId(*id))
			return Invalid(nullptr, "\"id\" must be a string or an integer");

		const Json* version = JsonUtils::Find(message, "jsonrpc");
		if (!version || *version != "2.0")
			return Invalid(echoedId, "\"jsonrpc\" must be \"2.0\"");
		const Json* method = JsonUtils::Find(message, "method");
		if (!method || !method->is_string() || method->get_ref<const std::string&>().empty())
			return Invalid(echoedId, "\"method\" must be a non-empty string");

		RpcRequest request;
		request.HasId = hasId;
		request.Id = echoedId;
		request.Method = method->get<std::string>();
		if (const Json* params = JsonUtils::Find(message, "params"))
		{
			if (params->is_array())
			{
				RpcItem item;
				CommandError error = CommandError::Make(ErrorCode::InvalidParams, fmt::format("{}: parameters must be passed by name (a JSON object), not as an array", request.Method));
				item.ErrorResponse = hasId ? MakeError(echoedId, error) : Json(nullptr);
				return item;
			}
			if (!params->is_object() && !params->is_null())
				return Invalid(echoedId, "\"params\" must be an object");
			if (params->is_object())
				request.Params = *params;
		}
		RpcItem item;
		item.Request = std::move(request);
		return item;
	}

	RpcMessage JsonRpc::Parse(std::string_view line)
	{
		RpcMessage message;
		JsonUtils::ParseFailure failure;
		Result<Json> document = JsonUtils::Parse(line, &failure);
		if (document.IsError())
		{
			RpcItem item;
			// Too deep or too many members: a valid document the editor refuses (not a parse error).
			const bool tooDeep = failure.Byte == 0 && (JsonUtils::ExceedsDepth(line, JsonUtils::MaxDepth) || JsonUtils::ExceedsMemberLimit(line, JsonUtils::MaxObjectMembers));
			CommandError error = tooDeep ? CommandError::Make(ErrorCode::InvalidRequest, failure.Message).WithData("reason", failure.Message)
										 : CommandError::Make(ErrorCode::ParseError, fmt::format("Parse error: {}", failure.Message)).WithData("byte", failure.Byte).WithData("detail", failure.Message);
			item.ErrorResponse = MakeError(nullptr, error);
			message.Items.push_back(std::move(item));
			return message;
		}

		if (document->is_array())
		{
			message.IsBatch = true;
			if (document->empty())
			{
				message.IsBatch = false;
				message.Items.push_back(Invalid(nullptr, "an empty batch"));
				return message;
			}
			for (const Json& element : *document)
				message.Items.push_back(ParseRequest(element));
			return message;
		}
		message.Items.push_back(ParseRequest(*document));
		return message;
	}

	Json JsonRpc::MakeRequest(const Json& id, std::string_view method, const Json& params)
	{
		Json request = Json::object();
		request["jsonrpc"] = "2.0";
		request["id"] = id;
		request["method"] = std::string(method);
		request["params"] = params.is_null() ? Json::object() : params;
		return request;
	}

	Json JsonRpc::MakeNotification(std::string_view method, const Json& params)
	{
		Json notification = Json::object();
		notification["jsonrpc"] = "2.0";
		notification["method"] = std::string(method);
		notification["params"] = params.is_null() ? Json::object() : params;
		return notification;
	}

	Json JsonRpc::MakeResult(const Json& id, Json result)
	{
		Json response = Json::object();
		response["jsonrpc"] = "2.0";
		response["id"] = id;
		response["result"] = std::move(result);
		return response;
	}

	Json JsonRpc::MakeError(const Json& id, const CommandError& error)
	{
		Json response = Json::object();
		response["jsonrpc"] = "2.0";
		response["id"] = id;
		response["error"] = error.ToJson();
		return response;
	}

}
