#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Debug/ProfileTypes.h"
#include "Melaphyre/Scripting/ScriptError.h"
#include "Melaphyre/Scripting/ScriptPropertySchema.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

#include <array>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class LuaContext;
	struct ScriptSource;

	// One behaviour class loaded into one Lua state (Docs/Design/Scripting.md §8.1): the script's
	// returned table, its lifecycle methods (cached at load: replacing Player.OnUpdate later does not
	// change dispatch), its Properties schema and the engine tables that make instances:
	//
	//   instance (self) --metatable--> { __index = Methods, __name = "Player" }
	//   Methods = { StartCoroutine, ..., SetEnabled } --metatable--> { __index = class table }
	//
	// The engine never modifies the class table, so user inheritance through its own metatable works.
	// Holds registry references only; destroy it while its context is alive.
	class ScriptClass
	{
		struct PrivateTag
		{
			explicit PrivateTag() = default;
		};
	public:
		// Evaluates the script (with the definition budget, scene functions unavailable) and
		// validates it. On failure returns null and fills `error`. A script whose top level returns
		// something other than a table is a module for require, not a behaviour: that fails too, and
		// `returnedType` (when given) receives the Lua type of what it returned ("function", "nil", ...).
		static Scope<ScriptClass> Load(LuaContext& context, const ScriptSource& source, ScriptError& error, std::string* returnedType = nullptr);
		// Use Load().
		ScriptClass(PrivateTag, LuaContext& context, const ScriptSource& source);
		~ScriptClass();

		ScriptClass(const ScriptClass&) = delete;
		ScriptClass& operator=(const ScriptClass&) = delete;

		const std::string& GetName() const { return m_Name; }
		const std::string& GetPath() const { return m_Path; }
		AssetHandle GetHandle() const { return m_Handle; }
		const ScriptPropertySchema& GetSchema() const { return m_Schema; }
		// Script assets this class requires, directly or indirectly (hot reload).
		const std::set<AssetHandle>& GetDependencies() const { return m_Dependencies; }
		// Long-form Properties keys that were not recognized (reported as warnings).
		const std::vector<std::string>& GetWarnings() const { return m_Warnings; }

		bool Implements(ScriptMethod method) const { return m_MethodRefs[static_cast<size_t>(method)] >= 0; }
		int GetMethodRef(ScriptMethod method) const { return m_MethodRefs[static_cast<size_t>(method)]; }
		int GetInstanceMetatableRef() const { return m_InstanceMetatableRef; }
		std::vector<std::string> GetImplementedMethods() const;

		// The profiler's scopes of this class (Docs/Design/Profiler.md §4): "Player.OnUpdate" for a method,
		// "Player.Coroutine" for its coroutines, "Player.<message>" for SendMessage, each a Script scope with
		// the script's path as its source. Registered on first use.
		ProfileScopeId GetProfileScope(ScriptMethod method) const;
		ProfileScopeId GetCoroutineProfileScope() const;
		ProfileScopeId GetMessageProfileScope(std::string_view message) const;

		// "Player" for Assets/Scripts/Player.lua.
		static std::string ClassNameFromPath(std::string_view path);
		// Names a class may not define and properties may not use.
		static bool IsReservedName(std::string_view name);

	private:
		// Runs inside Load's protected call: the class table is at `classIndex`.
		void Initialize(int classIndex);
	private:
		LuaContext& m_Context;
		std::string m_Name;
		std::string m_Path;
		AssetHandle m_Handle = 0;
		ScriptPropertySchema m_Schema;
		std::set<AssetHandle> m_Dependencies;
		std::vector<std::string> m_Warnings;
		std::array<int, static_cast<size_t>(ScriptMethod::Count)> m_MethodRefs;
		int m_ClassRef = -2;
		int m_MethodsRef = -2;
		int m_InstanceMetatableRef = -2;
		// Profiler scopes: the methods, then the coroutines (NoProfileScope until registered).
		static constexpr ProfileScopeId NoProfileScope = UINT32_MAX;
		mutable std::array<ProfileScopeId, static_cast<size_t>(ScriptMethod::Count) + 1> m_ProfileScopes;
		mutable std::unordered_map<std::string, ProfileScopeId> m_MessageProfileScopes;
	};

}
