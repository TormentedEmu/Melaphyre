#pragma once

#include <cstdint>
#include <vector>

struct lua_State;

namespace Melaphyre {

	class LuaContext;
	class ScriptSystem;
	struct ScriptTime;

	// Coroutines started with self:StartCoroutine (Docs/Design/Scripting.md §15). Each runs on its
	// own Lua thread, owned by a behaviour instance. Start() runs it immediately until its first
	// yield (Unity semantics); afterwards ResumeAll() resumes the ready ones once per frame after
	// OnUpdate, in start order. Waits are tagged yields:
	//
	//   Coroutine.WaitForSeconds(s)  scaled time (stops while Time.timeScale is 0)
	//   Coroutine.WaitForFrames(n)   frames
	//   Coroutine.WaitUntil(f)       f() is called each frame until it returns a truthy value
	//   coroutine.yield()            the next frame
	//
	// A coroutine never resumes in the frame it yielded in. Errors fault the owning instance.
	class LuaCoroutineScheduler
	{
	public:
		LuaCoroutineScheduler(ScriptSystem& system, LuaContext& context);
		~LuaCoroutineScheduler();

		LuaCoroutineScheduler(const LuaCoroutineScheduler&) = delete;
		LuaCoroutineScheduler& operator=(const LuaCoroutineScheduler&) = delete;

		// Called from StartCoroutine (inside a Lua call): the function and its `argumentCount`
		// arguments are on the top of L's stack and are moved to the new thread. Returns the id.
		uint32_t Start(lua_State* L, uint32_t owner, int argumentCount);
		// Stops a coroutine of `owner` (0: any owner). Unknown ids are ignored.
		void Stop(uint32_t id, uint32_t owner = 0);
		void StopAll(uint32_t owner);
		void StopEverything();

		// Resumes every coroutine that is ready, in start order. Coroutines started during the pass
		// wait for the next frame.
		void ResumeAll(const ScriptTime& time);

		struct CoroutineInfo
		{
			uint32_t Id = 0;
			uint32_t Owner = 0; // the behaviour instance
			lua_State* Thread = nullptr;
		};

		// The coroutines whose threads exist (not yet closed), in start order: the debugger lists them.
		std::vector<CoroutineInfo> GetCoroutines() const;
		// Number of coroutines that have not finished or been stopped.
		size_t GetActiveCount() const;
		size_t GetActiveCount(uint32_t owner) const;

		// Coroutine.WaitForSeconds/WaitForFrames/WaitUntil: yield a tagged wait.
		static int WaitForSeconds(lua_State* L);
		static int WaitForFrames(lua_State* L);
		static int WaitUntil(lua_State* L);
	private:
		enum class WaitKind : uint8_t
		{
			NextFrame = 0,
			Seconds,
			Frames,
			Until
		};

		struct Coroutine
		{
			uint32_t Id = 0;
			uint32_t Owner = 0;
			int ThreadRef = -2; // LUA_NOREF
			lua_State* Thread = nullptr;
			WaitKind Wait = WaitKind::NextFrame;
			double ResumeTime = 0.0;
			uint64_t ResumeFrame = 0;
			uint64_t YieldFrame = 0;
			bool Running = false;
			bool Stopped = false;
		};

		// Resumes `coroutine` (at `index`) with `argumentCount` values already on its stack.
		void Resume(size_t index, lua_State* from, int argumentCount);
		// Reads the wait the coroutine yielded (`resultCount` values on its stack).
		void ReadWait(Coroutine& coroutine, int resultCount);
		bool IsReady(size_t index, const ScriptTime& time);
		// Closes the thread of a stopped coroutine (when it is not running) and frees its reference.
		void Release(size_t index);
		static bool IsClosable(lua_State* thread);
		void RemoveStopped();
	private:
		ScriptSystem& m_System;
		LuaContext& m_Context;
		std::vector<Coroutine> m_Coroutines; // start order
		uint32_t m_NextId = 1;
		uint32_t m_PassDepth = 0;
	};

}
