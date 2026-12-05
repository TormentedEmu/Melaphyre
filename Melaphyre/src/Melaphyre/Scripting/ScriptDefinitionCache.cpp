#include "mppch.h"
#include "ScriptDefinitionCache.h"

#include "Melaphyre/Scripting/Lua/LuaAllocator.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaErrorHandler.h"
#include "Melaphyre/Scripting/ScriptAssetProvider.h"
#include "Melaphyre/Scripting/ScriptClass.h"
#include "Melaphyre/Scripting/ScriptEngine.h"

namespace Melaphyre {

	ScriptDefinitionCache::ScriptDefinitionCache() = default;

	ScriptDefinitionCache::~ScriptDefinitionCache()
	{
		if (m_Provider)
			m_Provider->RemoveChangeListener(m_ProviderListener);
	}

	void ScriptDefinitionCache::SetAssetProvider(Ref<IScriptAssetProvider> provider)
	{
		if (m_Provider)
			m_Provider->RemoveChangeListener(m_ProviderListener);
		m_Provider = std::move(provider);
		m_ProviderListener = 0;
		Clear();
		if (m_Provider)
			m_ProviderListener = m_Provider->AddChangeListener([this](AssetHandle script) { OnScriptChanged(script); });
	}

	const ScriptClassInfo* ScriptDefinitionCache::GetClass(AssetHandle script)
	{
		if (auto it = m_Classes.find(script); it != m_Classes.end())
			return &it->second;
		if (!m_Provider || !m_Provider->LoadScript(script))
			return nullptr;
		auto [it, inserted] = m_Classes.insert_or_assign(script, Evaluate(script));
		return &it->second;
	}

	void ScriptDefinitionCache::Clear()
	{
		m_Classes.clear();
		m_Context.reset();
	}

	std::optional<ScriptError> ScriptDefinitionCache::CheckSyntax(std::string_view source, std::string_view path)
	{
		// A bare state is enough to compile: lua_load runs the parser in protected mode.
		LuaAllocator allocator;
		lua_State* L = lua_newstate(&LuaAllocator::Allocate, &allocator);
		if (!L)
			return ScriptError{ "not enough memory to check the script", std::string(path) };
		if (source.size() >= 3 && static_cast<unsigned char>(source[0]) == 0xEF && static_cast<unsigned char>(source[1]) == 0xBB && static_cast<unsigned char>(source[2]) == 0xBF)
			source.remove_prefix(3);
		const std::string chunkName = fmt::format("@{}", path);
		std::optional<ScriptError> result;
		if (luaL_loadbufferx(L, source.data(), source.size(), chunkName.c_str(), "t") != LUA_OK)
		{
			ScriptError error;
			LuaErrorHandler::FromMessage(LuaErrorHandler::MessageOf(L, -1), error);
			if (error.File.empty())
				error.File = std::string(path);
			result = std::move(error);
		}
		lua_close(L);
		return result;
	}

	uint64_t ScriptDefinitionCache::AddListener(ChangeListener listener)
	{
		const uint64_t id = m_NextListenerId++;
		m_Listeners.emplace(id, std::move(listener));
		return id;
	}

	void ScriptDefinitionCache::RemoveListener(uint64_t id)
	{
		m_Listeners.erase(id);
	}

	void ScriptDefinitionCache::OnScriptChanged(AssetHandle script)
	{
		MP_PROFILE_FUNCTION();

		// Syntax errors are reported at once, before anything is evaluated.
		std::optional<ScriptSource> source = m_Provider ? m_Provider->LoadScript(script) : std::nullopt;
		bool syntaxReported = false;
		if (source)
		{
			if (std::optional<ScriptError> syntax = CheckSyntax(source->Source, source->Path))
			{
				MP_CORE_ERROR("{}", syntax->ToString());
				syntaxReported = true;
			}
		}

		// The script and everything that requires it, directly or through other modules.
		std::vector<AssetHandle> affected = { script };
		for (const auto& [handle, info] : m_Classes)
		{
			if (handle != script && info.Dependencies.contains(script))
				affected.push_back(handle);
		}
		std::sort(affected.begin() + 1, affected.end());

		// A fresh state: module caches of the old one hold the previous versions.
		m_Context.reset();
		for (AssetHandle handle : affected)
		{
			m_Classes.erase(handle);
			const ScriptClassInfo* info = GetClass(handle);
			if (!info || !info->LoadError || (handle == script && syntaxReported))
				continue;
			// A module that returns a function or a value is fine (only attaching it would fail); one that
			// returns nothing is more likely a behaviour that lost its return statement.
			if (!info->IsValueModule())
				MP_CORE_ERROR("{}", info->LoadError->ToString());
			else if (info->ReturnedType == "nil")
				MP_CORE_WARN("{} returns nothing: a behaviour ends with 'return <its class table>' (as a module, require gives true)", info->Path);
		}

		if (ScriptEngine::GetRunningSystemCount() == 0)
			m_ReportedWhilePlaying.clear();
		else if (source && m_ReportedWhilePlaying.insert(script).second)
			MP_CORE_INFO("{} changed; the change applies the next time Play starts", source->Path);

		std::vector<ChangeListener> listeners;
		for (const auto& [id, listener] : m_Listeners)
			listeners.push_back(listener);
		for (AssetHandle handle : affected)
		{
			for (const ChangeListener& listener : listeners)
				listener(handle);
		}
	}

	bool ScriptDefinitionCache::EnsureContext()
	{
		if (m_Context)
			return true;
		LuaContextSpecification specification;
		specification.Kind = LuaContextKind::Definitions;
		specification.Name = "script definitions";
		specification.Assets = m_Provider;
		specification.Settings = ScriptEngine::GetSettings();
		specification.Settings.RandomSeed = 0;
		specification.Settings.RecordApiCoverage = false;
		specification.BindingModules = ScriptEngine::GetBindingModules();
		Result<Scope<LuaContext>> context = LuaContext::Create(specification);
		if (context.IsError())
		{
			MP_CORE_ERROR("Script definitions are unavailable: {}", context.GetError());
			return false;
		}
		m_Context = std::move(context).GetValue();
		return true;
	}

	ScriptClassInfo ScriptDefinitionCache::Evaluate(AssetHandle script)
	{
		ScriptClassInfo info;
		info.Handle = script;
		std::optional<ScriptSource> source = m_Provider->LoadScript(script);
		if (!source)
		{
			info.LoadError = ScriptError{ fmt::format("script asset {} was not found", script) };
			return info;
		}
		info.Path = source->Path;
		info.ClassName = ScriptClass::ClassNameFromPath(source->Path);
		if (!EnsureContext())
		{
			info.LoadError = ScriptError{ "script definitions are unavailable (see the log)", source->Path };
			return info;
		}

		ScriptError error;
		Scope<ScriptClass> scriptClass;
		std::string returnedType;
		try
		{
			scriptClass = ScriptClass::Load(*m_Context, *source, error, &returnedType);
		}
		catch (const LuaPanic& panic)
		{
			m_Context.reset();
			info.LoadError = ScriptError{ panic.what(), source->Path };
			return info;
		}
		if (!scriptClass)
		{
			// A module that returns a function or a value loads fine for require; it is no behaviour.
			if (!returnedType.empty())
			{
				info.Kind = ScriptKind::Module;
				info.ReturnedType = returnedType;
			}
			info.LoadError = std::move(error);
			return info;
		}
		info.ReturnedType = "table";
		info.Schema = scriptClass->GetSchema();
		info.Methods = scriptClass->GetImplementedMethods();
		info.Warnings = scriptClass->GetWarnings();
		info.Dependencies = scriptClass->GetDependencies();
		info.Kind = info.Methods.empty() && info.Schema.Properties.empty() ? ScriptKind::Module : ScriptKind::Behaviour;
		return info;
	}

}
