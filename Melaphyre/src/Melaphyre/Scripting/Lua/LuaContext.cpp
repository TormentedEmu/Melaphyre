#include "mppch.h"
#include "LuaContext.h"

#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Debug/LuaDebugger.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaErrorHandler.h"
#include "Melaphyre/Scripting/Lua/LuaInternals.h"
#include "Melaphyre/Scripting/Lua/LuaModuleLoader.h"
#include "Melaphyre/Scripting/Lua/LuaSandbox.h"

namespace Melaphyre {

	namespace {

		std::atomic<uint32_t> s_PanicCount = 0;

		// The abort error's identity: a light userdata scripts cannot create.
		char s_AbortTag;

		constexpr std::string_view AbortMessage = "script execution was ended by the debugger (play stopped while the game was stopped)";
		constexpr std::string_view FrozenMessage = "the game is stopped in the Lua debugger: scripts cannot run until it continues";

		// A UTF-8 byte order mark at the start of a file (luaL_loadbufferx does not skip it).
		std::string_view StripByteOrderMark(std::string_view source)
		{
			if (source.size() >= 3 && static_cast<unsigned char>(source[0]) == 0xEF && static_cast<unsigned char>(source[1]) == 0xBB && static_cast<unsigned char>(source[2]) == 0xBF)
				source.remove_prefix(3);
			return source;
		}

	}

	void ScriptRaiseString(lua_State* L, std::string_view message)
	{
		lua_pushlstring(L, message.data(), message.size());
		lua_error(L);
		// lua_error never returns: it throws (Lua is compiled as C++) or, outside every protected call,
		// reaches the panic handler, which throws LuaPanic.
		std::abort();
	}

	std::string LuaTypeName(lua_State* L, int index)
	{
		if (luaL_getmetafield(L, index, "__name") != LUA_TNIL)
		{
			std::string name = lua_type(L, -1) == LUA_TSTRING ? std::string(LuaStringView(L, -1)) : std::string(luaL_typename(L, index));
			lua_pop(L, 1);
			return name;
		}
		return luaL_typename(L, index);
	}

	std::string ScriptError::ToString() const
	{
		std::string text;
		if (!Context.empty())
			text = Context + ": ";
		if (!File.empty())
			text += Line > 0 ? fmt::format("{}:{}: ", File, Line) : File + ": ";
		text += Message;
		return text;
	}

	void LuaContext::StateCloser::operator()(lua_State* L) const
	{
		lua_close(L);
	}

	LuaContext::LuaContext(PrivateTag, const LuaContextSpecification& specification)
		: m_Specification(specification)
	{
	}

	LuaContext::~LuaContext()
	{
		// While the state still exists: the debugger releases what it holds in it.
		if (m_Debugger)
			m_Debugger->Unregister(*this);
	}

	Result<Scope<LuaContext>> LuaContext::Create(const LuaContextSpecification& specification)
	{
		MP_PROFILE_FUNCTION();

		Scope<LuaContext> context = CreateScope<LuaContext>(PrivateTag(), specification);
		if (Result<void> initialized = context->Initialize(); initialized.IsError())
			return Error(initialized.GetError());
		return context;
	}

	LuaContext& LuaContext::From(lua_State* L)
	{
		return **static_cast<LuaContext**>(lua_getextraspace(L));
	}

	Result<void> LuaContext::Initialize()
	{
		lua_State* L = lua_newstate(&LuaAllocator::Allocate, &m_Allocator);
		if (!L)
			return Error("could not create a Lua state (out of memory)");
		m_State.reset(L);
		// lua_newthread copies the main thread's extra space, so From() works on coroutines too.
		*static_cast<LuaContext**>(lua_getextraspace(L)) = this;
		lua_atpanic(L, &LuaContext::OnPanic);
		lua_setwarnf(L, &LuaContext::OnWarning, this);

		// Everything that allocates runs inside one protected call.
		ScriptError error;
		const bool initialized = ProtectedInvoke([this](lua_State* state) -> int {
			LuaSandbox::OpenLibraries(state);

			lua_createtable(state, 0, 64);
			m_SandboxRef = luaL_ref(state, LUA_REGISTRYINDEX);

			// Entity userdata are interned in a weak-valued cache keyed by handle (index + version).
			lua_createtable(state, 0, 0);
			lua_createtable(state, 0, 1);
			lua_pushliteral(state, "v");
			lua_setfield(state, -2, "__mode");
			lua_setmetatable(state, -2);
			m_EntityCacheRef = luaL_ref(state, LUA_REGISTRYINDEX);

			m_Lua = CreateScope<sol::state_view>(state);
			m_Modules = CreateScope<LuaModuleLoader>(*this);
			m_Modules->Initialize(state);

			PushSandbox();
			LuaSandbox::Populate(state, -1);
			lua_pop(state, 1);

			LuaApiBinder binder(*this);
			RegisterBuiltinLuaApi(binder);
			return 0;
		}, error);
		if (!initialized)
			return Error("could not initialize the Lua state for '{}': {}", m_Specification.Name, error.ToString());

		for (const ScriptBindingModule& module : m_Specification.BindingModules)
		{
			ScriptError moduleError;
			const bool registered = ProtectedInvoke([this, &module](lua_State*) -> int {
				LuaApiBinder binder(*this);
				module.Register(binder);
				return 0;
			}, moduleError);
			if (!registered)
				MP_CORE_ERROR("Lua bindings '{}' failed to register for '{}'; scripts run without them: {}", module.Name, m_Specification.Name, moduleError.ToString());
		}

		// Seed math.random: reproducible with a fixed seed; otherwise logged so a run can be repeated.
		if (m_Specification.Settings.RandomSeed)
			m_RandomSeed = *m_Specification.Settings.RandomSeed;
		else if (m_Specification.Kind == LuaContextKind::Runtime)
			m_RandomSeed = static_cast<int64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
		const bool seeded = ProtectedInvoke([this](lua_State* state) -> int {
			lua_getglobal(state, LUA_MATHLIBNAME);
			lua_getfield(state, -1, "randomseed");
			lua_pushinteger(state, static_cast<lua_Integer>(m_RandomSeed));
			lua_call(state, 1, 0);
			lua_pop(state, 1);
			return 0;
		}, error);
		if (!seeded)
			return Error("could not seed math.random for '{}': {}", m_Specification.Name, error.ToString());
		if (m_Specification.Kind == LuaContextKind::Runtime)
			MP_CORE_INFO("Lua random seed for '{}': {}", m_Specification.Name, m_RandomSeed);

		// Lua 5.4's generational collector suits many short-lived values (math userdata).
		lua_gc(L, LUA_GCGEN, 0, 0);

		m_RecordCoverage = m_Specification.Settings.RecordApiCoverage;
		m_CoverageCounts.assign(m_ApiRegistry.GetCoverageLabels().size(), 0);
		m_Budget.Install(L, m_Specification.Settings.InstructionBudget);
		// The cap applies from now on, so even a small cap leaves room for the bound API.
		m_Allocator.SetLimit(m_Specification.Settings.MemoryLimit == 0 ? 0 : std::max(m_Specification.Settings.MemoryLimit, m_Allocator.GetUsed()));
		return {};
	}

	bool LuaContext::ProtectedCall(lua_State* L, int argumentCount, int resultCount, ScriptError& error, uint64_t budget)
	{
		// While the debugger holds the state, no script code runs: a stopped game is frozen (reads in an
		// InspectionScope, such as the Inspector's live property values, still run) and an aborting one
		// ends every call at once.
		if (m_Gate == LuaExecutionGate::Aborting || (m_Gate == LuaExecutionGate::Frozen && m_InspectionDepth == 0))
		{
			lua_pop(L, argumentCount + 1);
			error = ScriptError{ std::string(m_Gate == LuaExecutionGate::Aborting ? AbortMessage : FrozenMessage) };
			error.Aborted = true;
			if (m_Gate == LuaExecutionGate::Frozen)
				MP_CORE_WARN("'{}': a script call was refused because the game is stopped in the Lua debugger", m_Specification.Name);
			return false;
		}
		if (!lua_checkstack(L, 1))
		{
			lua_pop(L, argumentCount + 1);
			error = ScriptError{ "the Lua stack is exhausted" };
			return false;
		}
		const int base = lua_gettop(L) - argumentCount; // index of the function
		lua_pushcfunction(L, &LuaErrorHandler::MessageHandler);
		lua_insert(L, base);

		LuaBudgetScope budgetScope(m_Budget, budget);
		const int status = lua_pcall(L, argumentCount, resultCount, base);
		if (status == LUA_OK)
		{
			lua_remove(L, base);
			return true;
		}
		LuaErrorHandler::Collect(L, status, true, error);
		lua_settop(L, base - 1);
		return false;
	}

	void LuaContext::LoadChunk(lua_State* L, std::string_view source, std::string_view chunkName)
	{
		source = StripByteOrderMark(source);
		const std::string name = fmt::format("@{}", chunkName);
		if (luaL_loadbufferx(L, source.data(), source.size(), name.c_str(), "t") != LUA_OK)
			lua_error(L); // the syntax error message is on the stack
		// The debugger shows (and binds breakpoints to) the text that runs, even if the file changes later.
		if (m_Debugger)
			m_Debugger->OnChunkLoaded(*this, chunkName, source);
		PushNewEnvironment(L);
		lua_setupvalue(L, -2, 1); // a main chunk's only upvalue is _ENV
	}

	Result<std::vector<std::string>> LuaContext::Execute(std::string_view code, std::string_view chunkName)
	{
		std::vector<std::string> results;
		ScriptError error;
		const bool executed = ProtectedInvoke([&](lua_State* L) -> int {
			const int base = lua_gettop(L);
			LoadChunk(L, code, chunkName);
			lua_call(L, 0, LUA_MULTRET);
			for (int i = base + 1; i <= lua_gettop(L); i++)
			{
				size_t length = 0;
				const char* text = luaL_tolstring(L, i, &length);
				results.emplace_back(text, length);
				lua_pop(L, 1);
			}
			lua_settop(L, base);
			return 0;
		}, error);
		if (!executed)
			return Error(error.ToString());
		return results;
	}

	void LuaContext::PushNewEnvironment(lua_State* L)
	{
		LuaSandbox::PushNewEnvironment(L, m_SandboxRef);
	}

	void LuaContext::PushSandbox()
	{
		lua_rawgeti(GetState(), LUA_REGISTRYINDEX, m_SandboxRef);
	}

	void LuaContext::SetSandboxGlobal(const char* name)
	{
		lua_State* L = GetState();
		PushSandbox();
		lua_insert(L, -2);
		lua_setfield(L, -2, name);
		lua_pop(L, 1);
	}

	void LuaContext::RecordCoverageSlow(uint32_t id)
	{
		if (id >= m_CoverageCounts.size())
			m_CoverageCounts.resize(static_cast<size_t>(id) + 1, 0);
		m_CoverageCounts[id]++;
	}

	LuaContext::DefinitionScope::DefinitionScope(LuaContext& context, std::string chunk)
		: m_Context(context), m_Previous(std::move(context.m_LoadingChunk))
	{
		m_Context.m_LoadingChunk = std::move(chunk);
	}

	LuaContext::DefinitionScope::~DefinitionScope()
	{
		m_Context.m_LoadingChunk = std::move(m_Previous);
	}

	Scene& LuaContext::RequireScene(lua_State* L, std::string_view what)
	{
		LuaContext& context = From(L);
		if (context.IsLoadingDefinition())
			ScriptRaise(L, "{} cannot be called while {} is being loaded; call it from OnCreate or later", what, context.GetLoadingChunk());
		if (!context.GetScene())
			ScriptRaise(L, "{} requires a running scene", what);
		return *context.GetScene();
	}

	void LuaContext::Hook(lua_State* L, lua_Debug* debug)
	{
		LuaContext& context = From(L);
		// Aborting: every thread fires on every instruction, and each one ends the script.
		if (context.m_Gate == LuaExecutionGate::Aborting)
			RaiseAbort(L);
		if (debug->event == LUA_HOOKCOUNT)
		{
			LuaBudget::OnCount(L);
			return;
		}
		if (context.m_Debugger)
		{
			context.m_Debugger->OnHook(context, L, debug);
			// Ended while stopped here: not even the rest of this line runs.
			if (context.m_Gate == LuaExecutionGate::Aborting)
				RaiseAbort(L);
		}
	}

	void LuaContext::SetHookCount(lua_State* thread, int count)
	{
		lua_sethook(thread, &LuaContext::Hook, LUA_MASKCOUNT | m_DebugMask, count);
	}

	void LuaContext::SetDebugMask(int mask)
	{
		mask &= LUA_MASKLINE | LUA_MASKCALL | LUA_MASKRET;
		if (mask == m_DebugMask || !m_State)
			return;
		m_DebugMask = mask;
		LuaInternals::ForEachThread(GetState(), [this](lua_State* thread) {
			// Each thread keeps its count (a thread escalated by the budget stays escalated).
			const int count = lua_gethookcount(thread) > 0 ? lua_gethookcount(thread) : LuaBudget::Interval;
			SetHookCount(thread, count);
		});
	}

	void LuaContext::SetGate(LuaExecutionGate gate)
	{
		if (gate == m_Gate)
			return;
		m_Gate = gate;
		if (gate == LuaExecutionGate::Aborting && m_State)
			LuaInternals::ForEachThread(GetState(), [this](lua_State* thread) { SetHookCount(thread, 1); });
	}

	void LuaContext::PushAbortError(lua_State* L)
	{
		lua_pushlightuserdata(L, &s_AbortTag);
	}

	void LuaContext::RaiseAbort(lua_State* L)
	{
		PushAbortError(L);
		lua_error(L);
		std::abort();
	}

	bool LuaContext::IsAbortError(lua_State* L, int index)
	{
		return lua_islightuserdata(L, index) && lua_touserdata(L, index) == &s_AbortTag;
	}

	std::string_view LuaContext::GetAbortMessage()
	{
		return AbortMessage;
	}

	uint32_t LuaContext::GetPanicCount()
	{
		return s_PanicCount.load();
	}

	int LuaContext::OnPanic(lua_State* L)
	{
		s_PanicCount++;
		const std::string message = LuaErrorHandler::MessageOf(L, -1);
		MP_CORE_CRITICAL("Unprotected Lua error in '{}' (engine bug): {}", From(L).m_Specification.Name, message);
		// Returning would abort the process; the engine entry point catches this and stops scripting.
		throw LuaPanic(message);
	}

	void LuaContext::OnWarning(void* userData, const char* message, int toContinue)
	{
		LuaContext& context = *static_cast<LuaContext*>(userData);
		const std::string_view piece = message ? std::string_view(message) : std::string_view();
		// Control messages ("@on", "@off") are single pieces; warnings are always reported.
		if (context.m_WarningText.empty() && !toContinue && !piece.empty() && piece.front() == '@')
			return;
		context.m_WarningText += piece;
		if (toContinue)
			return;
		MP_CORE_WARN("Lua warning in '{}': {}", context.m_Specification.Name, context.m_WarningText);
		context.m_WarningText.clear();
	}

}
