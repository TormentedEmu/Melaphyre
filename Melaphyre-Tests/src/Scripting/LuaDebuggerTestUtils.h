#pragma once

#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace Melaphyre::Tests {

	// Plays the part of the editor's stop loop in tests (Docs/Design/LuaDebugger.md §10): installs
	// itself as the Lua debugger's host and holds a session. Each stop calls the handler once from the
	// host's loop; the handler inspects and then continues or steps. A handler that does neither fails
	// the test, and the game continues, so a test cannot hang.
	class TestDebugHost final : public ILuaDebugHost
	{
	public:
		using Handler = std::function<void(LuaDebugger& debugger, const LuaStopInfo& stop)>;

		TestDebugHost();
		~TestDebugHost() override;

		TestDebugHost(const TestDebugHost&) = delete;
		TestDebugHost& operator=(const TestDebugHost&) = delete;

		void SetHandler(Handler handler) { m_Handler = std::move(handler); }
		void SetBlocker(std::optional<std::string> blocker) { m_Blocker = std::move(blocker); }
		const std::vector<LuaStopInfo>& GetStops() const { return m_Stops; }
		std::vector<int> GetStopLines() const;
		uint32_t GetStoppedCalls() const { return m_StoppedCalls; }
		uint32_t GetResumedCalls() const { return m_ResumedCalls; }

		std::optional<std::string> GetStopBlocker() override { return m_Blocker; }
		void PumpWhileStopped() override;
		void OnStopped(const LuaStopInfo& stop) override;
		void OnResumed() override;
	private:
		Handler m_Handler;
		std::optional<std::string> m_Blocker;
		uint64_t m_HandledStop = 0;
		std::vector<LuaStopInfo> m_Stops;
		uint32_t m_StoppedCalls = 0;
		uint32_t m_ResumedCalls = 0;
	};

}
