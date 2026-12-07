#include "mppch.h"
#include "LuaDebugger.h"

#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaCoroutineScheduler.h"
#include "Melaphyre/Scripting/Lua/LuaErrorHandler.h"
#include "Melaphyre/Scripting/Lua/LuaInternals.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <iterator>

// The inspection half of the Lua debugger (Docs/Design/LuaDebugger.md §6): threads, stack frames,
// scopes, variables and evaluation while the game is stopped. Everything that may run script code
// (metamethods, __tostring, evaluated expressions) runs on a fresh thread through RunIsolated: with
// breakpoints suppressed and an instruction budget, so it can neither stop again nor hang the editor.

namespace Melaphyre {

	namespace {

		constexpr uint32_t FrameIndexBits = 16;
		constexpr uint32_t MaxFramesPerThread = (1u << FrameIndexBits) - 2;
		constexpr size_t MaxStringLength = 4096;     // characters of a string value shown in lists
		constexpr size_t MaxPreviewEntries = 5;      // entries of a table preview
		constexpr size_t MaxPreviewStringLength = 40;
		constexpr uint32_t MaxListedChildren = 2000; // a request without a count lists at most this many
		constexpr int MaxUserdataFields = 256;

		std::string_view SourcePathOf(const char* source)
		{
			if (!source || source[0] != '@')
				return {};
			return std::string_view(source + 1);
		}

		// Room for the pushes of one inspection step. Lua guarantees free slots only on entry to a C
		// function: after lua_call with LUA_MULTRET (an evaluation's results) none are left. Every
		// function here that pushes reserves first; the error ends the inspection cleanly.
		void ReserveStack(lua_State* L)
		{
			if (!lua_checkstack(L, LUA_MINSTACK))
				ScriptRaise(L, "the Lua stack is exhausted");
		}

		bool IsNative(const lua_Debug& frame)
		{
			return (frame.what && std::string_view(frame.what) == "C") || SourcePathOf(frame.source).empty();
		}

		bool IsIdentifier(std::string_view text)
		{
			static constexpr std::string_view Keywords[] = { "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if",
				"in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while" };
			if (text.empty() || std::isdigit(static_cast<unsigned char>(text.front())))
				return false;
			for (char c : text)
			{
				if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_')
					return false;
			}
			return std::find(std::begin(Keywords), std::end(Keywords), text) == std::end(Keywords);
		}

		std::string Quote(std::string_view text, size_t maxLength)
		{
			std::string quoted = "\"";
			const bool cut = text.size() > maxLength;
			for (char c : text.substr(0, std::min(text.size(), maxLength)))
			{
				switch (c)
				{
					case '"': quoted += "\\\""; break;
					case '\\': quoted += "\\\\"; break;
					case '\n': quoted += "\\n"; break;
					case '\r': quoted += "\\r"; break;
					case '\t': quoted += "\\t"; break;
					default:
						if (static_cast<unsigned char>(c) < 0x20)
							quoted += fmt::format("\\{}", static_cast<int>(static_cast<unsigned char>(c)));
						else
							quoted.push_back(c);
						break;
				}
			}
			quoted += cut ? "\"…" : "\"";
			return quoted;
		}

		// A number as Lua prints it (integers without a fraction, floats with "%.14g" and ".0").
		std::string NumberText(lua_State* L, int index)
		{
			lua_pushvalue(L, index);
			size_t length = 0;
			const char* text = lua_tolstring(L, -1, &length);
			std::string result(text ? std::string_view(text, length) : std::string_view());
			lua_pop(L, 1);
			return result;
		}

		// The engine's name of a userdata type: the locked metatable's __metatable ("Vec3", "Rigidbody"),
		// else its __name.
		std::string UserdataTypeName(lua_State* L, int index)
		{
			if (!lua_getmetatable(L, index))
				return "userdata";
			std::string name = "userdata";
			lua_pushliteral(L, "__metatable");
			if (lua_rawget(L, -2) == LUA_TSTRING)
				name = std::string(LuaStringView(L, -1));
			else
			{
				lua_pop(L, 1);
				lua_pushliteral(L, "__name");
				if (lua_rawget(L, -2) == LUA_TSTRING)
					name = std::string(LuaStringView(L, -1));
			}
			lua_pop(L, 2);
			return name;
		}

		// The class name of a table from its metatable's __name ("Player" for behaviour instances).
		std::string TableClassName(lua_State* L, int index)
		{
			if (!lua_getmetatable(L, index))
				return {};
			std::string name;
			lua_pushliteral(L, "__name");
			if (lua_rawget(L, -2) == LUA_TSTRING)
				name = std::string(LuaStringView(L, -1));
			lua_pop(L, 2);
			return name;
		}

		int ToStringFunction(lua_State* L)
		{
			luaL_tolstring(L, 1, nullptr);
			return 1;
		}

		int IndexFunction(lua_State* L)
		{
			lua_gettable(L, 1);
			return 1;
		}

		int AssignFunction(lua_State* L)
		{
			lua_settable(L, 1);
			return 0;
		}

		// tostring(value) with metamethods, protected: a failing __tostring gives its error.
		std::string ProtectedToString(lua_State* L, int index)
		{
			index = lua_absindex(L, index);
			if (!lua_checkstack(L, 3))
				return "?";
			lua_pushcfunction(L, &ToStringFunction);
			lua_pushvalue(L, index);
			if (lua_pcall(L, 1, 1, 0) != LUA_OK)
			{
				std::string error = fmt::format("<tostring failed: {}>", LuaErrorHandler::MessageOf(L, -1));
				lua_pop(L, 1);
				return error;
			}
			std::string text(LuaStringView(L, -1));
			lua_pop(L, 1);
			return text;
		}

		// A short form for table previews: no metamethods, no nesting.
		std::string ShortValue(lua_State* L, int index)
		{
			switch (lua_type(L, index))
			{
				case LUA_TNIL: return "nil";
				case LUA_TBOOLEAN: return lua_toboolean(L, index) ? "true" : "false";
				case LUA_TNUMBER: return NumberText(L, index);
				case LUA_TSTRING: return Quote(LuaStringView(L, index), MaxPreviewStringLength);
				case LUA_TTABLE: return "{…}";
				case LUA_TFUNCTION: return "function";
				case LUA_TUSERDATA: return UserdataTypeName(L, index);
				default: return luaL_typename(L, index);
			}
		}

		std::string KeyName(lua_State* L, int index)
		{
			switch (lua_type(L, index))
			{
				case LUA_TSTRING:
				{
					const std::string_view key = LuaStringView(L, index);
					return IsIdentifier(key) ? std::string(key) : "[" + Quote(key, MaxStringLength) + "]";
				}
				case LUA_TNUMBER: return "[" + NumberText(L, index) + "]";
				case LUA_TBOOLEAN: return lua_toboolean(L, index) ? "[true]" : "[false]";
				default: return fmt::format("[{}: {}]", luaL_typename(L, index), lua_topointer(L, index));
			}
		}

		std::string ChildEvaluateName(const std::string& parent, const std::string& keyName)
		{
			if (parent.empty())
				return {};
			if (!keyName.empty() && keyName.front() == '[')
				return keyName.find(": 0x") != std::string::npos ? std::string() : parent + keyName;
			return parent + "." + keyName;
		}

		// The sort order of a table's keys: integers ascending, then other numbers, strings, booleans and
		// the rest (in traversal order).
		struct KeyOrder
		{
			int Rank = 0;
			double Number = 0.0;
			std::string Text;
			int Position = 0; // in the key table
		};

		bool IsIndexKey(lua_State* L, int index)
		{
			return lua_isinteger(L, index) != 0;
		}

		// Parses a child name back into a key ("[3]" -> 3, "name" -> "name", "[\"a b\"]" -> "a b").
		bool PushKeyFromName(lua_State* L, std::string_view name)
		{
			if (name.size() < 2 || name.front() != '[' || name.back() != ']')
			{
				lua_pushlstring(L, name.data(), name.size());
				return true;
			}
			std::string_view inner = name.substr(1, name.size() - 2);
			if (inner == "true" || inner == "false")
			{
				lua_pushboolean(L, inner == "true");
				return true;
			}
			if (inner.size() >= 2 && inner.front() == '"' && inner.back() == '"')
			{
				std::string text;
				for (size_t i = 1; i + 1 < inner.size(); i++)
				{
					char c = inner[i];
					if (c == '\\' && i + 2 < inner.size())
					{
						c = inner[++i];
						if (c == 'n')
							c = '\n';
						else if (c == 't')
							c = '\t';
						else if (c == 'r')
							c = '\r';
					}
					text.push_back(c);
				}
				lua_pushlstring(L, text.data(), text.size());
				return true;
			}
			int64_t integer = 0;
			const auto [end, error] = std::from_chars(inner.data(), inner.data() + inner.size(), integer);
			if (error == std::errc() && end == inner.data() + inner.size())
			{
				lua_pushinteger(L, static_cast<lua_Integer>(integer));
				return true;
			}
			return false;
		}

		// --- Evaluation in a frame -------------------------------------------------------------------

		// What the environment of an evaluated chunk reads and writes: a frame of a stopped thread.
		// A full userdata, so a chunk that keeps its _ENV past the evaluation finds it invalid instead of
		// a dangling thread.
		struct FrameAccess
		{
			lua_State* Thread = nullptr;
			int Level = 0;
			bool Valid = false;
		};

		FrameAccess& AccessOf(lua_State* E, lua_Debug& frame)
		{
			FrameAccess& access = *static_cast<FrameAccess*>(lua_touserdata(E, lua_upvalueindex(1)));
			if (!access.Valid)
				ScriptRaise(E, "this environment belonged to a debugger evaluation that has ended");
			if (!lua_getstack(access.Thread, access.Level, &frame))
				ScriptRaise(E, "the frame no longer exists");
			if (!lua_checkstack(access.Thread, 4))
				ScriptRaise(E, "the Lua stack is exhausted");
			return access;
		}

		// The last active local named `name` (inner blocks shadow outer ones), or 0.
		int FindLocal(lua_State* T, lua_Debug& frame, std::string_view name)
		{
			int found = 0;
			for (int i = 1;; i++)
			{
				const char* local = lua_getlocal(T, &frame, i);
				if (!local)
					break;
				lua_pop(T, 1);
				if (name == local)
					found = i;
			}
			return found;
		}

		// The upvalue of the function at `functionIndex` of T named `name`, or 0.
		int FindUpvalue(lua_State* T, int functionIndex, std::string_view name)
		{
			for (int i = 1;; i++)
			{
				const char* upvalue = lua_getupvalue(T, functionIndex, i);
				if (!upvalue)
					return 0;
				lua_pop(T, 1);
				if (name == upvalue)
					return i;
			}
		}

		// Pushes the frame's global table onto E: the function's _ENV, else the sandbox (read-only).
		// Returns false for the sandbox.
		bool PushFrameGlobals(lua_State* E, lua_State* T, lua_Debug& frame)
		{
			lua_getinfo(T, "f", &frame);
			const int environment = FindUpvalue(T, -1, "_ENV");
			if (environment != 0)
			{
				lua_getupvalue(T, -1, environment);
				lua_xmove(T, E, 1);
				lua_pop(T, 1);
				if (lua_type(E, -1) == LUA_TTABLE)
					return true;
				lua_pop(E, 1);
			}
			else
				lua_pop(T, 1);
			LuaContext& context = LuaContext::From(E);
			context.PushSandbox();
			lua_xmove(context.GetState(), E, 1);
			return false;
		}

		int FrameIndex(lua_State* E)
		{
			lua_Debug frame{};
			FrameAccess& access = AccessOf(E, frame);
			lua_State* T = access.Thread;
			if (lua_type(E, 2) == LUA_TSTRING)
			{
				const std::string_view name = LuaStringView(E, 2);
				if (const int local = FindLocal(T, frame, name))
				{
					lua_getlocal(T, &frame, local);
					lua_xmove(T, E, 1);
					return 1;
				}
				lua_getinfo(T, "f", &frame);
				if (const int upvalue = FindUpvalue(T, -1, name))
				{
					lua_getupvalue(T, -1, upvalue);
					lua_xmove(T, E, 1);
					lua_pop(T, 1);
					return 1;
				}
				lua_pop(T, 1);
			}
			PushFrameGlobals(E, T, frame);
			lua_pushvalue(E, 2);
			lua_gettable(E, -2);
			return 1;
		}

		int FrameNewIndex(lua_State* E)
		{
			lua_Debug frame{};
			FrameAccess& access = AccessOf(E, frame);
			lua_State* T = access.Thread;
			if (lua_type(E, 2) == LUA_TSTRING)
			{
				const std::string_view name = LuaStringView(E, 2);
				if (const int local = FindLocal(T, frame, name))
				{
					lua_pushvalue(E, 3);
					lua_xmove(E, T, 1);
					lua_setlocal(T, &frame, local);
					return 0;
				}
				lua_getinfo(T, "f", &frame);
				if (const int upvalue = FindUpvalue(T, -1, name))
				{
					lua_pushvalue(E, 3);
					lua_xmove(E, T, 1);
					lua_setupvalue(T, -2, upvalue);
					lua_pop(T, 1);
					return 0;
				}
				lua_pop(T, 1);
			}
			if (!PushFrameGlobals(E, T, frame))
				ScriptRaise(E, "this frame has no global table to assign '{}' in", lua_type(E, 2) == LUA_TSTRING ? LuaStringView(E, 2) : std::string_view("?"));
			lua_pushvalue(E, 2);
			lua_pushvalue(E, 3);
			lua_settable(E, -3);
			return 0;
		}

		// Called on the fresh thread: the body's std::exceptions become Lua errors.
		int IsolatedTrampoline(lua_State* E)
		{
			auto& body = *static_cast<const std::function<int(lua_State*)>*>(lua_touserdata(E, 1));
			lua_remove(E, 1);
			std::string failure;
			try
			{
				return body(E);
			}
			catch (const std::exception& exception)
			{
				failure = exception.what();
			}
			ScriptRaiseString(E, failure);
		}

		void NameFrame(lua_State* T, lua_Debug& frame, LuaStackFrame& result, std::string_view className)
		{
			std::string name;
			if (frame.name && *frame.name)
				name = frame.name;
			else if (frame.what && std::string_view(frame.what) == "main")
				name = "main chunk";
			else if (result.Native)
				name = "native function";
			else if (!className.empty() && lua_getinfo(T, "f", &frame))
			{
				// Called by the engine (no calling instruction names it): find the method in the class.
				const int function = lua_gettop(T);
				if (lua_getlocal(T, &frame, 1))
				{
					if (lua_type(T, -1) == LUA_TTABLE && lua_getmetatable(T, -1))
					{
						// instance -> InstanceMeta.__index (Behaviour methods) -> its metatable.__index (the class)
						lua_pushliteral(T, "__index");
						if (lua_rawget(T, -2) == LUA_TTABLE && lua_getmetatable(T, -1))
						{
							lua_pushliteral(T, "__index");
							if (lua_rawget(T, -2) == LUA_TTABLE)
							{
								lua_pushnil(T);
								while (lua_next(T, -2))
								{
									if (lua_rawequal(T, -1, function) && lua_type(T, -2) == LUA_TSTRING)
									{
										name = std::string(LuaStringView(T, -2));
										lua_pop(T, 2);
										break;
									}
									lua_pop(T, 1);
								}
							}
							lua_pop(T, 2);
						}
						lua_pop(T, 2);
					}
					lua_pop(T, 1);
				}
				lua_settop(T, function - 1);
			}
			if (name.empty())
				name = fmt::format("function <{}:{}>", SourcePathOf(frame.source), frame.linedefined);
			if (result.Native)
				result.Name = "[native] " + name;
			else if (!className.empty() && name != "main chunk" && name.find('<') == std::string::npos)
				result.Name = fmt::format("{}:{}", className, name);
			else
				result.Name = std::move(name);
		}

	}

	// --- Threads and frames ------------------------------------------------------------------------

	Result<void> LuaDebugger::RequireStop() const
	{
		if (!m_Stop || !m_Stop->Context)
			return Error("the game is not stopped");
		return {};
	}

	uint32_t LuaDebugger::ThreadIdOf(LuaContext& context, const lua_State* thread)
	{
		if (thread == context.GetState())
			return 1;
		ContextEntry* entry = FindContext(context);
		if (!entry)
			return 0;
		auto [it, inserted] = entry->ThreadIds.try_emplace(thread, entry->NextThreadId);
		if (inserted)
			entry->NextThreadId = entry->NextThreadId >= (1u << (32 - FrameIndexBits)) - 1 ? 2 : entry->NextThreadId + 1;
		return it->second;
	}

	void LuaDebugger::CollectThreads(StopState& stop)
	{
		LuaContext& context = *stop.Context;
		lua_State* main = context.GetState();
		ThreadEntry mainEntry;
		mainEntry.Id = 1;
		mainEntry.Thread = main;
		mainEntry.Name = fmt::format("Main thread ({})", context.GetSpecification().Name);
		stop.Threads.push_back(std::move(mainEntry));

		ScriptSystem* system = context.GetScriptSystem();
		std::vector<LuaCoroutineScheduler::CoroutineInfo> coroutines;
		if (system && system->GetExistingLuaContext() == &context)
			coroutines = system->GetCoroutines().GetCoroutines();
		bool stoppedListed = stop.Thread == main;
		for (const LuaCoroutineScheduler::CoroutineInfo& coroutine : coroutines)
		{
			ThreadEntry entry;
			entry.Id = ThreadIdOf(context, coroutine.Thread);
			entry.Thread = coroutine.Thread;
			const std::optional<ScriptInstanceInfo> owner = system->GetInstanceInfo(coroutine.Owner);
			if (owner)
			{
				entry.Entity = owner->EntityName;
				entry.EntityId = fmt::format("{}", static_cast<uint64_t>(owner->EntityID));
				entry.Script = owner->ClassName;
				entry.Name = fmt::format("Coroutine {} of {} on '{}'", coroutine.Id, owner->ClassName, owner->EntityName);
			}
			else
				entry.Name = fmt::format("Coroutine {}", coroutine.Id);
			stoppedListed = stoppedListed || coroutine.Thread == stop.Thread;
			stop.Threads.push_back(std::move(entry));
		}
		if (!stoppedListed)
		{
			ThreadEntry entry;
			entry.Id = ThreadIdOf(context, stop.Thread);
			entry.Thread = stop.Thread;
			entry.Name = "Coroutine (created by a script)";
			stop.Threads.push_back(std::move(entry));
		}
	}

	const LuaDebugger::ThreadEntry* LuaDebugger::FindThread(uint32_t threadId) const
	{
		if (!m_Stop)
			return nullptr;
		for (const ThreadEntry& thread : m_Stop->Threads)
		{
			if (thread.Id == threadId)
				return &thread;
		}
		return nullptr;
	}

	int LuaDebugger::FirstLevel(size_t threadIndex) const
	{
		return m_Stop->Threads[threadIndex].Thread == m_Stop->Thread ? m_Stop->BaseLevel : 0;
	}

	Result<void> LuaDebugger::CheckFrame(uint32_t frameId) const
	{
		if (Result<std::pair<size_t, int>> resolved = ResolveFrame(frameId); resolved.IsError())
			return Error(resolved.GetError());
		return {};
	}

	Result<std::pair<size_t, int>> LuaDebugger::ResolveFrame(uint32_t frameId) const
	{
		if (Result<void> stopped = RequireStop(); stopped.IsError())
			return Error(stopped.GetError());
		const uint32_t threadId = frameId >> FrameIndexBits;
		const uint32_t index = frameId & ((1u << FrameIndexBits) - 1);
		for (size_t i = 0; i < m_Stop->Threads.size(); i++)
		{
			if (m_Stop->Threads[i].Id != threadId || index == 0)
				continue;
			const int level = FirstLevel(i) + static_cast<int>(index) - 1;
			lua_Debug frame{};
			if (!lua_getstack(m_Stop->Threads[i].Thread, level, &frame))
				break;
			return std::pair<size_t, int>(i, level);
		}
		return Error("unknown frame {} (frame ids are valid until the game continues)", frameId);
	}

	uint32_t LuaDebugger::AddReference(Reference reference)
	{
		m_Stop->References.push_back(std::move(reference));
		return static_cast<uint32_t>(m_Stop->References.size());
	}

	std::vector<LuaThreadInfo> LuaDebugger::GetThreads() const
	{
		std::vector<LuaThreadInfo> threads;
		if (!m_Stop)
		{
			threads.push_back(LuaThreadInfo{ 1, "Main thread" });
			return threads;
		}
		for (const ThreadEntry& thread : m_Stop->Threads)
			threads.push_back(LuaThreadInfo{ thread.Id, thread.Name });
		return threads;
	}

	Result<LuaStackTrace> LuaDebugger::GetStackTrace(uint32_t threadId, uint32_t startFrame, uint32_t levels)
	{
		if (Result<void> stopped = RequireStop(); stopped.IsError())
			return Error(stopped.GetError());
		size_t threadIndex = m_Stop->Threads.size();
		for (size_t i = 0; i < m_Stop->Threads.size(); i++)
		{
			if (m_Stop->Threads[i].Id == threadId)
				threadIndex = i;
		}
		if (threadIndex == m_Stop->Threads.size())
			return Error("unknown thread {}", threadId);
		const ThreadEntry& thread = m_Stop->Threads[threadIndex];
		lua_State* T = thread.Thread;
		LuaContext& context = *m_Stop->Context;
		ScriptSystem* system = context.GetScriptSystem();
		const int first = FirstLevel(threadIndex);

		LuaStackTrace trace;
		lua_Debug frame{};
		for (int level = first; lua_getstack(T, level, &frame) && trace.TotalFrames < MaxFramesPerThread; level++)
			trace.TotalFrames++;
		const uint32_t end = levels == 0 ? trace.TotalFrames : std::min(trace.TotalFrames, startFrame + levels);
		if (!lua_checkstack(T, 8))
			return Error("the Lua stack is exhausted");
		for (uint32_t index = startFrame; index < end; index++)
		{
			const int level = first + static_cast<int>(index);
			if (!lua_getstack(T, level, &frame) || !lua_getinfo(T, "Sln", &frame))
				continue;
			LuaStackFrame result;
			result.Id = (thread.Id << FrameIndexBits) | (index + 1);
			result.Native = IsNative(frame);
			if (!result.Native)
			{
				result.Path = std::string(SourcePathOf(frame.source));
				result.Line = frame.currentline;
			}
			// The behaviour the frame runs for: `self`, else the coroutine's owner.
			std::string className;
			if (!result.Native && system)
			{
				const char* local = lua_getlocal(T, &frame, 1);
				if (local)
				{
					const uint32_t instance = std::string_view(local) == "self" ? system->FindInstanceId(T, -1) : 0;
					lua_pop(T, 1);
					if (const std::optional<ScriptInstanceInfo> info = instance ? system->GetInstanceInfo(instance) : std::nullopt)
					{
						result.Entity = info->EntityName;
						result.EntityId = fmt::format("{}", static_cast<uint64_t>(info->EntityID));
						result.Script = info->ClassName;
						className = info->ClassName;
					}
				}
			}
			if (result.Entity.empty() && !thread.Entity.empty())
			{
				result.Entity = thread.Entity;
				result.EntityId = thread.EntityId;
				result.Script = thread.Script;
			}
			NameFrame(T, frame, result, className);
			trace.Frames.push_back(std::move(result));
		}
		return trace;
	}

	Result<std::vector<LuaScope>> LuaDebugger::GetScopes(uint32_t frameId)
	{
		Result<std::pair<size_t, int>> resolved = ResolveFrame(frameId);
		if (resolved.IsError())
			return Error(resolved.GetError());
		const auto [threadIndex, level] = *resolved;
		lua_State* T = m_Stop->Threads[threadIndex].Thread;
		lua_Debug frame{};
		lua_getstack(T, level, &frame);
		if (!lua_getinfo(T, "Su", &frame) || !lua_checkstack(T, 2))
			return Error("frame {} cannot be read", frameId);
		std::vector<LuaScope> scopes;
		if (IsNative(frame))
			return scopes;

		uint32_t locals = 0;
		for (int i = 1;; i++)
		{
			const char* name = lua_getlocal(T, &frame, i);
			if (!name)
				break;
			lua_pop(T, 1);
			if (name[0] != '(')
				locals++;
		}
		scopes.push_back(LuaScope{ "Locals", AddReference(Reference{ ReferenceKind::Locals, threadIndex, level, 0, {} }), locals });

		uint32_t varargs = 0;
		while (lua_getlocal(T, &frame, -static_cast<int>(varargs + 1)))
		{
			lua_pop(T, 1);
			varargs++;
		}
		if (varargs > 0)
			scopes.push_back(LuaScope{ "Varargs", AddReference(Reference{ ReferenceKind::Varargs, threadIndex, level, 0, {} }), varargs });

		uint32_t upvalues = 0;
		bool hasEnvironment = false;
		lua_getinfo(T, "f", &frame);
		for (int i = 1;; i++)
		{
			const char* name = lua_getupvalue(T, -1, i);
			if (!name)
				break;
			const bool table = lua_type(T, -1) == LUA_TTABLE;
			lua_pop(T, 1);
			if (std::string_view(name) == "_ENV")
				hasEnvironment = hasEnvironment || table;
			else
				upvalues++;
		}
		lua_pop(T, 1);
		if (upvalues > 0)
			scopes.push_back(LuaScope{ "Upvalues", AddReference(Reference{ ReferenceKind::Upvalues, threadIndex, level, 0, {} }), upvalues });
		if (hasEnvironment)
			scopes.push_back(LuaScope{ "Globals", AddReference(Reference{ ReferenceKind::Globals, threadIndex, level, 0, {} }), 0 });
		return scopes;
	}

	// --- Values ------------------------------------------------------------------------------------

	LuaVariable LuaDebugger::DescribeValue(lua_State* E, int index, std::string name, std::string evaluateName)
	{
		index = lua_absindex(E, index);
		ReserveStack(E);
		LuaVariable variable;
		variable.Name = std::move(name);
		variable.EvaluateName = std::move(evaluateName);
		const int type = lua_type(E, index);
		variable.Type = luaL_typename(E, index);
		auto anchor = [&]() {
			lua_rawgeti(E, LUA_REGISTRYINDEX, m_Stop->AnchorRef);
			lua_pushvalue(E, index);
			lua_rawseti(E, -2, ++m_Stop->AnchorCount);
			lua_pop(E, 1);
			return AddReference(Reference{ ReferenceKind::Value, 0, 0, m_Stop->AnchorCount, variable.EvaluateName });
		};
		switch (type)
		{
			case LUA_TNIL: variable.Value = "nil"; break;
			case LUA_TBOOLEAN: variable.Value = lua_toboolean(E, index) ? "true" : "false"; break;
			case LUA_TNUMBER:
				variable.Value = NumberText(E, index);
				variable.Type = lua_isinteger(E, index) ? "integer" : "number";
				break;
			case LUA_TSTRING: variable.Value = Quote(LuaStringView(E, index), MaxStringLength); break;
			case LUA_TTABLE:
			{
				const std::string className = TableClassName(E, index);
				if (!className.empty())
					variable.Type = className;
				const lua_Unsigned length = lua_rawlen(E, index);
				std::string preview = className.empty() ? "{" : className + " {";
				size_t shown = 0;
				for (lua_Unsigned i = 1; i <= length && shown < MaxPreviewEntries; i++, shown++)
				{
					lua_rawgeti(E, index, static_cast<lua_Integer>(i));
					preview += (shown > 0 ? ", " : "") + ShortValue(E, -1);
					lua_pop(E, 1);
				}
				uint32_t named = 0;
				lua_pushnil(E);
				while (lua_next(E, index))
				{
					const bool inArray = lua_isinteger(E, -2) && lua_tointeger(E, -2) >= 1 && static_cast<lua_Unsigned>(lua_tointeger(E, -2)) <= length;
					if (!inArray)
					{
						named++;
						if (shown < MaxPreviewEntries)
						{
							preview += (shown > 0 ? ", " : "") + KeyName(E, -2) + " = " + ShortValue(E, -1);
							shown++;
						}
					}
					lua_pop(E, 1);
				}
				if (shown < length + named)
					preview += shown > 0 ? ", …" : "…";
				preview += "}";
				variable.Value = std::move(preview);
				variable.IndexedVariables = static_cast<uint32_t>(std::min<lua_Unsigned>(length, UINT32_MAX));
				variable.NamedVariables = named;
				const bool hasMetatable = lua_getmetatable(E, index) != 0;
				if (hasMetatable)
					lua_pop(E, 1);
				if (length + named > 0 || hasMetatable)
					variable.VariablesReference = anchor();
				break;
			}
			case LUA_TFUNCTION:
			{
				lua_Debug info;
				lua_pushvalue(E, index);
				if (lua_getinfo(E, ">S", &info) && !SourcePathOf(info.source).empty())
					variable.Value = fmt::format("function {}:{}", SourcePathOf(info.source), info.linedefined);
				else
					variable.Value = "native function";
				break;
			}
			case LUA_TUSERDATA:
				variable.Type = UserdataTypeName(E, index);
				variable.Value = ProtectedToString(E, index);
				variable.VariablesReference = anchor();
				break;
			case LUA_TTHREAD:
			{
				lua_State* thread = lua_tothread(E, index);
				const int status = lua_status(thread);
				lua_Debug top;
				const char* state = status == LUA_YIELD ? "suspended" : (status != LUA_OK ? "dead (error)" : (lua_getstack(thread, 0, &top) ? "running" : "finished"));
				variable.Value = fmt::format("coroutine ({})", state);
				break;
			}
			default:
				variable.Value = luaL_typename(E, index);
				break;
		}
		return variable;
	}

	void LuaDebugger::ListTable(lua_State* E, int tableIndex, const std::string& parentName, LuaVariableFilter filter, size_t start, size_t limit, std::vector<LuaVariable>& variables)
	{
		tableIndex = lua_absindex(E, tableIndex);
		ReserveStack(E);
		// The keys go into a scratch table (keys may be any value); C++ sorts their order.
		lua_createtable(E, 64, 0);
		const int keys = lua_gettop(E);
		std::vector<KeyOrder> order;
		lua_pushnil(E);
		while (lua_next(E, tableIndex))
		{
			lua_pop(E, 1);
			const bool indexed = IsIndexKey(E, -1);
			if ((filter == LuaVariableFilter::Indexed && !indexed) || (filter == LuaVariableFilter::Named && indexed))
				continue;
			KeyOrder key;
			key.Position = static_cast<int>(order.size()) + 1;
			switch (lua_type(E, -1))
			{
				case LUA_TNUMBER:
					key.Rank = indexed ? 0 : 1;
					key.Number = lua_tonumber(E, -1);
					break;
				case LUA_TSTRING:
					key.Rank = 2;
					key.Text = std::string(LuaStringView(E, -1));
					break;
				case LUA_TBOOLEAN:
					key.Rank = 3;
					key.Number = lua_toboolean(E, -1);
					break;
				default: key.Rank = 4; break;
			}
			lua_pushvalue(E, -1);
			lua_rawseti(E, keys, key.Position);
			order.push_back(std::move(key));
		}
		std::stable_sort(order.begin(), order.end(), [](const KeyOrder& a, const KeyOrder& b) {
			if (a.Rank != b.Rank)
				return a.Rank < b.Rank;
			if (a.Rank == 2)
				return a.Text < b.Text;
			return a.Number < b.Number;
		});
		const size_t total = order.size() + 1; // the metatable's place is after the keys
		const size_t begin = std::min(start, total);
		const size_t end = begin + std::min(limit, total - begin);
		for (size_t i = begin; i < std::min(end, order.size()); i++)
		{
			lua_rawgeti(E, keys, order[i].Position);
			const std::string name = KeyName(E, -1);
			lua_rawget(E, tableIndex);
			variables.push_back(DescribeValue(E, -1, name, ChildEvaluateName(parentName, name)));
			lua_pop(E, 1);
		}
		lua_settop(E, keys - 1);
		const bool metatableInWindow = begin <= order.size() && order.size() < end;
		if (metatableInWindow && filter != LuaVariableFilter::Indexed && lua_getmetatable(E, tableIndex))
		{
			variables.push_back(DescribeValue(E, -1, "[metatable]", parentName.empty() ? std::string() : fmt::format("getmetatable({})", parentName)));
			lua_pop(E, 1);
		}
	}

	void LuaDebugger::ListUserdata(lua_State* E, int index, const std::string& parentName, std::vector<LuaVariable>& variables)
	{
		index = lua_absindex(E, index);
		ReserveStack(E);
		bool listed = false;
		// Component proxies iterate their fields (__pairs): the reflected values, current.
		if (lua_getmetatable(E, index))
		{
			lua_pushliteral(E, "__pairs");
			const bool hasPairs = lua_rawget(E, -2) == LUA_TFUNCTION;
			if (hasPairs)
			{
				lua_pushvalue(E, index);
				if (lua_pcall(E, 1, 3, 0) == LUA_OK)
				{
					const int iterator = lua_gettop(E) - 2;
					for (int field = 0; field < MaxUserdataFields; field++)
					{
						lua_pushvalue(E, iterator);
						lua_pushvalue(E, iterator + 1);
						lua_pushvalue(E, iterator + 2);
						if (lua_pcall(E, 2, 2, 0) != LUA_OK)
						{
							lua_pop(E, 1);
							break;
						}
						if (lua_isnil(E, -2))
						{
							lua_pop(E, 2);
							break;
						}
						const std::string name = lua_type(E, -2) == LUA_TSTRING ? std::string(LuaStringView(E, -2)) : KeyName(E, -2);
						variables.push_back(DescribeValue(E, -1, name, ChildEvaluateName(parentName, name)));
						lua_pop(E, 1);
						lua_replace(E, iterator + 2);
						listed = true;
					}
					lua_settop(E, iterator - 1);
				}
				else
					lua_pop(E, 1);
				lua_pop(E, 1); // the metatable
			}
			else
				lua_pop(E, 2);
		}
		if (listed)
			return;

		// Other engine types: the properties the API registry records for them (Entity, Vec3, ...).
		const std::string typeName = UserdataTypeName(E, index);
		const LuaApiRegistry& registry = LuaContext::From(E).GetApiRegistry();
		std::vector<std::string> names;
		for (const LuaApiMember& member : registry.GetMembers())
		{
			if (member.Owner == typeName && member.Kind == LuaApiKind::Property)
				names.push_back(member.Name);
		}
		std::sort(names.begin(), names.end());
		for (const std::string& name : names)
		{
			lua_pushcfunction(E, &IndexFunction);
			lua_pushvalue(E, index);
			lua_pushlstring(E, name.data(), name.size());
			if (lua_pcall(E, 2, 1, 0) != LUA_OK)
			{
				LuaVariable failed;
				failed.Name = name;
				failed.Value = fmt::format("<{}>", LuaErrorHandler::MessageOf(E, -1));
				failed.Type = "error";
				variables.push_back(std::move(failed));
			}
			else
				variables.push_back(DescribeValue(E, -1, name, ChildEvaluateName(parentName, name)));
			lua_pop(E, 1);
		}
	}

	Result<std::vector<LuaVariable>> LuaDebugger::GetVariables(uint32_t reference, LuaVariableFilter filter, uint32_t start, uint32_t count)
	{
		if (Result<void> stopped = RequireStop(); stopped.IsError())
			return Error(stopped.GetError());
		if (reference == 0 || reference > m_Stop->References.size())
			return Error("unknown variables reference {} (references are valid until the game continues)", reference);
		const Reference target = m_Stop->References[reference - 1];
		LuaContext& context = *m_Stop->Context;
		std::vector<LuaVariable> variables;
		const size_t first = start;
		const size_t limit = count == 0 ? MaxListedChildren : count;
		bool windowed = false; // tables are listed for the window only; other lists are short
		Result<void> listed = RunIsolated(context, m_Stop->Thread, [&](lua_State* E) -> int {
			lua_State* T = m_Stop->Threads[target.Thread].Thread;
			lua_Debug frame{};
			const bool frameScope = target.Kind != ReferenceKind::Value;
			if (frameScope && (!lua_getstack(T, target.Level, &frame) || !lua_checkstack(T, 4)))
				ScriptRaise(E, "the frame no longer exists");
			switch (target.Kind)
			{
				case ReferenceKind::Locals:
					for (int i = 1;; i++)
					{
						const char* name = lua_getlocal(T, &frame, i);
						if (!name)
							break;
						lua_xmove(T, E, 1);
						if (name[0] != '(')
							variables.push_back(DescribeValue(E, -1, name, name));
						lua_pop(E, 1);
					}
					break;
				case ReferenceKind::Varargs:
					for (int i = 1; lua_getlocal(T, &frame, -i); i++)
					{
						lua_xmove(T, E, 1);
						variables.push_back(DescribeValue(E, -1, fmt::format("[{}]", i), fmt::format("select({}, ...)", i)));
						lua_pop(E, 1);
					}
					break;
				case ReferenceKind::Upvalues:
				{
					lua_getinfo(T, "f", &frame);
					for (int i = 1;; i++)
					{
						const char* name = lua_getupvalue(T, -1, i);
						if (!name)
							break;
						lua_xmove(T, E, 1);
						if (std::string_view(name) != "_ENV")
							variables.push_back(DescribeValue(E, -1, name, name));
						lua_pop(E, 1);
					}
					lua_pop(T, 1);
					break;
				}
				case ReferenceKind::Globals:
					if (PushFrameGlobals(E, T, frame))
						ListTable(E, -1, "", filter, first, limit, variables);
					windowed = true;
					lua_pop(E, 1);
					break;
				case ReferenceKind::Value:
					lua_rawgeti(E, LUA_REGISTRYINDEX, m_Stop->AnchorRef);
					lua_rawgeti(E, -1, target.Slot);
					if (lua_type(E, -1) == LUA_TTABLE)
					{
						ListTable(E, -1, target.EvaluateName, filter, first, limit, variables);
						windowed = true;
					}
					else if (lua_type(E, -1) == LUA_TUSERDATA && filter != LuaVariableFilter::Indexed)
						ListUserdata(E, -1, target.EvaluateName, variables);
					lua_pop(E, 2);
					break;
			}
			return 0;
		});
		if (listed.IsError())
			return Error(listed.GetError());
		if (windowed)
			return variables;
		const size_t begin = std::min(first, variables.size());
		const size_t last = begin + std::min(limit, variables.size() - begin);
		return std::vector<LuaVariable>(std::make_move_iterator(variables.begin() + static_cast<std::ptrdiff_t>(begin)), std::make_move_iterator(variables.begin() + static_cast<std::ptrdiff_t>(last)));
	}

	// --- Evaluation --------------------------------------------------------------------------------

	Result<void> LuaDebugger::RunIsolated(LuaContext& context, lua_State* from, const std::function<int(lua_State* thread)>& body)
	{
		if (context.IsAborting())
			return Error("the game is ending");
		lua_State* M = context.GetState();
		if (!lua_checkstack(M, 2))
			return Error("the Lua stack is exhausted");
		lua_State* E = lua_newthread(M);
		const int threadRef = luaL_ref(M, LUA_REGISTRYINDEX);
		lua_pushcfunction(E, &IsolatedTrampoline);
		lua_pushlightuserdata(E, const_cast<std::function<int(lua_State*)>*>(&body));

		// Restored on every path: breakpoints come back, the gate closes again.
		struct Isolation
		{
			LuaDebugger& Debugger;
			LuaContext& Context;
			LuaExecutionGate Gate;
			bool MainHooksOff;

			Isolation(LuaDebugger& debugger, LuaContext& context)
				: Debugger(debugger), Context(context), Gate(context.GetGate()), MainHooksOff(!LuaInternals::AreHooksAllowed(context.GetState()))
			{
				Debugger.m_SuppressDepth++;
				// What the evaluation calls runs (Scene.Instantiate's OnCreate, SendMessage, ...).
				Context.SetGate(LuaExecutionGate::Open);
				// Engine calls run on the main thread. Stopped in a hook on it, Lua has turned its hooks
				// off: on again for the evaluation, or what it calls would run without the budget.
				if (MainHooksOff)
					LuaInternals::SetHooksAllowed(Context.GetState(), true);
			}

			~Isolation()
			{
				if (MainHooksOff)
					LuaInternals::SetHooksAllowed(Context.GetState(), false);
				Context.SetGate(Gate);
				Debugger.m_SuppressDepth--;
			}

			Isolation(const Isolation&) = delete;
			Isolation& operator=(const Isolation&) = delete;
		};

		uint64_t budget = context.GetBudget().GetLimit();
		if (budget == 0)
			budget = ScriptSettings().InstructionBudget;
		int status = LUA_OK;
		std::string error;
		{
			Isolation isolation(*this, context);
			LuaBudgetSuspension suspension(context.GetBudget());
			{
				LuaBudgetScope scope(context.GetBudget(), budget);
				int results = 0;
				status = lua_resume(E, from, 1, &results);
			}
			if (status == LUA_YIELD)
				error = "the expression yielded (waits and coroutine.yield cannot run in the debugger)";
			else if (status != LUA_OK)
				error = context.GetApiRegistry().MapNativeTypeNames(LuaErrorHandler::MessageOf(E, -1));
			// To-be-closed variables of an interrupted evaluation run now, under the same limits.
			LuaBudgetScope scope(context.GetBudget(), budget);
			lua_closethread(E, from);
		}
		luaL_unref(M, LUA_REGISTRYINDEX, threadRef);
		if (!error.empty() || status != LUA_OK)
			return Error("{}", error.empty() ? std::string("the evaluation failed") : error);
		return {};
	}

	int LuaDebugger::EvaluateOnThread(lua_State* E, lua_State* thread, int level, std::string_view code)
	{
		lua_Debug frame{};
		if (!lua_getstack(thread, level, &frame) || !lua_checkstack(thread, 4))
			ScriptRaise(E, "the frame no longer exists");
		const std::string expression = "return " + std::string(code);
		if (luaL_loadbufferx(E, expression.data(), expression.size(), "=(evaluate)", "t") != LUA_OK)
		{
			const std::string expressionError = LuaErrorHandler::MessageOf(E, -1);
			lua_pop(E, 1);
			if (luaL_loadbufferx(E, code.data(), code.size(), "=(evaluate)", "t") != LUA_OK)
			{
				lua_pop(E, 1);
				ScriptRaiseString(E, expressionError);
			}
		}
		const int chunk = lua_gettop(E);

		// _ENV: reads and writes go to the frame's locals, then its upvalues, then its globals.
		auto* access = static_cast<FrameAccess*>(lua_newuserdatauv(E, sizeof(FrameAccess), 0));
		*access = FrameAccess{ thread, level, true };
		// The _ENV proxy may outlive the evaluation (stored in a table or a closure): it must stop reaching
		// the frame however the evaluation ends, errors (C++ exceptions) included.
		struct AccessEnd
		{
			FrameAccess* Access;
			~AccessEnd() { Access->Valid = false; }
		} accessEnd{ access };
		const int accessIndex = lua_gettop(E);
		lua_createtable(E, 0, 0);
		lua_createtable(E, 0, 3);
		lua_pushvalue(E, accessIndex);
		lua_pushcclosure(E, &FrameIndex, 1);
		lua_setfield(E, -2, "__index");
		lua_pushvalue(E, accessIndex);
		lua_pushcclosure(E, &FrameNewIndex, 1);
		lua_setfield(E, -2, "__newindex");
		lua_pushboolean(E, 0);
		lua_setfield(E, -2, "__metatable");
		lua_setmetatable(E, -2);
		lua_setupvalue(E, chunk, 1);

		// The frame's varargs are the chunk's: `...` reads them.
		lua_pushvalue(E, chunk);
		int varargs = 0;
		while (lua_checkstack(E, 2) && lua_getlocal(thread, &frame, -(varargs + 1)))
		{
			lua_xmove(thread, E, 1);
			varargs++;
		}
		lua_call(E, varargs, LUA_MULTRET);
		ReserveStack(E);
		// Results stay above `base`; the chunk and the access userdata are removed below them.
		const int results = lua_gettop(E) - accessIndex;
		lua_remove(E, accessIndex);
		lua_remove(E, chunk);
		return results;
	}

	Result<bool> LuaDebugger::EvaluateCondition(LuaContext& context, lua_State* L, std::string_view condition)
	{
		bool truthy = false;
		Result<void> evaluated = RunIsolated(context, L, [&](lua_State* E) -> int {
			const int results = EvaluateOnThread(E, L, 0, condition);
			truthy = results > 0 && lua_toboolean(E, -results);
			return 0;
		});
		if (evaluated.IsError())
			return Error(evaluated.GetError());
		return truthy;
	}

	std::string LuaDebugger::Interpolate(LuaContext& context, lua_State* L, std::string_view message)
	{
		std::string text;
		size_t position = 0;
		while (position < message.size())
		{
			const char c = message[position];
			if ((c == '{' || c == '}') && position + 1 < message.size() && message[position + 1] == c)
			{
				text.push_back(c);
				position += 2;
				continue;
			}
			const size_t close = c == '{' ? message.find('}', position + 1) : std::string_view::npos;
			if (close == std::string_view::npos)
			{
				text.push_back(c);
				position++;
				continue;
			}
			const std::string_view expression = message.substr(position + 1, close - position - 1);
			std::string value;
			Result<void> evaluated = RunIsolated(context, L, [&](lua_State* E) -> int {
				const int results = EvaluateOnThread(E, L, 0, expression);
				for (int i = 0; i < results; i++)
				{
					if (i > 0)
						value += ", ";
					value += ProtectedToString(E, -results + i);
				}
				if (results == 0)
					value = "nil";
				return 0;
			});
			text += evaluated ? value : fmt::format("{{error: {}}}", evaluated.GetError());
			position = close + 1;
		}
		return text;
	}

	Result<LuaEvaluation> LuaDebugger::Evaluate(std::string_view expression, std::optional<uint32_t> frameId)
	{
		if (Result<void> stopped = RequireStop(); stopped.IsError())
			return Error(stopped.GetError());
		if (expression.empty())
			return Error("expression is empty");
		size_t threadIndex = 0;
		int level = 0;
		if (frameId)
		{
			Result<std::pair<size_t, int>> resolved = ResolveFrame(*frameId);
			if (resolved.IsError())
				return Error(resolved.GetError());
			threadIndex = resolved->first;
			level = resolved->second;
		}
		else
		{
			// The innermost Lua frame of the stopped thread.
			for (size_t i = 0; i < m_Stop->Threads.size(); i++)
			{
				if (m_Stop->Threads[i].Thread == m_Stop->Thread)
					threadIndex = i;
			}
			lua_State* T = m_Stop->Thread;
			level = m_Stop->BaseLevel;
			lua_Debug frame{};
			for (int candidate = m_Stop->BaseLevel; lua_getstack(T, candidate, &frame); candidate++)
			{
				if (lua_getinfo(T, "S", &frame) && !IsNative(frame))
				{
					level = candidate;
					break;
				}
			}
		}
		lua_State* thread = m_Stop->Threads[threadIndex].Thread;
		LuaEvaluation evaluation;
		Result<void> evaluated = RunIsolated(*m_Stop->Context, m_Stop->Thread, [&](lua_State* E) -> int {
			const int results = EvaluateOnThread(E, thread, level, expression);
			evaluation.ResultCount = static_cast<uint32_t>(results);
			for (int i = 0; i < results; i++)
			{
				LuaVariable value = DescribeValue(E, -results + i, {}, i == 0 && results == 1 ? std::string(expression) : std::string());
				if (i == 0)
				{
					evaluation.Type = value.Type;
					evaluation.VariablesReference = value.VariablesReference;
				}
				else
					evaluation.Value += ", ";
				evaluation.Value += value.Value;
			}
			return 0;
		});
		if (evaluated.IsError())
			return Error(evaluated.GetError());
		return evaluation;
	}

	Result<LuaVariable> LuaDebugger::SetVariable(uint32_t reference, std::string_view name, std::string_view value)
	{
		if (Result<void> stopped = RequireStop(); stopped.IsError())
			return Error(stopped.GetError());
		if (reference == 0 || reference > m_Stop->References.size())
			return Error("unknown variables reference {} (references are valid until the game continues)", reference);
		if (name.empty())
			return Error("name is empty");
		if (value.empty())
			return Error("value is empty");
		const Reference target = m_Stop->References[reference - 1];
		// The value is a Lua expression read in the variable's frame (or, for fields, the innermost one).
		size_t threadIndex = target.Thread;
		int level = target.Level;
		if (target.Kind == ReferenceKind::Value)
		{
			for (size_t i = 0; i < m_Stop->Threads.size(); i++)
			{
				if (m_Stop->Threads[i].Thread == m_Stop->Thread)
					threadIndex = i;
			}
			level = m_Stop->BaseLevel;
			lua_Debug frame{};
			for (int candidate = m_Stop->BaseLevel; lua_getstack(m_Stop->Thread, candidate, &frame); candidate++)
			{
				if (lua_getinfo(m_Stop->Thread, "S", &frame) && !IsNative(frame))
				{
					level = candidate;
					break;
				}
			}
		}
		lua_State* T = m_Stop->Threads[threadIndex].Thread;
		LuaVariable result;
		Result<void> assigned = RunIsolated(*m_Stop->Context, m_Stop->Thread, [&](lua_State* E) -> int {
			const int results = EvaluateOnThread(E, T, level, value);
			if (results == 0)
				lua_pushnil(E);
			else if (results > 1)
				lua_pop(E, results - 1);
			const int newValue = lua_gettop(E);
			lua_Debug frame{};
			if (target.Kind != ReferenceKind::Value && (!lua_getstack(T, target.Level, &frame) || !lua_checkstack(T, 4)))
				ScriptRaise(E, "the frame no longer exists");
			const std::string key(name);
			switch (target.Kind)
			{
				case ReferenceKind::Locals:
				{
					const int local = key.front() != '(' ? FindLocal(T, frame, key) : 0;
					if (local == 0)
						ScriptRaise(E, "no local '{}' in this frame", key);
					lua_pushvalue(E, newValue);
					lua_xmove(E, T, 1);
					lua_setlocal(T, &frame, local);
					break;
				}
				case ReferenceKind::Varargs:
				{
					// "[n]": the name the variables list gives varargs.
					int index = 0;
					const bool bracketed = key.size() >= 3 && key.front() == '[' && key.back() == ']';
					const std::string_view digits = bracketed ? std::string_view(key).substr(1, key.size() - 2) : std::string_view();
					const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), index);
					if (!bracketed || error != std::errc() || end != digits.data() + digits.size() || index < 1)
						ScriptRaise(E, "'{}' is not a vararg (use [1], [2], ...)", key);
					lua_pushvalue(E, newValue);
					lua_xmove(E, T, 1);
					if (!lua_setlocal(T, &frame, -index))
					{
						lua_pop(T, 1);
						ScriptRaise(E, "no vararg {} in this frame", index);
					}
					break;
				}
				case ReferenceKind::Upvalues:
				{
					lua_getinfo(T, "f", &frame);
					const int upvalue = FindUpvalue(T, -1, key);
					if (upvalue == 0)
					{
						lua_pop(T, 1);
						ScriptRaise(E, "no upvalue '{}' in this frame", key);
					}
					lua_pushvalue(E, newValue);
					lua_xmove(E, T, 1);
					lua_setupvalue(T, -2, upvalue);
					lua_pop(T, 1);
					break;
				}
				case ReferenceKind::Globals:
					if (!PushFrameGlobals(E, T, frame))
						ScriptRaise(E, "this frame has no global table");
					lua_pushlstring(E, key.data(), key.size());
					lua_pushvalue(E, newValue);
					lua_rawset(E, -3);
					lua_pop(E, 1);
					break;
				case ReferenceKind::Value:
				{
					lua_rawgeti(E, LUA_REGISTRYINDEX, m_Stop->AnchorRef);
					lua_rawgeti(E, -1, target.Slot);
					const int container = lua_gettop(E);
					if (lua_type(E, container) == LUA_TTABLE)
					{
						if (!PushKeyFromName(E, key))
							ScriptRaise(E, "'{}' cannot be assigned (only string, number and boolean keys)", key);
						lua_pushvalue(E, newValue);
						lua_rawset(E, container);
					}
					else if (lua_type(E, container) == LUA_TUSERDATA)
					{
						// Through the binding (component fields, Entity.name, Vec3.x): its errors are the error.
						lua_pushcfunction(E, &AssignFunction);
						lua_pushvalue(E, container);
						lua_pushlstring(E, key.data(), key.size());
						lua_pushvalue(E, newValue);
						lua_call(E, 3, 0);
					}
					else
						ScriptRaise(E, "this value has no assignable fields");
					lua_pop(E, 2);
					break;
				}
			}
			result = DescribeValue(E, newValue, key, target.Kind == ReferenceKind::Value ? ChildEvaluateName(target.EvaluateName, key) : key);
			return 0;
		});
		if (assigned.IsError())
			return Error(assigned.GetError());
		return result;
	}

}
