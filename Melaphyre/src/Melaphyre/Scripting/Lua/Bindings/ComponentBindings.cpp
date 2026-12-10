#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaComponentProxy.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"
#include "Melaphyre/Scripting/Lua/LuaValue.h"

namespace Melaphyre {

	namespace {

		constexpr const char* ComponentsKey = "@Components";             // type index + 1 -> metatable
		constexpr const char* ComponentMembersKey = "@ComponentMembers"; // type index + 1 -> members table

		struct ComponentProxy
		{
			entt::entity Handle = entt::null;
			uint32_t TypeIndex = 0;
		};

		const ComponentInfo& InfoOf(uint32_t typeIndex)
		{
			return *ComponentRegistry::GetAll()[typeIndex];
		}

		// The Script component's entries are owned by the scripting system while the scene runs: they
		// change through Entity:AddScript and behaviour:SetEnabled, not by assignment.
		bool IsScriptOwned(const ComponentInfo& component)
		{
			return component.TypeID == entt::type_hash<ScriptComponent>::value();
		}

		bool IsReadOnly(const ComponentInfo& component, const FieldInfo& field)
		{
			return field.HasFlag(FieldFlags::ReadOnly) || IsScriptOwned(component);
		}

		// The proxy at `index` when its metatable is `metatableIndex` (upvalue), else a Lua error.
		ComponentProxy& CheckProxy(lua_State* L, int index, int metatableIndex, std::string_view owner)
		{
			if (lua_type(L, index) != LUA_TUSERDATA || !lua_getmetatable(L, index) || !lua_rawequal(L, -1, metatableIndex))
				ScriptRaise(L, "{} member used on a {} value (call methods with ':')", owner, LuaTypeName(L, index));
			lua_pop(L, 1);
			return *static_cast<ComponentProxy*>(lua_touserdata(L, index));
		}

		// The component behind a proxy; raises when the entity or the component is gone. Null for a
		// component type without data (no fields).
		void* ResolveComponent(lua_State* L, const ComponentProxy& proxy, const ComponentInfo& info, Scene*& sceneOut)
		{
			Scene& scene = LuaContext::RequireScene(L, info.Name);
			Entity entity(proxy.Handle, &scene);
			if (!scene.IsValid(entity))
				ScriptRaise(L, "{}: attempt to use a component of a destroyed entity", info.Name);
			if (!info.Has(scene.GetRegistry(), proxy.Handle))
				ScriptRaise(L, "{} was removed from '{}'", info.Name, entity.GetName());
			sceneOut = &scene;
			return info.Get(scene.GetRegistry(), proxy.Handle);
		}

		std::vector<std::string> MemberNames(lua_State* L, int membersIndex)
		{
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

		constexpr std::string_view EntityKey = "entity"; // every component has it; pairs() lists the data fields only
		constexpr int MethodMember = -1;
		constexpr int EntityMember = -2;

		// Looks the key up in the members table (upvalue 1): pushes the method and returns MethodMember, or
		// returns the field index or EntityMember.
		int LookupMember(lua_State* L, const ComponentInfo& info, int keyIndex)
		{
			if (lua_type(L, keyIndex) != LUA_TSTRING)
				ScriptRaise(L, "{} has no member of type {}", info.Name, LuaTypeName(L, keyIndex));
			lua_pushvalue(L, keyIndex);
			const int type = lua_rawget(L, lua_upvalueindex(1));
			if (type == LUA_TFUNCTION)
				return MethodMember;
			if (type != LUA_TNUMBER)
			{
				const std::string_view key = LuaStringView(L, keyIndex);
				if (key == EntityKey)
				{
					lua_pop(L, 1);
					return EntityMember;
				}
				std::vector<std::string> names = MemberNames(L, lua_upvalueindex(1));
				names.emplace_back(EntityKey);
				ScriptRaise(L, "{} has no member '{}'{}", info.Name, key, LuaBinding::Suggest(key, names));
			}
			const int field = static_cast<int>(lua_tointeger(L, -1));
			lua_pop(L, 1);
			return field;
		}

		void RecordFieldCoverage(lua_State* L, int field, int slot)
		{
			LuaContext& context = LuaContext::From(L);
			if (!context.IsRecordingCoverage())
				return;
			lua_rawgeti(L, lua_upvalueindex(3), 2 * field + slot);
			if (lua_isinteger(L, -1))
				context.RecordCoverage(static_cast<uint32_t>(lua_tointeger(L, -1)));
			lua_pop(L, 1);
		}

		// __index(proxy, key). Upvalues: members, metatable, coverage ids, type index.
		int ComponentIndex(lua_State* L)
		{
			const ComponentInfo& info = InfoOf(static_cast<uint32_t>(lua_tointeger(L, lua_upvalueindex(4))));
			const ComponentProxy& proxy = CheckProxy(L, 1, lua_upvalueindex(2), info.Name);
			const int field = LookupMember(L, info, 2);
			if (field == MethodMember)
				return 1; // called with ':'
			Scene* scene = nullptr;
			const void* component = ResolveComponent(L, proxy, info, scene);
			if (field == EntityMember)
			{
				// Its coverage id follows the fields'.
				RecordFieldCoverage(L, static_cast<int>(info.Fields.size()), 1);
				LuaValueType entityType;
				entityType.Type = ValueType::Entity;
				LuaValue::Push(L, Value::Entity(Entity(proxy.Handle, scene).GetUUID()), entityType);
				return 1;
			}
			RecordFieldCoverage(L, field, 1);
			const FieldInfo& fieldInfo = info.Fields[static_cast<size_t>(field)];
			LuaValue::Push(L, fieldInfo.Get(component), LuaValueType::Of(fieldInfo));
			return 1;
		}

		// __newindex(proxy, key, value). Upvalues as ComponentIndex.
		int ComponentNewIndex(lua_State* L)
		{
			const ComponentInfo& info = InfoOf(static_cast<uint32_t>(lua_tointeger(L, lua_upvalueindex(4))));
			const ComponentProxy& proxy = CheckProxy(L, 1, lua_upvalueindex(2), info.Name);
			const int field = LookupMember(L, info, 2);
			const std::string_view key = LuaStringView(L, 2);
			if (field == MethodMember)
				ScriptRaise(L, "{}.{} is a method and cannot be assigned", info.Name, key);
			if (field == EntityMember)
				ScriptRaise(L, "{}.{} is read-only", info.Name, key);
			const FieldInfo& fieldInfo = info.Fields[static_cast<size_t>(field)];
			if (IsReadOnly(info, fieldInfo))
				ScriptRaise(L, "{}.{} is read-only", info.Name, key);
			// Converted first: the component pointer is used right after it is resolved (pools move).
			Result<Value> value = LuaValue::ToValue(L, 3, LuaValueType::Of(fieldInfo));
			if (value.IsError())
				ScriptRaise(L, "{}.{}: {}", info.Name, key, value.GetError());
			Scene* scene = nullptr;
			ResolveComponent(L, proxy, info, scene);
			// The scene's shared path: the running systems hear about the change.
			if (Result<void> set = scene->SetComponentField(Entity(proxy.Handle, scene), info, fieldInfo, *value); set.IsError())
				ScriptRaise(L, "{}.{}: {}", info.Name, key, set.GetError());
			RecordFieldCoverage(L, field, 2);
			return 0;
		}

		// A component method. Upvalues: type index, method index, coverage id, metatable.
		int ComponentMethod(lua_State* L)
		{
			const ComponentInfo& info = InfoOf(static_cast<uint32_t>(lua_tointeger(L, lua_upvalueindex(1))));
			const MethodInfo& method = info.Methods[static_cast<size_t>(lua_tointeger(L, lua_upvalueindex(2)))];
			LuaContext::From(L).RecordCoverage(static_cast<uint32_t>(lua_tointeger(L, lua_upvalueindex(3))));
			const ComponentProxy& proxy = CheckProxy(L, 1, lua_upvalueindex(4), fmt::format("{}:{}", info.Name, method.Name));
			Scene* scene = nullptr;
			ResolveComponent(L, proxy, info, scene);

			const int given = lua_gettop(L) - 1;
			if (given > static_cast<int>(method.Parameters.size()))
				ScriptRaise(L, "{}:{} takes {} argument(s), got {}", info.Name, method.Name, method.Parameters.size(), given);
			std::vector<Value> arguments;
			arguments.reserve(method.Parameters.size());
			for (size_t i = 0; i < method.Parameters.size(); i++)
			{
				if (static_cast<int>(i) >= given)
				{
					arguments.emplace_back();
					continue;
				}
				LuaValueType type;
				type.Type = method.Parameters[i].Type;
				Result<Value> argument = LuaValue::ToValue(L, static_cast<int>(i) + 2, type);
				if (argument.IsError())
					ScriptRaise(L, "{}:{} argument {} ({}): {}", info.Name, method.Name, i + 1, method.Parameters[i].Name, argument.GetError());
				arguments.push_back(std::move(argument).GetValue());
			}
			Result<Value> result = method.Invoke(*scene, proxy.Handle, arguments);
			if (result.IsError())
				ScriptRaise(L, "{}:{}: {}", info.Name, method.Name, result.GetError());
			if (method.ReturnType == ValueType::None)
				return 0;
			LuaValueType type;
			type.Type = method.ReturnType;
			LuaValue::Push(L, *result, type);
			return 1;
		}

		int ComponentEquals(lua_State* L)
		{
			if (!lua_getmetatable(L, 1) || !lua_getmetatable(L, 2) || !lua_rawequal(L, -1, -2))
			{
				lua_pushboolean(L, 0);
				return 1;
			}
			const auto* a = static_cast<const ComponentProxy*>(lua_touserdata(L, 1));
			const auto* b = static_cast<const ComponentProxy*>(lua_touserdata(L, 2));
			lua_pushboolean(L, a->Handle == b->Handle && a->TypeIndex == b->TypeIndex);
			return 1;
		}

		// Upvalue: the component name.
		int ComponentToString(lua_State* L)
		{
			const std::string_view name = LuaStringView(L, lua_upvalueindex(1));
			const auto* proxy = static_cast<const ComponentProxy*>(lua_touserdata(L, 1));
			Scene* scene = LuaContext::From(L).GetScene();
			Entity entity = proxy && scene ? Entity(proxy->Handle, scene) : Entity();
			const std::string text = scene && scene->IsValid(entity) ? fmt::format("{}(entity '{}')", name, entity.GetName()) : fmt::format("{}(destroyed entity)", name);
			lua_pushlstring(L, text.data(), text.size());
			return 1;
		}

		// The __pairs iterator: (proxy, key) -> next member name and its value. Upvalue: members.
		int ComponentNext(lua_State* L)
		{
			lua_settop(L, 2);
			if (!lua_next(L, lua_upvalueindex(1)))
				return 0;
			lua_pop(L, 1);
			lua_pushvalue(L, -1);
			lua_gettable(L, 1); // through __index: fields read their current value
			return 2;
		}

		int ComponentPairs(lua_State* L)
		{
			lua_pushvalue(L, lua_upvalueindex(1));
			lua_pushcclosure(L, &ComponentNext, 1);
			lua_pushvalue(L, 1);
			lua_pushnil(L);
			return 3;
		}

		std::string MethodSignature(const MethodInfo& method)
		{
			std::string signature = "(";
			for (size_t i = 0; i < method.Parameters.size(); i++)
			{
				if (i > 0)
					signature += ", ";
				// A parameter without a type (ValueType::None) takes any value, such as a message's data.
				const MethodParameter& parameter = method.Parameters[i];
				const std::string type = parameter.Type == ValueType::None ? std::string("any") : LuaTypeOfField(parameter.Type, ValueType::None, AssetType::None, nullptr);
				signature += fmt::format("{}: {}", parameter.Name, type);
			}
			signature += ")";
			if (method.ReturnType != ValueType::None)
				signature += ": " + LuaTypeOfField(method.ReturnType, ValueType::None, AssetType::None, nullptr);
			return signature;
		}

		std::string FieldDescription(const ComponentInfo& component, const FieldInfo& field)
		{
			std::string description = field.Tooltip.empty() ? fmt::format("{} ({}).", field.DisplayName, field.Name) : field.Tooltip + ".";
			if (field.Min || field.Max)
				description += fmt::format(" Range [{}, {}].", field.Min ? fmt::format("{}", *field.Min) : "-inf", field.Max ? fmt::format("{}", *field.Max) : "inf");
			if (IsScriptOwned(component))
				description += " Read-only from scripts: use Entity:AddScript and behaviour:SetEnabled.";
			return description;
		}

		void BindComponent(LuaApiBinder& binder, uint32_t typeIndex, const ComponentInfo& info, int componentsIndex, int membersIndex)
		{
			lua_State* L = binder.GetState();
			LuaApiRegistry& registry = binder.GetRegistry();
			// A component whose name is already a Lua type or namespace (Transform, Camera) is documented
			// as <Name>Component; GetComponent still takes the component name.
			const std::string typeName = binder.GetComponentTypeName(info.Name);
			registry.AddType(typeName, LuaApiTypeKind::Component, info.Description.empty() ? fmt::format("The {} component.", info.DisplayName) : info.Description);

			lua_createtable(L, 0, static_cast<int>(info.Fields.size() + info.Methods.size()));
			const int members = lua_gettop(L);
			lua_createtable(L, static_cast<int>(info.Fields.size()) * 2, 0);
			const int coverage = lua_gettop(L);
			lua_createtable(L, 0, 8);
			const int metatable = lua_gettop(L);

			for (size_t i = 0; i < info.Fields.size(); i++)
			{
				const FieldInfo& field = info.Fields[i];
				const std::string name = ToLuaFieldName(field.Name);
				const std::string type = LuaTypeOfField(field);
				const size_t member = binder.RecordMember(typeName, name, LuaApiKind::Property, {}, type, FieldDescription(info, field), IsReadOnly(info, field));
				const LuaApiMember& recorded = registry.GetMembers()[member];
				lua_pushinteger(L, static_cast<lua_Integer>(i));
				lua_setfield(L, members, name.c_str());
				lua_pushinteger(L, static_cast<lua_Integer>(recorded.CoverageId));
				lua_rawseti(L, coverage, static_cast<lua_Integer>(2 * i + 1));
				if (recorded.WriteCoverageId != NoCoverageId)
				{
					lua_pushinteger(L, static_cast<lua_Integer>(recorded.WriteCoverageId));
					lua_rawseti(L, coverage, static_cast<lua_Integer>(2 * i + 2));
				}
			}
			const size_t entityMember = binder.RecordMember(typeName, std::string(EntityKey), LuaApiKind::Property, {}, "Entity", "The entity the component belongs to.", true);
			lua_pushinteger(L, static_cast<lua_Integer>(registry.GetMembers()[entityMember].CoverageId));
			lua_rawseti(L, coverage, static_cast<lua_Integer>(2 * info.Fields.size() + 1));
			for (size_t i = 0; i < info.Methods.size(); i++)
			{
				const MethodInfo& method = info.Methods[i];
				const std::string description = method.Description.empty() ? fmt::format("{}.{}.", info.Name, method.Name) : method.Description;
				const size_t member = binder.RecordMember(typeName, method.Name, LuaApiKind::Method, MethodSignature(method), {}, description, true);
				lua_pushinteger(L, static_cast<lua_Integer>(typeIndex));
				lua_pushinteger(L, static_cast<lua_Integer>(i));
				lua_pushinteger(L, static_cast<lua_Integer>(registry.GetMembers()[member].CoverageId));
				lua_pushvalue(L, metatable);
				lua_pushcclosure(L, &ComponentMethod, 4);
				lua_setfield(L, members, method.Name.c_str());
			}

			for (auto [name, function] : { std::pair{ "__index", &ComponentIndex }, std::pair{ "__newindex", &ComponentNewIndex } })
			{
				lua_pushvalue(L, members);
				lua_pushvalue(L, metatable);
				lua_pushvalue(L, coverage);
				lua_pushinteger(L, static_cast<lua_Integer>(typeIndex));
				lua_pushcclosure(L, function, 4);
				lua_setfield(L, metatable, name);
			}
			lua_pushcfunction(L, &ComponentEquals);
			lua_setfield(L, metatable, "__eq");
			lua_pushstring(L, typeName.c_str());
			lua_pushcclosure(L, &ComponentToString, 1);
			lua_setfield(L, metatable, "__tostring");
			lua_pushvalue(L, members);
			lua_pushcclosure(L, &ComponentPairs, 1);
			lua_setfield(L, metatable, "__pairs");
			lua_pushstring(L, typeName.c_str());
			lua_setfield(L, metatable, "__name");
			lua_pushstring(L, typeName.c_str());
			lua_setfield(L, metatable, "__metatable");

			lua_rawseti(L, componentsIndex, static_cast<lua_Integer>(typeIndex) + 1);
			lua_pop(L, 1);
			lua_rawseti(L, membersIndex, static_cast<lua_Integer>(typeIndex) + 1);
		}

		// The members table of component `typeIndex` on top of the stack.
		void PushMembers(lua_State* L, uint32_t typeIndex)
		{
			const auto& bindings = LuaContext::From(L).GetBindingRefs();
			const auto members = bindings.find(ComponentMembersKey);
			MP_CORE_ASSERT(members != bindings.end(), "component bindings are not registered");
			lua_rawgeti(L, LUA_REGISTRYINDEX, members->second);
			lua_rawgeti(L, -1, static_cast<lua_Integer>(typeIndex) + 1);
			lua_remove(L, -2);
		}

	}

	bool IsScriptableComponent(const ComponentInfo& component)
	{
		return !component.HasFlag(ComponentFlags::Hidden);
	}

	uint32_t RequireComponentType(lua_State* L, std::string_view name)
	{
		const auto& components = ComponentRegistry::GetAll();
		for (uint32_t i = 0; i < components.size(); i++)
		{
			if (components[i]->Name != name)
				continue;
			if (!IsScriptableComponent(*components[i]))
				ScriptRaise(L, "the {} component is not available to scripts", name);
			return i;
		}
		// Names for the suggestion only when the lookup failed: this runs on every component access.
		std::vector<std::string> names;
		for (const ComponentInfo* component : components)
		{
			if (IsScriptableComponent(*component))
				names.push_back(component->Name);
		}
		ScriptRaise(L, "unknown component '{}'{}", name, LuaBinding::Suggest(name, names));
	}

	void SetComponentMethod(lua_State* L, std::string_view component, std::string_view name)
	{
		const int function = lua_gettop(L);
		const uint32_t typeIndex = RequireComponentType(L, component);
		PushMembers(L, typeIndex);
		MP_CORE_ASSERT(lua_type(L, -1) == LUA_TTABLE, "component '{}' has no Lua bindings", component);
		lua_pushlstring(L, name.data(), name.size());
		[[maybe_unused]] const int existing = lua_rawget(L, -2);
		MP_CORE_ASSERT(existing == LUA_TNIL, "{} already has a member '{}'", component, name);
		lua_pop(L, 1);
		lua_pushlstring(L, name.data(), name.size());
		lua_pushvalue(L, function);
		lua_rawset(L, -3);
		lua_settop(L, function - 1);
	}

	Entity ResolveComponentProxy(lua_State* L, int index, std::string_view component, std::string_view what)
	{
		index = lua_absindex(L, index);
		const uint32_t typeIndex = RequireComponentType(L, component);
		bool matches = false;
		if (lua_type(L, index) == LUA_TUSERDATA && lua_getmetatable(L, index))
		{
			const auto& bindings = LuaContext::From(L).GetBindingRefs();
			const auto components = bindings.find(ComponentsKey);
			MP_CORE_ASSERT(components != bindings.end(), "component bindings are not registered");
			lua_rawgeti(L, LUA_REGISTRYINDEX, components->second);
			lua_rawgeti(L, -1, static_cast<lua_Integer>(typeIndex) + 1);
			matches = lua_rawequal(L, -1, -3) != 0;
			lua_pop(L, 3);
		}
		if (!matches)
			ScriptRaise(L, "{} is a {} method: call it with ':' on a {} component (got {})", what, component, component, LuaTypeName(L, index));
		const auto& proxy = *static_cast<const ComponentProxy*>(lua_touserdata(L, index));
		Scene* scene = nullptr;
		ResolveComponent(L, proxy, InfoOf(typeIndex), scene);
		return Entity(proxy.Handle, scene);
	}

	void PushComponentProxy(lua_State* L, entt::entity entity, uint32_t typeIndex)
	{
		auto* proxy = static_cast<ComponentProxy*>(lua_newuserdatauv(L, sizeof(ComponentProxy), 0));
		proxy->Handle = entity;
		proxy->TypeIndex = typeIndex;
		const auto& bindings = LuaContext::From(L).GetBindingRefs();
		auto components = bindings.find(ComponentsKey);
		MP_CORE_ASSERT(components != bindings.end(), "component bindings are not registered");
		lua_rawgeti(L, LUA_REGISTRYINDEX, components->second);
		lua_rawgeti(L, -1, static_cast<lua_Integer>(typeIndex) + 1);
		lua_setmetatable(L, -3);
		lua_pop(L, 1);
	}

	std::string ToLuaFieldName(std::string_view name)
	{
		std::string result(name);
		size_t upper = 0;
		while (upper < result.size() && result[upper] >= 'A' && result[upper] <= 'Z')
			upper++;
		// The last capital of a leading acronym starts the next word: SSAOEnabled -> ssaoEnabled.
		size_t lowered = upper;
		if (upper > 1 && upper < result.size() && result[upper] >= 'a' && result[upper] <= 'z')
			lowered = upper - 1;
		for (size_t i = 0; i < lowered; i++)
			result[i] = static_cast<char>(result[i] - 'A' + 'a');
		return result;
	}

	std::string LuaTypeOfField(ValueType type, ValueType elementType, AssetType assetFilter, const std::vector<std::string>* enumNames)
	{
		switch (type)
		{
			case ValueType::None: return "nil";
			case ValueType::Bool: return "boolean";
			case ValueType::Int: return "integer";
			case ValueType::Float: return "number";
			case ValueType::String: return "string";
			case ValueType::Vec2: return "Vec2";
			case ValueType::Vec3: return "Vec3";
			case ValueType::Vec4: return "Vec4";
			case ValueType::Quat: return "Quat";
			case ValueType::Color3:
			case ValueType::Color4: return "Color";
			case ValueType::Enum:
			{
				if (!enumNames || enumNames->empty())
					return "string";
				std::string literals;
				for (const std::string& name : *enumNames)
					literals += (literals.empty() ? "\"" : "|\"") + name + "\"";
				return literals;
			}
			case ValueType::Entity: return "Entity|nil";
			case ValueType::Asset: return assetFilter == AssetType::Material ? "Material|nil" : "Asset|nil";
			case ValueType::Array:
			{
				const std::string element = elementType == ValueType::None ? std::string("any") : LuaTypeOfField(elementType, ValueType::None, assetFilter, enumNames);
				return element.find('|') != std::string::npos ? fmt::format("({})[]", element) : element + "[]";
			}
			case ValueType::Map: return "table<string, any>";
		}
		return "any";
	}

	std::string LuaTypeOfField(const FieldInfo& field)
	{
		if (field.Type != ValueType::Array || field.ElementType != ValueType::Map || field.ElementFields.empty())
			return LuaTypeOfField(field.Type, field.ElementType, field.AssetFilter, field.EnumNames.empty() ? nullptr : &field.EnumNames);
		std::string record = "{ ";
		for (size_t i = 0; i < field.ElementFields.size(); i++)
		{
			const FieldInfo& key = field.ElementFields[i];
			record += fmt::format("{}{}: {}", i > 0 ? ", " : "", key.Name, LuaTypeOfField(key));
		}
		return record + " }[]";
	}

	void RegisterComponentBindings(LuaApiBinder& binder)
	{
		lua_State* L = binder.GetState();
		const auto& components = ComponentRegistry::GetAll();
		lua_createtable(L, static_cast<int>(components.size()), 0);
		const int componentsIndex = lua_gettop(L);
		lua_createtable(L, static_cast<int>(components.size()), 0);
		const int membersIndex = lua_gettop(L);
		for (uint32_t i = 0; i < components.size(); i++)
		{
			if (IsScriptableComponent(*components[i]))
				BindComponent(binder, i, *components[i], componentsIndex, membersIndex);
			else
			{
				lua_pushboolean(L, 0);
				lua_rawseti(L, componentsIndex, static_cast<lua_Integer>(i) + 1);
			}
		}
		auto& bindings = binder.GetContext().GetBindingRefs();
		bindings[ComponentMembersKey] = luaL_ref(L, LUA_REGISTRYINDEX);
		bindings[ComponentsKey] = luaL_ref(L, LUA_REGISTRYINDEX);
	}

}
