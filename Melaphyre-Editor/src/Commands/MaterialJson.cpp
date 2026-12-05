#include "MaterialJson.h"

#include "Commands/ValueJson.h"

namespace Melaphyre {

	namespace {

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

	}

	const ComponentInfo& MaterialJson::GetFields()
	{
		static const ComponentInfo s_Fields = BuildFields();
		return s_Fields;
	}

	Json MaterialJson::ToWire(const MaterialProperties& properties)
	{
		return ValueJson::ComponentToWire(GetFields(), &properties);
	}

	std::optional<CommandError> MaterialJson::Apply(CommandContext& context, MaterialProperties& properties, const Json& values)
	{
		const ComponentInfo& fields = GetFields();
		Expected<ValueJson::FieldValues> parsed = ValueJson::ParseComponentValues(context, fields, values);
		if (!parsed)
			return parsed.GetError();
		for (const auto& [field, value] : *parsed)
		{
			if (Result<void> set = field->Set(&properties, value); set.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("Material.{}", set.GetError())).WithData("field", fmt::format("Material.{}", field->Name));
		}
		return std::nullopt;
	}

}
