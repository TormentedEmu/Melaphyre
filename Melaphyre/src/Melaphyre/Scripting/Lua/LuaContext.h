#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Scripting/Lua/LuaAllocator.h"
#include "Melaphyre/Scripting/Lua/LuaApiRegistry.h"
#include "Melaphyre/Scripting/Lua/LuaBudget.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/Scripting/ScriptError.h"

#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class IScriptAssetProvider;
	class LuaDebugger;
	class LuaModuleLoader;
	class Scene;
	class ScriptSystem;

	enum class LuaContextKind
	{
		Definitions = 0, // no scene: evaluates script files for their class tables and properties
		Runtime          // a running scene: behaviours, lifecycle, coroutines
	};

	struct LuaContextSpecification
	{
		LuaContextKind Kind = LuaContextKind::Runtime;
		std::string Name = "Lua";        // for log messages (the scene name)
		Scene* TargetScene = nullptr;    // Runtime only
		ScriptSystem* System = nullptr;  // Runtime only
		Ref<IScriptAssetProvider> Assets; // require; may be null
		ScriptSettings Settings;
		std::vector<ScriptBindingModule> BindingModules;
	};

	// How far scripts may run while the Lua debugger holds the state (Docs/Design/LuaDebugger.md §3).
	enum class LuaExecutionGate : uint8_t
	{
		Open = 0, // scripts run normally
		Frozen,   // stopped at a breakpoint: engine calls into Lua functions are refused
		Aborting  // play ends while stopped: every engine call and every instruction raises the abort error
	};

	// Raised (as a C++ exception) by the panic handler: a Lua error escaped every protected call, which
	// is an engine bug. Entry points that touch Lua outside protected calls catch it and stop scripting
	// for the scene.
	class LuaPanic : public std::exception
	{
	public:
		explicit LuaPanic(std::string message)
			: m_Message(std::move(message))
		{
		}

		const char* what() const noexcept override { return m_Message.c_str(); }
	private:
		std::string m_Message;
	};

	// One sandboxed Lua state (Docs/Design/Scripting.md §4): our allocator with a memory cap, the
	// instruction budget, the panic and warning handlers, the sandbox and the bound API. Every
	// engine→Lua call goes through ProtectedCall/ProtectedInvoke. Used on the main thread only.
	class LuaContext
	{
		struct PrivateTag
		{
			explicit PrivateTag() = default;
		};
	public:
		static Result<Scope<LuaContext>> Create(const LuaContextSpecification& specification);
		// Use Create().
		LuaContext(PrivateTag, const LuaContextSpecification& specification);
		~LuaContext();

		LuaContext(const LuaContext&) = delete;
		LuaContext& operator=(const LuaContext&) = delete;

		// The context of any thread (coroutine) of a state created by Create().
		static LuaContext& From(lua_State* L);

		lua_State* GetState() const { return m_State.get(); }
		sol::state_view& GetLua() { return *m_Lua; }
		const LuaContextSpecification& GetSpecification() const { return m_Specification; }
		LuaContextKind GetKind() const { return m_Specification.Kind; }
		Scene* GetScene() const { return m_Specification.TargetScene; }
		ScriptSystem* GetScriptSystem() const { return m_Specification.System; }
		IScriptAssetProvider* GetAssets() const { return m_Specification.Assets.get(); }
		LuaModuleLoader& GetModules() { return *m_Modules; }

		// --- Calls --------------------------------------------------------------------------
		// Engine-initiated calls use the main thread. Bindings that call back into Lua pass the
		// thread they run on (`L`: a coroutine when a script coroutine called them), so values move
		// on the caller's stack and the C-call depth is counted on that thread.

		// Calls the function below the `argumentCount` arguments on the top of the stack under the
		// message handler and the instruction budget (`budget` 0: the context's budget; nested calls
		// share the outermost budget). On success the results are on the stack; on failure `error`
		// is filled and the function and arguments are popped.
		bool ProtectedCall(int argumentCount, int resultCount, ScriptError& error, uint64_t budget = 0)
		{
			return ProtectedCall(GetState(), argumentCount, resultCount, error, budget);
		}
		bool ProtectedCall(lua_State* L, int argumentCount, int resultCount, ScriptError& error, uint64_t budget = 0);

		// Runs `function(lua_State*) -> int` (the number of results it pushed) inside a protected
		// call, for anything that allocates or may raise: building tables, reading user tables
		// through metamethods, sol2 registration. std::exceptions become script errors. The
		// `argumentCount` values on the top of the stack are passed to the function (stack 1..n).
		template<typename Function>
		bool ProtectedInvoke(Function&& function, ScriptError& error, int resultCount = 0, uint64_t budget = 0, int argumentCount = 0)
		{
			return ProtectedInvokeOn(GetState(), std::forward<Function>(function), error, resultCount, budget, argumentCount);
		}

		template<typename Function>
		bool ProtectedInvokeOn(lua_State* L, Function&& function, ScriptError& error, int resultCount = 0, uint64_t budget = 0, int argumentCount = 0)
		{
			using Callable = std::remove_reference_t<Function>;
			if (!lua_checkstack(L, 3))
			{
				lua_pop(L, argumentCount);
				error = ScriptError{ "the Lua stack is exhausted" };
				return false;
			}
			lua_pushcfunction(L, &InvokeTrampoline<Callable>);
			lua_insert(L, -(argumentCount + 1));
			lua_pushlightuserdata(L, static_cast<void*>(std::addressof(function)));
			lua_insert(L, -(argumentCount + 1));
			return ProtectedCall(L, argumentCount + 1, resultCount, error, budget);
		}

		// Loads `source` (text only; a UTF-8 byte order mark is skipped) as a chunk named
		// "@<chunkName>" with a new environment and pushes the function on `L`. Must run inside a
		// protected call (it allocates); syntax errors are raised as Lua errors.
		void LoadChunk(lua_State* L, std::string_view source, std::string_view chunkName);
		void LoadChunk(std::string_view source, std::string_view chunkName) { LoadChunk(GetState(), source, chunkName); }

		// Loads and runs `code` in a new environment (console, tests); the results are converted with
		// tostring. Errors are returned, never raised.
		Result<std::vector<std::string>> Execute(std::string_view code, std::string_view chunkName = "console");

		// --- Sandbox ------------------------------------------------------------------------
		// Pushes a new environment table whose reads fall through to the Sandbox (inside a protected
		// call: it allocates).
		void PushNewEnvironment(lua_State* L);
		// Pushes the Sandbox table (raw; never raises).
		void PushSandbox();
		// Pops the value on the top of the stack and publishes it in the Sandbox as `name` (inside a
		// protected call). Bindings and the test harness use it; scripts cannot.
		void SetSandboxGlobal(const char* name);

		// --- Services -----------------------------------------------------------------------
		LuaApiRegistry& GetApiRegistry() { return m_ApiRegistry; }
		void RecordCoverage(uint32_t id)
		{
			if (m_RecordCoverage && id != NoCoverageId)
				RecordCoverageSlow(id);
		}
		const std::vector<uint32_t>& GetCoverageCounts() const { return m_CoverageCounts; }

		LuaBudget& GetBudget() { return m_Budget; }
		const LuaAllocator& GetAllocator() const { return m_Allocator; }
		// Registry reference of the weak-valued entity cache (one userdata per live entity).
		int GetEntityCacheRef() const { return m_EntityCacheRef; }
		// Registry references of binding tables: namespace and enum members by name, and internal
		// tables under keys starting with '@' ("@Behaviour", "@Components").
		std::unordered_map<std::string, int>& GetBindingRefs() { return m_BindingRefs; }
		bool IsRecordingCoverage() const { return m_RecordCoverage; }
		int64_t GetRandomSeed() const { return m_RandomSeed; }

		// The location recorded by the message handler for the current failing call.
		ScriptError& GetPendingError() { return m_PendingError; }

		// --- Hooks and the debugger (Docs/Design/LuaDebugger.md §4) ---------------------------------
		// The one lua_Hook of every thread of the state (Lua allows a single hook per thread): count
		// events charge the instruction budget, line, call and return events go to the attached
		// debugger. With no debugger events wanted only the count event is set.
		static void Hook(lua_State* L, lua_Debug* debug);
		// Installs the hook on `thread` firing every `count` instructions, keeping the debugger's events.
		void SetHookCount(lua_State* thread, int count);
		// The debugger that receives this state's events, or null (set by LuaDebugger::Register).
		void SetDebugger(LuaDebugger* debugger) { m_Debugger = debugger; }
		LuaDebugger* GetDebugger() const { return m_Debugger; }
		// The debugger events (LUA_MASKLINE, LUA_MASKCALL, LUA_MASKRET) every thread receives besides
		// the budget's count event. Visits every thread of the state when the mask changes.
		void SetDebugMask(int mask);
		int GetDebugMask() const { return m_DebugMask; }
		LuaExecutionGate GetGate() const { return m_Gate; }
		// Marks protected invokes that only read state (no script code runs: the Inspector's live
		// property values) as allowed while the game is frozen.
		class InspectionScope
		{
		public:
			explicit InspectionScope(LuaContext& context)
				: m_Context(context)
			{
				m_Context.m_InspectionDepth++;
			}

			~InspectionScope() { m_Context.m_InspectionDepth--; }

			InspectionScope(const InspectionScope&) = delete;
			InspectionScope& operator=(const InspectionScope&) = delete;
		private:
			LuaContext& m_Context;
		};

		// Aborting also makes every thread fire its hook on every instruction, so no script code runs.
		void SetGate(LuaExecutionGate gate);
		bool IsAborting() const { return m_Gate == LuaExecutionGate::Aborting; }
		// The abort error: a light userdata no script can forge. Scripts that catch it with pcall are
		// stopped again at their next instruction.
		static void PushAbortError(lua_State* L);
		[[noreturn]] static void RaiseAbort(lua_State* L);
		static bool IsAbortError(lua_State* L, int index);
		static std::string_view GetAbortMessage();

		// While a script file's top level runs for its class definition, functions that need a
		// running scene raise an error naming the file (Docs/Design/Scripting.md §8.1).
		bool IsLoadingDefinition() const { return !m_LoadingChunk.empty(); }
		const std::string& GetLoadingChunk() const { return m_LoadingChunk; }
		class DefinitionScope
		{
		public:
			DefinitionScope(LuaContext& context, std::string chunk);
			~DefinitionScope();

			DefinitionScope(const DefinitionScope&) = delete;
			DefinitionScope& operator=(const DefinitionScope&) = delete;
		private:
			LuaContext& m_Context;
			std::string m_Previous;
		};

		// Raises a Lua error unless the context has a running scene and no definition is loading.
		// `what` names the API ("Scene.CreateEntity").
		static Scene& RequireScene(lua_State* L, std::string_view what);

		// Total panics since the process started (tests assert it stays 0).
		static uint32_t GetPanicCount();
	private:
		Result<void> Initialize();
		void RecordCoverageSlow(uint32_t id);

		static int OnPanic(lua_State* L);
		static void OnWarning(void* userData, const char* message, int toContinue);

		template<typename Callable>
		static int InvokeTrampoline(lua_State* L)
		{
			Callable& callable = *static_cast<Callable*>(lua_touserdata(L, 1));
			lua_remove(L, 1);
			std::string failure;
			try
			{
				return callable(L);
			}
			catch (const std::exception& exception)
			{
				failure = exception.what();
			}
			// Raised outside the catch block, like sol2's trampoline: lua_error throws.
			ScriptRaiseString(L, failure);
		}
	private:
		struct StateCloser
		{
			void operator()(lua_State* L) const;
		};

		LuaContextSpecification m_Specification;
		LuaAllocator m_Allocator;
		LuaBudget m_Budget;
		LuaApiRegistry m_ApiRegistry;
		std::vector<uint32_t> m_CoverageCounts;
		bool m_RecordCoverage = false;
		ScriptError m_PendingError;
		LuaDebugger* m_Debugger = nullptr;
		int m_DebugMask = 0;
		LuaExecutionGate m_Gate = LuaExecutionGate::Open;
		uint32_t m_InspectionDepth = 0;
		std::string m_LoadingChunk;
		std::string m_WarningText; // a warning arriving in pieces
		int64_t m_RandomSeed = 0;

		// Declared before every member holding Lua references: members are destroyed in reverse
		// order, so those references are released before lua_close (Docs/Design/Scripting.md §4.5).
		std::unique_ptr<lua_State, StateCloser> m_State;
		Scope<sol::state_view> m_Lua;
		Scope<LuaModuleLoader> m_Modules;
		int m_SandboxRef = LUA_NOREF;
		int m_EntityCacheRef = LUA_NOREF;
		std::unordered_map<std::string, int> m_BindingRefs;
	};

}
