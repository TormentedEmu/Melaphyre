#include "mppch.h"
#include "LuaCoroutineScheduler.h"

#include "Melaphyre/Scripting/Debug/LuaDebugger.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaErrorHandler.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

namespace Melaphyre {

	namespace {

		// Light userdata tags: scripts cannot forge them with coroutine.yield.
		char s_SecondsTag;
		char s_FramesTag;
		char s_UntilTag;

		void RequireYieldable(lua_State* L, std::string_view function)
		{
			if (!lua_isyieldable(L))
				ScriptRaise(L, "Coroutine.{} can only be used inside a coroutine started with self:StartCoroutine", function);
		}

	}

	LuaCoroutineScheduler::LuaCoroutineScheduler(ScriptSystem& system, LuaContext& context)
		: m_System(system), m_Context(context)
	{
	}

	LuaCoroutineScheduler::~LuaCoroutineScheduler()
	{
		StopEverything();
	}

	int LuaCoroutineScheduler::WaitForSeconds(lua_State* L)
	{
		if (lua_type(L, 1) != LUA_TNUMBER)
			ScriptRaise(L, "Coroutine.WaitForSeconds expects a number of seconds (got {})", LuaTypeName(L, 1));
		const double seconds = lua_tonumber(L, 1);
		if (!std::isfinite(seconds))
			ScriptRaise(L, "Coroutine.WaitForSeconds: {} is not a finite number of seconds", seconds);
		RequireYieldable(L, "WaitForSeconds");
		lua_pushlightuserdata(L, &s_SecondsTag);
		lua_pushnumber(L, std::max(seconds, 0.0));
		// With Lua compiled as C++ this throws through this frame: nothing here needs destruction.
		return lua_yield(L, 2);
	}

	int LuaCoroutineScheduler::WaitForFrames(lua_State* L)
	{
		if (!lua_isinteger(L, 1) || lua_tointeger(L, 1) < 0)
			ScriptRaise(L, "Coroutine.WaitForFrames expects a frame count >= 0 (got {})", LuaTypeName(L, 1));
		const lua_Integer frames = lua_tointeger(L, 1);
		RequireYieldable(L, "WaitForFrames");
		lua_pushlightuserdata(L, &s_FramesTag);
		lua_pushinteger(L, frames);
		return lua_yield(L, 2);
	}

	int LuaCoroutineScheduler::WaitUntil(lua_State* L)
	{
		if (lua_type(L, 1) != LUA_TFUNCTION)
			ScriptRaise(L, "Coroutine.WaitUntil expects a function (got {})", LuaTypeName(L, 1));
		RequireYieldable(L, "WaitUntil");
		lua_pushlightuserdata(L, &s_UntilTag);
		lua_pushvalue(L, 1);
		return lua_yield(L, 2);
	}

	uint32_t LuaCoroutineScheduler::Start(lua_State* L, uint32_t owner, int argumentCount)
	{
		lua_State* thread = lua_newthread(L);
		// lua_xmove does not grow the target stack; a new thread has room for few values.
		if (!lua_checkstack(thread, argumentCount + 1))
		{
			lua_pop(L, 1);
			ScriptRaise(L, "self:StartCoroutine: too many arguments ({})", argumentCount);
		}
		const int threadRef = luaL_ref(L, LUA_REGISTRYINDEX);
		lua_xmove(L, thread, argumentCount + 1);

		Coroutine coroutine;
		coroutine.Id = m_NextId++;
		coroutine.Owner = owner;
		coroutine.ThreadRef = threadRef;
		coroutine.Thread = thread;
		coroutine.YieldFrame = m_System.GetTime().FrameCount;
		m_Coroutines.push_back(coroutine);

		// Runs until the first yield right away, inside the caller's call (shared budget).
		Resume(m_Coroutines.size() - 1, L, argumentCount);
		return coroutine.Id;
	}

	void LuaCoroutineScheduler::Resume(size_t index, lua_State* from, int argumentCount)
	{
		// Copies: nested StartCoroutine calls may grow the vector during the resume.
		lua_State* thread = m_Coroutines[index].Thread;
		m_Coroutines[index].Running = true;
		int resultCount = 0;
		int status = LUA_OK;
		{
			const ScriptSystem::ScopedCall call(m_System, m_Coroutines[index].Owner, ScriptSystem::CoroutineCall{});
			LuaBudgetScope budget(m_Context.GetBudget());
			status = lua_resume(thread, from, argumentCount, &resultCount);
		}

		Coroutine& coroutine = m_Coroutines[index];
		coroutine.Running = false;
		if (status == LUA_YIELD)
			ReadWait(coroutine, resultCount);
		else
		{
			const bool failed = status != LUA_OK;
			ScriptError error;
			if (failed)
			{
				LuaErrorHandler::CollectFromThread(thread, status, error);
				// Nothing caught the error: the debugger may stop on the dead coroutine, whose stack still
				// shows where it was raised.
				if (LuaDebugger* debugger = m_Context.GetDebugger(); debugger && !error.Aborted)
					debugger->OnCoroutineError(m_Context, thread);
			}
			// Looked up again: code evaluated while the debugger was stopped may have started coroutines.
			Coroutine& finished = m_Coroutines[index];
			finished.Stopped = true;
			const uint32_t owner = finished.Owner;
			Release(index);
			if (failed)
				m_System.Fault(owner, "coroutine", std::move(error));
		}
		if (m_Coroutines[index].Stopped)
			Release(index);
	}

	void LuaCoroutineScheduler::ReadWait(Coroutine& coroutine, int resultCount)
	{
		lua_State* thread = coroutine.Thread;
		const ScriptTime& time = m_System.GetTime();
		coroutine.YieldFrame = time.FrameCount;
		coroutine.Wait = WaitKind::NextFrame;
		if (resultCount >= 2 && lua_islightuserdata(thread, -resultCount))
		{
			const void* tag = lua_touserdata(thread, -resultCount);
			const int value = -resultCount + 1;
			if (tag == &s_SecondsTag)
			{
				coroutine.Wait = WaitKind::Seconds;
				coroutine.ResumeTime = time.Time + lua_tonumber(thread, value);
			}
			else if (tag == &s_FramesTag)
			{
				coroutine.Wait = WaitKind::Frames;
				coroutine.ResumeFrame = time.FrameCount + static_cast<uint64_t>(std::max<lua_Integer>(lua_tointeger(thread, value), 0));
			}
			else if (tag == &s_UntilTag)
			{
				// The predicate stays on the suspended thread's stack (no allocation outside a
				// protected call); it is dropped before the thread resumes.
				coroutine.Wait = WaitKind::Until;
				lua_settop(thread, lua_gettop(thread) - (resultCount - 2));
				lua_remove(thread, -2);
				return;
			}
		}
		lua_pop(thread, resultCount);
	}

	bool LuaCoroutineScheduler::IsReady(size_t index, const ScriptTime& time)
	{
		const Coroutine& coroutine = m_Coroutines[index];
		if (coroutine.Stopped || coroutine.Running || time.FrameCount <= coroutine.YieldFrame)
			return false;
		switch (coroutine.Wait)
		{
			case WaitKind::NextFrame: return true;
			case WaitKind::Seconds: return time.Time >= coroutine.ResumeTime;
			case WaitKind::Frames: return time.FrameCount >= coroutine.ResumeFrame;
			case WaitKind::Until: break;
		}

		lua_State* L = m_Context.GetState();
		lua_State* thread = coroutine.Thread;
		if (!lua_checkstack(thread, 1) || !lua_checkstack(L, 2))
			return false;
		lua_pushvalue(thread, -1);
		lua_xmove(thread, L, 1);
		const uint32_t owner = coroutine.Owner;
		ScriptError error;
		if (!m_Context.ProtectedCall(0, 1, error))
		{
			m_System.Fault(owner, "WaitUntil predicate", std::move(error));
			return false;
		}
		const bool ready = lua_toboolean(L, -1) != 0;
		lua_pop(L, 1);
		return ready && !m_Coroutines[index].Stopped;
	}

	void LuaCoroutineScheduler::ResumeAll(const ScriptTime& time)
	{
		MP_PROFILE_FUNCTION();

		// Play is ending while the game was stopped in the debugger: nothing resumes.
		if (m_Context.IsAborting())
			return;
		m_PassDepth++;
		const size_t count = m_Coroutines.size();
		for (size_t i = 0; i < count; i++)
		{
			if (!IsReady(i, time))
				continue;
			if (m_Coroutines[i].Wait == WaitKind::Until)
				lua_pop(m_Coroutines[i].Thread, 1);
			Resume(i, m_Context.GetState(), 0);
		}
		m_PassDepth--;
		RemoveStopped();
	}

	void LuaCoroutineScheduler::Stop(uint32_t id, uint32_t owner)
	{
		for (size_t i = 0; i < m_Coroutines.size(); i++)
		{
			Coroutine& coroutine = m_Coroutines[i];
			if (coroutine.Id != id || (owner != 0 && coroutine.Owner != owner))
				continue;
			if (!coroutine.Stopped)
			{
				coroutine.Stopped = true;
				Release(i);
			}
			return;
		}
	}

	void LuaCoroutineScheduler::StopAll(uint32_t owner)
	{
		// By index: closing a coroutine may run script code that starts new ones.
		for (size_t i = 0; i < m_Coroutines.size(); i++)
		{
			if (m_Coroutines[i].Owner == owner && !m_Coroutines[i].Stopped)
			{
				m_Coroutines[i].Stopped = true;
				Release(i);
			}
		}
	}

	void LuaCoroutineScheduler::StopEverything()
	{
		for (size_t i = 0; i < m_Coroutines.size(); i++)
		{
			m_Coroutines[i].Stopped = true;
			Release(i);
		}
		// Threads that could not be closed (still running) are freed with the state.
		m_Coroutines.clear();
	}

	std::vector<LuaCoroutineScheduler::CoroutineInfo> LuaCoroutineScheduler::GetCoroutines() const
	{
		std::vector<CoroutineInfo> coroutines;
		for (const Coroutine& coroutine : m_Coroutines)
		{
			if (coroutine.Thread)
				coroutines.push_back(CoroutineInfo{ coroutine.Id, coroutine.Owner, coroutine.Thread });
		}
		return coroutines;
	}

	size_t LuaCoroutineScheduler::GetActiveCount() const
	{
		return static_cast<size_t>(std::count_if(m_Coroutines.begin(), m_Coroutines.end(), [](const Coroutine& coroutine) { return !coroutine.Stopped; }));
	}

	size_t LuaCoroutineScheduler::GetActiveCount(uint32_t owner) const
	{
		return static_cast<size_t>(std::count_if(m_Coroutines.begin(), m_Coroutines.end(), [owner](const Coroutine& coroutine) { return !coroutine.Stopped && coroutine.Owner == owner; }));
	}

	bool LuaCoroutineScheduler::IsClosable(lua_State* thread)
	{
		// Suspended, failed, finished or never started; not running or resuming another coroutine
		// (a script can resume a scheduler thread itself through coroutine.running()).
		const int status = lua_status(thread);
		if (status != LUA_OK)
			return true;
		lua_Debug debug;
		return lua_getstack(thread, 0, &debug) == 0;
	}

	void LuaCoroutineScheduler::Release(size_t index)
	{
		Coroutine& coroutine = m_Coroutines[index];
		// A running coroutine (stopping itself, or the caller of a nested one) is released when its
		// resume returns or by a later pass.
		if (coroutine.Running || !coroutine.Thread || !IsClosable(coroutine.Thread))
			return;
		// Cleared before closing: to-be-closed variables run script code, which may start or stop
		// coroutines (the vector may grow, this entry may be stopped again).
		lua_State* thread = coroutine.Thread;
		const int threadRef = coroutine.ThreadRef;
		coroutine.Thread = nullptr;
		coroutine.ThreadRef = LUA_NOREF;

		lua_State* L = m_Context.GetState();
		// A coroutine that died with an error reports that error again here; it was reported already.
		const bool failedBefore = lua_status(thread) != LUA_OK && lua_status(thread) != LUA_YIELD;
		int status = LUA_OK;
		{
			LuaBudgetScope budget(m_Context.GetBudget());
			status = lua_closethread(thread, L);
		}
		if (status != LUA_OK && !failedBefore && !LuaContext::IsAbortError(thread, -1))
			MP_CORE_WARN("Scene '{}': closing a stopped coroutine failed: {}", m_Context.GetSpecification().Name, LuaErrorHandler::MessageOf(thread, -1));
		luaL_unref(L, LUA_REGISTRYINDEX, threadRef);
	}

	void LuaCoroutineScheduler::RemoveStopped()
	{
		if (m_PassDepth > 0)
			return;
		for (const Coroutine& coroutine : m_Coroutines)
		{
			if (coroutine.Running)
				return;
		}
		// Stopped while a script resumed them by hand: close them now.
		for (size_t i = 0; i < m_Coroutines.size(); i++)
		{
			if (m_Coroutines[i].Stopped && m_Coroutines[i].Thread)
				Release(i);
		}
		std::erase_if(m_Coroutines, [](const Coroutine& coroutine) { return coroutine.Stopped && !coroutine.Thread; });
	}

}
