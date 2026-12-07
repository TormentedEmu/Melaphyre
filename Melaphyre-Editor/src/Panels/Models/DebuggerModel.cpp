#include "DebuggerModel.h"

#include <algorithm>
#include <utility>

namespace Melaphyre {

	namespace {

		Json RequestOf(const LuaBreakpoint& breakpoint)
		{
			Json request = Json{ { "line", breakpoint.RequestedLine } };
			if (!breakpoint.Condition.empty())
				request["condition"] = breakpoint.Condition;
			if (!breakpoint.HitCondition.empty())
				request["hitCondition"] = breakpoint.HitCondition;
			if (!breakpoint.LogMessage.empty())
				request["logMessage"] = breakpoint.LogMessage;
			return request;
		}

	}

	bool DebuggerModel::TrackStop(uint64_t stopId)
	{
		if (stopId == m_StopId)
			return false;
		m_StopId = stopId;
		m_SelectedFrame = 0;
		return stopId != 0;
	}

	void DebuggerModel::OpenScript(std::string script, int line)
	{
		m_Script = std::move(script);
		m_FocusLine = std::max(line, 0);
		m_SelectedLine = m_FocusLine;
		m_ScrollRequested = true;
	}

	bool DebuggerModel::ConsumeScrollRequest()
	{
		return std::exchange(m_ScrollRequested, false);
	}

	Json DebuggerModel::ToggleBreakpoint(const std::vector<LuaBreakpoint>& breakpoints, std::string_view script, int line)
	{
		Json requests = Json::array();
		bool removed = false;
		for (const LuaBreakpoint& breakpoint : breakpoints)
		{
			if (breakpoint.Path != script)
				continue;
			// A gutter click on the line a breakpoint shows at (bound or requested) removes it.
			if (!removed && (breakpoint.Line == line || breakpoint.RequestedLine == line))
			{
				removed = true;
				continue;
			}
			requests.push_back(RequestOf(breakpoint));
		}
		if (!removed)
			requests.push_back(Json{ { "line", line } });
		return Json{ { "script", std::string(script) }, { "breakpoints", std::move(requests) } };
	}

	Json DebuggerModel::RemoveBreakpoint(const std::vector<LuaBreakpoint>& breakpoints, uint32_t id)
	{
		const auto target = std::find_if(breakpoints.begin(), breakpoints.end(), [id](const LuaBreakpoint& breakpoint) { return breakpoint.Id == id; });
		if (target == breakpoints.end())
			return nullptr;
		Json requests = Json::array();
		for (const LuaBreakpoint& breakpoint : breakpoints)
		{
			if (breakpoint.Path == target->Path && breakpoint.Id != id)
				requests.push_back(RequestOf(breakpoint));
		}
		return Json{ { "script", target->Path }, { "breakpoints", std::move(requests) } };
	}

	bool DebuggerModel::AddWatch(std::string expression)
	{
		while (!expression.empty() && (expression.back() == ' ' || expression.back() == '\t'))
			expression.pop_back();
		while (!expression.empty() && (expression.front() == ' ' || expression.front() == '\t'))
			expression.erase(expression.begin());
		if (expression.empty() || m_Watches.size() >= MaxWatches)
			return false;
		if (std::any_of(m_Watches.begin(), m_Watches.end(), [&](const Watch& watch) { return watch.Expression == expression; }))
			return false;
		m_Watches.push_back(Watch{ std::move(expression) });
		return true;
	}

	void DebuggerModel::RemoveWatch(size_t index)
	{
		if (index < m_Watches.size())
			m_Watches.erase(m_Watches.begin() + static_cast<std::ptrdiff_t>(index));
	}

}
