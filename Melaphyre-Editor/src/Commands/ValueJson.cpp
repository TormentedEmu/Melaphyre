#include "ValueJson.h"

#include "Commands/CommandContext.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre {

	namespace {

		Json Numbers(std::initializer_list<float> values)
		{
			Json array = Json::array();
			for (float value : values)
				array.push_back(JsonUtils::Number(value));
			return array;
		}

		bool IsIdentityComponent(const ComponentInfo& info)
		{
			return info.TypeID == entt::type_hash<IDComponent>::value() || info.TypeID == entt::type_hash<RelationshipComponent>::value();
		}

		// Replaces entity and asset references inside a field's JSON by id/handle strings.
		Expected<Json> ResolveReferences(CommandContext& context, const Json& json, ValueType type, AssetType assetFilter, const std::string& where)
		{
			if (type == ValueType::Entity)
			{
				if (json.is_null())
					return Json("0");
				if (!json.is_string() && !json.is_number_unsigned())
					return CommandError::Make(ErrorCode::TypeMismatch, fmt::format("{}: expected an entity reference (id string, path or name) or null, got {}", where, json.type_name()));
				Expected<Entity> entity = context.ResolveEntity(json);
				if (!entity)
					return entity.GetError();
				return Json(std::to_string(static_cast<uint64_t>(entity->GetUUID())));
			}
			if (type == ValueType::Asset)
			{
				if (json.is_null())
					return json;
				if (!json.is_string() && !json.is_number_unsigned())
					return CommandError::Make(ErrorCode::TypeMismatch, fmt::format("{}: expected an asset reference (path, \"Builtin/...\" or handle string) or null, got {}", where, json.type_name()));
				if (json.is_string() && json.get<std::string>() == "0")
					return Json(nullptr);
				Expected<AssetHandle> asset = context.ResolveAsset(json, assetFilter);
				if (!asset)
					return asset.GetError();
				return Json(std::to_string(static_cast<uint64_t>(*asset)));
			}
			return json;
		}

		// "#RRGGBB" / "#RRGGBBAA" -> [r, g, b(, a)], each byte / 255 (no transfer function: the same
		// space as the stored numbers).
		Expected<Json> ParseHexColor(const std::string& text, bool withAlpha, const std::string& where)
		{
			auto hex = [](char character) -> int {
				if (character >= '0' && character <= '9')
					return character - '0';
				if (character >= 'a' && character <= 'f')
					return character - 'a' + 10;
				if (character >= 'A' && character <= 'F')
					return character - 'A' + 10;
				return -1;
			};
			const bool valid = (text.size() == 7 || text.size() == 9) && text.front() == '#' && std::all_of(text.begin() + 1, text.end(), [&](char c) { return hex(c) >= 0; });
			if (!valid)
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: '{}' is not a color (\"#RRGGBB\", \"#RRGGBBAA\" or [r, g, b, a])", where, text)).WithData("field", where);
			Json color = Json::array();
			for (size_t i = 1; i + 1 < text.size(); i += 2)
				color.push_back(JsonUtils::Number((hex(text[i]) * 16 + hex(text[i + 1])) / 255.0f));
			if (withAlpha && color.size() == 3)
				color.push_back(1.0);
			if (!withAlpha && color.size() == 4)
				color.erase(3);
			return color;
		}

	}

	Json ValueJson::ToWire(const Value& value, const FieldInfo* field)
	{
		switch (value.GetType())
		{
			case ValueType::None: return nullptr;
			case ValueType::Bool: return value.GetBool();
			case ValueType::Int: return value.GetInt();
			case ValueType::Float: return JsonUtils::Number(value.GetFloat());
			case ValueType::String: return value.GetString();
			case ValueType::Vec2:
			{
				const glm::vec2 v = value.GetVec2();
				return Numbers({ v.x, v.y });
			}
			case ValueType::Vec3:
			case ValueType::Color3:
			{
				const glm::vec3 v = value.GetVec3();
				return Numbers({ v.x, v.y, v.z });
			}
			case ValueType::Vec4:
			case ValueType::Color4:
			{
				const glm::vec4 v = value.GetVec4();
				return Numbers({ v.x, v.y, v.z, v.w });
			}
			case ValueType::Quat:
			{
				const glm::vec3 euler = Math::QuatToEulerDegrees(value.GetQuat());
				return Numbers({ euler.x, euler.y, euler.z });
			}
			case ValueType::Enum:
			{
				const int64_t index = value.GetEnum();
				if (field && index >= 0 && index < static_cast<int64_t>(field->EnumNames.size()))
					return field->EnumNames[static_cast<size_t>(index)];
				return index;
			}
			case ValueType::Entity:
			{
				const uint64_t id = value.GetEntity();
				return id == 0 ? Json(nullptr) : Json(std::to_string(id));
			}
			case ValueType::Asset:
			{
				const AssetHandle handle = value.GetAsset().Handle;
				if (static_cast<uint64_t>(handle) == 0)
					return nullptr;
				std::string reference = AssetManager::GetActive().GetReferenceText(handle);
				return reference.empty() ? std::to_string(static_cast<uint64_t>(handle)) : reference;
			}
			case ValueType::Array:
			{
				Json array = Json::array();
				for (const Value& element : value.GetArray())
					array.push_back(ToWire(element, field));
				return array;
			}
			case ValueType::Map:
			{
				Json object = Json::object();
				for (const auto& [key, element] : value.GetMap())
					object[key] = ToWire(element);
				return object;
			}
		}
		return nullptr;
	}

	Json ValueJson::ComponentToWire(const ComponentInfo& component, const void* data, const std::vector<std::string>* fields)
	{
		Json object = Json::object();
		if (!data)
			return object;
		for (const FieldInfo& field : component.Fields)
		{
			if (!field.IsSerialized())
				continue;
			if (fields && std::find(fields->begin(), fields->end(), field.Name) == fields->end())
				continue;
			object[field.Name] = ToWire(field.Get(data), &field);
		}
		return object;
	}

	Json ValueJson::EntityComponentsToWire(Entity entity, const std::vector<const ComponentInfo*>* only)
	{
		Json components = Json::object();
		const entt::registry& registry = entity.GetScene()->GetRegistry();
		for (const ComponentInfo* info : ComponentRegistry::GetAll())
		{
			if (!info->IsSerialized() || IsIdentityComponent(*info) || !info->Has(registry, entity.GetHandle()))
				continue;
			if (only && std::find(only->begin(), only->end(), info) == only->end())
				continue;
			components[info->Name] = ComponentToWire(*info, info->GetConst(registry, entity.GetHandle()));
		}
		return components;
	}

	Expected<Value> ValueJson::FieldFromWire(CommandContext& context, const ComponentInfo& component, const FieldInfo& field, const Json& json)
	{
		const std::string where = fmt::format("{}.{}", component.Name, field.Name);
		Json resolved = json;
		if ((field.Type == ValueType::Color3 || field.Type == ValueType::Color4) && json.is_string())
		{
			Expected<Json> color = ParseHexColor(json.get<std::string>(), field.Type == ValueType::Color4, where);
			if (!color)
				return color.GetError();
			resolved = std::move(*color);
		}
		else if (field.Type == ValueType::Color4 && json.is_array() && json.size() == 3)
		{
			resolved.push_back(1.0);
		}
		else if (field.Type == ValueType::Enum && json.is_string())
		{
			// Enum names are matched without regard to case ("spot" is Spot).
			for (const std::string& name : field.EnumNames)
			{
				if (StringUtils::EqualsIgnoreCase(name, json.get_ref<const std::string&>()))
					resolved = name;
			}
		}
		else if (field.Type == ValueType::Entity || field.Type == ValueType::Asset)
		{
			Expected<Json> converted = ResolveReferences(context, json, field.Type, field.AssetFilter, where);
			if (!converted)
				return converted.GetError();
			resolved = std::move(*converted);
		}
		else if (field.Type == ValueType::Array && json.is_array() && (field.ElementType == ValueType::Entity || field.ElementType == ValueType::Asset))
		{
			for (size_t i = 0; i < resolved.size(); i++)
			{
				Expected<Json> converted = ResolveReferences(context, json[i], field.ElementType, field.AssetFilter, fmt::format("{}[{}]", where, i));
				if (!converted)
					return converted.GetError();
				resolved[i] = std::move(*converted);
			}
		}
		else if (field.Type == ValueType::Array && json.is_array() && component.TypeID == entt::type_hash<ScriptComponent>::value())
		{
			// Script entries name their script by asset reference.
			for (size_t i = 0; i < resolved.size(); i++)
			{
				if (const Json* script = JsonUtils::Find(json[i], "Script"); script && (script->is_string() || script->is_number_unsigned()))
				{
					Expected<AssetHandle> handle = context.ResolveAsset(*script, AssetType::LuaScript);
					if (!handle)
						return handle.GetError();
					resolved[i]["Script"] = std::to_string(static_cast<uint64_t>(*handle));
				}
			}
		}

		std::vector<std::string> warnings;
		Result<Value> value = ValueFromJson(JsonUtils::ToEngine(resolved), ValueReadContext::ForField(field, nullptr, &warnings));
		if (value.IsError())
		{
			const bool wrongShape = (json.is_string() && field.Type != ValueType::String && field.Type != ValueType::Enum) || json.is_object() != (field.Type == ValueType::Map);
			return CommandError::Make(wrongShape ? ErrorCode::TypeMismatch : ErrorCode::InvalidValue, fmt::format("{}: {}", where, value.GetError()), fmt::format("{} is a {} field; component.list shows every field's type.", where, ValueTypeToString(field.Type)))
				.WithData("field", where);
		}
		return std::move(*value);
	}

	Expected<ValueJson::FieldValues> ValueJson::ParseComponentValues(CommandContext& context, const ComponentInfo& component, const Json& values)
	{
		if (!values.is_object())
			return CommandError::Make(ErrorCode::InvalidParams, fmt::format("{}: the values must be an object of field names to values", component.Name));

		std::vector<std::string> fieldNames;
		for (const FieldInfo& field : component.Fields)
		{
			if (field.IsSerialized() && !field.HasFlag(FieldFlags::Hidden))
				fieldNames.push_back(field.Name);
		}

		FieldValues parsed;
		for (const auto& [name, json] : values.items())
		{
			const FieldInfo* field = component.FindField(name);
			if (!field || !field->IsSerialized())
			{
				const std::vector<std::string> close = Suggestions::Find(name, fieldNames, 3);
				std::string hint = close.empty() ? fmt::format("{} fields: {}", component.Name, Suggestions::Join(fieldNames)) : fmt::format("Did you mean {}? Field names are PascalCase.", Suggestions::Join(close));
				return CommandError::Make(ErrorCode::FieldNotFound, fmt::format("{} has no field '{}'", component.Name, name), std::move(hint))
					.WithData("field", name)
					.WithData("suggestions", close);
			}
			if (field->HasFlag(FieldFlags::ReadOnly) || field->HasFlag(FieldFlags::Hidden))
				return CommandError::Make(ErrorCode::ReadOnly, fmt::format("{}.{} is read-only", component.Name, name)).WithData("target", fmt::format("{}.{}", component.Name, name));
			Expected<Value> value = FieldFromWire(context, component, *field, json);
			if (!value)
				return value.GetError();
			parsed.emplace_back(field, std::move(*value));
		}
		return parsed;
	}

	std::optional<CommandError> ValueJson::ApplyComponentValues(Entity entity, const ComponentInfo& component, const FieldValues& values, bool notifyChanges)
	{
		Scene& scene = *entity.GetScene();
		void* data = component.Get(scene.GetRegistry(), entity.GetHandle());
		if (!data)
		{
			if (values.empty())
				return std::nullopt;
			return CommandError::Make(ErrorCode::ComponentMissing, fmt::format("Entity '{}' has no {} component", entity.GetName(), component.Name));
		}
		// The scene's shared write path: running systems (physics, audio, scripts) see each change
		// through ISceneSystem::OnComponentChanged.
		for (const auto& [field, value] : values)
		{
			Result<void> set = notifyChanges ? scene.SetComponentField(entity, component, *field, value) : field->Set(data, value);
			if (set.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}.{}", component.Name, set.GetError())).WithData("field", fmt::format("{}.{}", component.Name, field->Name));
		}
		return std::nullopt;
	}

	Expected<const ComponentInfo*> ValueJson::FindComponentType(std::string_view name, bool allowHidden)
	{
		const ComponentInfo* info = ComponentRegistry::Find(name);
		if (!info && name.ends_with("Component"))
			info = ComponentRegistry::Find(name.substr(0, name.size() - std::string_view("Component").size()));
		if (info && (allowHidden || !info->HasFlag(ComponentFlags::Hidden)))
			return info;

		std::vector<std::string> names;
		for (const ComponentInfo* candidate : ComponentRegistry::GetAll())
		{
			if (allowHidden || !candidate->HasFlag(ComponentFlags::Hidden))
				names.push_back(candidate->Name);
		}
		const std::vector<std::string> close = Suggestions::Find(name, names, 3, 3);
		if (info)
			return CommandError::Make(ErrorCode::NotAllowed, fmt::format("'{}' is an internal component", name), "Entity names, tags, layers and parents have their own commands (entity.rename, entity.setTag, entity.setLayer, entity.setParent).").WithData("component", std::string(name));
		std::string hint = close.empty() ? fmt::format("Components: {}", Suggestions::Join(names)) : fmt::format("Did you mean {}?", Suggestions::Join(close));
		return CommandError::Make(ErrorCode::ComponentTypeNotFound, fmt::format("Unknown component type '{}'", name), std::move(hint)).WithData("component", std::string(name)).WithData("suggestions", close);
	}

	Json ValueJson::DescribeField(const FieldInfo& field, const void* defaults)
	{
		Json description = Json::object();
		description["name"] = field.Name;
		description["displayName"] = field.DisplayName;
		const ValueType type = field.Type;
		description["type"] = std::string(ValueTypeToString(type));
		if (type == ValueType::Array && field.ElementType != ValueType::None)
			description["elementType"] = std::string(ValueTypeToString(field.ElementType));
		if (defaults)
			description["default"] = ToWire(field.Get(defaults), &field);
		if (field.Min)
			description["min"] = JsonUtils::Number(*field.Min);
		if (field.Max)
			description["max"] = JsonUtils::Number(*field.Max);
		if (field.Step > 0.0)
			description["step"] = JsonUtils::Number(field.Step);
		if (!field.EnumNames.empty())
			description["enum"] = field.EnumNames;
		if (field.AssetFilter != AssetType::None)
			description["assetType"] = std::string(AssetTypeToString(field.AssetFilter));
		if (!field.Tooltip.empty())
			description["tooltip"] = field.Tooltip;
		if (!field.Group.empty())
			description["group"] = field.Group;
		if (field.Presentation != FieldPresentation::Default)
			description["presentation"] = std::string(FieldPresentationToString(field.Presentation));
		if (!field.ElementFields.empty())
		{
			Json elements = Json::array();
			for (const FieldInfo& element : field.ElementFields)
				elements.push_back(DescribeField(element, nullptr));
			description["elementFields"] = std::move(elements);
		}
		description["readOnly"] = field.HasFlag(FieldFlags::ReadOnly) || field.HasFlag(FieldFlags::Hidden);
		return description;
	}

}
