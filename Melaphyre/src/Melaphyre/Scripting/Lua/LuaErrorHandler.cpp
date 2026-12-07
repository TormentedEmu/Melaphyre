#include "mppch.h"
#include "LuaErrorHandler.h"

#include "Melaphyre/Scripting/Debug/LuaDebugger.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"

#include <charconv>

namespace Melaphyre {

	namespace {

		// Like luaL_traceback (Lua's LEVELS1 / LEVELS2).
		constexpr int TracebackFirstFrames = 10;
		constexpr int TracebackLastFrames = 11;

		// The chunk name without Lua's '@' or '=' marker ("@Assets/A.lua" -> "Assets/A.lua").
		std::string_view SourceName(const char* source)
		{
			std::string_view name = source ? std::string_view(source) : std::string_view();
			if (!name.empty() && (name.front() == '@' || name.front() == '='))
				name.remove_prefix(1);
			return name;
		}

		struct MessagePrefix
		{
			std::string_view ShortSource;
			int Line = 0;
			size_t Length = 0; // characters of "<source>:<line>: "
		};

		// Splits "<short_src>:<line>: rest" (what luaL_where/luaG_runerror prepend).
		std::optional<MessagePrefix> ParsePrefix(std::string_view message)
		{
			// The source may itself contain ':' (drive letters, "[string \"a:b\"]"): take the first
			// ":<digits>: " sequence.
			for (size_t colon = message.find(':'); colon != std::string_view::npos; colon = message.find(':', colon + 1))
			{
				size_t end = colon + 1;
				while (end < message.size() && message[end] >= '0' && message[end] <= '9')
					end++;
				if (end == colon + 1 || end + 1 >= message.size() || message[end] != ':' || message[end + 1] != ' ')
					continue;
				int line = 0;
				const auto [pointer, error] = std::from_chars(message.data() + colon + 1, message.data() + end, line);
				if (error != std::errc() || pointer != message.data() + end)
					continue;
				return MessagePrefix{ message.substr(0, colon), line, end + 2 };
			}
			return std::nullopt;
		}

		std::string DescribeFrame(const lua_Debug& debug)
		{
			if (debug.namewhat && *debug.namewhat != '\0')
				return fmt::format("{} '{}'", debug.namewhat, debug.name ? debug.name : "?");
			if (debug.what && std::string_view(debug.what) == "main")
				return "main chunk";
			if (debug.what && std::string_view(debug.what) == "C")
				return "native function";
			return fmt::format("function <{}:{}>", SourceName(debug.source), debug.linedefined);
		}

		void AppendFrame(std::string& traceback, const lua_Debug& debug)
		{
			traceback += "\n\t";
			if (debug.currentline > 0)
				traceback += fmt::format("{}:{}: ", SourceName(debug.source), debug.currentline);
			else if (debug.what && std::string_view(debug.what) == "C")
				traceback += "[native]: ";
			else
				traceback += fmt::format("{}: ", SourceName(debug.source));
			traceback += "in ";
			traceback += DescribeFrame(debug);
		}

		// The location of the error: the Lua frame named by the message prefix (errors raised with
		// error(msg, 2) point at the caller) or else the innermost Lua frame with a line. Without
		// `L` only the prefix is used (the stack no longer holds the failed call).
		void FindLocation(lua_State* L, int firstLevel, std::string_view message, ScriptError& error)
		{
			const std::optional<MessagePrefix> prefix = ParsePrefix(message);
			std::string innermostFile;
			int innermostLine = 0;
			lua_Debug debug;
			for (int level = firstLevel; L && lua_getstack(L, level, &debug); level++)
			{
				if (!lua_getinfo(L, "Sl", &debug) || debug.currentline <= 0)
					continue;
				if (innermostLine == 0)
				{
					innermostFile = std::string(SourceName(debug.source));
					innermostLine = debug.currentline;
				}
				if (prefix && prefix->Line == debug.currentline && prefix->ShortSource == std::string_view(debug.short_src))
				{
					error.File = std::string(SourceName(debug.source));
					error.Line = debug.currentline;
					error.Message = std::string(message.substr(prefix->Length));
					return;
				}
			}

			error.Message = std::string(message);
			if (prefix)
			{
				// A prefix that names no running frame (a syntax error, or a message re-raised from
				// elsewhere): the prefix is the best location available.
				error.File = std::string(prefix->ShortSource);
				error.Line = prefix->Line;
				error.Message = std::string(message.substr(prefix->Length));
				return;
			}
			error.File = std::move(innermostFile);
			error.Line = innermostLine;
		}

	}

	std::string LuaErrorHandler::MessageOf(lua_State* L, int index)
	{
		switch (lua_type(L, index))
		{
			case LUA_TSTRING: return std::string(LuaStringView(L, index));
			case LUA_TNUMBER:
				if (lua_isinteger(L, index))
					return fmt::format("{}", lua_tointeger(L, index));
				return fmt::format("{}", lua_tonumber(L, index));
			case LUA_TNIL: return "nil";
			case LUA_TBOOLEAN: return lua_toboolean(L, index) ? "true" : "false";
			default: return fmt::format("(error object is a {} value)", LuaTypeName(L, index));
		}
	}

	int LuaErrorHandler::MessageHandler(lua_State* L)
	{
		// The debugger's abort error passes through unchanged, never reported (and never a stop).
		if (LuaContext::IsAbortError(L, 1))
		{
			lua_settop(L, 1);
			return 1;
		}
		std::string message;
		if (lua_type(L, 1) == LUA_TSTRING || lua_type(L, 1) == LUA_TNUMBER || lua_isnoneornil(L, 1) || lua_type(L, 1) == LUA_TBOOLEAN)
			message = MessageOf(L, 1);
		else if (luaL_callmeta(L, 1, "__tostring") && lua_type(L, -1) == LUA_TSTRING)
			message = std::string(LuaStringView(L, -1));
		else
			message = fmt::format("(error object is a {} value)", LuaTypeName(L, 1));

		LuaContext& context = LuaContext::From(L);
		message = context.GetApiRegistry().MapNativeTypeNames(message);
		ScriptError& pending = context.GetPendingError();
		pending = ScriptError();
		FindLocation(L, 1, message, pending);
		pending.Traceback = BuildTraceback(L, 1);

		// Nothing caught the error: the debugger may stop here, where the stack is still intact.
		if (LuaDebugger* debugger = context.GetDebugger())
		{
			// Code run during the stop (an evaluation's engine calls) reports its own errors through the
			// same pending slot: this error's location and traceback are kept aside meanwhile.
			ScriptError saved = pending;
			debugger->OnUncaughtError(context, L, message);
			context.GetPendingError() = std::move(saved);
			// Play stopped while the game was stopped here: the call ends without another line running.
			if (context.IsAborting())
			{
				LuaContext::PushAbortError(L);
				return 1;
			}
		}

		lua_pushlstring(L, message.data(), message.size());
		return 1;
	}

	void LuaErrorHandler::Collect(lua_State* L, int status, bool useHandlerLocation, ScriptError& error)
	{
		LuaContext& context = LuaContext::From(L);
		if (status == LUA_ERRRUN && LuaContext::IsAbortError(L, -1))
		{
			context.GetPendingError() = ScriptError();
			error.Message = std::string(LuaContext::GetAbortMessage());
			error.Aborted = true;
			return;
		}
		switch (status)
		{
			case LUA_ERRRUN:
			case LUA_ERRSYNTAX:
			{
				if (useHandlerLocation && status == LUA_ERRRUN)
				{
					ScriptError& pending = context.GetPendingError();
					error.Message = std::move(pending.Message);
					error.File = std::move(pending.File);
					error.Line = pending.Line;
					error.Traceback = std::move(pending.Traceback);
					pending = ScriptError();
					if (!error.Message.empty() || !error.File.empty())
						return;
				}
				const std::string message = context.GetApiRegistry().MapNativeTypeNames(MessageOf(L, -1));
				FindLocation(nullptr, 0, message, error);
				return;
			}
			case LUA_ERRMEM:
				// The message handler is not called for memory errors.
				error.Message = "not enough memory";
				return;
			case LUA_ERRERR:
				error.Message = "error while handling a script error";
				return;
			default:
				// A C++ exception that is not a std::exception crossed Lua (Lua's catch (...)).
				error.Message = "native code raised an unknown exception";
				return;
		}
	}

	void LuaErrorHandler::CollectFromThread(lua_State* thread, int status, ScriptError& error)
	{
		if (status == LUA_ERRMEM)
		{
			error.Message = "not enough memory";
			return;
		}
		if (status != LUA_ERRRUN || LuaContext::IsAbortError(thread, -1))
		{
			Collect(thread, status, false, error);
			return;
		}
		const std::string message = LuaContext::From(thread).GetApiRegistry().MapNativeTypeNames(MessageOf(thread, -1));
		FindLocation(thread, 0, message, error);
		error.Traceback = BuildTraceback(thread, 0);
	}

	void LuaErrorHandler::FromMessage(std::string_view message, ScriptError& error)
	{
		FindLocation(nullptr, 0, message, error);
	}

	std::string LuaErrorHandler::BuildTraceback(lua_State* L, int level)
	{
		// Count the frames first so the middle of a deep stack can be elided.
		lua_Debug debug;
		int last = level;
		while (lua_getstack(L, last, &debug))
			last++;
		const int frameCount = last - level;

		std::string traceback = "stack traceback:";
		for (int current = level; current < last; current++)
		{
			const int index = current - level;
			if (frameCount > TracebackFirstFrames + TracebackLastFrames && index == TracebackFirstFrames)
			{
				const int skipped = frameCount - TracebackFirstFrames - TracebackLastFrames;
				traceback += fmt::format("\n\t... ({} frames skipped)", skipped);
				current += skipped - 1;
				continue;
			}
			if (!lua_getstack(L, current, &debug) || !lua_getinfo(L, "Slnt", &debug))
				continue;
			AppendFrame(traceback, debug);
		}
		return traceback;
	}

}
