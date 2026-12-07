#include "mppch.h"
#include "LuaDebugger.h"

#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaErrorHandler.h"
#include "Melaphyre/Scripting/Lua/LuaInternals.h"
#include "Melaphyre/Scripting/ScriptAssetProvider.h"
#include "Melaphyre/Scripting/ScriptEngine.h"

#include <lauxlib.h>

#include <algorithm>
#include <charconv>
#include <memory>

namespace Melaphyre {

	namespace {

		// The chunk name without Lua's '@' marker; empty for chunks that are not files ("=[C]").
		std::string_view SourcePathOf(const char* source)
		{
			if (!source || source[0] != '@')
				return {};
			return std::string_view(source + 1);
		}

		std::string_view Trim(std::string_view text)
		{
			while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
				text.remove_prefix(1);
			while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
				text.remove_suffix(1);
			return text;
		}

		// A project path as chunk names spell it: relative, forward slashes, no "." or ".." segments.
		Result<std::string> NormalizeScriptPath(std::string_view path)
		{
			std::string normalized(path);
			std::replace(normalized.begin(), normalized.end(), '\\', '/');
			if (normalized.empty())
				return Error("path is empty");
			if (normalized.front() == '/' || (normalized.size() > 1 && normalized[1] == ':'))
				return Error("path '{}' must be relative to the project (\"Assets/Scripts/Player.lua\")", path);
			size_t start = 0;
			while (start <= normalized.size())
			{
				const size_t end = std::min(normalized.find('/', start), normalized.size());
				const std::string_view segment = std::string_view(normalized).substr(start, end - start);
				if (segment.empty() || segment == "." || segment == "..")
					return Error("path '{}' has an empty, '.' or '..' segment", path);
				start = end + 1;
			}
			return normalized;
		}

		bool CompilesAsExpression(std::string_view expression, std::string& error)
		{
			lua_State* L = luaL_newstate();
			if (!L)
			{
				error = "out of memory";
				return false;
			}
			const std::string code = "return " + std::string(expression);
			bool compiled = luaL_loadbufferx(L, code.data(), code.size(), "=condition", "t") == LUA_OK;
			if (!compiled)
			{
				lua_settop(L, 0);
				compiled = luaL_loadbufferx(L, expression.data(), expression.size(), "=condition", "t") == LUA_OK;
				if (!compiled)
					error = LuaErrorHandler::MessageOf(L, -1);
			}
			lua_close(L);
			return compiled;
		}

		// The {expression} parts of a logpoint message ("{{" and "}}" are literal braces).
		struct MessagePart
		{
			std::string Text;
			bool IsExpression = false;
		};

		Result<std::vector<MessagePart>> ParseLogMessage(std::string_view message)
		{
			std::vector<MessagePart> parts;
			std::string text;
			for (size_t i = 0; i < message.size(); i++)
			{
				const char c = message[i];
				if ((c == '{' || c == '}') && i + 1 < message.size() && message[i + 1] == c)
				{
					text.push_back(c);
					i++;
					continue;
				}
				if (c == '}')
					return Error("unmatched '}}' at character {} (write '}}}}' for a brace)", i + 1);
				if (c != '{')
				{
					text.push_back(c);
					continue;
				}
				const size_t close = message.find('}', i + 1);
				if (close == std::string_view::npos)
					return Error("unmatched '{{' at character {}", i + 1);
				const std::string_view expression = Trim(message.substr(i + 1, close - i - 1));
				if (expression.empty())
					return Error("empty '{{}}' at character {}", i + 1);
				if (!text.empty())
					parts.push_back(MessagePart{ std::move(text), false });
				text.clear();
				parts.push_back(MessagePart{ std::string(expression), true });
				i = close;
			}
			if (!text.empty())
				parts.push_back(MessagePart{ std::move(text), false });
			return parts;
		}

	}

	std::string_view LuaStopReasonName(LuaStopReason reason)
	{
		switch (reason)
		{
			case LuaStopReason::Breakpoint: return "breakpoint";
			case LuaStopReason::Step: return "step";
			case LuaStopReason::Pause: return "pause";
			case LuaStopReason::Exception: return "exception";
			case LuaStopReason::Break: return "break";
		}
		return "pause";
	}

	std::string_view LuaStepKindName(LuaStepKind kind)
	{
		switch (kind)
		{
			case LuaStepKind::In: return "in";
			case LuaStepKind::Over: return "over";
			case LuaStepKind::Out: return "out";
		}
		return "over";
	}

	LuaDebugger& LuaDebugger::Get()
	{
		static LuaDebugger s_Debugger;
		return s_Debugger;
	}

	LuaDebugger::~LuaDebugger()
	{
		// Lua states unregister when they close; any still registered at exit forget the debugger.
		for (ContextEntry& entry : m_Contexts)
			entry.Context->SetDebugger(nullptr);
	}

	// --- Sessions and clients ----------------------------------------------------------------------

	void LuaDebugger::BeginSession()
	{
		m_SessionCount++;
		UpdateMasks();
	}

	void LuaDebugger::EndSession()
	{
		if (m_SessionCount == 0)
			return;
		if (--m_SessionCount > 0)
			return;
		// Nobody is left to continue a stopped game, or to want anything.
		m_Breakpoints.clear();
		m_BreakpointChunks.clear();
		m_Exceptions = LuaExceptionFilters();
		m_PauseRequested = false;
		ClearStep();
		if (m_RunState == LuaDebugRunState::Stopped)
			m_RunState = LuaDebugRunState::Running;
		UpdateMasks();
	}

	void LuaDebugger::AddListener(ILuaDebugListener* listener)
	{
		if (listener && std::find(m_Listeners.begin(), m_Listeners.end(), listener) == m_Listeners.end())
			m_Listeners.push_back(listener);
	}

	void LuaDebugger::RemoveListener(ILuaDebugListener* listener)
	{
		std::erase(m_Listeners, listener);
	}

	void LuaDebugger::Notify(const std::function<void(ILuaDebugListener&)>& function)
	{
		// A copy: listeners may come and go while they are told.
		const std::vector<ILuaDebugListener*> listeners = m_Listeners;
		for (ILuaDebugListener* listener : listeners)
		{
			if (std::find(m_Listeners.begin(), m_Listeners.end(), listener) != m_Listeners.end())
				function(*listener);
		}
	}

	void LuaDebugger::Output(std::string_view text, std::string_view path, int line)
	{
		MP_CORE_INFO("{}:{}: {}", path, line, text);
		Notify([&](ILuaDebugListener& listener) { listener.OnDebugOutput(text, path, line); });
	}

	// --- Registration and hooks --------------------------------------------------------------------

	LuaDebugger::ContextEntry* LuaDebugger::FindContext(const LuaContext& context)
	{
		for (ContextEntry& entry : m_Contexts)
		{
			if (entry.Context == &context)
				return &entry;
		}
		return nullptr;
	}

	void LuaDebugger::Register(LuaContext& context)
	{
		if (FindContext(context))
			return;
		m_Contexts.push_back(ContextEntry{ &context });
		context.SetDebugger(this);
		context.SetDebugMask(m_AppliedMask);
		if (m_Aborting)
			context.SetGate(LuaExecutionGate::Aborting);
	}

	void LuaDebugger::Unregister(LuaContext& context)
	{
		if (!FindContext(context))
			return;
		// A state never closes while it is stopped: play stops by aborting first (§3.3).
		MP_CORE_ASSERT(!m_Stop || m_Stop->Context != &context, "a Lua state closed while the debugger was stopped in it");
		if (m_Stop && m_Stop->Context == &context)
		{
			m_Stop.reset();
			m_AbortRequested = true;
		}
		if (m_Step && m_Step->Context == &context)
			ClearStep();
		context.SetDebugMask(0);
		context.SetDebugger(nullptr);
		std::erase_if(m_Contexts, [&](const ContextEntry& entry) { return entry.Context == &context; });
		// The texts that ran belong to the scenes that ran them.
		if (m_Contexts.empty())
			m_LoadedSources.clear();
	}

	int LuaDebugger::ComputeMask() const
	{
		if (m_SessionCount == 0)
			return 0;
		int mask = 0;
		if (!m_Breakpoints.empty() || m_PauseRequested || m_Step)
			mask |= LUA_MASKLINE;
		if (m_Step)
			mask |= LUA_MASKCALL | LUA_MASKRET;
		return mask;
	}

	void LuaDebugger::UpdateMasks()
	{
		const int mask = ComputeMask();
		if (mask == m_AppliedMask)
			return;
		m_AppliedMask = mask;
		for (ContextEntry& entry : m_Contexts)
			entry.Context->SetDebugMask(mask);
	}

	bool LuaDebugger::CanBreak(const LuaContext& context) const
	{
		return m_SessionCount > 0 && m_SuppressDepth == 0 && m_RunState == LuaDebugRunState::Running && context.GetGate() == LuaExecutionGate::Open;
	}

	void LuaDebugger::OnHook(LuaContext& context, lua_State* L, lua_Debug* debug)
	{
		if (!CanBreak(context))
			return;
		switch (debug->event)
		{
			case LUA_HOOKLINE:
				OnLine(context, L, debug);
				break;
			case LUA_HOOKCALL:
			case LUA_HOOKTAILCALL:
				OnStepCall(L, debug);
				break;
			case LUA_HOOKRET:
				OnStepReturn(L, debug);
				break;
			default:
				break;
		}
	}

	void LuaDebugger::OnLine(LuaContext& context, lua_State* L, lua_Debug* debug)
	{
		LuaStopReason reason = LuaStopReason::Pause;
		bool stop = false;
		if (m_PauseRequested)
			stop = true;
		else if (m_Step && StepWantsStop(L, debug))
		{
			stop = true;
			reason = LuaStopReason::Step;
		}

		std::vector<uint32_t> hits;
		std::string exceptionText;
		// On every line, the cheap tests first: is this function's chunk one with breakpoints (its name read
		// from the prototype, no lua_getinfo), and does one bind to this line?
		const std::string_view chunk = m_BreakpointChunks.empty() ? std::string_view() : LuaInternals::GetSource(debug);
		const auto watched = chunk.empty() ? m_BreakpointChunks.end() : std::find_if(m_BreakpointChunks.begin(), m_BreakpointChunks.end(), [chunk](const WatchedChunk& candidate) { return candidate.Chunk == chunk; });
		std::vector<uint32_t> candidates;
		if (watched != m_BreakpointChunks.end() && std::binary_search(watched->Lines.begin(), watched->Lines.end(), debug->currentline))
		{
			for (const BreakpointState& breakpoint : *watched->Breakpoints)
			{
				if (breakpoint.Info.Verified && breakpoint.Info.Line == debug->currentline)
					candidates.push_back(breakpoint.Info.Id);
			}
		}
		if (!candidates.empty())
		{
			const std::string path = watched->Path;
			// Conditions run script code, which cannot change breakpoints; each is still looked up again.
			for (uint32_t id : candidates)
			{
				const auto current = m_Breakpoints.find(path);
				if (current == m_Breakpoints.end())
					break;
				const auto it = std::find_if(current->second.begin(), current->second.end(), [id](const BreakpointState& breakpoint) { return breakpoint.Info.Id == id; });
				if (it == current->second.end())
					continue;
				std::string conditionError;
				if (CheckBreakpoint(context, L, *it, conditionError))
				{
					hits.push_back(id);
					if (!conditionError.empty())
						exceptionText = std::move(conditionError);
				}
			}
		}
		if (!hits.empty())
		{
			stop = true;
			reason = LuaStopReason::Breakpoint;
		}
		if (stop)
			Stop(context, L, reason, 0, std::move(hits), std::move(exceptionText));
	}

	bool LuaDebugger::CheckBreakpoint(LuaContext& context, lua_State* L, BreakpointState& breakpoint, std::string& conditionError)
	{
		if (!breakpoint.Info.Condition.empty())
		{
			Result<bool> condition = EvaluateCondition(context, L, breakpoint.Info.Condition);
			if (condition.IsError())
			{
				// A broken condition stops, like a breakpoint without one, and says why.
				conditionError = fmt::format("the breakpoint condition '{}' failed: {}", breakpoint.Info.Condition, condition.GetError());
				breakpoint.Info.Hits++;
				return true;
			}
			if (!*condition)
				return false;
		}
		breakpoint.Info.Hits++;
		const uint64_t hits = breakpoint.Info.Hits;
		bool due = true;
		switch (breakpoint.Rule)
		{
			case HitRule::Always: due = true; break;
			case HitRule::Equal: due = hits == breakpoint.RuleCount; break;
			case HitRule::AtLeast: due = hits >= breakpoint.RuleCount; break;
			case HitRule::Greater: due = hits > breakpoint.RuleCount; break;
			case HitRule::Multiple: due = breakpoint.RuleCount > 0 && hits % breakpoint.RuleCount == 0; break;
		}
		if (!due)
			return false;
		if (breakpoint.Info.LogMessage.empty())
			return true;
		// A logpoint: the message, and the line runs on.
		const std::string path = breakpoint.Info.Path;
		const int line = breakpoint.Info.Line;
		Output(Interpolate(context, L, breakpoint.Info.LogMessage), path, line);
		return false;
	}

	// --- Stepping ----------------------------------------------------------------------------------

	bool LuaDebugger::StepWantsStop(lua_State* L, lua_Debug* debug)
	{
		StepState& step = *m_Step;
		if (step.Anywhere)
			return true;
		lua_State* thread = step.Thread;
		if (L != thread)
		{
			const int status = lua_status(thread);
			// The stepping coroutine waits (a yield): only its own next line ends the step.
			if (status == LUA_YIELD)
				return false;
			lua_Debug top;
			// It died, or returned to the engine: the next line anywhere.
			if (status != LUA_OK || !lua_getstack(thread, 0, &top))
				return true;
			// It is running and resumed this thread, directly or through others: a nested call.
			return step.Kind == LuaStepKind::In;
		}
		if (step.Kind == LuaStepKind::In)
			return true;

		auto functionAt = [](lua_State* state, lua_Debug* frame) -> const void* {
			if (!lua_getinfo(state, "f", frame))
				return nullptr;
			const void* function = lua_topointer(state, -1);
			lua_pop(state, 1);
			return function;
		};

		if (debug->i_ci == step.Frame)
		{
			if (step.FrameReplaced)
				return false;
			// The same call info running another function: the stepping frame is gone (a call made
			// after it ended, on the same line as its caller's call).
			if (functionAt(L, debug) != step.Function)
				return true;
			return step.Kind == LuaStepKind::Over;
		}
		// Deeper (the frame is further down the stack) or gone (an error unwound it).
		lua_Debug frame;
		for (int level = 1; lua_getstack(L, level, &frame); level++)
		{
			if (frame.i_ci != step.Frame)
				continue;
			return !(step.FrameReplaced || functionAt(L, &frame) == step.Function);
		}
		return true;
	}

	void LuaDebugger::OnStepCall(lua_State* L, lua_Debug* debug)
	{
		if (!m_Step || L != m_Step->Thread || debug->event != LUA_HOOKTAILCALL)
			return;
		// A tail call reuses the frame: what runs there now is deeper than the stepping function.
		if (debug->i_ci == m_Step->Frame)
			m_Step->FrameReplaced = true;
	}

	void LuaDebugger::OnStepReturn(lua_State* L, lua_Debug* debug)
	{
		if (!m_Step || L != m_Step->Thread || debug->i_ci != m_Step->Frame || m_Step->Anywhere)
			return;
		// The stepping frame returns: step on in its caller, the nearest Lua frame below. Native
		// callers (pcall, table.sort) are stepped over.
		StepState& step = *m_Step;
		lua_Debug frame;
		for (int level = 1; lua_getstack(L, level, &frame); level++)
		{
			if (!lua_getinfo(L, "Sf", &frame))
				continue;
			const void* function = lua_topointer(L, -1);
			lua_pop(L, 1);
			if (frame.what && std::string_view(frame.what) == "C")
				continue;
			step.Frame = frame.i_ci;
			step.Function = function;
			step.FrameReplaced = false;
			if (step.Kind == LuaStepKind::Out)
				step.Kind = LuaStepKind::Over;
			return;
		}
		// Back to the engine (or the end of the coroutine): the next line anywhere.
		step.Anywhere = true;
	}

	void LuaDebugger::ClearStep()
	{
		if (!m_Step)
			return;
		if (m_Step->ThreadRef != LUA_NOREF && m_Step->Context)
			luaL_unref(m_Step->Context->GetState(), LUA_REGISTRYINDEX, m_Step->ThreadRef);
		m_Step.reset();
	}

	// --- Execution control -------------------------------------------------------------------------

	const LuaStopInfo* LuaDebugger::GetStop() const
	{
		return m_Stop ? &m_Stop->Info : nullptr;
	}

	Result<void> LuaDebugger::Continue()
	{
		if (m_RunState != LuaDebugRunState::Stopped)
		{
			// Cancels a pause or step that has not stopped yet.
			if (!m_PauseRequested && !m_Step)
				return Error("the game is not stopped");
			m_PauseRequested = false;
			ClearStep();
			UpdateMasks();
			return {};
		}
		m_PauseRequested = false;
		ClearStep();
		m_RunState = LuaDebugRunState::Running;
		return {};
	}

	Result<void> LuaDebugger::Pause()
	{
		if (m_SessionCount == 0)
			return Error("no debugger session is active");
		if (m_RunState == LuaDebugRunState::Stopped)
			return Error("the game is already stopped");
		ClearStep();
		m_PauseRequested = true;
		UpdateMasks();
		return {};
	}

	Result<void> LuaDebugger::Step(LuaStepKind kind, uint32_t threadId)
	{
		if (m_RunState != LuaDebugRunState::Stopped || !m_Stop)
			return Error("the game is not stopped");
		StopState& stop = *m_Stop;
		const ThreadEntry* thread = FindThread(threadId == 0 ? stop.Info.ThreadId : threadId);
		if (!thread)
			return Error("unknown thread {}", threadId);
		LuaContext& context = *stop.Context;
		lua_State* M = context.GetState();
		lua_State* T = thread->Thread;

		StepState step;
		step.Kind = kind;
		step.Context = &context;
		step.Thread = T;
		// The innermost Lua frame of the thread (a stop in an error handler starts below it).
		if (!lua_checkstack(T, 2))
			return Error("the Lua stack is exhausted");
		lua_Debug frame;
		const int first = T == stop.Thread ? stop.BaseLevel : 0;
		for (int level = first; lua_getstack(T, level, &frame); level++)
		{
			if (!lua_getinfo(T, "Sf", &frame))
				continue;
			const void* function = lua_topointer(T, -1);
			lua_pop(T, 1);
			if (frame.what && std::string_view(frame.what) == "C")
				continue;
			step.Frame = frame.i_ci;
			step.Function = function;
			break;
		}
		// No Lua frame (a dead or finished coroutine): the next line anywhere.
		step.Anywhere = step.Frame == nullptr;
		if (!lua_checkstack(M, 1) || !lua_checkstack(T, 1))
			return Error("the Lua stack is exhausted");
		lua_pushthread(T);
		lua_xmove(T, M, 1);
		step.ThreadRef = luaL_ref(M, LUA_REGISTRYINDEX);

		ClearStep();
		m_Step = step;
		m_PauseRequested = false;
		m_RunState = LuaDebugRunState::Running;
		return {};
	}

	void LuaDebugger::RequestAbort()
	{
		m_Aborting = true;
		m_AbortRequested = true;
		m_PauseRequested = false;
		ClearStep();
		for (ContextEntry& entry : m_Contexts)
			entry.Context->SetGate(LuaExecutionGate::Aborting);
		if (m_RunState == LuaDebugRunState::Stopped)
			m_RunState = LuaDebugRunState::Running;
	}

	void LuaDebugger::EndAbort()
	{
		if (!m_Aborting)
			return;
		m_Aborting = false;
		m_AbortRequested = false;
		for (ContextEntry& entry : m_Contexts)
			entry.Context->SetGate(LuaExecutionGate::Open);
		UpdateMasks();
	}

	void LuaDebugger::DropPauseAndStep()
	{
		if (m_RunState == LuaDebugRunState::Stopped)
			return;
		m_PauseRequested = false;
		ClearStep();
		UpdateMasks();
	}

	// --- Stops -------------------------------------------------------------------------------------

	void LuaDebugger::OnUncaughtError(LuaContext& context, lua_State* L, std::string_view message)
	{
		if (!(m_Exceptions.Uncaught || m_Exceptions.All) || !CanBreak(context))
			return;
		Stop(context, L, LuaStopReason::Exception, 1, {}, std::string(message));
	}

	void LuaDebugger::OnCaughtError(LuaContext& context, lua_State* L)
	{
		if (!m_Exceptions.All || !CanBreak(context))
			return;
		std::string message = context.GetApiRegistry().MapNativeTypeNames(LuaErrorHandler::MessageOf(L, 1));
		Stop(context, L, LuaStopReason::Exception, 1, {}, std::move(message));
	}

	void LuaDebugger::OnCoroutineError(LuaContext& context, lua_State* thread)
	{
		if (!(m_Exceptions.Uncaught || m_Exceptions.All) || !CanBreak(context))
			return;
		std::string message = context.GetApiRegistry().MapNativeTypeNames(LuaErrorHandler::MessageOf(thread, -1));
		Stop(context, thread, LuaStopReason::Exception, 0, {}, std::move(message));
	}

	void LuaDebugger::OnBreakCall(LuaContext& context, lua_State* L)
	{
		if (!CanBreak(context))
			return;
		Stop(context, L, LuaStopReason::Break, 1, {}, {});
	}

	void LuaDebugger::Stop(LuaContext& context, lua_State* L, LuaStopReason reason, int baseLevel, std::vector<uint32_t> breakpoints, std::string exceptionText)
	{
		if (m_RunState == LuaDebugRunState::Stopped || m_Stop)
			return;
		// Any stop ends a pause or step that was under way.
		m_PauseRequested = false;
		ClearStep();

		std::optional<std::string> blocker = m_Host ? m_Host->GetStopBlocker() : std::optional<std::string>("no debugger host is running");
		if (!blocker && !lua_checkstack(context.GetState(), 3))
			blocker = "the Lua stack is exhausted";
		if (blocker)
		{
			lua_Debug frame;
			std::string where;
			for (int level = baseLevel; lua_getstack(L, level, &frame); level++)
			{
				if (lua_getinfo(L, "Sl", &frame) && frame.currentline > 0)
				{
					where = fmt::format(" at {}:{}", SourcePathOf(frame.source), frame.currentline);
					break;
				}
			}
			const std::string text = fmt::format("The Lua debugger did not stop{} ({}): {}", where, LuaStopReasonName(reason), *blocker);
			if (text != m_LastSkippedStop)
				MP_CORE_WARN("{}", text);
			m_LastSkippedStop = text;
			UpdateMasks();
			return;
		}

		StopState& stop = m_Stop.emplace();
		stop.Context = &context;
		stop.Thread = L;
		stop.BaseLevel = baseLevel;
		stop.Info.StopId = m_NextStopId++;
		stop.Info.Reason = reason;
		stop.Info.Breakpoints = std::move(breakpoints);
		stop.Info.ExceptionText = std::move(exceptionText);
		stop.Info.Target = context.GetSpecification().Name;
		lua_State* M = context.GetState();
		// Unprotected (a hook or a handler): only a memory error could raise here, as it could in any
		// line of the script.
		lua_createtable(M, 8, 0);
		// The stopped thread stays alive while it is inspected (an evaluation may stop its coroutine).
		if (L != M && lua_checkstack(L, 1))
		{
			lua_pushthread(L);
			lua_xmove(L, M, 1);
			lua_rawseti(M, -2, ++stop.AnchorCount);
		}
		stop.AnchorRef = luaL_ref(M, LUA_REGISTRYINDEX);
		CollectThreads(stop);
		// The listed coroutines too: an evaluation may stop them (StopAllCoroutines), and their stacks are
		// read until the game continues.
		lua_rawgeti(M, LUA_REGISTRYINDEX, stop.AnchorRef);
		for (const ThreadEntry& thread : stop.Threads)
		{
			if (thread.Thread == M || thread.Thread == L || !lua_checkstack(thread.Thread, 1))
				continue;
			lua_pushthread(thread.Thread);
			lua_xmove(thread.Thread, M, 1);
			lua_rawseti(M, -2, ++stop.AnchorCount);
		}
		lua_pop(M, 1);
		stop.Info.ThreadId = ThreadIdOf(context, L);

		// Where: the innermost Lua frame, and the behaviour it belongs to.
		Result<LuaStackTrace> trace = GetStackTrace(stop.Info.ThreadId, 0, 0);
		if (trace)
		{
			for (const LuaStackFrame& frame : trace->Frames)
			{
				if (frame.Native)
					continue;
				stop.Info.Path = frame.Path;
				stop.Info.Line = frame.Line;
				stop.Info.Entity = frame.Entity;
				stop.Info.EntityId = frame.EntityId;
				stop.Info.Script = frame.Script;
				break;
			}
		}
		const std::string location = stop.Info.Path.empty() ? std::string("native code") : fmt::format("{}:{}", stop.Info.Path, stop.Info.Line);
		switch (reason)
		{
			case LuaStopReason::Breakpoint: stop.Info.Description = fmt::format("Breakpoint at {}", location); break;
			case LuaStopReason::Step: stop.Info.Description = fmt::format("Step to {}", location); break;
			case LuaStopReason::Pause: stop.Info.Description = fmt::format("Paused at {}", location); break;
			case LuaStopReason::Exception: stop.Info.Description = fmt::format("Error at {}: {}", location, stop.Info.ExceptionText); break;
			case LuaStopReason::Break: stop.Info.Description = fmt::format("Debug.Break() at {}", location); break;
		}
		m_LastSkippedStop.clear();

		m_RunState = LuaDebugRunState::Stopped;
		m_AbortRequested = false;
		context.SetGate(LuaExecutionGate::Frozen);
		MP_CORE_INFO("Lua debugger: {}", stop.Info.Description);
		const LuaStopInfo info = stop.Info;
		m_Host->OnStopped(info);
		Notify([&](ILuaDebugListener& listener) { listener.OnDebugStopped(info); });

		// The game stays frozen here, inside the hook, while the host keeps everything else going.
		while (m_RunState == LuaDebugRunState::Stopped && !m_AbortRequested && m_Host)
			m_Host->PumpWhileStopped();

		const bool aborted = m_AbortRequested || m_Aborting;
		ReleaseStop();
		m_RunState = LuaDebugRunState::Running;
		if (FindContext(context))
			context.SetGate(aborted ? LuaExecutionGate::Aborting : LuaExecutionGate::Open);
		if (m_Host)
			m_Host->OnResumed();
		Notify([](ILuaDebugListener& listener) { listener.OnDebugContinued(); });
		UpdateMasks();
	}

	void LuaDebugger::ReleaseStop()
	{
		if (!m_Stop)
			return;
		if (m_Stop->Context && m_Stop->AnchorRef != LUA_NOREF && FindContext(*m_Stop->Context))
			luaL_unref(m_Stop->Context->GetState(), LUA_REGISTRYINDEX, m_Stop->AnchorRef);
		m_Stop.reset();
	}

	// --- Breakpoints -------------------------------------------------------------------------------

	Result<std::vector<LuaBreakpoint>> LuaDebugger::SetBreakpoints(std::string_view path, std::span<const LuaBreakpointRequest> requests, const ILuaDebugListener* origin)
	{
		Result<std::string> normalized = NormalizeScriptPath(path);
		if (normalized.IsError())
			return Error("path: {}", normalized.GetError());
		std::vector<BreakpointState> states;
		states.reserve(requests.size());
		for (size_t i = 0; i < requests.size(); i++)
		{
			const LuaBreakpointRequest& request = requests[i];
			if (request.Line < 1)
				return Error("breakpoints[{}].line must be 1 or more (got {})", i, request.Line);
			BreakpointState state;
			state.Info.Path = *normalized;
			state.Info.RequestedLine = request.Line;
			state.Info.Line = request.Line;
			state.Info.Condition = std::string(Trim(request.Condition));
			state.Info.HitCondition = std::string(Trim(request.HitCondition));
			state.Info.LogMessage = request.LogMessage;

			std::string_view rule = state.Info.HitCondition;
			if (!rule.empty())
			{
				if (rule.starts_with(">="))
				{
					state.Rule = HitRule::AtLeast;
					rule.remove_prefix(2);
				}
				else if (rule.starts_with("=="))
				{
					state.Rule = HitRule::Equal;
					rule.remove_prefix(2);
				}
				else if (rule.starts_with('>'))
				{
					state.Rule = HitRule::Greater;
					rule.remove_prefix(1);
				}
				else if (rule.starts_with('%'))
				{
					state.Rule = HitRule::Multiple;
					rule.remove_prefix(1);
				}
				else
					state.Rule = HitRule::Equal;
				rule = Trim(rule);
				uint64_t count = 0;
				const auto [end, error] = std::from_chars(rule.data(), rule.data() + rule.size(), count);
				// N, ==N and %N with N = 0 could never stop.
				const bool never = count == 0 && (state.Rule == HitRule::Multiple || state.Rule == HitRule::Equal);
				if (rule.empty() || error != std::errc() || end != rule.data() + rule.size() || never)
					return Error("breakpoints[{}].hitCondition '{}' is not valid (use N, ==N, >=N, >N or %N with a whole number N; N, ==N and %N need 1 or more)", i, request.HitCondition);
				state.RuleCount = count;
			}
			if (!state.Info.LogMessage.empty())
			{
				Result<std::vector<MessagePart>> parts = ParseLogMessage(state.Info.LogMessage);
				if (parts.IsError())
					return Error("breakpoints[{}].logMessage: {}", i, parts.GetError());
			}
			states.push_back(std::move(state));
		}

		const Result<std::vector<int>> lines = GetCodeLines(*normalized);
		std::vector<BreakpointState> previous;
		if (auto existing = m_Breakpoints.find(*normalized); existing != m_Breakpoints.end())
			previous = existing->second;
		std::vector<bool> kept(previous.size(), false);
		std::vector<LuaBreakpoint> result;
		std::vector<LuaBreakpoint> added;
		for (BreakpointState& state : states)
		{
			// Clients send a script's whole list when one of its breakpoints changes: one asked for again
			// unchanged keeps its id and hit count (and so its %N progress).
			size_t same = previous.size();
			for (size_t j = 0; j < previous.size() && same == previous.size(); j++)
			{
				const LuaBreakpoint& before = previous[j].Info;
				if (!kept[j] && before.RequestedLine == state.Info.RequestedLine && before.Condition == state.Info.Condition && before.HitCondition == state.Info.HitCondition && before.LogMessage == state.Info.LogMessage)
					same = j;
			}
			if (same < previous.size())
			{
				kept[same] = true;
				state.Info.Id = previous[same].Info.Id;
				state.Info.Hits = previous[same].Info.Hits;
			}
			else
				state.Info.Id = m_NextBreakpointId++;
			Bind(state, lines);
			result.push_back(state.Info);
			if (same == previous.size())
				added.push_back(state.Info);
		}
		if (states.empty())
			m_Breakpoints.erase(*normalized);
		else
			m_Breakpoints[*normalized] = std::move(states);
		RebuildBreakpointChunks();
		UpdateMasks();

		// The other clients (a debug adapter's client while the editor changes breakpoints, and the other
		// way round) hear what changed; the one that asked has the answer.
		std::vector<LuaBreakpoint> removed;
		for (size_t j = 0; j < previous.size(); j++)
		{
			if (!kept[j])
				removed.push_back(previous[j].Info);
		}
		for (const LuaBreakpoint& breakpoint : removed)
		{
			Notify([&](ILuaDebugListener& listener) {
				if (&listener != origin)
					listener.OnBreakpointRemoved(breakpoint);
			});
		}
		for (const LuaBreakpoint& breakpoint : added)
		{
			Notify([&](ILuaDebugListener& listener) {
				if (&listener != origin)
					listener.OnBreakpointAdded(breakpoint);
			});
		}
		return result;
	}

	std::vector<LuaBreakpoint> LuaDebugger::GetBreakpoints() const
	{
		std::vector<LuaBreakpoint> breakpoints;
		for (const auto& [path, states] : m_Breakpoints)
		{
			for (const BreakpointState& state : states)
				breakpoints.push_back(state.Info);
		}
		return breakpoints;
	}

	void LuaDebugger::ClearBreakpoints()
	{
		m_Breakpoints.clear();
		RebuildBreakpointChunks();
		UpdateMasks();
	}

	void LuaDebugger::RebuildBreakpointChunks()
	{
		m_BreakpointChunks.clear();
		for (auto& [path, states] : m_Breakpoints)
		{
			WatchedChunk watched{ "@" + path, path, &states, {} };
			for (const BreakpointState& state : states)
			{
				if (state.Info.Verified)
					watched.Lines.push_back(state.Info.Line);
			}
			std::sort(watched.Lines.begin(), watched.Lines.end());
			watched.Lines.erase(std::unique(watched.Lines.begin(), watched.Lines.end()), watched.Lines.end());
			m_BreakpointChunks.push_back(std::move(watched));
		}
	}

	Result<std::vector<int>> LuaDebugger::GetCodeLines(std::string_view path)
	{
		if (auto loaded = m_LoadedSources.find(path); loaded != m_LoadedSources.end())
		{
			if (!loaded->second.CodeLines)
				loaded->second.CodeLines = LuaInternals::CollectCodeLines(loaded->second.Text, path);
			return *loaded->second.CodeLines;
		}
		Result<LuaSourceText> source = GetSource(path);
		if (source.IsError())
			return Error(source.GetError());
		if (!source->Error.empty())
			return Error(source->Error);
		return source->CodeLines;
	}

	void LuaDebugger::Bind(BreakpointState& breakpoint, const Result<std::vector<int>>& lines) const
	{
		LuaBreakpoint& info = breakpoint.Info;
		info.Line = info.RequestedLine;
		info.Verified = false;
		info.Message.clear();
		if (lines.IsError())
		{
			info.Message = lines.GetError();
			return;
		}
		const auto line = std::lower_bound(lines->begin(), lines->end(), info.RequestedLine);
		if (line == lines->end())
		{
			info.Message = fmt::format("no code at or after line {}", info.RequestedLine);
			return;
		}
		std::string error;
		if (!info.Condition.empty() && !CompilesAsExpression(info.Condition, error))
		{
			info.Message = fmt::format("the condition does not compile: {}", error);
			return;
		}
		info.Line = *line;
		info.Verified = true;
	}

	void LuaDebugger::RebindFile(std::string_view path)
	{
		auto file = m_Breakpoints.find(path);
		if (file == m_Breakpoints.end())
			return;
		const Result<std::vector<int>> lines = GetCodeLines(path);
		std::vector<LuaBreakpoint> changed;
		for (BreakpointState& state : file->second)
		{
			const LuaBreakpoint before = state.Info;
			Bind(state, lines);
			if (before.Line != state.Info.Line || before.Verified != state.Info.Verified || before.Message != state.Info.Message)
				changed.push_back(state.Info);
		}
		// The lines the line hook looks for moved with the bindings.
		if (!changed.empty())
			RebuildBreakpointChunks();
		for (const LuaBreakpoint& breakpoint : changed)
			Notify([&](ILuaDebugListener& listener) { listener.OnBreakpointChanged(breakpoint); });
	}

	void LuaDebugger::OnChunkLoaded([[maybe_unused]] LuaContext& context, std::string_view chunkName, std::string_view source)
	{
		auto it = m_LoadedSources.find(chunkName);
		if (it != m_LoadedSources.end() && it->second.Text == source)
			return;
		LoadedSource& loaded = m_LoadedSources[std::string(chunkName)];
		loaded.Text = std::string(source);
		loaded.CodeLines.reset();
		RebindFile(chunkName);
	}

	Result<LuaSourceText> LuaDebugger::GetSource(std::string_view path)
	{
		Result<std::string> normalized = NormalizeScriptPath(path);
		if (normalized.IsError())
			return Error("path: {}", normalized.GetError());
		LuaSourceText text;
		text.Path = *normalized;
		if (auto loaded = m_LoadedSources.find(*normalized); loaded != m_LoadedSources.end())
		{
			text.Text = loaded->second.Text;
			text.Running = true;
		}
		else
		{
			// Through the asset system: exported games read Assets.mpak, never loose files.
			const Ref<IScriptAssetProvider>& assets = ScriptEngine::GetAssetProvider();
			const std::optional<AssetHandle> handle = assets ? assets->FindScript(*normalized) : std::nullopt;
			std::optional<ScriptSource> source = handle ? assets->LoadScript(*handle) : std::nullopt;
			if (!source)
				return Error("no script '{}' in the project", *normalized);
			text.Text = std::move(source->Source);
		}
		Result<std::vector<int>> lines = LuaInternals::CollectCodeLines(text.Text, text.Path);
		if (lines)
			text.CodeLines = std::move(*lines);
		else
			text.Error = lines.GetError();
		return text;
	}

}
