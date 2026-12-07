#include "mppch.h"
#include "ScriptClass.h"

#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaModuleLoader.h"
#include "Melaphyre/Scripting/Lua/LuaValue.h"
#include "Melaphyre/Scripting/ScriptAssetProvider.h"

namespace Melaphyre {

	namespace {

		// Engine methods every instance has (Methods table); a class may not shadow them.
		constexpr std::string_view BehaviourMethodNames[] = { "StartCoroutine", "StopCoroutine", "StopAllCoroutines", "IsEnabled", "SetEnabled" };

		constexpr std::string_view LongFormKeys[] = {
			"type", "default", "min", "max", "step", "tooltip", "displayName", "category", "order", "hidden", "readOnly", "values", "elementType", "assetType"
		};

		bool IsIdentifier(std::string_view name)
		{
			if (name.empty() || (name[0] >= '0' && name[0] <= '9'))
				return false;
			for (const char character : name)
			{
				const bool valid = (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') || character == '_';
				if (!valid)
					return false;
			}
			return true;
		}

		std::optional<ValueType> ParseTypeName(std::string_view name, AssetType& assetFilter)
		{
			static constexpr std::pair<std::string_view, ValueType> Types[] = {
				{ "Bool", ValueType::Bool },
				{ "Int", ValueType::Int },
				{ "Float", ValueType::Float },
				{ "String", ValueType::String },
				{ "Vec2", ValueType::Vec2 },
				{ "Vec3", ValueType::Vec3 },
				{ "Vec4", ValueType::Vec4 },
				{ "Quat", ValueType::Quat },
				{ "Color", ValueType::Color4 },
				{ "Color3", ValueType::Color3 },
				{ "Color4", ValueType::Color4 },
				{ "Entity", ValueType::Entity },
				{ "Enum", ValueType::Enum },
				{ "Array", ValueType::Array },
				{ "Asset", ValueType::Asset },
			};
			for (const auto& [typeName, type] : Types)
			{
				if (typeName == name)
					return type;
			}
			if (std::optional<AssetType> asset = AssetTypeFromString(name); asset && *asset != AssetType::None)
			{
				assetFilter = *asset;
				return ValueType::Asset;
			}
			return std::nullopt;
		}

		// Types of the short form (`speed = 5`): the value's own type.
		std::optional<ValueType> InferType(lua_State* L, int index)
		{
			switch (lua_type(L, index))
			{
				case LUA_TBOOLEAN: return ValueType::Bool;
				case LUA_TNUMBER: return ValueType::Float; // numbers are Float unless declared Int
				case LUA_TSTRING: return ValueType::String;
				case LUA_TUSERDATA:
				{
					Result<Value> value = LuaValue::ToValue(L, index);
					if (value.IsError())
						return std::nullopt;
					switch (value->GetType())
					{
						case ValueType::Vec2:
						case ValueType::Vec3:
						case ValueType::Vec4:
						case ValueType::Quat:
						case ValueType::Color4: return value->GetType();
						default: return std::nullopt;
					}
				}
				default: return std::nullopt;
			}
		}

		Value DefaultFor(ValueType type, AssetType assetFilter)
		{
			switch (type)
			{
				case ValueType::Bool: return Value::Bool(false);
				case ValueType::Int: return Value::Int(0);
				case ValueType::Float: return Value::Float(0.0);
				case ValueType::String: return Value::String("");
				case ValueType::Vec2: return Value::Vec2(glm::vec2(0.0f));
				case ValueType::Vec3: return Value::Vec3(glm::vec3(0.0f));
				case ValueType::Vec4: return Value::Vec4(glm::vec4(0.0f));
				case ValueType::Quat: return Value::Quat(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
				case ValueType::Color3: return Value::Color3(glm::vec3(1.0f));
				case ValueType::Color4: return Value::Color4(glm::vec4(1.0f));
				case ValueType::Entity: return Value::Entity(0);
				case ValueType::Enum: return Value::Enum(0);
				case ValueType::Array: return Value::Array();
				case ValueType::Asset: return Value::Asset(0, assetFilter);
				default: return Value();
			}
		}

		// Pushes t[key] (raw: Properties tables are script data).
		int RawField(lua_State* L, int table, const char* key)
		{
			lua_pushstring(L, key);
			return lua_rawget(L, table);
		}

		std::optional<double> OptionalNumber(lua_State* L, int table, const char* key, std::string_view property)
		{
			const int type = RawField(L, table, key);
			std::optional<double> result;
			if (type == LUA_TNUMBER)
				result = lua_tonumber(L, -1);
			else if (type != LUA_TNIL)
				ScriptRaise(L, "property '{}': {} must be a number (got {})", property, key, LuaTypeName(L, -1));
			lua_pop(L, 1);
			return result;
		}

		std::string OptionalString(lua_State* L, int table, const char* key, std::string_view property)
		{
			const int type = RawField(L, table, key);
			std::string result;
			if (type == LUA_TSTRING)
				result = std::string(LuaStringView(L, -1));
			else if (type != LUA_TNIL)
				ScriptRaise(L, "property '{}': {} must be a string (got {})", property, key, LuaTypeName(L, -1));
			lua_pop(L, 1);
			return result;
		}

		bool OptionalBool(lua_State* L, int table, const char* key, std::string_view property)
		{
			const int type = RawField(L, table, key);
			bool result = false;
			if (type == LUA_TBOOLEAN)
				result = lua_toboolean(L, -1) != 0;
			else if (type != LUA_TNIL)
				ScriptRaise(L, "property '{}': {} must be a boolean (got {})", property, key, LuaTypeName(L, -1));
			lua_pop(L, 1);
			return result;
		}

		Value ConvertDefault(lua_State* L, int index, const ScriptPropertyInfo& property)
		{
			if (property.Type == ValueType::Entity && !lua_isnil(L, index))
				ScriptRaise(L, "property '{}': Entity properties have no default (they are set in the scene)", property.Name);
			Result<Value> value = LuaValue::ToValue(L, index, LuaValueType::Of(property));
			if (value.IsError())
				ScriptRaise(L, "property '{}': default: {}", property.Name, value.GetError());
			return std::move(value).GetValue();
		}

		ScriptPropertyInfo ParseLongForm(lua_State* L, int table, const std::string& name, std::vector<std::string>& warnings)
		{
			ScriptPropertyInfo property;
			property.Name = name;

			// Unknown keys are reported, not fatal: a typo should not stop the game.
			lua_pushnil(L);
			while (lua_next(L, table))
			{
				lua_pop(L, 1);
				const std::string_view key = LuaStringView(L, -1);
				if (lua_type(L, -1) != LUA_TSTRING || std::find(std::begin(LongFormKeys), std::end(LongFormKeys), key) == std::end(LongFormKeys))
					warnings.push_back(fmt::format("property '{}': unknown key '{}' ignored", name, lua_type(L, -1) == LUA_TSTRING ? std::string(key) : LuaTypeName(L, -1)));
			}

			const std::string typeName = OptionalString(L, table, "type", name);
			const std::string assetTypeName = OptionalString(L, table, "assetType", name);
			if (!assetTypeName.empty())
			{
				std::optional<AssetType> assetType = AssetTypeFromString(assetTypeName);
				if (!assetType || *assetType == AssetType::None)
					ScriptRaise(L, "property '{}': unknown assetType '{}'", name, assetTypeName);
				property.AssetFilter = *assetType;
			}

			const int defaultType = RawField(L, table, "default");
			const int defaultIndex = lua_gettop(L);
			if (!typeName.empty())
			{
				std::optional<ValueType> type = ParseTypeName(typeName, property.AssetFilter);
				if (!type)
					ScriptRaise(L, "property '{}': unknown type '{}'", name, typeName);
				property.Type = *type;
			}
			else if (defaultType != LUA_TNIL)
			{
				std::optional<ValueType> type = InferType(L, defaultIndex);
				if (!type)
					ScriptRaise(L, "property '{}': cannot infer the type of a {} default; add type = \"...\"", name, LuaTypeName(L, defaultIndex));
				property.Type = *type;
			}
			else
				ScriptRaise(L, "property '{}' needs a type or a default", name);

			if (property.Type == ValueType::Enum)
			{
				if (RawField(L, table, "values") != LUA_TTABLE)
					ScriptRaise(L, "property '{}': Enum properties need values = {{ \"A\", \"B\", ... }}", name);
				const int values = lua_gettop(L);
				const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, values));
				for (lua_Integer i = 1; i <= count; i++)
				{
					if (lua_rawgeti(L, values, i) != LUA_TSTRING)
						ScriptRaise(L, "property '{}': values[{}] must be a string", name, i);
					std::string value(LuaStringView(L, -1));
					if (std::find(property.EnumNames.begin(), property.EnumNames.end(), value) != property.EnumNames.end())
						ScriptRaise(L, "property '{}': value '{}' is listed twice", name, value);
					property.EnumNames.push_back(std::move(value));
					lua_pop(L, 1);
				}
				if (property.EnumNames.empty())
					ScriptRaise(L, "property '{}': values must not be empty", name);
				lua_pop(L, 1);
			}
			if (property.Type == ValueType::Array)
			{
				const std::string elementName = OptionalString(L, table, "elementType", name);
				if (elementName.empty())
					ScriptRaise(L, "property '{}': Array properties need elementType = \"...\"", name);
				AssetType elementAsset = property.AssetFilter;
				std::optional<ValueType> elementType = ParseTypeName(elementName, elementAsset);
				if (!elementType)
					ScriptRaise(L, "property '{}': unknown elementType '{}'", name, elementName);
				if (*elementType == ValueType::Array || *elementType == ValueType::Enum)
					ScriptRaise(L, "property '{}': arrays of {} are not supported", name, elementName);
				property.ElementType = *elementType;
				property.AssetFilter = elementAsset;
			}

			property.Min = OptionalNumber(L, table, "min", name);
			property.Max = OptionalNumber(L, table, "max", name);
			property.Step = OptionalNumber(L, table, "step", name);
			if (property.Min && property.Max && *property.Min > *property.Max)
				ScriptRaise(L, "property '{}': min ({}) is greater than max ({})", name, *property.Min, *property.Max);
			if (property.Step && *property.Step < 0.0)
				ScriptRaise(L, "property '{}': step must not be negative", name);
			property.Tooltip = OptionalString(L, table, "tooltip", name);
			property.DisplayName = OptionalString(L, table, "displayName", name);
			property.Category = OptionalString(L, table, "category", name);
			property.Hidden = OptionalBool(L, table, "hidden", name);
			property.ReadOnly = OptionalBool(L, table, "readOnly", name);
			if (std::optional<double> order = OptionalNumber(L, table, "order", name))
			{
				if (*order != std::floor(*order) || std::abs(*order) > 1e15)
					ScriptRaise(L, "property '{}': order must be an integer", name);
				property.Order = static_cast<int64_t>(*order);
			}

			if (defaultType == LUA_TNIL)
				property.Default = DefaultFor(property.Type, property.AssetFilter);
			else
				property.Default = ConvertDefault(L, defaultIndex, property);
			lua_pop(L, 1); // default

			if (property.Default.IsNumber() && (property.Min || property.Max))
			{
				const double number = property.Default.ToFloat().ValueOr(0.0);
				if ((property.Min && number < *property.Min) || (property.Max && number > *property.Max))
					ScriptRaise(L, "property '{}': default ({}) is outside [{}, {}]", name, number, property.Min.value_or(-INFINITY), property.Max.value_or(INFINITY));
			}
			return property;
		}

		// Inspector order: explicit `order` values, then alphabetical (Lua tables keep no declaration order).
		bool PropertyOrder(const ScriptPropertyInfo& a, const ScriptPropertyInfo& b)
		{
			return a.Order != b.Order ? a.Order < b.Order : a.Name < b.Name;
		}

		void ParseProperties(lua_State* L, int table, ScriptPropertySchema& schema, std::vector<std::string>& warnings)
		{
			lua_pushnil(L);
			while (lua_next(L, table))
			{
				const int value = lua_gettop(L);
				if (lua_type(L, value - 1) != LUA_TSTRING)
					ScriptRaise(L, "Properties keys must be names (found a {} key)", LuaTypeName(L, value - 1));
				const std::string name(LuaStringView(L, value - 1));
				if (!IsIdentifier(name))
					ScriptRaise(L, "property '{}': names must be identifiers", name);
				if (ScriptClass::IsReservedName(name))
					ScriptRaise(L, "property '{}': the name is reserved by the engine", name);

				ScriptPropertyInfo property;
				if (lua_type(L, value) == LUA_TTABLE)
					property = ParseLongForm(L, value, name, warnings);
				else
				{
					std::optional<ValueType> type = InferType(L, value);
					if (!type)
						ScriptRaise(L, "property '{}': a {} value is not a property; use the long form {{ type = ..., default = ... }}", name, LuaTypeName(L, value));
					property.Name = name;
					property.Type = *type;
					property.Default = ConvertDefault(L, value, property);
				}
				if (property.DisplayName.empty())
					property.DisplayName = ScriptPropertyDisplayName(name);
				schema.Properties.push_back(std::move(property));
				lua_settop(L, value - 1);
			}
			std::sort(schema.Properties.begin(), schema.Properties.end(), &PropertyOrder);
		}

	}

	ScriptClass::ScriptClass(PrivateTag, LuaContext& context, const ScriptSource& source)
		: m_Context(context), m_Name(ClassNameFromPath(source.Path)), m_Path(source.Path), m_Handle(source.Handle)
	{
		m_MethodRefs.fill(LUA_NOREF);
		m_ProfileScopes.fill(NoProfileScope);
	}

	ScriptClass::~ScriptClass()
	{
		lua_State* L = m_Context.GetState();
		for (int ref : m_MethodRefs)
			luaL_unref(L, LUA_REGISTRYINDEX, ref);
		luaL_unref(L, LUA_REGISTRYINDEX, m_ClassRef);
		luaL_unref(L, LUA_REGISTRYINDEX, m_MethodsRef);
		luaL_unref(L, LUA_REGISTRYINDEX, m_InstanceMetatableRef);
	}

	Scope<ScriptClass> ScriptClass::Load(LuaContext& context, const ScriptSource& source, ScriptError& error, std::string* returnedType)
	{
		MP_PROFILE_FUNCTION();

		Scope<ScriptClass> scriptClass = CreateScope<ScriptClass>(PrivateTag(), context, source);
		const bool loaded = context.ProtectedInvoke([&](lua_State* L) -> int {
			LuaModuleLoader::OwnerScope owner(context.GetModules(), source.Handle);
			{
				LuaContext::DefinitionScope definition(context, source.Path);
				context.LoadChunk(L, source.Source, source.Path);
				lua_call(L, 0, 1);
			}
			if (!lua_istable(L, -1))
			{
				if (returnedType)
					*returnedType = LuaTypeName(L, -1);
				ScriptRaise(L, "{} must return a behaviour table (got {}); scripts that return something else are modules for require", source.Path, LuaTypeName(L, -1));
			}
			scriptClass->Initialize(lua_gettop(L));
			return 0;
		}, error, 0, context.GetSpecification().Settings.DefinitionBudget);
		if (!loaded)
		{
			if (error.File.empty())
				error.File = source.Path;
			return nullptr;
		}
		scriptClass->m_Dependencies = context.GetModules().GetDependencies(source.Handle);
		return scriptClass;
	}

	void ScriptClass::Initialize(int classIndex)
	{
		lua_State* L = m_Context.GetState();

		for (size_t i = 0; i < static_cast<size_t>(ScriptMethod::Count); i++)
		{
			const std::string name(ScriptMethodName(static_cast<ScriptMethod>(i)));
			const int type = lua_getfield(L, classIndex, name.c_str());
			if (type == LUA_TFUNCTION)
				m_MethodRefs[i] = luaL_ref(L, LUA_REGISTRYINDEX);
			else if (type == LUA_TNIL)
				lua_pop(L, 1);
			else
				ScriptRaise(L, "{}.{} must be a function (got {})", m_Name, name, LuaTypeName(L, -1));
		}

		for (std::string_view method : BehaviourMethodNames)
		{
			const std::string name(method);
			if (lua_getfield(L, classIndex, name.c_str()) != LUA_TNIL)
				ScriptRaise(L, "{} defines '{}', which is an engine method of behaviours; choose another name", m_Name, name);
			lua_pop(L, 1);
		}

		const int propertiesType = lua_getfield(L, classIndex, "Properties");
		if (propertiesType == LUA_TTABLE)
			ParseProperties(L, lua_gettop(L), m_Schema, m_Warnings);
		else if (propertiesType != LUA_TNIL)
			ScriptRaise(L, "{}.Properties must be a table (got {})", m_Name, LuaTypeName(L, -1));
		lua_pop(L, 1);

		// Methods: the engine's behaviour methods, falling back to the class.
		lua_createtable(L, 0, static_cast<int>(std::size(BehaviourMethodNames)));
		const int methods = lua_gettop(L);
		auto& bindings = m_Context.GetBindingRefs();
		if (auto prototype = bindings.find("@Behaviour"); prototype != bindings.end())
		{
			lua_rawgeti(L, LUA_REGISTRYINDEX, prototype->second);
			lua_pushnil(L);
			while (lua_next(L, -2))
			{
				lua_pushvalue(L, -2);
				lua_insert(L, -2);
				lua_rawset(L, methods);
			}
			lua_pop(L, 1);
		}
		lua_createtable(L, 0, 1);
		lua_pushvalue(L, classIndex);
		lua_setfield(L, -2, "__index");
		lua_setmetatable(L, methods);

		lua_createtable(L, 0, 3);
		lua_pushvalue(L, methods);
		lua_setfield(L, -2, "__index");
		lua_pushlstring(L, m_Name.data(), m_Name.size());
		lua_setfield(L, -2, "__name");
		lua_pushlstring(L, m_Name.data(), m_Name.size());
		lua_setfield(L, -2, "__metatable");
		m_InstanceMetatableRef = luaL_ref(L, LUA_REGISTRYINDEX);
		m_MethodsRef = luaL_ref(L, LUA_REGISTRYINDEX);

		lua_pushvalue(L, classIndex);
		m_ClassRef = luaL_ref(L, LUA_REGISTRYINDEX);
	}

	ProfileScopeId ScriptClass::GetProfileScope(ScriptMethod method) const
	{
		ProfileScopeId& scope = m_ProfileScopes[static_cast<size_t>(method)];
		if (scope == NoProfileScope)
			scope = Profiler::RegisterScope(fmt::format("{}.{}", m_Name, ScriptMethodName(method)), ProfileCategory::Scripts, ProfileScopeKind::Script, m_Path);
		return scope;
	}

	ProfileScopeId ScriptClass::GetCoroutineProfileScope() const
	{
		ProfileScopeId& scope = m_ProfileScopes.back();
		if (scope == NoProfileScope)
			scope = Profiler::RegisterScope(fmt::format("{}.Coroutine", m_Name), ProfileCategory::Scripts, ProfileScopeKind::Script, m_Path);
		return scope;
	}

	ProfileScopeId ScriptClass::GetMessageProfileScope(std::string_view message) const
	{
		const auto it = m_MessageProfileScopes.find(std::string(message));
		if (it != m_MessageProfileScopes.end())
			return it->second;
		const ProfileScopeId scope = Profiler::RegisterScope(fmt::format("{}.{}", m_Name, message), ProfileCategory::Scripts, ProfileScopeKind::Script, m_Path);
		m_MessageProfileScopes.emplace(std::string(message), scope);
		return scope;
	}

	std::vector<std::string> ScriptClass::GetImplementedMethods() const
	{
		std::vector<std::string> methods;
		for (size_t i = 0; i < static_cast<size_t>(ScriptMethod::Count); i++)
		{
			if (m_MethodRefs[i] >= 0)
				methods.emplace_back(ScriptMethodName(static_cast<ScriptMethod>(i)));
		}
		return methods;
	}

	std::string ScriptClass::ClassNameFromPath(std::string_view path)
	{
		const size_t slash = path.find_last_of("/\\");
		if (slash != std::string_view::npos)
			path.remove_prefix(slash + 1);
		const size_t dot = path.find_last_of('.');
		if (dot != std::string_view::npos && dot > 0)
			path = path.substr(0, dot);
		return std::string(path);
	}

	bool ScriptClass::IsReservedName(std::string_view name)
	{
		if (name == "entity" || name == "transform" || name == "Properties")
			return true;
		if (std::find(std::begin(BehaviourMethodNames), std::end(BehaviourMethodNames), name) != std::end(BehaviourMethodNames))
			return true;
		for (size_t i = 0; i < static_cast<size_t>(ScriptMethod::Count); i++)
		{
			if (ScriptMethodName(static_cast<ScriptMethod>(i)) == name)
				return true;
		}
		return false;
	}

}
