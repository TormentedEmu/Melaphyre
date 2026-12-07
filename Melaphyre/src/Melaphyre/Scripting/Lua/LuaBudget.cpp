#include "mppch.h"
#include "LuaBudget.h"

#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"

namespace Melaphyre {

	void LuaBudget::Install(lua_State* L, uint64_t limit)
	{
		m_Limit = limit;
		// The hook is installed even when the limit is 0: a scope may still arm a limit of its own
		// (class definitions). One C call per Interval instructions costs nothing measurable.
		LuaContext::From(L).SetHookCount(L, Interval);
	}

	void LuaBudget::OnCount(lua_State* L)
	{
		LuaContext& context = LuaContext::From(L);
		LuaBudget& budget = context.GetBudget();
		if (budget.m_Depth == 0 || budget.m_ScopeLimit == 0)
		{
			// Unlimited (or Lua running outside an engine call, e.g. finalizers during teardown).
			if (lua_gethookcount(L) != Interval)
				context.SetHookCount(L, Interval);
			return;
		}

		if (!budget.m_Exceeded)
		{
			// The count of the hook that fired (1 on a thread left escalated by an earlier call).
			budget.m_Remaining -= lua_gethookcount(L);
			if (budget.m_Remaining > 0)
			{
				// A thread left escalated by an earlier call (coroutines keep their hook) is healed.
				if (lua_gethookcount(L) != Interval)
					context.SetHookCount(L, Interval);
				return;
			}
			budget.m_Exceeded = true;
		}

		// From now on fire on every instruction: a script that catches this error with pcall is
		// stopped again at the first instruction it runs outside that pcall.
		context.SetHookCount(L, 1);
		ScriptRaise(L, "script exceeded its instruction budget ({} instructions); possible infinite loop", budget.m_ScopeLimit);
	}

	LuaBudgetScope::LuaBudgetScope(LuaBudget& budget, uint64_t limit)
		: m_Budget(budget)
	{
		if (m_Budget.m_Depth == 0)
		{
			m_Budget.m_ScopeLimit = limit != 0 ? limit : m_Budget.m_Limit;
			m_Budget.m_Remaining = static_cast<int64_t>(std::min<uint64_t>(m_Budget.m_ScopeLimit, static_cast<uint64_t>(std::numeric_limits<int64_t>::max())));
			m_Budget.m_Exceeded = false;
		}
		m_Budget.m_Depth++;
	}

	LuaBudgetScope::~LuaBudgetScope()
	{
		m_Budget.m_Depth--;
	}

	LuaBudgetSuspension::LuaBudgetSuspension(LuaBudget& budget)
		: m_Budget(budget), m_Remaining(budget.m_Remaining), m_ScopeLimit(budget.m_ScopeLimit), m_Depth(budget.m_Depth), m_Exceeded(budget.m_Exceeded)
	{
		m_Budget.m_Depth = 0;
		m_Budget.m_Exceeded = false;
	}

	LuaBudgetSuspension::~LuaBudgetSuspension()
	{
		m_Budget.m_Remaining = m_Remaining;
		m_Budget.m_ScopeLimit = m_ScopeLimit;
		m_Budget.m_Depth = m_Depth;
		m_Budget.m_Exceeded = m_Exceeded;
	}

}
