#pragma once

#include "Melaphyre/Scripting/Lua/LuaApiRegistry.h"

#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// A use of the engine's Lua API that cannot work, found without running the script.
	struct LuaSourceWarning
	{
		int Line = 0;
		std::string Message;
	};

	// Compares a script's use of the engine's API with what is bound (lua.check's warnings): misspelled
	// members of namespaces, value types and enums ("Mathf.Flor"), component names
	// (GetComponent("RigidBody")), members of components, entities and other engine objects whose type is
	// plain from the script (`local body = self.entity:GetComponent("Rigidbody")`), dots and colons mixed up,
	// and writes to read-only members.
	//
	// It guesses nothing: a variable has a type only when every assignment to its name in the file gives it
	// that one, so a script that keeps the types of its variables to itself gets no warnings, right or wrong.
	class LuaSourceCheck
	{
	public:
		// `source` must be valid Lua (ScriptDefinitionCache::CheckSyntax).
		static std::vector<LuaSourceWarning> Check(std::string_view source, const LuaApiRegistry& api);
	};

}
