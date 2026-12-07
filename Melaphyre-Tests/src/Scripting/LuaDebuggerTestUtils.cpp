#include "LuaDebuggerTestUtils.h"

#include <doctest/doctest.h>

namespace Melaphyre::Tests {

	TestDebugHost::TestDebugHost()
	{
		LuaDebugger::Get().SetHost(this);
		LuaDebugger::Get().BeginSession();
	}

	TestDebugHost::~TestDebugHost()
	{
		LuaDebugger& debugger = LuaDebugger::Get();
		debugger.EndSession();
		debugger.EndAbort();
		debugger.SetHost(nullptr);
	}

	std::vector<int> TestDebugHost::GetStopLines() const
	{
		std::vector<int> lines;
		for (const LuaStopInfo& stop : m_Stops)
			lines.push_back(stop.Line);
		return lines;
	}

	void TestDebugHost::PumpWhileStopped()
	{
		LuaDebugger& debugger = LuaDebugger::Get();
		const LuaStopInfo* stop = debugger.GetStop();
		REQUIRE(stop);
		if (stop->StopId == m_HandledStop)
		{
			FAIL_CHECK("the stop handler neither continued nor stepped");
			static_cast<void>(debugger.Continue());
			return;
		}
		m_HandledStop = stop->StopId;
		const LuaStopInfo copy = *stop;
		m_Stops.push_back(copy);
		if (m_Handler)
			m_Handler(debugger, copy);
		else
			static_cast<void>(debugger.Continue());
	}

	void TestDebugHost::OnStopped([[maybe_unused]] const LuaStopInfo& stop)
	{
		m_StoppedCalls++;
	}

	void TestDebugHost::OnResumed()
	{
		m_ResumedCalls++;
	}

}
