#include "mppch.h"
#include "DebugAdapter.h"

#include "Melaphyre/Core/FileSystem.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>

namespace Melaphyre {

	namespace {

		using Json = nlohmann::json;

		constexpr std::string_view FilterUncaught = "uncaught";
		constexpr std::string_view FilterAll = "all";
		// Like debug.setBreakpoints: the line hook and each condition's evaluation scale with it.
		constexpr size_t MaxBreakpointsPerScript = 1000;

		std::string Lowercase(std::string_view text)
		{
			std::string lower(text);
			std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return lower;
		}

		std::string Generic(std::string_view path)
		{
			std::string generic(path);
			std::replace(generic.begin(), generic.end(), '\\', '/');
			return generic;
		}

		// Reads optional typed fields; a field of the wrong type is an error naming it.
		class Arguments
		{
		public:
			Arguments(const Json& json, std::string command)
				: m_Json(json), m_Command(std::move(command))
			{
			}

			const Json* Find(std::string_view name) const
			{
				if (!m_Json.is_object())
					return nullptr;
				auto it = m_Json.find(std::string(name));
				return it == m_Json.end() || it->is_null() ? nullptr : &*it;
			}

			Result<std::optional<int64_t>> Integer(std::string_view name) const
			{
				const Json* value = Find(name);
				if (!value)
					return std::optional<int64_t>();
				if (!value->is_number_integer())
					return Error("{}: arguments.{} must be an integer", m_Command, name);
				return std::optional<int64_t>(value->get<int64_t>());
			}

			Result<std::optional<std::string>> String(std::string_view name) const
			{
				const Json* value = Find(name);
				if (!value)
					return std::optional<std::string>();
				if (!value->is_string())
					return Error("{}: arguments.{} must be a string", m_Command, name);
				return std::optional<std::string>(value->get<std::string>());
			}

			Result<bool> Boolean(std::string_view name, bool fallback) const
			{
				const Json* value = Find(name);
				if (!value)
					return fallback;
				if (!value->is_boolean())
					return Error("{}: arguments.{} must be a boolean", m_Command, name);
				return value->get<bool>();
			}

			Result<uint32_t> Id(std::string_view name) const
			{
				Result<std::optional<int64_t>> value = Integer(name);
				if (value.IsError())
					return Error(value.GetError());
				if (!*value || **value < 0 || **value > static_cast<int64_t>(UINT32_MAX))
					return Error("{}: arguments.{} is required (a non-negative integer)", m_Command, name);
				return static_cast<uint32_t>(**value);
			}
		private:
			const Json& m_Json;
			std::string m_Command;
		};

	}

	DebugAdapter::DebugAdapter(DebugAdapterOptions options, Sender sender, IDebugAdapterHost* host)
		: m_Options(std::move(options)), m_Sender(std::move(sender)), m_Host(host)
	{
		LuaDebugger& debugger = LuaDebugger::Get();
		debugger.BeginSession();
		debugger.AddListener(this);
	}

	DebugAdapter::~DebugAdapter()
	{
		LuaDebugger& debugger = LuaDebugger::Get();
		debugger.RemoveListener(this);
		debugger.EndSession();
	}

	std::string DebugAdapter::ToClientPath(std::string_view scriptPath) const
	{
		if (m_Options.ProjectDirectory.empty())
			return std::string(scriptPath);
		std::filesystem::path file = m_Options.ProjectDirectory / FileSystem::FromUTF8(scriptPath);
		file.make_preferred();
		return FileSystem::ToUTF8(file.lexically_normal());
	}

	std::optional<std::string> DebugAdapter::ToScriptPath(std::string_view clientPath) const
	{
		const std::string path = Generic(clientPath);
		if (!m_Options.ProjectDirectory.empty())
		{
			std::string root = Generic(FileSystem::ToUTF8(m_Options.ProjectDirectory.lexically_normal()));
			while (!root.empty() && root.back() == '/')
				root.pop_back();
			// Drive letters and, on Windows and macOS, whole paths may differ in case between clients.
			if (path.size() > root.size() + 1 && path[root.size()] == '/' && Lowercase(path.substr(0, root.size())) == Lowercase(root))
				return path.substr(root.size() + 1);
		}
		// A copy of the project elsewhere (an exported game's sources): its "Assets/" part.
		if (path.starts_with("Assets/"))
			return path;
		const size_t assets = path.rfind("/Assets/");
		if (assets == std::string::npos)
			return std::nullopt;
		return path.substr(assets + 1);
	}

	// --- Messages ----------------------------------------------------------------------------------

	void DebugAdapter::Send(Json& message)
	{
		message["seq"] = m_NextSequence++;
		if (m_Sender)
			m_Sender(message.dump(-1, ' ', false, Json::error_handler_t::replace));
	}

	void DebugAdapter::Respond(int64_t requestSequence, const std::string& command, const Json& body)
	{
		Json message = { { "type", "response" }, { "request_seq", requestSequence }, { "success", true }, { "command", command } };
		if (!body.is_null())
			message["body"] = body;
		Send(message);
	}

	void DebugAdapter::Fail(int64_t requestSequence, const std::string& command, const std::string& text)
	{
		Json message = { { "type", "response" }, { "request_seq", requestSequence }, { "success", false }, { "command", command }, { "message", text } };
		message["body"] = { { "error", { { "id", 1 }, { "format", text }, { "showUser", false } } } };
		Send(message);
	}

	void DebugAdapter::SendEvent(const std::string& event, const Json& body)
	{
		Json message = { { "type", "event" }, { "event", event } };
		if (!body.is_null())
			message["body"] = body;
		Send(message);
	}

	void DebugAdapter::HandleMessage(std::string_view text)
	{
		const Json message = Json::parse(text, nullptr, false);
		if (message.is_discarded() || !message.is_object())
		{
			SendEvent("output", { { "category", "stderr" }, { "output", "Melaphyre: a message that is not a JSON object was ignored\n" } });
			return;
		}
		auto type = message.find("type");
		auto command = message.find("command");
		auto sequence = message.find("seq");
		if (type == message.end() || *type != "request")
			return; // responses to reverse requests and events from clients are not used
		const int64_t requestSequence = sequence != message.end() && sequence->is_number_integer() ? sequence->get<int64_t>() : 0;
		if (command == message.end() || !command->is_string())
		{
			Fail(requestSequence, "", "the request has no command");
			return;
		}
		const std::string name = command->get<std::string>();
		auto arguments = message.find("arguments");
		static const Json s_NoArguments = Json::object();
		try
		{
			HandleRequest(requestSequence, name, arguments != message.end() ? *arguments : s_NoArguments);
		}
		catch (const nlohmann::json::exception& exception)
		{
			Fail(requestSequence, name, fmt::format("{}: malformed arguments ({})", name, exception.what()));
		}
	}

	Json DebugAdapter::MakeSource(std::string_view scriptPath)
	{
		const size_t slash = scriptPath.rfind('/');
		Json source = { { "name", std::string(slash == std::string_view::npos ? scriptPath : scriptPath.substr(slash + 1)) } };
		if (!m_Options.ProjectDirectory.empty())
		{
			source["path"] = ToClientPath(scriptPath);
			return source;
		}
		auto it = std::find(m_SourceReferences.begin(), m_SourceReferences.end(), scriptPath);
		if (it == m_SourceReferences.end())
			it = m_SourceReferences.insert(m_SourceReferences.end(), std::string(scriptPath));
		source["sourceReference"] = static_cast<int64_t>(it - m_SourceReferences.begin()) + 1;
		source["path"] = std::string(scriptPath);
		return source;
	}

	Json DebugAdapter::MakeBreakpoint(const LuaBreakpoint& breakpoint)
	{
		Json result = { { "id", breakpoint.Id }, { "verified", breakpoint.Verified }, { "line", breakpoint.Line }, { "source", MakeSource(breakpoint.Path) } };
		if (!breakpoint.Message.empty())
			result["message"] = breakpoint.Message;
		return result;
	}

	Json DebugAdapter::MakeVariable(const LuaVariable& variable)
	{
		Json result = { { "name", variable.Name }, { "value", variable.Value }, { "type", variable.Type }, { "variablesReference", variable.VariablesReference } };
		if (variable.NamedVariables > 0)
			result["namedVariables"] = variable.NamedVariables;
		if (variable.IndexedVariables > 0)
			result["indexedVariables"] = variable.IndexedVariables;
		if (!variable.EvaluateName.empty())
			result["evaluateName"] = variable.EvaluateName;
		return result;
	}

	void DebugAdapter::HandleRequest(int64_t sequence, const std::string& command, const Json& json)
	{
		LuaDebugger& debugger = LuaDebugger::Get();
		const Arguments arguments(json, command);
		auto fail = [&](const std::string& message) { Fail(sequence, command, message); };

		if (command == "initialize")
		{
			Json filters = Json::array({
				{ { "filter", FilterUncaught }, { "label", "Uncaught errors" }, { "description", "Errors no pcall catches (they would stop a behaviour)" }, { "default", false } },
				{ { "filter", FilterAll }, { "label", "All errors" }, { "description", "Also errors caught by pcall and xpcall" }, { "default", false } },
			});
			Json capabilities = {
				{ "supportsConfigurationDoneRequest", true },
				{ "supportsConditionalBreakpoints", true },
				{ "supportsHitConditionalBreakpoints", true },
				{ "supportsLogPoints", true },
				{ "supportsEvaluateForHovers", true },
				{ "supportsSetVariable", true },
				{ "supportsTerminateRequest", true },
				{ "supportTerminateDebuggee", true },
				{ "supportsDelayedStackTraceLoading", true },
				{ "exceptionBreakpointFilters", filters },
			};
			Respond(sequence, command, capabilities);
			SendEvent("initialized", nullptr);
			return;
		}
		if (command == "launch" || command == "attach")
		{
			// The engine is already running: launching and attaching both attach. An optional
			// "projectRoot" says where the client keeps the project's files.
			Result<std::optional<std::string>> root = arguments.String("projectRoot");
			if (root.IsError())
				return fail(root.GetError());
			if (*root && !(*root)->empty())
				m_Options.ProjectDirectory = FileSystem::FromUTF8(**root);
			return Respond(sequence, command, nullptr);
		}
		if (command == "configurationDone")
		{
			m_Configured = true;
			return Respond(sequence, command, nullptr);
		}
		if (command == "setBreakpoints")
		{
			const Json* source = arguments.Find("source");
			if (!source || !source->is_object() || !source->contains("path") || !(*source)["path"].is_string())
				return fail("setBreakpoints: arguments.source.path must be a string");
			const std::string clientPath = (*source)["path"].get<std::string>();
			const std::optional<std::string> script = ToScriptPath(clientPath);
			std::vector<LuaBreakpointRequest> requests;
			if (const Json* list = arguments.Find("breakpoints"))
			{
				if (!list->is_array())
					return fail("setBreakpoints: arguments.breakpoints must be an array");
				if (list->size() > MaxBreakpointsPerScript)
					return fail(fmt::format("setBreakpoints: arguments.breakpoints has {} items; a script takes at most {}", list->size(), MaxBreakpointsPerScript));
				for (size_t i = 0; i < list->size(); i++)
				{
					const Json& item = (*list)[i];
					if (!item.is_object() || !item.contains("line") || !item["line"].is_number_integer())
						return fail(fmt::format("setBreakpoints: arguments.breakpoints[{}].line must be an integer", i));
					LuaBreakpointRequest request;
					request.Line = static_cast<int>(std::clamp<int64_t>(item["line"].get<int64_t>(), 0, INT32_MAX));
					const std::pair<const char*, std::string*> fields[] = { { "condition", &request.Condition }, { "hitCondition", &request.HitCondition }, { "logMessage", &request.LogMessage } };
					for (const auto& [field, target] : fields)
					{
						if (!item.contains(field) || item[field].is_null())
							continue;
						if (!item[field].is_string())
							return fail(fmt::format("setBreakpoints: arguments.breakpoints[{}].{} must be a string", i, field));
						*target = item[field].get<std::string>();
					}
					requests.push_back(std::move(request));
				}
			}
			Json breakpoints = Json::array();
			if (!script)
			{
				// Not a project script: every breakpoint stays unverified, as debug adapters report it.
				for (const LuaBreakpointRequest& request : requests)
					breakpoints.push_back({ { "verified", false }, { "line", request.Line }, { "message", fmt::format("{} is not a script of this project (no Assets folder in its path)", clientPath) } });
				return Respond(sequence, command, { { "breakpoints", breakpoints } });
			}
			Result<std::vector<LuaBreakpoint>> set = debugger.SetBreakpoints(*script, requests, this);
			if (set.IsError())
				return fail(fmt::format("setBreakpoints: {}", set.GetError()));
			for (const LuaBreakpoint& breakpoint : *set)
				breakpoints.push_back(MakeBreakpoint(breakpoint));
			return Respond(sequence, command, { { "breakpoints", breakpoints } });
		}
		if (command == "setExceptionBreakpoints")
		{
			LuaExceptionFilters filters;
			if (const Json* list = arguments.Find("filters"))
			{
				if (!list->is_array())
					return fail("setExceptionBreakpoints: arguments.filters must be an array of strings");
				for (const Json& filter : *list)
				{
					if (!filter.is_string())
						return fail("setExceptionBreakpoints: arguments.filters must be an array of strings");
					if (filter == FilterUncaught)
						filters.Uncaught = true;
					else if (filter == FilterAll)
						filters.All = true;
					else
						return fail(fmt::format("setExceptionBreakpoints: unknown filter '{}' (use \"uncaught\" or \"all\")", filter.get<std::string>()));
				}
			}
			debugger.SetExceptionFilters(filters);
			return Respond(sequence, command, { { "breakpoints", Json::array() } });
		}
		if (command == "threads")
		{
			Json threads = Json::array();
			for (const LuaThreadInfo& thread : debugger.GetThreads())
				threads.push_back({ { "id", thread.Id }, { "name", thread.Name } });
			return Respond(sequence, command, { { "threads", threads } });
		}
		if (command == "stackTrace")
		{
			Result<uint32_t> thread = arguments.Id("threadId");
			if (thread.IsError())
				return fail(thread.GetError());
			Result<std::optional<int64_t>> start = arguments.Integer("startFrame");
			Result<std::optional<int64_t>> levels = arguments.Integer("levels");
			if (start.IsError() || levels.IsError())
				return fail(start.IsError() ? start.GetError() : levels.GetError());
			Result<LuaStackTrace> trace = debugger.GetStackTrace(*thread, static_cast<uint32_t>(std::clamp<int64_t>(start->value_or(0), 0, INT32_MAX)), static_cast<uint32_t>(std::clamp<int64_t>(levels->value_or(0), 0, INT32_MAX)));
			if (trace.IsError())
				return fail(trace.GetError());
			Json frames = Json::array();
			for (const LuaStackFrame& frame : trace->Frames)
			{
				std::string name = frame.Name;
				if (!frame.Entity.empty())
					name += fmt::format(" [{}]", frame.Entity);
				Json item = { { "id", frame.Id }, { "name", name }, { "line", frame.Line }, { "column", 1 } };
				if (!frame.Native)
					item["source"] = MakeSource(frame.Path);
				else
					item["presentationHint"] = "subtle";
				frames.push_back(std::move(item));
			}
			return Respond(sequence, command, { { "stackFrames", frames }, { "totalFrames", trace->TotalFrames } });
		}
		if (command == "scopes")
		{
			Result<uint32_t> frame = arguments.Id("frameId");
			if (frame.IsError())
				return fail(frame.GetError());
			Result<std::vector<LuaScope>> scopes = debugger.GetScopes(*frame);
			if (scopes.IsError())
				return fail(scopes.GetError());
			Json list = Json::array();
			for (const LuaScope& scope : *scopes)
			{
				Json item = { { "name", scope.Name }, { "variablesReference", scope.VariablesReference }, { "expensive", false } };
				if (scope.NamedVariables > 0)
					item["namedVariables"] = scope.NamedVariables;
				if (scope.Name == "Locals")
					item["presentationHint"] = "locals";
				list.push_back(std::move(item));
			}
			return Respond(sequence, command, { { "scopes", list } });
		}
		if (command == "variables")
		{
			Result<uint32_t> reference = arguments.Id("variablesReference");
			Result<std::optional<std::string>> filterName = arguments.String("filter");
			Result<std::optional<int64_t>> start = arguments.Integer("start");
			Result<std::optional<int64_t>> count = arguments.Integer("count");
			if (reference.IsError())
				return fail(reference.GetError());
			if (filterName.IsError() || start.IsError() || count.IsError())
				return fail(filterName.IsError() ? filterName.GetError() : (start.IsError() ? start.GetError() : count.GetError()));
			LuaVariableFilter filter = LuaVariableFilter::All;
			if (*filterName == "indexed")
				filter = LuaVariableFilter::Indexed;
			else if (*filterName == "named")
				filter = LuaVariableFilter::Named;
			Result<std::vector<LuaVariable>> variables = debugger.GetVariables(*reference, filter, static_cast<uint32_t>(std::clamp<int64_t>(start->value_or(0), 0, INT32_MAX)), static_cast<uint32_t>(std::clamp<int64_t>(count->value_or(0), 0, INT32_MAX)));
			if (variables.IsError())
				return fail(variables.GetError());
			Json list = Json::array();
			for (const LuaVariable& variable : *variables)
				list.push_back(MakeVariable(variable));
			return Respond(sequence, command, { { "variables", list } });
		}
		if (command == "evaluate")
		{
			Result<std::optional<std::string>> expression = arguments.String("expression");
			Result<std::optional<int64_t>> frame = arguments.Integer("frameId");
			if (expression.IsError() || frame.IsError())
				return fail(expression.IsError() ? expression.GetError() : frame.GetError());
			if (!*expression)
				return fail("evaluate: arguments.expression is required");
			if (!debugger.IsStopped())
				return fail("The game is not stopped: expressions are evaluated in a stopped frame.");
			std::optional<uint32_t> frameId;
			if (*frame)
				frameId = static_cast<uint32_t>(std::clamp<int64_t>(**frame, 0, UINT32_MAX));
			Result<LuaEvaluation> evaluation = debugger.Evaluate(**expression, frameId);
			if (evaluation.IsError())
				return fail(evaluation.GetError());
			return Respond(sequence, command, { { "result", evaluation->Value }, { "type", evaluation->Type }, { "variablesReference", evaluation->VariablesReference } });
		}
		if (command == "setVariable")
		{
			Result<uint32_t> reference = arguments.Id("variablesReference");
			Result<std::optional<std::string>> name = arguments.String("name");
			Result<std::optional<std::string>> value = arguments.String("value");
			if (reference.IsError())
				return fail(reference.GetError());
			if (name.IsError() || value.IsError() || !*name || !*value)
				return fail("setVariable: arguments.name and arguments.value must be strings");
			Result<LuaVariable> variable = debugger.SetVariable(*reference, **name, **value);
			if (variable.IsError())
				return fail(variable.GetError());
			Json body = { { "value", variable->Value }, { "type", variable->Type }, { "variablesReference", variable->VariablesReference } };
			return Respond(sequence, command, body);
		}
		if (command == "source")
		{
			std::string path;
			Result<std::optional<int64_t>> reference = arguments.Integer("sourceReference");
			if (reference.IsError())
				return fail(reference.GetError());
			if (*reference && **reference > 0 && static_cast<size_t>(**reference) <= m_SourceReferences.size())
				path = m_SourceReferences[static_cast<size_t>(**reference) - 1];
			else if (const Json* source = arguments.Find("source"); source && source->is_object() && source->contains("path") && (*source)["path"].is_string())
				path = ToScriptPath((*source)["path"].get<std::string>()).value_or((*source)["path"].get<std::string>());
			else
				return fail("source: arguments.sourceReference or arguments.source.path is required");
			Result<LuaSourceText> text = debugger.GetSource(path);
			if (text.IsError())
				return fail(text.GetError());
			return Respond(sequence, command, { { "content", text->Text }, { "mimeType", "text/x-lua" } });
		}
		if (command == "continue")
		{
			if (debugger.IsStopped())
				static_cast<void>(debugger.Continue());
			return Respond(sequence, command, { { "allThreadsContinued", true } });
		}
		if (command == "next" || command == "stepIn" || command == "stepOut")
		{
			Result<uint32_t> thread = arguments.Id("threadId");
			if (thread.IsError())
				return fail(thread.GetError());
			const LuaStepKind kind = command == "next" ? LuaStepKind::Over : (command == "stepIn" ? LuaStepKind::In : LuaStepKind::Out);
			if (Result<void> stepped = debugger.Step(kind, *thread); stepped.IsError())
				return fail(stepped.GetError());
			return Respond(sequence, command, nullptr);
		}
		if (command == "pause")
		{
			if (!debugger.IsStopped())
			{
				if (Result<void> paused = debugger.Pause(); paused.IsError())
					return fail(paused.GetError());
			}
			return Respond(sequence, command, nullptr);
		}
		if (command == "terminate")
		{
			Respond(sequence, command, nullptr);
			if (m_Host)
				m_Host->TerminateDebuggee();
			return;
		}
		if (command == "disconnect")
		{
			Result<bool> terminate = arguments.Boolean("terminateDebuggee", false);
			if (terminate.IsError())
				return fail(terminate.GetError());
			Respond(sequence, command, nullptr);
			m_Disconnected = true;
			if (*terminate && m_Host)
				m_Host->TerminateDebuggee();
			else if (debugger.IsStopped())
				static_cast<void>(debugger.Continue()); // a detaching client leaves the game running
			return;
		}
		fail(fmt::format("the request '{}' is not supported", command));
	}

	// --- Events ------------------------------------------------------------------------------------

	void DebugAdapter::OnDebugStopped(const LuaStopInfo& stop)
	{
		std::string reason(LuaStopReasonName(stop.Reason));
		if (stop.Reason == LuaStopReason::Break)
			reason = "breakpoint";
		Json body = { { "reason", reason }, { "description", stop.Description }, { "threadId", stop.ThreadId }, { "allThreadsStopped", true } };
		if (!stop.ExceptionText.empty())
			body["text"] = stop.ExceptionText;
		if (!stop.Breakpoints.empty())
			body["hitBreakpointIds"] = stop.Breakpoints;
		SendEvent("stopped", body);
	}

	void DebugAdapter::OnDebugContinued()
	{
		SendEvent("continued", { { "threadId", 1 }, { "allThreadsContinued", true } });
	}

	void DebugAdapter::OnDebugOutput(std::string_view text, std::string_view path, int line)
	{
		Json body = { { "category", "console" }, { "output", std::string(text) + "\n" } };
		if (!path.empty())
		{
			body["source"] = MakeSource(path);
			body["line"] = line;
		}
		SendEvent("output", body);
	}

	void DebugAdapter::OnBreakpointChanged(const LuaBreakpoint& breakpoint)
	{
		SendEvent("breakpoint", { { "reason", "changed" }, { "breakpoint", MakeBreakpoint(breakpoint) } });
	}

	void DebugAdapter::OnBreakpointAdded(const LuaBreakpoint& breakpoint)
	{
		// Set in the editor (its gutter, debug.setBreakpoints): the client shows it too.
		SendEvent("breakpoint", { { "reason", "new" }, { "breakpoint", MakeBreakpoint(breakpoint) } });
	}

	void DebugAdapter::OnBreakpointRemoved(const LuaBreakpoint& breakpoint)
	{
		SendEvent("breakpoint", { { "reason", "removed" }, { "breakpoint", { { "id", breakpoint.Id }, { "verified", false } } } });
	}

	void DebugAdapter::SendTerminated(std::optional<int> exitCode)
	{
		if (m_Terminated)
			return;
		m_Terminated = true;
		SendEvent("terminated", nullptr);
		if (exitCode)
			SendEvent("exited", { { "exitCode", *exitCode } });
	}

}
