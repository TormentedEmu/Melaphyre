#include "mppch.h"
#include "LuaValue.h"

#include "Melaphyre/Core/Unicode.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"
#include "Melaphyre/Scripting/ScriptPropertySchema.h"

#include <charconv>

namespace Melaphyre {

	namespace {

		constexpr int MaxDepth = 64;
		constexpr size_t MaxElements = 1'000'000;

		struct ConversionState
		{
			size_t Elements = 0;
		};

		template<typename T>
		T* TryGet(lua_State* L, int index)
		{
			if (lua_type(L, index) != LUA_TUSERDATA || !sol::stack::check<T>(L, index, &sol::no_panic))
				return nullptr;
			return &sol::stack::get<T&>(L, index);
		}

		std::optional<uint64_t> ParseDecimalID(std::string_view text)
		{
			uint64_t id = 0;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
			if (text.empty() || error != std::errc() || end != text.data() + text.size())
				return std::nullopt;
			return id;
		}

		Error Expected(lua_State* L, int index, std::string_view expected)
		{
			return Error("expected {}, got {}", expected, LuaTypeName(L, index));
		}

		Result<Value> Convert(lua_State* L, int index, const LuaValueType& type, int depth, ConversionState& state);

		// A table whose keys are exactly 1..n.
		std::optional<size_t> SequenceLength(lua_State* L, int index)
		{
			const size_t length = static_cast<size_t>(lua_rawlen(L, index));
			size_t count = 0;
			lua_pushnil(L);
			while (lua_next(L, index))
			{
				lua_pop(L, 1);
				if (!lua_isinteger(L, -1))
				{
					lua_pop(L, 1);
					return std::nullopt;
				}
				const lua_Integer key = lua_tointeger(L, -1);
				if (key < 1 || static_cast<size_t>(key) > length)
				{
					lua_pop(L, 1);
					return std::nullopt;
				}
				count++;
			}
			if (count != length)
				return std::nullopt;
			return length;
		}

		Result<Value> ConvertArray(lua_State* L, int index, const LuaValueType& type, int depth, ConversionState& state)
		{
			// Each level keeps a few values on the Lua stack; reserve them before descending.
			if (!lua_checkstack(L, 4))
				return Error("the value is nested too deeply for the Lua stack");
			const std::optional<size_t> length = SequenceLength(L, index);
			if (!length)
				return Error("expected an array (a table with keys 1 to n)");
			LuaValueType elementType;
			elementType.Type = type.ElementType;
			elementType.AssetFilter = type.AssetFilter;
			elementType.EnumNames = type.EnumNames;
			ValueArray elements;
			elements.reserve(*length);
			for (size_t i = 1; i <= *length; i++)
			{
				if (++state.Elements > MaxElements)
					return Error("the value has more than {} elements", MaxElements);
				lua_rawgeti(L, index, static_cast<lua_Integer>(i));
				Result<Value> element = Convert(L, lua_gettop(L), elementType, depth + 1, state);
				lua_pop(L, 1);
				if (element.IsError())
					return Error("element {}: {}", i, element.GetError());
				elements.push_back(std::move(element).GetValue());
			}
			return Value::Array(std::move(elements));
		}

		Result<Value> ConvertMap(lua_State* L, int index, int depth, ConversionState& state)
		{
			if (!lua_checkstack(L, 4))
				return Error("the value is nested too deeply for the Lua stack");
			std::vector<std::pair<std::string, int>> keys;
			lua_pushnil(L);
			while (lua_next(L, index))
			{
				lua_pop(L, 1);
				if (lua_type(L, -1) != LUA_TSTRING)
				{
					const std::string keyType = LuaTypeName(L, -1);
					lua_pop(L, 1);
					return Error("map keys must be strings (found a {} key)", keyType);
				}
				if (++state.Elements > MaxElements)
				{
					lua_pop(L, 1);
					return Error("the value has more than {} elements", MaxElements);
				}
				keys.emplace_back(std::string(LuaStringView(L, -1)), 0);
			}
			// Sorted keys: the result does not depend on the table's hash order.
			std::sort(keys.begin(), keys.end());
			ValueMap entries;
			entries.reserve(keys.size());
			for (const auto& [key, unused] : keys)
			{
				if (!Unicode::IsValidUTF8(key))
					return Error("map key is not valid UTF-8");
				lua_pushlstring(L, key.data(), key.size());
				lua_rawget(L, index);
				Result<Value> element = Convert(L, lua_gettop(L), {}, depth + 1, state);
				lua_pop(L, 1);
				if (element.IsError())
					return Error("'{}': {}", key, element.GetError());
				entries.emplace_back(key, std::move(element).GetValue());
			}
			return Value::Map(std::move(entries));
		}

		Result<Value> Infer(lua_State* L, int index, int depth, ConversionState& state)
		{
			switch (lua_type(L, index))
			{
				case LUA_TNIL:
				case LUA_TNONE: return Value();
				case LUA_TBOOLEAN: return Value::Bool(lua_toboolean(L, index) != 0);
				case LUA_TNUMBER:
					if (lua_isinteger(L, index))
						return Value::Int(lua_tointeger(L, index));
					return Value::Float(lua_tonumber(L, index));
				case LUA_TSTRING:
				{
					const std::string_view text = LuaStringView(L, index);
					if (!Unicode::IsValidUTF8(text))
						return Error("the string is not valid UTF-8");
					return Value::String(std::string(text));
				}
				case LUA_TTABLE:
					if (SequenceLength(L, index))
						return ConvertArray(L, index, {}, depth, state);
					return ConvertMap(L, index, depth, state);
				case LUA_TUSERDATA:
					if (const glm::vec2* vector = TryGet<glm::vec2>(L, index))
						return Value::Vec2(*vector);
					if (const glm::vec3* vector = TryGet<glm::vec3>(L, index))
						return Value::Vec3(*vector);
					if (const glm::vec4* vector = TryGet<glm::vec4>(L, index))
						return Value::Vec4(*vector);
					if (const glm::quat* rotation = TryGet<glm::quat>(L, index))
						return Value::Quat(*rotation);
					if (const ScriptColor* color = TryGet<ScriptColor>(L, index))
						return Value::Color4(glm::vec4(color->r, color->g, color->b, color->a));
					if (std::optional<ScriptAsset> asset = ToAssetReference(L, index))
						return Value::Asset(asset->Handle, asset->Type);
					if (ScriptEntity* entity = ToScriptEntity(L, index))
					{
						Scene* scene = LuaContext::From(L).GetScene();
						if (!scene || !IsLive(*scene, *entity))
							return Error("the entity (id {}) was destroyed", entity->ID);
						return Value::Entity(entity->ID);
					}
					break;
				default: break;
			}
			return Error("a {} value cannot be stored", LuaTypeName(L, index));
		}

		Result<Value> Convert(lua_State* L, int index, const LuaValueType& type, int depth, ConversionState& state)
		{
			if (depth > MaxDepth)
				return Error("the value is nested deeper than {} levels", MaxDepth);
			const int luaType = lua_type(L, index);
			switch (type.Type)
			{
				case ValueType::None: return Infer(L, index, depth, state);
				case ValueType::Bool:
					if (luaType != LUA_TBOOLEAN)
						return Expected(L, index, "boolean");
					return Value::Bool(lua_toboolean(L, index) != 0);
				case ValueType::Int:
					if (luaType != LUA_TNUMBER)
						return Expected(L, index, "integer");
					if (lua_isinteger(L, index))
						return Value::Int(lua_tointeger(L, index));
					else
					{
						const double number = lua_tonumber(L, index);
						if (!std::isfinite(number) || number != std::floor(number) || number < -9.2233720368547758e18 || number >= 9.2233720368547758e18)
							return Error("expected integer, got {}", number);
						return Value::Int(static_cast<int64_t>(number));
					}
				case ValueType::Float:
					if (luaType != LUA_TNUMBER)
						return Expected(L, index, "number");
					return Value::Float(lua_tonumber(L, index));
				case ValueType::String:
				{
					if (luaType != LUA_TSTRING)
						return Expected(L, index, "string");
					const std::string_view text = LuaStringView(L, index);
					if (!Unicode::IsValidUTF8(text))
						return Error("the string is not valid UTF-8");
					return Value::String(std::string(text));
				}
				case ValueType::Vec2:
				case ValueType::Vec3:
				case ValueType::Vec4:
				case ValueType::Quat:
				{
					Result<Value> value = Infer(L, index, depth, state);
					if (value.IsError())
						return value;
					const ValueType actual = value->GetType();
					if (type.Type == ValueType::Vec2 && actual == ValueType::Vec2)
						return value;
					if (type.Type == ValueType::Vec3 && (actual == ValueType::Vec3 || actual == ValueType::Color4))
						return actual == ValueType::Vec3 ? value : Result<Value>(Value::Vec3(glm::vec3(value->GetVec4())));
					if (type.Type == ValueType::Vec4 && (actual == ValueType::Vec4 || actual == ValueType::Color4))
						return Value::Vec4(value->GetVec4());
					if (type.Type == ValueType::Quat && (actual == ValueType::Quat || actual == ValueType::Vec3))
					{
						Result<glm::quat> rotation = value->ToQuat();
						if (rotation.IsError())
							return Error(rotation.GetError());
						return Value::Quat(*rotation);
					}
					if (actual == ValueType::Array)
					{
						switch (type.Type)
						{
							case ValueType::Vec2:
								if (Result<glm::vec2> v = value->ToVec2(); v.IsOk())
									return Value::Vec2(*v);
								break;
							case ValueType::Vec3:
								if (Result<glm::vec3> v = value->ToVec3(); v.IsOk())
									return Value::Vec3(*v);
								break;
							case ValueType::Vec4:
								if (Result<glm::vec4> v = value->ToVec4(); v.IsOk())
									return Value::Vec4(*v);
								break;
							default:
								if (Result<glm::quat> q = value->ToQuat(); q.IsOk())
									return Value::Quat(*q);
								break;
						}
					}
					return Expected(L, index, ValueTypeToString(type.Type));
				}
				case ValueType::Color3:
				case ValueType::Color4:
				{
					glm::vec4 color;
					if (const ScriptColor* scriptColor = TryGet<ScriptColor>(L, index))
						color = glm::vec4(scriptColor->r, scriptColor->g, scriptColor->b, scriptColor->a);
					else if (const glm::vec4* vector4 = TryGet<glm::vec4>(L, index))
						color = *vector4;
					else if (const glm::vec3* vector3 = TryGet<glm::vec3>(L, index))
						color = glm::vec4(*vector3, 1.0f);
					else
						return Expected(L, index, "Color");
					return type.Type == ValueType::Color3 ? Value::Color3(glm::vec3(color)) : Value::Color4(color);
				}
				case ValueType::Enum:
				{
					const size_t count = type.EnumNames ? type.EnumNames->size() : 0;
					if (luaType == LUA_TSTRING && type.EnumNames)
					{
						const std::string_view name = LuaStringView(L, index);
						auto it = std::find(type.EnumNames->begin(), type.EnumNames->end(), name);
						if (it == type.EnumNames->end())
						{
							std::string names;
							for (const std::string& candidate : *type.EnumNames)
								names += (names.empty() ? "" : ", ") + candidate;
							return Error("'{}' is not one of {}", name, names);
						}
						return Value::Enum(static_cast<int64_t>(it - type.EnumNames->begin()));
					}
					if (luaType == LUA_TNUMBER && lua_isinteger(L, index))
					{
						const lua_Integer value = lua_tointeger(L, index);
						if (value < 0 || static_cast<size_t>(value) >= count)
							return Error("{} is not a valid value index (0 to {})", value, static_cast<int64_t>(count) - 1);
						return Value::Enum(value);
					}
					return Expected(L, index, "an enumerator name");
				}
				case ValueType::Entity:
				{
					if (luaType == LUA_TNIL || luaType == LUA_TNONE)
						return Value::Entity(0);
					if (luaType == LUA_TSTRING)
					{
						if (std::optional<uint64_t> id = ParseDecimalID(LuaStringView(L, index)))
							return Value::Entity(*id);
						return Error("'{}' is not an entity ID", LuaStringView(L, index));
					}
					if (!ToScriptEntity(L, index))
						return Expected(L, index, "Entity");
					return Infer(L, index, depth, state);
				}
				case ValueType::Asset:
				{
					if (luaType == LUA_TNIL || luaType == LUA_TNONE)
						return Value::Asset(0, type.AssetFilter);
					if (luaType == LUA_TSTRING)
					{
						if (std::optional<uint64_t> handle = ParseDecimalID(LuaStringView(L, index)))
							return Value::Asset(*handle, type.AssetFilter);
						return Error("'{}' is not an asset ID", LuaStringView(L, index));
					}
					const std::optional<ScriptAsset> asset = ToAssetReference(L, index);
					if (!asset)
						return Expected(L, index, type.AssetFilter == AssetType::Material ? "Material" : "Asset");
					if (type.AssetFilter != AssetType::None && asset->Type != AssetType::None && asset->Type != type.AssetFilter)
						return Error("expected a {} asset, got a {}", AssetTypeToString(type.AssetFilter), AssetTypeToString(asset->Type));
					return Value::Asset(asset->Handle, type.AssetFilter != AssetType::None ? type.AssetFilter : asset->Type);
				}
				case ValueType::Array:
					if (luaType != LUA_TTABLE)
						return Expected(L, index, "array");
					return ConvertArray(L, index, type, depth, state);
				case ValueType::Map:
					if (luaType != LUA_TTABLE)
						return Expected(L, index, "table");
					return ConvertMap(L, index, depth, state);
			}
			return Error("unsupported value type {}", ValueTypeToString(type.Type));
		}

	}

	LuaValueType LuaValueType::Of(const FieldInfo& field)
	{
		LuaValueType type;
		type.Type = field.Type;
		type.ElementType = field.ElementType;
		type.AssetFilter = field.AssetFilter;
		type.EnumNames = field.EnumNames.empty() ? nullptr : &field.EnumNames;
		return type;
	}

	LuaValueType LuaValueType::Of(const ScriptPropertyInfo& property)
	{
		LuaValueType type;
		type.Type = property.Type;
		type.ElementType = property.ElementType;
		type.AssetFilter = property.AssetFilter;
		type.EnumNames = property.EnumNames.empty() ? nullptr : &property.EnumNames;
		return type;
	}

	void LuaValue::Push(lua_State* L, const Value& value, const LuaValueType& type)
	{
		PushNested(L, value, type, 0);
	}

	void LuaValue::PushNested(lua_State* L, const Value& value, const LuaValueType& type, int depth)
	{
		if (depth > MaxDepth)
			luaL_error(L, "the value is nested deeper than %d levels", MaxDepth);

		switch (value.GetType())
		{
			case ValueType::None: lua_pushnil(L); return;
			case ValueType::Bool: lua_pushboolean(L, value.GetBool() ? 1 : 0); return;
			case ValueType::Int: lua_pushinteger(L, static_cast<lua_Integer>(value.GetInt())); return;
			case ValueType::Float: lua_pushnumber(L, static_cast<lua_Number>(value.GetFloat())); return;
			case ValueType::String: lua_pushlstring(L, value.GetString().data(), value.GetString().size()); return;
			case ValueType::Vec2: sol::stack::push(L, value.GetVec2()); return;
			case ValueType::Vec3: sol::stack::push(L, value.GetVec3()); return;
			case ValueType::Vec4: sol::stack::push(L, value.GetVec4()); return;
			case ValueType::Quat: sol::stack::push(L, value.GetQuat()); return;
			case ValueType::Color3:
			{
				const glm::vec3 color = value.GetVec3();
				sol::stack::push(L, ScriptColor{ color.r, color.g, color.b, 1.0f });
				return;
			}
			case ValueType::Color4:
			{
				const glm::vec4 color = value.GetVec4();
				sol::stack::push(L, ScriptColor{ color.r, color.g, color.b, color.a });
				return;
			}
			case ValueType::Enum:
			{
				const int64_t index = value.GetEnum();
				if (type.EnumNames && index >= 0 && static_cast<size_t>(index) < type.EnumNames->size())
				{
					const std::string& name = (*type.EnumNames)[static_cast<size_t>(index)];
					lua_pushlstring(L, name.data(), name.size());
				}
				else
					lua_pushinteger(L, static_cast<lua_Integer>(index));
				return;
			}
			case ValueType::Entity:
			{
				Scene* scene = LuaContext::From(L).GetScene();
				const UUID id = value.GetEntity();
				Entity entity = scene && id.IsValid() ? scene->GetEntityByUUID(id) : Entity();
				PushEntity(L, entity ? entity.GetHandle() : entt::null);
				return;
			}
			case ValueType::Asset:
			{
				const AssetReference& asset = value.GetAsset();
				if (!asset.Handle.IsValid())
				{
					lua_pushnil(L);
					return;
				}
				PushAssetReference(L, asset.Handle, asset.Type != AssetType::None ? asset.Type : type.AssetFilter);
				return;
			}
			case ValueType::Array:
			{
				const ValueArray& elements = value.GetArray();
				LuaValueType elementType;
				elementType.Type = type.ElementType;
				elementType.AssetFilter = type.AssetFilter;
				elementType.EnumNames = type.EnumNames;
				luaL_checkstack(L, 3, "a nested value");
				lua_createtable(L, static_cast<int>(elements.size()), 0);
				for (size_t i = 0; i < elements.size(); i++)
				{
					PushNested(L, elements[i], elementType, depth + 1);
					lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
				}
				return;
			}
			case ValueType::Map:
			{
				const ValueMap& entries = value.GetMap();
				luaL_checkstack(L, 3, "a nested value");
				lua_createtable(L, 0, static_cast<int>(entries.size()));
				for (const auto& [key, element] : entries)
				{
					lua_pushlstring(L, key.data(), key.size());
					PushNested(L, element, {}, depth + 1);
					lua_rawset(L, -3);
				}
				return;
			}
		}
		lua_pushnil(L);
	}

	Result<Value> LuaValue::ToValue(lua_State* L, int index, const LuaValueType& type)
	{
		ConversionState state;
		return Convert(L, lua_absindex(L, index), type, 0, state);
	}

}
