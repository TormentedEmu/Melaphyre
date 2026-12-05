#include "mppch.h"
#include "PluginLuaBindings.h"

#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Plugins/PluginRegistry.h"
#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaValue.h"

#include <nlohmann/json.hpp>

// Plugins.Call(name, ...) marshals through JSON: Lua values become reflection Values (LuaValue) and
// then JSON (ValueToJson: vectors as arrays, entities as ID strings); the JSON result comes back the
// same way. The plugin runs with the calling script's scene as its context scene.

namespace Melaphyre {

	namespace {

		// Converting nested tables (and pushing nested results) uses a few stack slots per level, up to
		// the converters' depth limit of 64; a C function is only guaranteed LUA_MINSTACK (20) slots.
		constexpr int ConversionStackSlots = 256;

		std::vector<std::string> FunctionNames()
		{
			std::vector<std::string> names;
			for (const PluginRegistryEntry* entry : PluginManager::GetRegistry().GetScriptFunctions())
				names.push_back(entry->Name);
			return names;
		}

		// Plugins.Call(name, ...). A C function: it takes any number of arguments.
		int PluginsCall(lua_State* L)
		{
			if (lua_type(L, 1) != LUA_TSTRING)
				ScriptRaise(L, "Plugins.Call expects the function's name as its first argument (got {})", LuaTypeName(L, 1));
			const std::string name(LuaStringView(L, 1));
			const PluginRegistry& registry = PluginManager::GetRegistry();
			if (!registry.FindScriptFunction(name))
				ScriptRaise(L, "Plugins.Call: no plugin function is named '{}'{}", name, LuaBinding::Suggest(name, FunctionNames()));

			luaL_checkstack(L, ConversionStackSlots, "Plugins.Call");
			nlohmann::json arguments = nlohmann::json::array();
			const int top = lua_gettop(L);
			for (int index = 2; index <= top; index++)
			{
				Result<Value> argument = LuaValue::ToValue(L, index);
				if (argument.IsError())
					ScriptRaise(L, "Plugins.Call('{}') argument {}: {}", name, index - 1, argument.GetError());
				arguments.push_back(ValueToJson(*argument));
			}

			PluginCallResult result;
			{
				PluginManager::ContextSceneScope scope(LuaContext::From(L).GetScene());
				result = registry.InvokeScriptFunction(name, arguments);
			}
			if (!result.Succeeded)
			{
				const std::string error = result.ExceptionType.empty() ? result.Error : fmt::format("{}: {}", result.ExceptionType, result.Error);
				ScriptRaise(L, "Plugins.Call('{}'): {}", name, error);
			}
			Result<Value> value = ValueFromJson(result.Value);
			if (value.IsError())
				ScriptRaise(L, "Plugins.Call('{}'): the result cannot be converted to Lua: {}", name, value.GetError());
			LuaValue::Push(L, *value);
			return 1;
		}

		bool PluginsHas(const std::string& name)
		{
			return PluginManager::GetRegistry().FindScriptFunction(name) != nullptr;
		}

	}

	void RegisterPluginLuaBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Plugins", "Functions of C# plugins (registered with ScriptBridge.Register in a plugin's OnLoad).")
			.RawFunction("Call", "(name: string, ...: any): any", "Calls the plugin function name with the arguments (numbers, strings, booleans, tables, vectors, entities) and returns its result; raises when no plugin registered name or the function fails.", &PluginsCall)
			.Function("Has", "(name: string): boolean", "True when a loaded plugin registered a function called name.", &PluginsHas);
	}

}
