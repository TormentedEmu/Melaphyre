#include "mppch.h"
#include "LuaApiBinder.h"

#include "Melaphyre/Scripting/Lua/Bindings/LuaComponentProxy.h"

namespace Melaphyre {

	namespace {

		// Member records of namespaces and enums: { kind, value or getter, setter, read id, write id }.
		enum NamespaceRecordField : int
		{
			RecordKind = 1,
			RecordValue = 2,
			RecordSetter = 3,
			RecordReadId = 4,
			RecordWriteId = 5
		};

		enum NamespaceRecordKind : lua_Integer
		{
			KindValue = 0,
			KindProperty = 1
		};

		std::vector<std::string> MemberNames(lua_State* L, int membersIndex)
		{
			membersIndex = lua_absindex(L, membersIndex);
			std::vector<std::string> names;
			lua_pushnil(L);
			while (lua_next(L, membersIndex))
			{
				lua_pop(L, 1);
				if (lua_type(L, -1) == LUA_TSTRING)
					names.emplace_back(LuaStringView(L, -1));
			}
			return names;
		}

		[[noreturn]] void RaiseUnknownMember(lua_State* L, std::string_view owner, int keyIndex)
		{
			if (lua_type(L, keyIndex) != LUA_TSTRING)
				ScriptRaise(L, "{} has no member of type {}", owner, LuaTypeName(L, keyIndex));
			const std::string_view key = LuaStringView(L, keyIndex);
			const std::string suggestion = LuaBinding::Suggest(key, MemberNames(L, lua_upvalueindex(1)));
			ScriptRaise(L, "{} has no member '{}'{}", owner, key, suggestion);
		}

		// Pushes the current value of the member record at `recordIndex`.
		void PushRecordValue(lua_State* L, int recordIndex)
		{
			lua_rawgeti(L, recordIndex, RecordKind);
			const lua_Integer kind = lua_tointeger(L, -1);
			lua_pop(L, 1);
			lua_rawgeti(L, recordIndex, RecordValue);
			if (kind == KindProperty)
				lua_call(L, 0, 1);
		}

		// __index(proxy, key) with upvalues (members, name).
		int NamespaceIndex(lua_State* L)
		{
			const std::string_view owner = LuaStringView(L, lua_upvalueindex(2));
			lua_pushvalue(L, 2);
			if (lua_type(L, 2) != LUA_TSTRING || lua_rawget(L, lua_upvalueindex(1)) != LUA_TTABLE)
				RaiseUnknownMember(L, owner, 2);
			const int record = lua_gettop(L);
			lua_rawgeti(L, record, RecordReadId);
			LuaContext::From(L).RecordCoverage(static_cast<uint32_t>(lua_tointeger(L, -1)));
			lua_pop(L, 1);
			PushRecordValue(L, record);
			return 1;
		}

		// __newindex(proxy, key, value) with upvalues (members, name).
		int NamespaceNewIndex(lua_State* L)
		{
			const std::string_view owner = LuaStringView(L, lua_upvalueindex(2));
			lua_pushvalue(L, 2);
			if (lua_type(L, 2) != LUA_TSTRING || lua_rawget(L, lua_upvalueindex(1)) != LUA_TTABLE)
			{
				if (lua_type(L, 2) == LUA_TSTRING)
					ScriptRaise(L, "cannot add '{}' to {}: engine namespaces are read-only", LuaStringView(L, 2), owner);
				ScriptRaise(L, "cannot add a {} key to {}: engine namespaces are read-only", LuaTypeName(L, 2), owner);
			}
			const int record = lua_gettop(L);
			if (lua_rawgeti(L, record, RecordSetter) != LUA_TFUNCTION)
				ScriptRaise(L, "{}.{} is read-only", owner, LuaStringView(L, 2));
			lua_rawgeti(L, record, RecordWriteId);
			LuaContext::From(L).RecordCoverage(static_cast<uint32_t>(lua_tointeger(L, -1)));
			lua_pop(L, 1);
			lua_pushvalue(L, 3);
			lua_call(L, 1, 0);
			return 0;
		}

		// The iterator of __pairs: (proxy, key) -> next key, its current value. Upvalue: members.
		int NamespaceNext(lua_State* L)
		{
			lua_settop(L, 2);
			if (!lua_next(L, lua_upvalueindex(1)))
				return 0;
			const int record = lua_gettop(L);
			PushRecordValue(L, record);
			lua_remove(L, record);
			return 2;
		}

		int NamespacePairs(lua_State* L)
		{
			lua_pushvalue(L, lua_upvalueindex(1));
			lua_pushcclosure(L, &NamespaceNext, 1);
			lua_pushvalue(L, 1);
			lua_pushnil(L);
			return 3;
		}

		int NamespaceToString(lua_State* L)
		{
			lua_pushvalue(L, lua_upvalueindex(1));
			return 1;
		}

		// __newindex of usertype tables. Upvalue: the type name.
		int ReadOnlyTypeGuard(lua_State* L)
		{
			const std::string_view owner = LuaStringView(L, lua_upvalueindex(1));
			if (lua_type(L, 2) == LUA_TSTRING)
				ScriptRaise(L, "cannot assign '{}' to {}: engine types are read-only", LuaStringView(L, 2), owner);
			ScriptRaise(L, "cannot assign a {} key to {}: engine types are read-only", LuaTypeName(L, 2), owner);
		}

		// Pushes a namespace proxy (userdata) for the members table at `membersIndex`.
		void PushProxy(lua_State* L, int membersIndex, std::string_view name)
		{
			membersIndex = lua_absindex(L, membersIndex);
			lua_newuserdatauv(L, 0, 0);
			lua_createtable(L, 0, 7);
			lua_pushvalue(L, membersIndex);
			lua_pushlstring(L, name.data(), name.size());
			lua_pushcclosure(L, &NamespaceIndex, 2);
			lua_setfield(L, -2, "__index");
			lua_pushvalue(L, membersIndex);
			lua_pushlstring(L, name.data(), name.size());
			lua_pushcclosure(L, &NamespaceNewIndex, 2);
			lua_setfield(L, -2, "__newindex");
			lua_pushvalue(L, membersIndex);
			lua_pushcclosure(L, &NamespacePairs, 1);
			lua_setfield(L, -2, "__pairs");
			lua_pushlstring(L, name.data(), name.size());
			lua_pushcclosure(L, &NamespaceToString, 1);
			lua_setfield(L, -2, "__tostring");
			lua_pushlstring(L, name.data(), name.size());
			lua_setfield(L, -2, "__name");
			lua_pushlstring(L, name.data(), name.size());
			lua_setfield(L, -2, "__metatable");
			lua_setmetatable(L, -2);
		}

		size_t EditDistance(std::string_view a, std::string_view b)
		{
			std::vector<size_t> previous(b.size() + 1);
			std::vector<size_t> current(b.size() + 1);
			for (size_t j = 0; j <= b.size(); j++)
				previous[j] = j;
			for (size_t i = 1; i <= a.size(); i++)
			{
				current[0] = i;
				for (size_t j = 1; j <= b.size(); j++)
				{
					const size_t substitution = previous[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1);
					current[j] = std::min({ previous[j] + 1, current[j - 1] + 1, substitution });
				}
				std::swap(previous, current);
			}
			return previous[b.size()];
		}

	}

	namespace LuaBinding {

		std::vector<LuaApiSignature> ParseSignatures(std::string_view owner, std::string_view name, std::string_view text)
		{
			if (text.empty())
				return {};
			Result<std::vector<LuaApiSignature>> signatures = LuaApiRegistry::ParseSignatures(text);
			MP_CORE_ASSERT(signatures.IsOk(), "Lua API {}.{}: {}", owner, name, signatures.IsOk() ? std::string() : signatures.GetError());
			return signatures.IsOk() ? std::move(signatures).GetValue() : std::vector<LuaApiSignature>();
		}

		void LockMetatables(lua_State* L, std::span<const std::string* const> registryNames, std::string_view luaName)
		{
			for (const std::string* registryName : registryNames)
			{
				if (luaL_getmetatable(L, registryName->c_str()) == LUA_TTABLE)
				{
					lua_pushlstring(L, luaName.data(), luaName.size());
					lua_setfield(L, -2, "__metatable");
					lua_pushlstring(L, luaName.data(), luaName.size());
					lua_setfield(L, -2, "__name");
				}
				lua_pop(L, 1);
			}
		}

		void PushReadOnlyTypeGuard(lua_State* L, std::string_view luaName)
		{
			lua_pushlstring(L, luaName.data(), luaName.size());
			lua_pushcclosure(L, &ReadOnlyTypeGuard, 1);
		}

		std::string Suggest(std::string_view name, const std::vector<std::string>& candidates)
		{
			const std::string* best = nullptr;
			size_t bestDistance = 3;
			for (const std::string& candidate : candidates)
			{
				const size_t distance = EditDistance(name, candidate);
				if (distance < bestDistance || (distance == bestDistance && best && candidate < *best))
				{
					best = &candidate;
					bestDistance = distance;
				}
			}
			if (!best || bestDistance > 2 || bestDistance >= name.size())
				return {};
			return fmt::format(" (did you mean '{}'?)", *best);
		}

	}

	LuaNamespaceBinder::LuaNamespaceBinder(LuaApiBinder& binder, std::string name, int membersRef)
		: m_Binder(binder), m_Name(std::move(name)), m_MembersRef(membersRef)
	{
	}

	lua_State* LuaNamespaceBinder::GetState() const
	{
		return m_Binder.GetState();
	}

	LuaNamespaceBinder& LuaNamespaceBinder::RawFunction(std::string_view name, std::string_view signatures, std::string_view description, lua_CFunction function)
	{
		const size_t member = Record(name, LuaApiKind::Function, signatures, {}, description, true);
		lua_pushcfunction(GetState(), function);
		StoreValue(name, member);
		return *this;
	}

	size_t LuaNamespaceBinder::Record(std::string_view name, LuaApiKind kind, std::string_view signatures, std::string_view type, std::string_view description, bool readOnly)
	{
		return m_Binder.RecordMember(m_Name, name, kind, signatures, type, description, readOnly);
	}

	void LuaNamespaceBinder::StoreValue(std::string_view name, size_t member)
	{
		lua_State* L = GetState();
		const LuaApiMember& info = m_Binder.GetRegistry().GetMembers()[member];
		const int value = lua_gettop(L);
		lua_rawgeti(L, LUA_REGISTRYINDEX, m_MembersRef);
		lua_createtable(L, 5, 0);
		lua_pushinteger(L, KindValue);
		lua_rawseti(L, -2, RecordKind);
		lua_pushvalue(L, value);
		lua_rawseti(L, -2, RecordValue);
		lua_pushinteger(L, static_cast<lua_Integer>(info.CoverageId));
		lua_rawseti(L, -2, RecordReadId);
		lua_setfield(L, -2, std::string(name).c_str());
		lua_settop(L, value - 1);
	}

	void LuaNamespaceBinder::StoreProperty(std::string_view name, size_t member, bool writable)
	{
		lua_State* L = GetState();
		const LuaApiMember& info = m_Binder.GetRegistry().GetMembers()[member];
		const int getter = lua_gettop(L) - (writable ? 1 : 0);
		lua_rawgeti(L, LUA_REGISTRYINDEX, m_MembersRef);
		lua_createtable(L, 5, 0);
		lua_pushinteger(L, KindProperty);
		lua_rawseti(L, -2, RecordKind);
		lua_pushvalue(L, getter);
		lua_rawseti(L, -2, RecordValue);
		if (writable)
		{
			lua_pushvalue(L, getter + 1);
			lua_rawseti(L, -2, RecordSetter);
			lua_pushinteger(L, static_cast<lua_Integer>(info.WriteCoverageId));
			lua_rawseti(L, -2, RecordWriteId);
		}
		lua_pushinteger(L, static_cast<lua_Integer>(info.CoverageId));
		lua_rawseti(L, -2, RecordReadId);
		lua_setfield(L, -2, std::string(name).c_str());
		lua_settop(L, getter - 1);
	}

	LuaApiBinder::LuaApiBinder(LuaContext& context)
		: m_Context(context)
	{
	}

	LuaNamespaceBinder LuaApiBinder::Namespace(std::string_view name, std::string_view description)
	{
		auto& namespaces = m_Context.GetBindingRefs();
		if (auto it = namespaces.find(std::string(name)); it != namespaces.end())
			return LuaNamespaceBinder(*this, std::string(name), it->second);

		GetRegistry().AddType(name, LuaApiTypeKind::Namespace, description);
		lua_State* L = GetState();
		lua_createtable(L, 0, 16);
		PushProxy(L, -1, name);
		m_Context.SetSandboxGlobal(std::string(name).c_str());
		const int membersRef = luaL_ref(L, LUA_REGISTRYINDEX);
		namespaces.emplace(std::string(name), membersRef);
		return LuaNamespaceBinder(*this, std::string(name), membersRef);
	}

	void LuaApiBinder::Enum(std::string_view name, std::string_view description, std::span<const std::pair<std::string_view, int64_t>> values)
	{
		LuaApiType& type = GetRegistry().AddType(name, LuaApiTypeKind::Enum, description);
		MP_CORE_ASSERT(type.EnumValues.empty(), "Lua enum '{}' is registered twice", name);
		for (const auto& [valueName, value] : values)
			type.EnumValues.emplace_back(std::string(valueName), value);
		const uint32_t coverageId = type.CoverageId;

		lua_State* L = GetState();
		lua_createtable(L, 0, static_cast<int>(values.size()));
		for (const auto& [valueName, value] : values)
		{
			lua_createtable(L, 5, 0);
			lua_pushinteger(L, KindValue);
			lua_rawseti(L, -2, RecordKind);
			lua_pushinteger(L, static_cast<lua_Integer>(value));
			lua_rawseti(L, -2, RecordValue);
			lua_pushinteger(L, static_cast<lua_Integer>(coverageId));
			lua_rawseti(L, -2, RecordReadId);
			lua_setfield(L, -2, std::string(valueName).c_str());
		}
		PushProxy(L, -1, name);
		m_Context.SetSandboxGlobal(std::string(name).c_str());
		const int membersRef = luaL_ref(L, LUA_REGISTRYINDEX);
		m_Context.GetBindingRefs().emplace(std::string(name), membersRef);
	}

	size_t LuaApiBinder::RecordMember(std::string_view owner, std::string_view name, LuaApiKind kind, std::string_view signatures, std::string_view type, std::string_view description, bool readOnly)
	{
		LuaApiMember member;
		member.Owner = std::string(owner);
		member.Name = std::string(name);
		member.Kind = kind;
		member.ReadOnly = readOnly;
		member.Signatures = LuaBinding::ParseSignatures(owner, name, signatures);
		member.Type = std::string(type);
		member.Description = std::string(description);
		return GetRegistry().AddMember(std::move(member));
	}

	void LuaApiBinder::PublishType(std::string_view name)
	{
		const std::string key(name);
		lua_getglobal(GetState(), key.c_str());
		m_Context.SetSandboxGlobal(key.c_str());
	}

	std::string LuaApiBinder::GetComponentTypeName(std::string_view component)
	{
		const LuaApiType* type = GetRegistry().FindType(component);
		return type && type->Kind != LuaApiTypeKind::Component ? fmt::format("{}Component", component) : std::string(component);
	}

	void LuaApiBinder::StoreComponentMethod(std::string_view component, std::string_view name)
	{
		SetComponentMethod(GetState(), component, name);
	}

}
