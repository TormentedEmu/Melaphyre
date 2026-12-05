#pragma once

namespace Melaphyre {

	class LuaApiBinder;

	// The "Plugins" Lua namespace (a ScriptEngine binding module registered by PluginManager): calls the
	// script functions C# plugins register with ScriptBridge.Register. Bound in every build, so the
	// Lua API is the same with and without .NET; without plugins every name is unknown.
	void RegisterPluginLuaBindings(LuaApiBinder& binder);

}
