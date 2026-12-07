#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct lua_State;
struct lua_Debug;

namespace Melaphyre {

	class LuaContext;

	enum class LuaDebugRunState : uint8_t
	{
		Running = 0, // scripts run (or the game is idle between frames)
		Stopped      // the game is stopped at a line; the host keeps the UI and servers responsive
	};

	enum class LuaStopReason : uint8_t
	{
		Breakpoint = 0,
		Step,
		Pause,
		Exception,
		Break // Debug.Break() in a script
	};

	enum class LuaStepKind : uint8_t
	{
		In = 0,
		Over,
		Out
	};

	std::string_view LuaStopReasonName(LuaStopReason reason);   // "breakpoint", "step", ...
	std::string_view LuaStepKindName(LuaStepKind kind);         // "in", "over", "out"

	// A line breakpoint as a client asks for it (the Debug Adapter Protocol's SourceBreakpoint).
	struct LuaBreakpointRequest
	{
		int Line = 0;             // 1-based
		std::string Condition;    // a Lua expression evaluated in the frame: stops only when truthy
		std::string HitCondition; // "N" or "==N" (the Nth hit), ">=N", ">N", "%N" (every Nth hit)
		std::string LogMessage;   // a logpoint: logs the text ({expression} is replaced) and never stops
	};

	struct LuaBreakpoint
	{
		uint32_t Id = 0;
		std::string Path;      // "Assets/Scripts/Player.lua"
		int RequestedLine = 0;
		int Line = 0;          // where it binds: the requested line or the next line with code
		bool Verified = false; // binds to code; otherwise Message says why not
		std::string Message;
		std::string Condition;
		std::string HitCondition;
		std::string LogMessage;
		uint64_t Hits = 0;     // times the line ran with the condition true
	};

	struct LuaExceptionFilters
	{
		bool Uncaught = false; // errors no pcall catches (they would fault a behaviour)
		bool All = false;      // also errors caught by pcall/xpcall
	};

	struct LuaStopInfo
	{
		uint64_t StopId = 0;          // increases with every stop; references are valid for one stop
		LuaStopReason Reason = LuaStopReason::Pause;
		std::string Description;      // "Breakpoint at Assets/Scripts/Player.lua:12"
		std::string ExceptionText;    // the error message (exceptions, failed conditions)
		std::vector<uint32_t> Breakpoints; // the breakpoints that stopped
		uint32_t ThreadId = 1;        // the thread that stopped (1: the main thread)
		std::string Path;             // the innermost Lua frame
		int Line = 0;
		std::string Entity;           // the entity and script that frame belongs to, where known
		std::string EntityId;
		std::string Script;
		std::string Target;           // the scene whose scripts stopped
	};

	struct LuaThreadInfo
	{
		uint32_t Id = 0;
		std::string Name;
	};

	struct LuaStackFrame
	{
		uint32_t Id = 0;       // valid during one stop
		std::string Name;      // "Player:OnUpdate", "main chunk", "[native] error"
		std::string Path;      // empty for native frames
		int Line = 0;
		bool Native = false;
		std::string Entity;    // owner of the frame: the behaviour behind `self`, or the coroutine's
		std::string EntityId;
		std::string Script;
	};

	struct LuaStackTrace
	{
		std::vector<LuaStackFrame> Frames;
		uint32_t TotalFrames = 0;
	};

	struct LuaScope
	{
		std::string Name; // "Locals", "Varargs", "Upvalues", "Globals"
		uint32_t VariablesReference = 0;
		uint32_t NamedVariables = 0;
	};

	enum class LuaVariableFilter : uint8_t
	{
		All = 0,
		Indexed, // integer keys of tables
		Named    // everything else
	};

	struct LuaVariable
	{
		std::string Name;
		std::string Value;             // a readable form ("Vec3(1, 2, 3)", "{1, 2, x = 3, …}")
		std::string Type;              // "number", "table", "Vec3", "Rigidbody"
		uint32_t VariablesReference = 0; // > 0: has children (valid during one stop)
		uint32_t NamedVariables = 0;
		uint32_t IndexedVariables = 0;
		std::string EvaluateName;      // an expression that reads it in the frame, where one exists
	};

	struct LuaEvaluation
	{
		std::string Value;             // the results, separated by ", "
		std::string Type;              // of the first result
		uint32_t VariablesReference = 0;
		uint32_t ResultCount = 0;
	};

	struct LuaSourceText
	{
		std::string Path;
		std::string Text;
		std::vector<int> CodeLines; // lines that hold code (where breakpoints bind)
		std::string Error;          // why the lines are unknown (a syntax error)
		bool Running = false;       // the text a running scene loaded (the file may have changed since)
	};

	// What hosts the game while it is stopped (Docs/Design/LuaDebugger.md §3): the editor keeps its UI
	// and command servers going, the game player its debug adapter and window. Main thread only.
	class ILuaDebugHost
	{
	public:
		virtual ~ILuaDebugHost() = default;

		// Why the game cannot stop now (nobody could continue it, a UI frame is being drawn, ...);
		// nullopt when it can. A stop that cannot happen is skipped and logged.
		virtual std::optional<std::string> GetStopBlocker() = 0;
		// One round of the loop that runs while the game is stopped: keeps the UI, the servers and the
		// window responsive without advancing the game. Called until the debugger continues or aborts;
		// it should wait for work rather than spin.
		virtual void PumpWhileStopped() = 0;
		// The game stopped or continues (after OnStopped, before the listeners hear of it).
		virtual void OnStopped([[maybe_unused]] const LuaStopInfo& stop) {}
		virtual void OnResumed() {}
	};

	// Clients of the debugger (the editor's panel and commands, a debug adapter session).
	class ILuaDebugListener
	{
	public:
		virtual ~ILuaDebugListener() = default;

		virtual void OnDebugStopped([[maybe_unused]] const LuaStopInfo& stop) {}
		virtual void OnDebugContinued() {}
		// Logpoint messages and the debugger's own notes, with the line that produced them.
		virtual void OnDebugOutput([[maybe_unused]] std::string_view text, [[maybe_unused]] std::string_view path, [[maybe_unused]] int line) {}
		// A breakpoint's binding changed (its script loaded, changed or was found).
		virtual void OnBreakpointChanged([[maybe_unused]] const LuaBreakpoint& breakpoint) {}
		// Another client set a script's breakpoints (SetBreakpoints with another origin): these are new, and
		// these are gone. Breakpoints it asked for again unchanged keep their ids and hit counts.
		virtual void OnBreakpointAdded([[maybe_unused]] const LuaBreakpoint& breakpoint) {}
		virtual void OnBreakpointRemoved([[maybe_unused]] const LuaBreakpoint& breakpoint) {}
	};

	// The Lua debugger (Docs/Design/LuaDebugger.md): line breakpoints with conditions, hit counts and
	// logpoints, pause and stepping across calls, returns, tail calls, errors and coroutines, breaks on
	// errors, and inspection of a stopped game (threads, stacks, scopes, variables, evaluation).
	//
	// Process-wide, main thread only. Every Lua state of a playing scene registers with it. While no
	// session is active (BeginSession), or a session has no breakpoints and nothing to step, the states
	// run with the instruction budget's count hook alone: the debugger costs nothing. A stop runs the
	// host's loop inside the Lua hook (the game is frozen mid-frame, the host stays responsive); only
	// commands that cannot run scripts may run meanwhile.
	class LuaDebugger
	{
	public:
		static LuaDebugger& Get();

		LuaDebugger() = default;
		~LuaDebugger();

		LuaDebugger(const LuaDebugger&) = delete;
		LuaDebugger& operator=(const LuaDebugger&) = delete;

		// --- Sessions and clients --------------------------------------------------------------------
		// Sessions are counted (the editor keeps one, each debug adapter client adds one). When the last
		// one ends, breakpoints, filters and requests are cleared and a stopped game continues.
		void BeginSession();
		void EndSession();
		bool IsSessionActive() const { return m_SessionCount > 0; }
		void SetHost(ILuaDebugHost* host) { m_Host = host; }
		ILuaDebugHost* GetHost() const { return m_Host; }
		void AddListener(ILuaDebugListener* listener);
		void RemoveListener(ILuaDebugListener* listener);
		// Whether a Lua state of a playing scene is registered.
		bool HasTargets() const { return !m_Contexts.empty(); }

		// --- Breakpoints ------------------------------------------------------------------------------
		// Replaces the breakpoints of one script (a project path, "Assets/Scripts/Player.lua"). Each binds
		// to its line or the next line with code, or is unverified with a message. The error names the
		// first invalid request field.
		// `origin`, when it is a listener, is not told of the change (it has the answer); every other
		// listener hears of the breakpoints added and removed.
		Result<std::vector<LuaBreakpoint>> SetBreakpoints(std::string_view path, std::span<const LuaBreakpointRequest> requests, const ILuaDebugListener* origin = nullptr);
		std::vector<LuaBreakpoint> GetBreakpoints() const;
		void ClearBreakpoints();
		void SetExceptionFilters(const LuaExceptionFilters& filters) { m_Exceptions = filters; }
		const LuaExceptionFilters& GetExceptionFilters() const { return m_Exceptions; }
		bool BreaksOnCaughtErrors() const { return m_SessionCount > 0 && m_Exceptions.All; }

		// --- Execution control ------------------------------------------------------------------------
		LuaDebugRunState GetRunState() const { return m_RunState; }
		bool IsStopped() const { return m_RunState == LuaDebugRunState::Stopped; }
		// Stops so far (increases with every stop): callers that run frames end early after a stop.
		uint64_t GetStopCount() const { return m_NextStopId - 1; }
		// The current stop, or null while running.
		const LuaStopInfo* GetStop() const;
		// A pause, step or abort waits for the game to run a line (or to unwind).
		bool IsPauseRequested() const { return m_PauseRequested; }
		bool IsStepping() const { return m_Step.has_value(); }
		Result<void> Continue();
		// Stops at the next line any script runs.
		Result<void> Pause();
		// Steps the stopped thread (or another listed thread: it continues until that thread runs).
		Result<void> Step(LuaStepKind kind, uint32_t threadId = 0);
		// Ends the stopped scripts without running another line (play stops while stopped): every
		// registered state raises the abort error at once until EndAbort().
		void RequestAbort();
		bool IsAborting() const { return m_Aborting; }
		void EndAbort();
		// The game a pause or step was asked for ended (play stopped): neither carries over to the next.
		void DropPauseAndStep();

		// --- Inspection (while stopped) -------------------------------------------------------------
		std::vector<LuaThreadInfo> GetThreads() const;
		Result<LuaStackTrace> GetStackTrace(uint32_t threadId, uint32_t startFrame = 0, uint32_t levels = 0);
		Result<std::vector<LuaScope>> GetScopes(uint32_t frameId);
		Result<std::vector<LuaVariable>> GetVariables(uint32_t reference, LuaVariableFilter filter = LuaVariableFilter::All, uint32_t start = 0, uint32_t count = 0);
		// Whether a frame id or a variables reference names something of the current stop (callers report
		// a bad id as a bad argument, apart from errors of the code they run).
		Result<void> CheckFrame(uint32_t frameId) const;
		bool HasReference(uint32_t reference) const { return m_Stop && reference > 0 && reference <= m_Stop->References.size(); }
		// Runs `expression` (or statements) in a frame (default: the innermost Lua frame of the stop),
		// with its locals, upvalues and varargs visible and assignable. Breakpoints do not trigger
		// inside; the instruction budget applies.
		Result<LuaEvaluation> Evaluate(std::string_view expression, std::optional<uint32_t> frameId = std::nullopt);
		// Assigns the value of the Lua expression `value` (evaluated in the variable's frame) to a
		// local, upvalue, global, table field or userdata property. Returns the variable as it reads now.
		Result<LuaVariable> SetVariable(uint32_t reference, std::string_view name, std::string_view value);
		// The text of a script as it runs (or, before it ran, as the asset system has it).
		Result<LuaSourceText> GetSource(std::string_view path);

		// --- Engine integration (Lua states, error handling, bindings) -------------------------------
		void Register(LuaContext& context);
		void Unregister(LuaContext& context);
		void OnHook(LuaContext& context, lua_State* L, lua_Debug* debug);
		void OnChunkLoaded(LuaContext& context, std::string_view chunkName, std::string_view source);
		// The engine's message handler (nothing caught the error); the stack is intact.
		void OnUncaughtError(LuaContext& context, lua_State* L, std::string_view message);
		// pcall/xpcall's handler while BreaksOnCaughtErrors(): the error is at index 1 of L.
		void OnCaughtError(LuaContext& context, lua_State* L);
		// An engine coroutine died with an error (on the top of `thread`, whose stack is intact).
		void OnCoroutineError(LuaContext& context, lua_State* thread);
		// Debug.Break(): stops at the caller.
		void OnBreakCall(LuaContext& context, lua_State* L);
	private:
		enum class HitRule : uint8_t
		{
			Always = 0,
			Equal,
			AtLeast,
			Greater,
			Multiple
		};

		struct BreakpointState
		{
			LuaBreakpoint Info;
			HitRule Rule = HitRule::Always;
			uint64_t RuleCount = 0;
		};

		struct ContextEntry
		{
			LuaContext* Context = nullptr;
			std::unordered_map<const lua_State*, uint32_t> ThreadIds;
			uint32_t NextThreadId = 2;
		};

		struct StepState
		{
			LuaStepKind Kind = LuaStepKind::Over;
			LuaContext* Context = nullptr;
			lua_State* Thread = nullptr;
			int ThreadRef = -2;              // LUA_NOREF: keeps the thread alive while stepping
			const void* Frame = nullptr;     // the call (lua_Debug::i_ci) the step started in
			const void* Function = nullptr;  // the function that call runs
			bool FrameReplaced = false;      // a tail call took the frame over
			bool Anywhere = false;           // the stepping frames are gone: stop at the next line anywhere
		};

		struct ThreadEntry
		{
			uint32_t Id = 0;
			lua_State* Thread = nullptr;
			std::string Name;
			std::string Entity;   // engine coroutines: the owning behaviour
			std::string EntityId;
			std::string Script;
		};

		enum class ReferenceKind : uint8_t
		{
			Locals = 0,
			Varargs,
			Upvalues,
			Globals,
			Value
		};

		struct Reference
		{
			ReferenceKind Kind = ReferenceKind::Value;
			size_t Thread = 0; // index into StopState::Threads (frame scopes)
			int Level = 0;     // Lua stack level (frame scopes)
			int Slot = 0;      // index in the anchor table (values)
			std::string EvaluateName;
		};

		struct StopState
		{
			LuaContext* Context = nullptr;
			lua_State* Thread = nullptr;
			int BaseLevel = 0;   // stack levels above the stop that belong to the debugger's machinery
			LuaStopInfo Info;
			int AnchorRef = -2;  // registry table keeping threads and expanded values alive
			int AnchorCount = 0;
			std::vector<ThreadEntry> Threads;
			std::vector<Reference> References;
		};

		struct LoadedSource
		{
			std::string Text;
			std::optional<Result<std::vector<int>>> CodeLines; // computed on first use
		};

		ContextEntry* FindContext(const LuaContext& context);
		int ComputeMask() const;
		void UpdateMasks();
		void Notify(const std::function<void(ILuaDebugListener&)>& function);
		void Output(std::string_view text, std::string_view path, int line);
		bool CanBreak(const LuaContext& context) const;

		// Lines and stops.
		void OnLine(LuaContext& context, lua_State* L, lua_Debug* debug);
		bool StepWantsStop(lua_State* L, lua_Debug* debug);
		void OnStepCall(lua_State* L, lua_Debug* debug);
		void OnStepReturn(lua_State* L, lua_Debug* debug);
		// Checks one breakpoint whose line ran: condition, hits, logpoint. Returns whether to stop.
		bool CheckBreakpoint(LuaContext& context, lua_State* L, BreakpointState& breakpoint, std::string& conditionError);
		void Stop(LuaContext& context, lua_State* L, LuaStopReason reason, int baseLevel, std::vector<uint32_t> breakpoints, std::string exceptionText);
		void ClearStep();
		void ReleaseStop();

		// Breakpoint binding.
		Result<std::vector<int>> GetCodeLines(std::string_view path);
		void Bind(BreakpointState& breakpoint, const Result<std::vector<int>>& lines) const;
		void RebindFile(std::string_view path);
		void RebuildBreakpointChunks();

		// Inspection helpers (implemented in LuaDebuggerInspect.cpp).
		Result<void> RequireStop() const;
		void CollectThreads(StopState& stop);
		uint32_t ThreadIdOf(LuaContext& context, const lua_State* thread);
		const ThreadEntry* FindThread(uint32_t threadId) const;
		// The frame of a frame id: thread index and Lua stack level.
		Result<std::pair<size_t, int>> ResolveFrame(uint32_t frameId) const;
		int FirstLevel(size_t threadIndex) const;
		uint32_t AddReference(Reference reference);
		// Runs `body` on a fresh thread of `context` with breakpoints suppressed, the gate open and an
		// instruction budget of its own. `body` returns the number of results it left (they are
		// discarded); Lua errors and std::exceptions become the error.
		Result<void> RunIsolated(LuaContext& context, lua_State* from, const std::function<int(lua_State* thread)>& body);
		// Evaluates `code` in the frame at `level` of `thread`; leaves the results on `E`'s stack.
		int EvaluateOnThread(lua_State* E, lua_State* thread, int level, std::string_view code);
		Result<bool> EvaluateCondition(LuaContext& context, lua_State* L, std::string_view condition);
		std::string Interpolate(LuaContext& context, lua_State* L, std::string_view message);
		// Formats the value at `index` of E; anchors expandable values and returns their reference.
		LuaVariable DescribeValue(lua_State* E, int index, std::string name, std::string evaluateName);
		// The children [start, start + limit) in display order (sorted keys, then the metatable): only those
		// are described (each may get a reference and run __tostring), so paging a big table stays cheap.
		void ListTable(lua_State* E, int tableIndex, const std::string& parentName, LuaVariableFilter filter, size_t start, size_t limit, std::vector<LuaVariable>& variables);
		void ListUserdata(lua_State* E, int index, const std::string& parentName, std::vector<LuaVariable>& variables);
	private:
		ILuaDebugHost* m_Host = nullptr;
		std::vector<ILuaDebugListener*> m_Listeners;
		uint32_t m_SessionCount = 0;
		std::vector<ContextEntry> m_Contexts;
		int m_AppliedMask = 0;

		std::map<std::string, std::vector<BreakpointState>, std::less<>> m_Breakpoints;
		// The chunks that have breakpoints ("@" + path, map nodes are stable): the line hook compares the
		// running function's chunk name with these before anything else.
		struct WatchedChunk
		{
			std::string Chunk;
			std::string Path;
			std::vector<BreakpointState>* Breakpoints = nullptr;
			std::vector<int> Lines; // the lines verified breakpoints bind to, sorted
		};
		std::vector<WatchedChunk> m_BreakpointChunks;
		uint32_t m_NextBreakpointId = 1;
		LuaExceptionFilters m_Exceptions;
		std::map<std::string, LoadedSource, std::less<>> m_LoadedSources;

		LuaDebugRunState m_RunState = LuaDebugRunState::Running;
		bool m_PauseRequested = false;
		bool m_AbortRequested = false; // ends the stop loop
		bool m_Aborting = false;       // registered states raise the abort error
		std::optional<StepState> m_Step;
		std::optional<StopState> m_Stop;
		uint64_t m_NextStopId = 1;
		uint32_t m_SuppressDepth = 0; // evaluations in progress: no stops
		std::string m_LastSkippedStop; // logged once
	};

}
