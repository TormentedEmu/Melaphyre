#include "Commands/Builtin/BuiltinCommands.h"
#include "Editor/EditorDebugger.h"

#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cctype>

// The Lua debugger's commands (Docs/Design/LuaDebugger.md §7): breakpoints, execution control, and the
// inspection of a stopped game, for the Debugger panel, MCP agents, the CLI and JSON-RPC clients.

namespace Melaphyre::BuiltinCommands {

	namespace {

		constexpr uint32_t MaxInlineChildren = 50; // per level when `depth` expands children
		constexpr int64_t DefaultAdapterPort = 4711;

		CommandError NotStopped()
		{
			return CommandError::Make(ErrorCode::NotAllowed, "The game is not stopped in the Lua debugger",
				"Set a breakpoint (debug.setBreakpoints) and run until it stops (debug.continue {\"wait\": {\"frames\": 600}}), or pause it (debug.pause {\"wait\": {\"frames\": 60}}).");
		}

		Json VariableJson(const LuaVariable& variable)
		{
			Json json = Json{ { "name", variable.Name }, { "value", variable.Value }, { "type", variable.Type } };
			if (variable.VariablesReference > 0)
				json["reference"] = variable.VariablesReference;
			if (variable.NamedVariables > 0)
				json["named"] = variable.NamedVariables;
			if (variable.IndexedVariables > 0)
				json["indexed"] = variable.IndexedVariables;
			if (!variable.EvaluateName.empty())
				json["evaluateName"] = variable.EvaluateName;
			return json;
		}

		Json BreakpointJson(const LuaBreakpoint& breakpoint)
		{
			Json json = Json{ { "id", breakpoint.Id }, { "script", breakpoint.Path }, { "line", breakpoint.Line }, { "requestedLine", breakpoint.RequestedLine }, { "verified", breakpoint.Verified }, { "hits", breakpoint.Hits } };
			if (!breakpoint.Message.empty())
				json["message"] = breakpoint.Message;
			if (!breakpoint.Condition.empty())
				json["condition"] = breakpoint.Condition;
			if (!breakpoint.HitCondition.empty())
				json["hitCondition"] = breakpoint.HitCondition;
			if (!breakpoint.LogMessage.empty())
				json["logMessage"] = breakpoint.LogMessage;
			return json;
		}

		Json ListVariables(uint32_t reference, LuaVariableFilter filter, uint32_t start, uint32_t count, int depth, Expected<bool>& failure)
		{
			Json list = Json::array();
			Result<std::vector<LuaVariable>> variables = LuaDebugger::Get().GetVariables(reference, filter, start, count);
			if (variables.IsError())
			{
				failure = CommandError::Make(ErrorCode::InvalidValue, fmt::format("reference: {}", variables.GetError())).WithData("reference", reference);
				return list;
			}
			for (const LuaVariable& variable : *variables)
			{
				Json json = VariableJson(variable);
				if (depth > 0 && variable.VariablesReference > 0)
				{
					json["children"] = ListVariables(variable.VariablesReference, LuaVariableFilter::All, 0, MaxInlineChildren, depth - 1, failure);
					if (!failure)
						return list;
				}
				list.push_back(std::move(json));
			}
			return list;
		}

		// The innermost Lua frame of the stop (where evaluations and variables default to).
		std::optional<uint32_t> TopFrame()
		{
			const LuaStopInfo* stop = LuaDebugger::Get().GetStop();
			if (!stop)
				return std::nullopt;
			Result<LuaStackTrace> trace = LuaDebugger::Get().GetStackTrace(stop->ThreadId);
			if (trace.IsError())
				return std::nullopt;
			for (const LuaStackFrame& frame : trace->Frames)
			{
				if (!frame.Native)
					return frame.Id;
			}
			return trace->Frames.empty() ? std::nullopt : std::optional<uint32_t>(trace->Frames.front().Id);
		}

		Expected<uint32_t> ResolveFrame(CommandContext& context)
		{
			if (context.Has("frame"))
				return static_cast<uint32_t>(context.GetInteger("frame"));
			std::optional<uint32_t> frame = TopFrame();
			if (!frame)
				return CommandError::Make(ErrorCode::NotFound, "The stop has no frame");
			return *frame;
		}

		// A scope of a frame by name ("Locals", "Upvalues", "Varargs", "Globals"; any case).
		Expected<uint32_t> ResolveScope(uint32_t frame, const std::string& name)
		{
			Result<std::vector<LuaScope>> scopes = LuaDebugger::Get().GetScopes(frame);
			if (scopes.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("frame: {}", scopes.GetError())).WithData("frame", frame);
			std::vector<std::string> names;
			for (const LuaScope& scope : *scopes)
			{
				std::string lower = scope.Name;
				std::string wanted = name;
				std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				std::transform(wanted.begin(), wanted.end(), wanted.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				if (lower == wanted)
					return scope.VariablesReference;
				names.push_back(scope.Name);
			}
			return CommandError::Make(ErrorCode::NotFound, fmt::format("scope: frame {} has no scope '{}'", frame, name)).WithData("scopes", names);
		}

		Schema WaitSchema()
		{
			return Schema::Object()
				.Property("frames", Schema::Integer().Range(1, static_cast<double>(MaxDebugRunFrames)).Description("At most this many frames (fixed steps, back to back)."))
				.Property("seconds", Schema::Number().Range(0.001, 3600).Description("At most this much game time."))
				.MinProperties(1)
				.Description("Run the game until it stops in the debugger, or until the frames or game time are used up; the answer comes then.");
		}

		// With `wait`: how the wait ended. Without: the debugger's state (as debug.getState).
		Schema WaitResultSchema()
		{
			return Schema::Object()
				.Property("stopped", Schema::Boolean().Description("With wait: whether the game stopped."))
				.Property("reason", Schema::String().Description("With wait: a stop reason (breakpoint, step, pause, exception, break), or frames, seconds, playEnded."))
				.Property("state", Schema::String().Description("Without wait: the debugger's state, as debug.getState returns it."))
				.Property("frames", Schema::Integer())
				.Property("frame", Schema::Integer().Description("The play frame the game stopped in."))
				.Property("playing", Schema::Boolean())
				.Property("stop", Schema::Object().AnyProperties().Nullable().Description("Where and why it stopped, with the innermost frames (as debug.getState's stop); null while it runs."))
				.AnyProperties();
		}

		// Continue, pause and step share their answer: the state at once, or with `wait` the next stop.
		CommandResult Resume(CommandContext& context, const Json& params, Result<void> (*action)(const Json& params))
		{
			EditorContext& editor = context.GetEditor();
			LuaDebugger& debugger = LuaDebugger::Get();
			const bool wait = params.contains("wait");
			if (wait && editor.GetPlayState() != PlayState::Playing)
				return CommandError::Make(ErrorCode::WrongPlayMode, "wait needs play mode with scripts (play.start)").WithData("state", std::string(PlayStateName(editor)));
			if (wait && !context.GetOptions().DeferredAnswer && editor.IsGameCodeRunning())
				return CommandError::Make(ErrorCode::NotAllowed, "wait needs a caller that can be answered later while the game is stopped (JSON-RPC, MCP, the CLI)", "Continue without wait, then run frames with play.step.");
			if (Result<void> done = action(params); done.IsError())
				return CommandError::Make(ErrorCode::NotAllowed, done.GetError());
			if (!wait)
				return editor.GetDebugger().DescribeState();

			DebugRunRequest request;
			const Json& limits = params["wait"];
			if (limits.contains("frames"))
				request.Frames = limits["frames"].get<uint64_t>();
			if (limits.contains("seconds"))
				request.Seconds = limits["seconds"].get<double>();
			if (Ref<CommandAnswer>* slot = context.GetOptions().DeferredAnswer)
			{
				// Answered at the next stop, or when the frames run by the editor's next update are used up.
				Ref<CommandAnswer> answer = CreateRef<CommandAnswer>();
				*slot = answer;
				editor.GetDebugger().AddWaiter(answer);
				editor.RequestDebugRun(request);
				return Json{ { "deferred", true } };
			}
			// A caller that cannot be answered later (the UI, batch files): the frames run now; a stop
			// inside them is served by the editor's stop loop, and its result is what this returns.
			const uint64_t stops = debugger.GetStopCount();
			const DebugRunResult result = editor.RunDebugFrames(request);
			if (result.Stopped || debugger.GetStopCount() != stops)
			{
				Json answer = editor.GetDebugger().GetLastStopResult();
				answer["frames"] = result.Frames;
				return answer;
			}
			const std::string reason = result.PlayEnded ? "playEnded" : (result.Seconds ? "seconds" : "frames");
			return Json{ { "stopped", false }, { "reason", reason }, { "frames", result.Frames }, { "playing", editor.IsPlaying() } };
		}

		Result<void> ContinueAction(const Json&)
		{
			LuaDebugger& debugger = LuaDebugger::Get();
			// Not stopped: the wait (if any) simply runs the game; a pending pause or step is cancelled.
			if (!debugger.IsStopped() && !debugger.IsPauseRequested() && !debugger.IsStepping())
				return {};
			return debugger.Continue();
		}

		Result<void> PauseAction(const Json&)
		{
			LuaDebugger& debugger = LuaDebugger::Get();
			if (debugger.IsStopped())
				return {};
			return debugger.Pause();
		}

		Result<void> Step(const Json& params, LuaStepKind kind)
		{
			const uint32_t thread = params.contains("thread") ? params["thread"].get<uint32_t>() : 0;
			return LuaDebugger::Get().Step(kind, thread);
		}

		Result<void> StepInAction(const Json& params)
		{
			return Step(params, LuaStepKind::In);
		}

		Result<void> StepOverAction(const Json& params)
		{
			return Step(params, LuaStepKind::Over);
		}

		Result<void> StepOutAction(const Json& params)
		{
			return Step(params, LuaStepKind::Out);
		}

		void RegisterStep(CommandRegistry& registry, std::string name, std::string title, std::string summary, Result<void> (*action)(const Json& params))
		{
			CommandBuilder(registry, std::move(name), std::move(title))
				.Summary(std::move(summary))
				.Description("Only while the game is stopped. `thread` (from debug.threads) steps another coroutine: the step ends when that coroutine runs its next line. Without `wait` the answer is the debugger's state at once; with `wait` it comes when the game stops again (usually at once, within the same frame).")
				.Params(Schema::Object()
						.Property("thread", Schema::Integer().Minimum(1).Description("The thread to step (default: the stopped one)."))
						.Property("wait", WaitSchema()))
				.Result(Schema::Object().AnyProperties())
				.Flags(CommandFlags::DebuggerSafe | CommandFlags::RequiresProject)
				.PlayMode(PlayModePolicy::PlayOnly)
				.Errors({ ErrorCode::NotAllowed, ErrorCode::WrongPlayMode })
				.Example("Step and wait for the next line", Json{ { "wait", Json{ { "frames", 1 } } } })
				.Handler([action](CommandContext& context, const Json& params) -> CommandResult { return Resume(context, params, action); });
		}

	}

	void RegisterDebugCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "debug.getState", "Debugger state")
			.Summary("Returns whether the game is stopped in the Lua debugger, where and why (with the innermost frames), and the breakpoint, exception and adapter settings.")
			.Description("`state` is `stopped`, `running` (play mode with scripts) or `idle`. While stopped, the game is frozen in the middle of a frame: only read-only commands and the debug.* commands run.")
			.Result(Schema::Object()
					.Required("state", Schema::Enum({ "stopped", "running", "idle" }))
					.Required("stop", Schema::Object().AnyProperties().Nullable())
					.AnyProperties())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult { return context.GetEditor().GetDebugger().DescribeState(); });

		CommandBuilder(registry, "debug.setBreakpoints", "Set breakpoints")
			.Summary("Replaces the breakpoints of one script: lines, with optional conditions, hit conditions and logpoints.")
			.Description("A breakpoint binds to its line or the next line with code; one that cannot bind is `verified: false` with a `message`. `condition` is a Lua expression read in the frame; `hitCondition` is N or ==N (the Nth hit), >=N, >N or %N (every Nth; N, ==N and %N need 1 or more); `logMessage` makes a logpoint that logs (with {expression} parts) and never stops. An empty list removes the script's breakpoints; breakpoints sent again unchanged keep their ids and hit counts. The Debugger panel and a debug adapter client share these breakpoints (the client hears of changes made here).")
			.Params(Schema::Object()
					.Required("script", Schema::String().MinLength(1).Description("A script path, e.g. Assets/Scripts/Player.lua."))
					.Required("breakpoints", Schema::Array(Schema::Object().Required("line", Schema::Integer().Minimum(1)).Property("condition", Schema::String()).Property("hitCondition", Schema::String()).Property("logMessage", Schema::String())).MaxItems(1000)))
			.Result(Schema::Object().Required("script", Schema::String()).Required("breakpoints", Schema::Array(Schema::Object().AnyProperties())))
			.Flags(CommandFlags::DebuggerSafe | CommandFlags::Idempotent)
			.Errors({ ErrorCode::InvalidValue })
			.Example("Stop on line 12 when the player has no health", Json{ { "script", "Assets/Scripts/Player.lua" }, { "breakpoints", Json::array({ Json{ { "line", 12 }, { "condition", "self.health <= 0" } } }) } })
			.Example("Log the speed every frame without stopping", Json{ { "script", "Assets/Scripts/Player.lua" }, { "breakpoints", Json::array({ Json{ { "line", 20 }, { "logMessage", "speed = {self.speed}" } } }) } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			std::vector<LuaBreakpointRequest> requests;
			for (const Json& item : params["breakpoints"])
			{
				LuaBreakpointRequest request;
				request.Line = static_cast<int>(std::min<int64_t>(item["line"].get<int64_t>(), INT32_MAX));
				if (item.contains("condition"))
					request.Condition = item["condition"].get<std::string>();
				if (item.contains("hitCondition"))
					request.HitCondition = item["hitCondition"].get<std::string>();
				if (item.contains("logMessage"))
					request.LogMessage = item["logMessage"].get<std::string>();
				requests.push_back(std::move(request));
			}
			const std::string script = context.GetString("script");
			Result<std::vector<LuaBreakpoint>> set = LuaDebugger::Get().SetBreakpoints(script, requests);
			if (set.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, set.GetError()).WithData("script", script);
			Json breakpoints = Json::array();
			for (const LuaBreakpoint& breakpoint : *set)
				breakpoints.push_back(BreakpointJson(breakpoint));
			return Json{ { "script", set->empty() ? script : set->front().Path }, { "breakpoints", std::move(breakpoints) } };
		});

		CommandBuilder(registry, "debug.getBreakpoints", "List breakpoints")
			.Summary("Lists the breakpoints (all, or one script's) with where they bound and how often they were hit.")
			.Params(Schema::Object().Property("script", Schema::String().MinLength(1)))
			.Result(Schema::Object().Required("breakpoints", Schema::Array(Schema::Object().AnyProperties())))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			const std::string script = context.GetString("script");
			Json breakpoints = Json::array();
			for (const LuaBreakpoint& breakpoint : LuaDebugger::Get().GetBreakpoints())
			{
				if (script.empty() || breakpoint.Path == script)
					breakpoints.push_back(BreakpointJson(breakpoint));
			}
			return Json{ { "breakpoints", std::move(breakpoints) } };
		});

		CommandBuilder(registry, "debug.setExceptionBreakpoints", "Break on errors")
			.Summary("Stops the game where a script error is raised: errors nothing catches (uncaught), or also those pcall catches (all).")
			.Description("The stop happens before the stack unwinds, so the frames and locals of the error are there to inspect. Off by default.")
			.Params(Schema::Object()
					.Property("uncaught", Schema::Boolean().Default(false).Description("Errors no pcall catches (they would stop a behaviour)."))
					.Property("all", Schema::Boolean().Default(false).Description("Every error, also those caught by pcall/xpcall.")))
			.Result(Schema::Object().Required("uncaught", Schema::Boolean()).Required("all", Schema::Boolean()))
			.Flags(CommandFlags::DebuggerSafe | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			LuaExceptionFilters filters;
			filters.Uncaught = context.GetBool("uncaught");
			filters.All = context.GetBool("all");
			LuaDebugger::Get().SetExceptionFilters(filters);
			return Json{ { "uncaught", filters.Uncaught }, { "all", filters.All } };
		});

		CommandBuilder(registry, "debug.continue", "Continue")
			.Summary("Continues a stopped game; with wait, runs the game (frames back to back) until it stops again or the frames or game time run out.")
			.Description("Without `wait` the answer is the debugger's state at once. With `wait` the answer comes when the game stops (`stopped: true` with the stop: where, why, the innermost frames) or the limit is reached (`stopped: false`); this works whether or not the game was stopped, so it is how an agent runs to a breakpoint. Waits need a caller that can be answered later (JSON-RPC, MCP, the CLI); the Debugger panel continues without waiting.")
			.Params(Schema::Object().Property("wait", WaitSchema()))
			.Result(WaitResultSchema())
			.Flags(CommandFlags::DebuggerSafe | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::NotAllowed, ErrorCode::WrongPlayMode })
			.Example("Run until a breakpoint, at most 10 seconds of game time", Json{ { "wait", Json{ { "seconds", 10 } } } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult { return Resume(context, params, &ContinueAction); });

		CommandBuilder(registry, "debug.pause", "Pause scripts")
			.Summary("Stops the game at the next line any script runs; with wait, runs frames until that happens.")
			.Params(Schema::Object().Property("wait", WaitSchema()))
			.Result(WaitResultSchema())
			.Flags(CommandFlags::DebuggerSafe | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::NotAllowed, ErrorCode::WrongPlayMode })
			.Example("Stop in the next script that runs", Json{ { "wait", Json{ { "frames", 60 } } } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult { return Resume(context, params, &PauseAction); });

		RegisterStep(registry, "debug.stepOver", "Step over", "Runs to the next line of the stopped function (calls run through; a wait in a coroutine stops when that coroutine resumes).", &StepOverAction);
		RegisterStep(registry, "debug.stepIn", "Step in", "Runs to the next line, entering calls.", &StepInAction);
		RegisterStep(registry, "debug.stepOut", "Step out", "Runs until the stopped function returns, to the next line of its caller.", &StepOutAction);

		CommandBuilder(registry, "debug.threads", "Stopped threads")
			.Summary("Lists the Lua threads of the stopped game: the main thread and the coroutines (with their behaviours).")
			.Result(Schema::Object().Required("threads", Schema::Array(Schema::Object().Required("id", Schema::Integer()).Required("name", Schema::String()))))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext&, const Json&) -> CommandResult {
			Json threads = Json::array();
			for (const LuaThreadInfo& thread : LuaDebugger::Get().GetThreads())
				threads.push_back(Json{ { "id", thread.Id }, { "name", thread.Name } });
			return Json{ { "threads", std::move(threads) } };
		});

		CommandBuilder(registry, "debug.stackTrace", "Stack trace")
			.Summary("Returns the frames of a stopped thread: function, script, line, and the entity and behaviour each frame runs for.")
			.Description("Frame ids (for debug.variables, debug.evaluate) are valid until the game continues. Native frames (bindings, pcall) have no script.")
			.Params(Schema::Object()
					.Property("thread", Schema::Integer().Minimum(1).Description("Default: the thread that stopped."))
					.Property("start", Schema::Integer().Minimum(0).Default(0))
					.Property("levels", Schema::Integer().Range(0, 10000).Default(0).Description("0: every frame.")))
			.Result(Schema::Object().Required("thread", Schema::Integer()).Required("frames", Schema::Array(Schema::Object().AnyProperties())).Required("total", Schema::Integer()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::NotAllowed, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			LuaDebugger& debugger = LuaDebugger::Get();
			const LuaStopInfo* stop = debugger.GetStop();
			if (!stop)
				return NotStopped();
			const uint32_t thread = context.Has("thread") ? static_cast<uint32_t>(context.GetInteger("thread")) : stop->ThreadId;
			Result<LuaStackTrace> trace = debugger.GetStackTrace(thread, static_cast<uint32_t>(context.GetInteger("start")), static_cast<uint32_t>(context.GetInteger("levels")));
			if (trace.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("thread: {}", trace.GetError())).WithData("thread", thread);
			Json frames = Json::array();
			for (const LuaStackFrame& frame : trace->Frames)
			{
				Json json = Json{ { "id", frame.Id }, { "name", frame.Name }, { "native", frame.Native } };
				if (!frame.Native)
				{
					json["script"] = frame.Path;
					json["line"] = frame.Line;
				}
				if (!frame.Entity.empty())
				{
					json["entity"] = frame.Entity;
					json["entityId"] = frame.EntityId;
					json["behaviour"] = frame.Script;
				}
				frames.push_back(std::move(json));
			}
			return Json{ { "thread", thread }, { "frames", std::move(frames) }, { "total", trace->TotalFrames } };
		});

		CommandBuilder(registry, "debug.scopes", "Frame scopes")
			.Summary("Lists the scopes of a frame (Locals, Varargs, Upvalues, Globals) with their variable references.")
			.Params(Schema::Object().Property("frame", Schema::Integer().Minimum(1).Description("A frame id from debug.stackTrace (default: the innermost Lua frame).")))
			.Result(Schema::Object().Required("frame", Schema::Integer()).Required("scopes", Schema::Array(Schema::Object().Required("name", Schema::String()).Required("reference", Schema::Integer()).AnyProperties())))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::NotAllowed, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			if (!LuaDebugger::Get().IsStopped())
				return NotStopped();
			Expected<uint32_t> frame = ResolveFrame(context);
			if (!frame)
				return frame.GetError();
			Result<std::vector<LuaScope>> scopes = LuaDebugger::Get().GetScopes(*frame);
			if (scopes.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("frame: {}", scopes.GetError())).WithData("frame", *frame);
			Json list = Json::array();
			for (const LuaScope& scope : *scopes)
				list.push_back(Json{ { "name", scope.Name }, { "reference", scope.VariablesReference }, { "count", scope.NamedVariables } });
			return Json{ { "frame", *frame }, { "scopes", std::move(list) } };
		});

		CommandBuilder(registry, "debug.variables", "Variables")
			.Summary("Lists variables: a scope of a frame (default: the innermost frame's Locals) or the children of a table or object, expanded up to `depth` levels.")
			.Description("Pass `reference` (from a scope, a variable or an evaluation) for its children, or `frame` and `scope`. Tables list their entries (sorted: indices, then names) and their metatable; engine objects (entities, components, vectors) their properties. References are valid until the game continues. `depth` (0-3) inlines children (at most 50 per level).")
			.Params(Schema::Object()
					.Property("reference", Schema::Integer().Minimum(1))
					.Property("frame", Schema::Integer().Minimum(1))
					.Property("scope", Schema::String().MinLength(1).Default("Locals"))
					.Property("filter", Schema::Enum({ "all", "indexed", "named" }).Default("all"))
					.Property("start", Schema::Integer().Minimum(0).Default(0))
					.Property("count", Schema::Integer().Range(0, 100000).Default(0).Description("0: up to 2000."))
					.Property("depth", Schema::Integer().Range(0, 3).Default(0)))
			.Result(Schema::Object().Required("variables", Schema::Array(Schema::Object().AnyProperties())).Property("reference", Schema::Integer()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::NotAllowed, ErrorCode::InvalidValue, ErrorCode::NotFound })
			.Example("The innermost frame's locals with one level of children", Json{ { "depth", 1 } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			if (!LuaDebugger::Get().IsStopped())
				return NotStopped();
			uint32_t reference = 0;
			if (context.Has("reference"))
				reference = static_cast<uint32_t>(context.GetInteger("reference"));
			else
			{
				Expected<uint32_t> frame = ResolveFrame(context);
				if (!frame)
					return frame.GetError();
				Expected<uint32_t> scope = ResolveScope(*frame, context.GetString("scope"));
				if (!scope)
					return scope.GetError();
				reference = *scope;
			}
			const std::string filterName = context.GetString("filter");
			const LuaVariableFilter filter = filterName == "indexed" ? LuaVariableFilter::Indexed : (filterName == "named" ? LuaVariableFilter::Named : LuaVariableFilter::All);
			Expected<bool> failure = true;
			Json variables = ListVariables(reference, filter, static_cast<uint32_t>(context.GetInteger("start")), static_cast<uint32_t>(context.GetInteger("count")), static_cast<int>(context.GetInteger("depth")), failure);
			if (!failure)
				return failure.GetError();
			return Json{ { "reference", reference }, { "variables", std::move(variables) } };
		});

		CommandBuilder(registry, "debug.evaluate", "Evaluate")
			.Summary("Evaluates a Lua expression (or runs statements) in a frame of the stopped game, with its locals, upvalues and varargs visible and assignable.")
			.Description("Breakpoints do not stop inside the evaluation, and the script instruction budget bounds it. Assignments (`speed = 10`, `self.health = 100`) change the running game. Results come with a `reference` to expand tables and objects with debug.variables.")
			.Params(Schema::Object()
					.Required("expression", Schema::String().MinLength(1).MaxLength(65536))
					.Property("frame", Schema::Integer().Minimum(1).Description("Default: the innermost Lua frame of the stop.")))
			.Result(Schema::Object().Required("value", Schema::String()).Required("type", Schema::String()).Required("results", Schema::Integer()).Property("reference", Schema::Integer()))
			.Flags(CommandFlags::DebuggerSafe)
			.Errors({ ErrorCode::NotAllowed, ErrorCode::InvalidValue, ErrorCode::LuaError })
			.Example("A local and a field of self", Json{ { "expression", "speed * 2, self.entity.name" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			if (!LuaDebugger::Get().IsStopped())
				return NotStopped();
			std::optional<uint32_t> frame;
			if (context.Has("frame"))
			{
				frame = static_cast<uint32_t>(context.GetInteger("frame"));
				if (Result<void> valid = LuaDebugger::Get().CheckFrame(*frame); valid.IsError())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("frame: {}", valid.GetError())).WithData("frame", *frame);
			}
			Result<LuaEvaluation> evaluation = LuaDebugger::Get().Evaluate(context.GetString("expression"), frame);
			if (evaluation.IsError())
				return CommandError::Make(ErrorCode::LuaError, evaluation.GetError()).WithData("expression", context.GetString("expression"));
			Json result = Json{ { "value", evaluation->Value }, { "type", evaluation->Type }, { "results", evaluation->ResultCount } };
			if (evaluation->VariablesReference > 0)
				result["reference"] = evaluation->VariablesReference;
			return result;
		});

		CommandBuilder(registry, "debug.setVariable", "Set a variable")
			.Summary("Assigns the value of a Lua expression to a variable of the stopped game: a local, upvalue or global of a frame, or a field of a table or object.")
			.Description("Pass `reference` (a scope's or a table's) or `frame` and `scope`, and the variable's `name` as debug.variables lists it ([1] for indices). `value` is a Lua expression read in the frame: `10`, `\"text\"`, `Vec3(0, 1, 0)`, `other`.")
			.Params(Schema::Object()
					.Required("name", Schema::String().MinLength(1))
					.Required("value", Schema::String().MinLength(1).MaxLength(65536))
					.Property("reference", Schema::Integer().Minimum(1))
					.Property("frame", Schema::Integer().Minimum(1))
					.Property("scope", Schema::String().MinLength(1).Default("Locals")))
			.Result(Schema::Object().Required("variable", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::DebuggerSafe)
			.Errors({ ErrorCode::NotAllowed, ErrorCode::InvalidValue, ErrorCode::LuaError, ErrorCode::NotFound })
			.Example("Give the player full health", Json{ { "name", "health" }, { "value", "100" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			if (!LuaDebugger::Get().IsStopped())
				return NotStopped();
			uint32_t reference = 0;
			if (context.Has("reference"))
			{
				reference = static_cast<uint32_t>(context.GetInteger("reference"));
				if (!LuaDebugger::Get().HasReference(reference))
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("reference: unknown variables reference {} (references are valid until the game continues)", reference)).WithData("reference", reference);
			}
			else
			{
				Expected<uint32_t> frame = ResolveFrame(context);
				if (!frame)
					return frame.GetError();
				Expected<uint32_t> scope = ResolveScope(*frame, context.GetString("scope"));
				if (!scope)
					return scope.GetError();
				reference = *scope;
			}
			Result<LuaVariable> variable = LuaDebugger::Get().SetVariable(reference, context.GetString("name"), context.GetString("value"));
			if (variable.IsError())
				return CommandError::Make(ErrorCode::LuaError, variable.GetError()).WithData("name", context.GetString("name"));
			return Json{ { "variable", VariableJson(*variable) } };
		});

		CommandBuilder(registry, "debug.source", "Script source")
			.Summary("Returns a script's text as the game runs it (or as the project has it before it ran) and the lines that hold code (where breakpoints bind).")
			.Params(Schema::Object().Required("script", Schema::String().MinLength(1)))
			.Result(Schema::Object().Required("script", Schema::String()).Required("text", Schema::String()).Required("codeLines", Schema::Array(Schema::Integer())).Required("running", Schema::Boolean()).Property("error", Schema::String()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::AssetNotFound })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Result<LuaSourceText> source = LuaDebugger::Get().GetSource(context.GetString("script"));
			if (source.IsError())
				return CommandError::Make(ErrorCode::AssetNotFound, source.GetError()).WithData("script", context.GetString("script"));
			Json result = Json{ { "script", source->Path }, { "text", source->Text }, { "codeLines", source->CodeLines }, { "running", source->Running } };
			if (!source->Error.empty())
				result["error"] = source->Error;
			return result;
		});

		CommandBuilder(registry, "debug.startAdapter", "Start the debug adapter")
			.Summary("Starts the Debug Adapter Protocol server on 127.0.0.1 so VS Code (or another DAP client) can attach to the editor's Lua debugger.")
			.Description("Local connections only, one client at a time. A client's evaluate runs any Lua in the game: start it only on your own machine. Preferences > Network > Lua Debug Adapter starts it with the editor.")
			.Params(Schema::Object().Property("port", Schema::Integer().Range(0, 65535).Default(DefaultAdapterPort).Description("0: a free port.")))
			.Result(Schema::Object().Required("port", Schema::Integer()).Required("running", Schema::Boolean()))
			.Flags(CommandFlags::DebuggerSafe | CommandFlags::Idempotent)
			.Errors({ ErrorCode::IoError })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Result<uint16_t> port = context.GetEditor().GetDebugger().StartAdapter(static_cast<uint16_t>(context.GetInteger("port")));
			if (port.IsError())
				return CommandError::Make(ErrorCode::IoError, port.GetError()).WithData("port", context.GetInteger("port"));
			return Json{ { "port", *port }, { "running", true } };
		});

		CommandBuilder(registry, "debug.stopAdapter", "Stop the debug adapter")
			.Summary("Stops the Debug Adapter Protocol server (a connected client is disconnected; a stopped game continues).")
			.Result(Schema::Object().Required("running", Schema::Boolean()))
			.Flags(CommandFlags::DebuggerSafe | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			context.GetEditor().GetDebugger().StopAdapter();
			return Json{ { "running", false } };
		});
	}

}
