#include "EditorDebugger.h"

#include "Editor/EditorContext.h"

#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/Log.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre {

	namespace {

		// Frames listed with a stop: enough to see the way in, small enough to read.
		constexpr uint32_t StopFrames = 12;

		Json FrameJson(const LuaStackFrame& frame)
		{
			Json json = Json{ { "id", frame.Id }, { "name", frame.Name }, { "native", frame.Native } };
			if (!frame.Native)
			{
				json["script"] = frame.Path;
				json["line"] = frame.Line;
			}
			if (!frame.Entity.empty())
			{
				json["entity"] = frame.Entity;
				json["entityId"] = frame.EntityId;
				json["behaviour"] = frame.Script;
			}
			return json;
		}

		// Every editor's debugger (main thread): each one is the host while it is the newest, and the one
		// before it takes over when it goes, whatever order editors close in.
		std::vector<EditorDebugger*> s_Debuggers;

	}

	EditorDebugger::EditorDebugger(EditorContext& editor)
		: m_Editor(editor)
	{
		LuaDebugger& debugger = LuaDebugger::Get();
		m_PreviousHost = debugger.GetHost();
		s_Debuggers.push_back(this);
		debugger.SetHost(this);
		debugger.AddListener(this);
		debugger.BeginSession();
		m_Adapter.SetHost(this);
	}

	EditorDebugger::~EditorDebugger()
	{
		CompleteWaiters(CommandError::Make(ErrorCode::Cancelled, "The editor closed while the command waited for the game to stop"));
		m_Adapter.Stop();
		LuaDebugger& debugger = LuaDebugger::Get();
		debugger.EndSession();
		debugger.RemoveListener(this);
		// Unlinked from the chain of hosts: a newer debugger that would hand back to this one hands back to
		// this one's predecessor instead.
		std::erase(s_Debuggers, this);
		for (EditorDebugger* other : s_Debuggers)
		{
			if (other->m_PreviousHost == this)
				other->m_PreviousHost = m_PreviousHost;
		}
		if (debugger.GetHost() == this)
			debugger.SetHost(m_PreviousHost);
		if (m_ImportsHeld)
		{
			if (EditorAssetManager* assets = m_Editor.GetAssetManager())
				assets->ReleaseImports();
		}
	}

	// --- Waiters -----------------------------------------------------------------------------------

	void EditorDebugger::AddWaiter(Ref<CommandAnswer> answer)
	{
		if (answer)
			m_Waiters.push_back(std::move(answer));
	}

	void EditorDebugger::CompleteWaiters(const CommandResult& result)
	{
		// Moved out first: completing may send the answer, and its callback may add a new waiter.
		std::vector<Ref<CommandAnswer>> waiters = std::move(m_Waiters);
		m_Waiters.clear();
		for (const Ref<CommandAnswer>& waiter : waiters)
			waiter->Complete(result);
	}

	void EditorDebugger::OnDebugRunFinished(const DebugRunResult& result)
	{
		if (result.Stopped)
			return; // answered at the stop
		std::string reason = result.PlayEnded ? "playEnded" : (result.Seconds ? "seconds" : "frames");
		CompleteWaiters(Json{ { "stopped", false }, { "reason", std::move(reason) }, { "frames", result.Frames }, { "playing", m_Editor.IsPlaying() } });
	}

	void EditorDebugger::OnPlayStopped()
	{
		LuaDebugger::Get().DropPauseAndStep();
		CompleteWaiters(Json{ { "stopped", false }, { "reason", "playEnded" }, { "frames", 0 }, { "playing", false } });
	}

	void EditorDebugger::OnDebugStopped(const LuaStopInfo& stop)
	{
		m_Editor.CancelDebugRun();
		m_LastStopResult = MakeStopResult(stop, m_Editor.GetPlayFrame());
		CompleteWaiters(m_LastStopResult);
	}

	// --- Descriptions ------------------------------------------------------------------------------

	Json EditorDebugger::DescribeStop(const LuaStopInfo& stop)
	{
		Json json = Json{
			{ "stopId", stop.StopId },
			{ "reason", std::string(LuaStopReasonName(stop.Reason)) },
			{ "description", stop.Description },
			{ "thread", stop.ThreadId },
			{ "scene", stop.Target },
		};
		if (!stop.Path.empty())
		{
			json["script"] = stop.Path;
			json["line"] = stop.Line;
		}
		if (!stop.Entity.empty())
		{
			json["entity"] = stop.Entity;
			json["entityId"] = stop.EntityId;
			json["behaviour"] = stop.Script;
		}
		if (!stop.ExceptionText.empty())
			json["error"] = stop.ExceptionText;
		if (!stop.Breakpoints.empty())
			json["breakpoints"] = stop.Breakpoints;
		Json frames = Json::array();
		if (Result<LuaStackTrace> trace = LuaDebugger::Get().GetStackTrace(stop.ThreadId, 0, StopFrames); trace)
		{
			for (const LuaStackFrame& frame : trace->Frames)
				frames.push_back(FrameJson(frame));
			json["totalFrames"] = trace->TotalFrames;
		}
		json["stack"] = std::move(frames);
		return json;
	}

	Json EditorDebugger::MakeStopResult(const LuaStopInfo& stop, uint64_t frame)
	{
		return Json{ { "stopped", true }, { "reason", std::string(LuaStopReasonName(stop.Reason)) }, { "frame", frame }, { "playing", true }, { "stop", DescribeStop(stop) } };
	}

	Json EditorDebugger::DescribeState()
	{
		LuaDebugger& debugger = LuaDebugger::Get();
		std::string state = "idle";
		if (debugger.IsStopped())
			state = "stopped";
		else if (m_Editor.IsPlaying() && m_Editor.GetPlayState() == PlayState::Playing)
			state = "running";
		Json json = Json{
			{ "state", state },
			{ "playing", m_Editor.IsPlaying() },
			{ "pausePending", debugger.IsPauseRequested() },
			{ "stepping", debugger.IsStepping() },
			{ "aborting", debugger.IsAborting() },
			{ "breakpoints", debugger.GetBreakpoints().size() },
			{ "exceptionFilters", Json{ { "uncaught", debugger.GetExceptionFilters().Uncaught }, { "all", debugger.GetExceptionFilters().All } } },
			{ "waiting", m_Waiters.size() },
			{ "adapter", Json{ { "running", m_Adapter.IsRunning() }, { "port", m_Adapter.GetPort() }, { "client", m_Adapter.HasClient() } } },
		};
		if (const LuaStopInfo* stop = debugger.GetStop())
			json["stop"] = DescribeStop(*stop);
		else
			json["stop"] = nullptr;
		return json;
	}

	// --- Debug adapter -----------------------------------------------------------------------------

	Result<uint16_t> EditorDebugger::StartAdapter(uint16_t port)
	{
		if (m_Adapter.IsRunning())
		{
			if (port == 0 || port == m_Adapter.GetPort())
				return m_Adapter.GetPort();
			m_Adapter.Stop();
		}
		DebugAdapterServerSpecification specification;
		specification.Port = port;
		specification.Adapter.ProjectDirectory = GetAdapterProjectDirectory();
		if (Result<void> started = m_Adapter.Start(specification); started.IsError())
			return Error(started.GetError());
		return m_Adapter.GetPort();
	}

	std::filesystem::path EditorDebugger::GetAdapterProjectDirectory() const
	{
		return m_Editor.HasProject() ? m_Editor.GetProjectDirectory() : std::filesystem::path();
	}

	void EditorDebugger::StopAdapter()
	{
		m_Adapter.Stop();
	}

	void EditorDebugger::PumpAdapter()
	{
		if (m_Adapter.IsRunning())
		{
			// The adapter may start before a project is open (the Preferences option), and projects change.
			if (std::filesystem::path project = GetAdapterProjectDirectory(); project != m_Adapter.GetProjectDirectory())
				m_Adapter.SetProjectDirectory(project);
			m_Adapter.Pump();
		}
		// A client that ends its debuggee ends play mode (the editor itself keeps running). Here, after its
		// messages were handled: ending play runs scripts (OnDisable, OnDestroy) that may stop in the
		// debugger, whose stop loop must not run inside the adapter's handling of a message.
		if (m_TerminateRequested)
		{
			m_TerminateRequested = false;
			if (m_Editor.IsPlaying())
			{
				if (std::optional<CommandError> stopped = m_Editor.StopPlay())
					MP_WARN("The debugger client could not stop play mode: {}", stopped->Message);
			}
		}
	}

	void EditorDebugger::TerminateDebuggee()
	{
		m_TerminateRequested = true;
	}

	// --- Stop loop ---------------------------------------------------------------------------------

	std::optional<std::string> EditorDebugger::GetStopBlocker()
	{
		if (!m_StopLoop.Pump)
			return std::string("the editor runs no stop loop here (a batch run without remote control)");
		if (m_StopLoop.Blocker)
			return m_StopLoop.Blocker();
		return std::nullopt;
	}

	void EditorDebugger::PumpWhileStopped()
	{
		if (m_StopLoop.Pump)
			m_StopLoop.Pump();
		else
			static_cast<void>(LuaDebugger::Get().Continue());
	}

	void EditorDebugger::OnStopped([[maybe_unused]] const LuaStopInfo& stop)
	{
		// Assets are swapped between frames only: finished imports wait until the game continues.
		if (EditorAssetManager* assets = m_Editor.GetAssetManager(); assets && !m_ImportsHeld)
		{
			assets->HoldImports();
			m_ImportsHeld = true;
		}
		m_Editor.BumpStateVersion();
	}

	void EditorDebugger::OnResumed()
	{
		if (m_ImportsHeld)
		{
			if (EditorAssetManager* assets = m_Editor.GetAssetManager())
				assets->ReleaseImports();
			m_ImportsHeld = false;
		}
		m_Editor.BumpStateVersion();
		if (m_StopLoop.Resumed)
			m_StopLoop.Resumed();
	}

}
