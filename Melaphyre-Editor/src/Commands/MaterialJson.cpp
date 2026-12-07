#include "MaterialJson.h"

#include "Commands/CommandContext.h"
#include "Commands/Json.h"
#include "Commands/ValueJson.h"

#include "Melaphyre/Asset/AssetManager.h"

namespace Melaphyre {

	namespace {

		constexpr std::string_view ParametersKey = "Parameters";

		template<typename M>
		FieldInfo& AddField(ComponentInfo& info, std::string name, M MaterialProperties::* member, ValueType type)
		{
			using Traits = Reflection::FieldTraits<std::remove_cv_t<M>>;
			FieldInfo& field = info.Fields.emplace_back();
			field.Name = name;
			field.DisplayName = std::move(name);
			field.Type = type;
			field.Getter = [member](const void* properties) { return Traits::ToValue(static_cast<const MaterialProperties*>(properties)->*member); };
			field.Setter = [member](void* properties, const Value& value) -> Result<void> {
				auto converted = Traits::FromValue(value);
				if (converted.IsError())
					return Error(converted.GetError());
				static_cast<MaterialProperties*>(properties)->*member = std::move(converted).GetValue();
				return {};
			};
			return field;
		}

		void AddTexture(ComponentInfo& info, std::string name, AssetHandle MaterialProperties::* texture, uint32_t MaterialProperties::* uvSet)
		{
			FieldInfo& map = AddField(info, name, texture, ValueType::Asset);
			map.AssetFilter = AssetType::Texture2D;
			map.Tooltip = "A Texture2D asset, or null";
			FieldInfo& set = AddField(info, name + "UVSet", uvSet, ValueType::Int);
			set.Min = 0.0;
			set.Max = 1.0;
		}

		ComponentInfo BuildFields()
		{
			ComponentInfo info;
			info.Name = "Material";
			info.DisplayName = "Material";
			FieldInfo& shadingModel = AddField(info, "ShadingModel", &MaterialProperties::ShadingModel, ValueType::Enum);
			shadingModel.EnumNames = { "Lit", "Unlit" };
			shadingModel.Tooltip = "Lit: physically based lighting. Unlit: the colour as it is, no lighting";
			AddField(info, "VertexColor", &MaterialProperties::VertexColor, ValueType::Bool).Tooltip = "Multiply the base colour by the mesh's vertex colour";
			FieldInfo& shader = AddField(info, "Shader", &MaterialProperties::Shader, ValueType::Asset);
			shader.AssetFilter = AssetType::SurfaceShader;
			shader.Tooltip = "A surface shader (.hlsl), or null for the built-in surface";
			AddField(info, "BaseColor", &MaterialProperties::BaseColor, ValueType::Color4).Tooltip = "sRGB-encoded color, alpha linear";
			AddTexture(info, "BaseColorMap", &MaterialProperties::BaseColorMap, &MaterialProperties::BaseColorMapUVSet);
			FieldInfo& metallic = AddField(info, "Metallic", &MaterialProperties::Metallic, ValueType::Float);
			metallic.Min = 0.0;
			metallic.Max = 1.0;
			FieldInfo& roughness = AddField(info, "Roughness", &MaterialProperties::Roughness, ValueType::Float);
			roughness.Min = 0.0;
			roughness.Max = 1.0;
			AddTexture(info, "MetallicRoughnessMap", &MaterialProperties::MetallicRoughnessMap, &MaterialProperties::MetallicRoughnessMapUVSet);
			AddTexture(info, "NormalMap", &MaterialProperties::NormalMap, &MaterialProperties::NormalMapUVSet);
			FieldInfo& normalScale = AddField(info, "NormalScale", &MaterialProperties::NormalScale, ValueType::Float);
			normalScale.Min = 0.0;
			normalScale.Max = 10.0;
			AddTexture(info, "OcclusionMap", &MaterialProperties::OcclusionMap, &MaterialProperties::OcclusionMapUVSet);
			FieldInfo& occlusion = AddField(info, "OcclusionStrength", &MaterialProperties::OcclusionStrength, ValueType::Float);
			occlusion.Min = 0.0;
			occlusion.Max = 1.0;
			AddField(info, "Emissive", &MaterialProperties::Emissive, ValueType::Color3);
			FieldInfo& emissiveIntensity = AddField(info, "EmissiveIntensity", &MaterialProperties::EmissiveIntensity, ValueType::Float);
			emissiveIntensity.Min = 0.0;
			emissiveIntensity.Max = 100000.0;
			AddTexture(info, "EmissiveMap", &MaterialProperties::EmissiveMap, &MaterialProperties::EmissiveMapUVSet);
			AddField(info, "AlphaMode", &MaterialProperties::AlphaMode, ValueType::Enum).EnumNames = { "Opaque", "Mask", "Blend" };
			FieldInfo& cutoff = AddField(info, "AlphaCutoff", &MaterialProperties::AlphaCutoff, ValueType::Float);
			cutoff.Min = 0.0;
			cutoff.Max = 1.0;
			AddField(info, "DoubleSided", &MaterialProperties::DoubleSided, ValueType::Bool);
			AddField(info, "Tiling", &MaterialProperties::Tiling, ValueType::Vec2);
			AddField(info, "Offset", &MaterialProperties::Offset, ValueType::Vec2);
			AddField(info, "UVRotation", &MaterialProperties::UVRotation, ValueType::Float).Tooltip = "Degrees, counter-clockwise";
			return info;
		}

		// The component name in parameter errors ("Material.Parameters.Speed").
		const ComponentInfo& ParameterInfo()
		{
			static const ComponentInfo s_Info = []() {
				ComponentInfo info;
				info.Name = "Material.Parameters";
				info.DisplayName = "Parameters";
				return info;
			}();
			return s_Info;
		}

		Json NumbersToJson(const glm::vec4& value, uint32_t count)
		{
			Json numbers = Json::array();
			for (uint32_t i = 0; i < count; i++)
				numbers.push_back(value[static_cast<glm::length_t>(i)]);
			return numbers;
		}

	}

	const ComponentInfo& MaterialJson::GetFields()
	{
		static const ComponentInfo s_Fields = BuildFields();
		return s_Fields;
	}

	FieldInfo MaterialJson::MakeParameterField(const SurfaceProperty& property)
	{
		FieldInfo field;
		field.Name = property.Name;
		field.DisplayName = property.Name;
		field.Type = property.GetValueType();
		if (property.IsTexture())
		{
			field.AssetFilter = AssetType::Texture2D;
			field.Tooltip = "A Texture2D asset, or null for the shader's default";
		}
		if (property.Range)
		{
			field.Min = property.Range->x;
			field.Max = property.Range->y;
		}
		return field;
	}

	Json MaterialJson::DescribeShader(const SurfaceShader& shader)
	{
		Json properties = Json::array();
		for (const SurfaceProperty& property : shader.GetProperties())
		{
			Json entry = { { "name", property.Name }, { "type", std::string(SurfacePropertyTypeToString(property.Type)) }, { "line", property.Line } };
			if (property.IsTexture())
			{
				constexpr std::string_view defaults[] = { "white", "black", "normal" };
				entry["default"] = std::string(defaults[static_cast<size_t>(property.TextureDefault)]);
			}
			else
				entry["default"] = property.GetComponentCount() == 1 ? Json(property.Default.x) : NumbersToJson(property.Default, property.GetComponentCount());
			if (property.Range)
			{
				entry["min"] = property.Range->x;
				entry["max"] = property.Range->y;
			}
			properties.push_back(std::move(entry));
		}
		return Json{ { "compiled", shader.IsCompiled() }, { "properties", std::move(properties) }, { "errors", shader.FormatErrors() } };
	}

	Json MaterialJson::ToWire(const MaterialProperties& properties, const SurfaceShader* shader)
	{
		Json wire = ValueJson::ComponentToWire(GetFields(), &properties);
		Json parameters = Json::object();
		if (shader)
		{
			for (const SurfaceProperty& property : shader->GetProperties())
			{
				const FieldInfo field = MakeParameterField(property);
				const Value* stored = properties.FindParameter(property.Name);
				Value value = property.GetDefaultValue();
				if (stored)
				{
					if (Result<Value> valid = property.Validate(*stored); valid.IsOk())
						value = std::move(*valid);
				}
				parameters[property.Name] = ValueJson::ToWire(value, &field);
			}
		}
		for (const MaterialParameter& parameter : properties.Parameters)
		{
			if (!parameters.contains(parameter.Name))
				parameters[parameter.Name] = ValueJson::ToWire(parameter.Data);
		}
		wire[std::string(ParametersKey)] = std::move(parameters);
		return wire;
	}

	std::optional<CommandError> MaterialJson::Apply(CommandContext& context, MaterialProperties& properties, const Json& values)
	{
		const ComponentInfo& fields = GetFields();
		Json fieldValues = values;
		Json parameterValues;
		if (fieldValues.is_object() && fieldValues.contains(ParametersKey))
		{
			parameterValues = std::move(fieldValues[std::string(ParametersKey)]);
			fieldValues.erase(std::string(ParametersKey));
		}
		Expected<ValueJson::FieldValues> parsed = ValueJson::ParseComponentValues(context, fields, fieldValues);
		if (!parsed)
			return parsed.GetError();

		// Everything goes to a copy first: an invalid value leaves the material unchanged.
		MaterialProperties updated = properties;
		for (const auto& [field, value] : *parsed)
		{
			if (Result<void> set = field->Set(&updated, value); set.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("Material.{}", set.GetError())).WithData("field", fmt::format("Material.{}", field->Name));
		}

		if (!parameterValues.is_null())
		{
			if (!parameterValues.is_object())
				return CommandError::Make(ErrorCode::InvalidValue, "Material.Parameters must be an object of property names and values", "For example {\"Parameters\": {\"Speed\": 2, \"Tint\": \"#FF8000\"}}; null resets a property to its default.").WithData("field", "Material.Parameters");
			const Ref<SurfaceShader> shader = MaterialParameters::FindShader(updated.Shader);
			for (const auto& [name, json] : parameterValues.items())
			{
				const std::string where = fmt::format("Material.Parameters.{}", name);
				if (json.is_null())
				{
					updated.RemoveParameter(name);
					continue;
				}
				if (!shader)
				{
					const std::string problem = static_cast<uint64_t>(updated.Shader) == 0 ? std::string("the material has no surface shader") : fmt::format("its shader {} is missing or not a surface shader", updated.Shader);
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: {}", where, problem), "Set Shader to a surface shader (.hlsl) first, or in the same call.").WithData("field", where);
				}
				const SurfaceProperty* property = shader->FindProperty(name);
				if (!property)
				{
					std::vector<std::string> names;
					for (const SurfaceProperty& declared : shader->GetProperties())
						names.push_back(declared.Name);
					const std::vector<std::string> close = Suggestions::Find(name, names, 3);
					std::string hint = close.empty() ? (names.empty() ? std::string("The shader declares no properties.") : fmt::format("The shader's properties: {}", Suggestions::Join(names))) : fmt::format("Did you mean {}?", Suggestions::Join(close));
					return CommandError::Make(ErrorCode::FieldNotFound, fmt::format("The shader '{}' declares no property '{}'", shader->GetAssetPath(), name), std::move(hint)).WithData("field", where).WithData("suggestions", close);
				}
				const FieldInfo field = MakeParameterField(*property);
				Expected<Value> value = ValueJson::FieldFromWire(context, ParameterInfo(), field, json);
				if (!value)
					return value.GetError();
				Result<Value> validated = property->Validate(*value);
				if (validated.IsError())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("Material.Parameters.{}", validated.GetError())).WithData("field", where);
				if (property->IsTexture() && static_cast<uint64_t>(validated->GetAsset().Handle) == 0)
					updated.RemoveParameter(name);
				else
					updated.SetParameter(name, std::move(*validated));
			}
			if (updated.Parameters.size() > MaxMaterialParameters)
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("Material.Parameters: at most {} values", MaxMaterialParameters)).WithData("field", "Material.Parameters");
		}
		properties = std::move(updated);
		return std::nullopt;
	}

}
