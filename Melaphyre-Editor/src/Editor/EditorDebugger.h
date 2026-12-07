#pragma once

#include "Commands/CommandSpec.h"

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Scripting/Debug/DebugAdapterServer.h"
#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace Melaphyre {

	class EditorContext;

	// How a run of frames the debug.* commands asked for ended (EditorContext::RunDebugFrames).
	struct DebugRunResult
	{
		uint64_t Frames = 0;
		bool Stopped = false;   // the game stopped in the debugger during the run
		bool PlayEnded = false; // play mode ended (Application.Quit, play.stop)
		bool Seconds = false;   // the run ended because its game time was used up
	};

	// The editor's side of the Lua debugger (Docs/Design/LuaDebugger.md §7): a debugger session that lasts
	// as long as the editor (breakpoints set in the Debugger panel or with debug.setBreakpoints apply
	// whenever a scene plays), the host of the stop loop, the answers of commands that wait for the game
	// to stop, and the debug adapter server for VS Code and other clients. Main thread only.
	class EditorDebugger final : public ILuaDebugHost, public ILuaDebugListener, public IDebugAdapterHost
	{
	public:
		// What the windowed or headless editor runs while the game is stopped; tests install their own.
		struct StopLoop
		{
			// One round of the loop (keep the UI and the servers going, never advance the game).
			std::function<void()> Pump;
			// Why the game cannot stop now; nullopt when it can.
			std::function<std::optional<std::string>()> Blocker;
			// The game continues (the windowed editor begins the frame it interrupted again).
			std::function<void()> Resumed;
		};

		explicit EditorDebugger(EditorContext& editor);
		~EditorDebugger() override;

		EditorDebugger(const EditorDebugger&) = delete;
		EditorDebugger& operator=(const EditorDebugger&) = delete;

		// Without a stop loop the game never stops (breakpoints are logged as skipped).
		void SetStopLoop(StopLoop loop) { m_StopLoop = std::move(loop); }
		const StopLoop& GetStopLoop() const { return m_StopLoop; }

		// --- Commands that wait for a stop -------------------------------------------------------
		// Answered at the next stop (with the stop), when the run of frames ends without one, or when
		// play mode ends.
		void AddWaiter(Ref<CommandAnswer> answer);
		size_t GetWaiterCount() const { return m_Waiters.size(); }
		// A run of frames the waiters were waiting on ended without a stop.
		void OnDebugRunFinished(const DebugRunResult& result);
		void OnPlayStopped();

		// The state of the debugger as the debug.* commands report it.
		Json DescribeState();
		// A stop as the commands report it: where, why, the innermost frames.
		static Json DescribeStop(const LuaStopInfo& stop);
		// What a wait answers when the game stopped.
		static Json MakeStopResult(const LuaStopInfo& stop, uint64_t frame);
		// The result of the latest stop (described while it lasted): waits that ran their frames
		// themselves answer it once the game continued.
		const Json& GetLastStopResult() const { return m_LastStopResult; }

		// --- Debug adapter server ----------------------------------------------------------------
		// Listens on 127.0.0.1:port for a DAP client (VS Code); port 0 picks a free one.
		Result<uint16_t> StartAdapter(uint16_t port);
		void StopAdapter();
		bool IsAdapterRunning() const { return m_Adapter.IsRunning(); }
		uint16_t GetAdapterPort() const { return m_Adapter.GetPort(); }
		bool HasAdapterClient() const { return m_Adapter.HasClient(); }
		// When the adapter last took a connection or a message (the headless idle timeout counts it).
		std::chrono::steady_clock::time_point GetAdapterLastActivity() const { return m_Adapter.GetLastActivity(); }
		// Handles what the client sent (every frame, and in the stop loop).
		void PumpAdapter();
		void WaitForAdapter(std::chrono::milliseconds timeout) { m_Adapter.WaitForWork(timeout); }

		// --- ILuaDebugHost -------------------------------------------------------------------------
		std::optional<std::string> GetStopBlocker() override;
		void PumpWhileStopped() override;
		void OnStopped(const LuaStopInfo& stop) override;
		void OnResumed() override;

		// --- ILuaDebugListener ---------------------------------------------------------------------
		void OnDebugStopped(const LuaStopInfo& stop) override;

		// --- IDebugAdapterHost ---------------------------------------------------------------------
		void TerminateDebuggee() override;
	private:
		void CompleteWaiters(const CommandResult& result);
		std::filesystem::path GetAdapterProjectDirectory() const;
	private:
		EditorContext& m_Editor;
		ILuaDebugHost* m_PreviousHost = nullptr;
		StopLoop m_StopLoop;
		std::vector<Ref<CommandAnswer>> m_Waiters;
		Json m_LastStopResult;
		DebugAdapterServer m_Adapter;
		bool m_TerminateRequested = false; // by the adapter's client, acted on after the adapter's pump
		bool m_ImportsHeld = false;
	};

}
