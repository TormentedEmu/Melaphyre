#pragma once

#include <cstdint>

struct lua_State;
struct lua_Debug;

namespace Melaphyre {

	// Bounds the number of Lua VM instructions one engine→Lua call may run, so an endless loop in
	// a script becomes a script error instead of a frozen engine (Docs/Design/Scripting.md §6.1).
	//
	// A count hook fires every Interval instructions and charges the budget. Once it is exhausted
	// the hook escalates to fire on every instruction and raises an error each time, so a script
	// that catches the error with pcall is stopped at the first instruction it runs outside that
	// pcall. The budget is armed only by the outermost call (LuaBudgetScope); nested calls
	// (Lua → C++ → Lua) share it. Hooks are per thread; coroutines inherit the creating thread's
	// hook and are healed when an earlier call left them escalated.
	//
	// The hook itself is LuaContext::Hook, the one lua_Hook of the state: it hands count events to
	// OnCount and line, call and return events to the Lua debugger (Lua allows one hook per thread).
	class LuaBudget
	{
	public:
		static constexpr int Interval = 10'000;

		// Installs the context's hook on the state's main thread with the count event. `limit` 0 means
		// unlimited (the hook still counts: a scope may arm a limit of its own).
		void Install(lua_State* L, uint64_t limit);

		uint64_t GetLimit() const { return m_Limit; }
		bool IsExceeded() const { return m_Exceeded; }
		// Depth of nested engine→Lua calls currently running (0: Lua is idle).
		uint32_t GetDepth() const { return m_Depth; }

		// A count event of thread `L` (LuaContext::Hook). Raises the budget error when it is used up.
		static void OnCount(lua_State* L);
	private:
		friend class LuaBudgetScope;
		friend class LuaBudgetSuspension;

		uint64_t m_Limit = 0;
		int64_t m_Remaining = 0;
		uint64_t m_ScopeLimit = 0; // the limit armed by the outermost scope
		uint32_t m_Depth = 0;
		bool m_Exceeded = false;
	};

	// Arms the budget for the outermost engine→Lua call; nested scopes only count depth. `limit`
	// overrides the budget's own limit for this call (for example the smaller budget used while a
	// class definition is evaluated); 0 uses the budget's limit.
	class LuaBudgetScope
	{
	public:
		explicit LuaBudgetScope(LuaBudget& budget, uint64_t limit = 0);
		~LuaBudgetScope();

		LuaBudgetScope(const LuaBudgetScope&) = delete;
		LuaBudgetScope& operator=(const LuaBudgetScope&) = delete;
	private:
		LuaBudget& m_Budget;
	};

	// Sets the running budget aside so that a nested evaluation (the debugger's watch expressions,
	// conditions and REPL, run while a script is stopped) is armed afresh by its own LuaBudgetScope;
	// the interrupted call gets its remaining budget back afterwards.
	class LuaBudgetSuspension
	{
	public:
		explicit LuaBudgetSuspension(LuaBudget& budget);
		~LuaBudgetSuspension();

		LuaBudgetSuspension(const LuaBudgetSuspension&) = delete;
		LuaBudgetSuspension& operator=(const LuaBudgetSuspension&) = delete;
	private:
		LuaBudget& m_Budget;
		int64_t m_Remaining = 0;
		uint64_t m_ScopeLimit = 0;
		uint32_t m_Depth = 0;
		bool m_Exceeded = false;
	};

}
