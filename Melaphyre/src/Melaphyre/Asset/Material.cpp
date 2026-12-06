#include "mppch.h"
#include "Material.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Core/VirtualFileSystem.h"

#include <yaml-cpp/yaml.h>

namespace Melaphyre {

	namespace {

		const std::vector<std::string> s_AlphaModeNames = { "Opaque", "Mask", "Blend" };

		constexpr std::string_view s_Keys[] = {
			"BaseColor",
			"BaseColorMap",
			"BaseColorMapUVSet",
			"Metallic",
			"Roughness",
			"MetallicRoughnessMap",
			"MetallicRoughnessMapUVSet",
			"NormalMap",
			"NormalMapUVSet",
			"NormalScale",
			"OcclusionMap",
			"OcclusionMapUVSet",
			"OcclusionStrength",
			"Emissive",
			"EmissiveIntensity",
			"EmissiveMap",
			"EmissiveMapUVSet",
			"AlphaMode",
			"AlphaCutoff",
			"DoubleSided",
			"Tiling",
			"Offset",
			"UVRotation",
		};

		// Reads the fields of the "Material" map: missing keys keep their defaults, invalid values are
		// warnings and keep the default, out-of-range values are clamped with a warning.
		class MaterialReader
		{
		public:
			MaterialReader(const YAML::Node& map, const IAssetReferenceResolver* resolver, std::vector<std::string>* warnings)
				: m_Map(map), m_Resolver(resolver), m_Warnings(warnings)
			{
			}

			float ReadFloat(std::string_view key, float fallback, float min, float max)
			{
				std::optional<Value> value = Read(key, ValueType::Float);
				if (!value)
					return fallback;
				const double number = value->GetFloat();
				if (!std::isfinite(number))
				{
					Warn("{}: {} is not a finite number; {} was used", key, number, fallback);
					return fallback;
				}
				const double clamped = std::clamp(number, static_cast<double>(min), static_cast<double>(max));
				if (clamped != number)
					Warn("{}: {} is outside [{}, {}]; {} was used", key, FormatNumber(number), min, max, FormatNumber(clamped));
				return static_cast<float>(clamped);
			}

			glm::vec4 ReadColor4(std::string_view key, const glm::vec4& fallback)
			{
				std::optional<Value> value = Read(key, ValueType::Color4);
				return value ? Sanitize(key, value->GetVec4(), fallback) : fallback;
			}

			glm::vec3 ReadColor3(std::string_view key, const glm::vec3& fallback)
			{
				std::optional<Value> value = Read(key, ValueType::Color3);
				return value ? Sanitize(key, value->GetVec3(), fallback) : fallback;
			}

			glm::vec2 ReadVec2(std::string_view key, const glm::vec2& fallback)
			{
				std::optional<Value> value = Read(key, ValueType::Vec2);
				return value ? Sanitize(key, value->GetVec2(), fallback) : fallback;
			}

			AssetHandle ReadTexture(std::string_view key)
			{
				std::optional<Value> value = Read(key, ValueType::Asset);
				return value ? value->GetAsset().Handle : AssetHandle(0);
			}

			uint32_t ReadUVSet(std::string_view key)
			{
				std::optional<Value> value = Read(key, ValueType::Int);
				if (!value)
					return 0;
				if (value->GetInt() != 0 && value->GetInt() != 1)
				{
					Warn("{}: UV set {} does not exist (0 or 1); 0 was used", key, value->GetInt());
					return 0;
				}
				return static_cast<uint32_t>(value->GetInt());
			}

			bool ReadBool(std::string_view key, bool fallback)
			{
				std::optional<Value> value = Read(key, ValueType::Bool);
				return value ? value->GetBool() : fallback;
			}

			MaterialAlphaMode ReadAlphaMode(std::string_view key)
			{
				std::optional<Value> value = Read(key, ValueType::Enum);
				if (!value)
					return MaterialAlphaMode::Opaque;
				if (value->GetEnum() < 0 || value->GetEnum() >= static_cast<int64_t>(s_AlphaModeNames.size()))
				{
					Warn("{}: {} is not an alpha mode; Opaque was used", key, value->GetEnum());
					return MaterialAlphaMode::Opaque;
				}
				return static_cast<MaterialAlphaMode>(value->GetEnum());
			}
		private:
			std::optional<Value> Read(std::string_view key, ValueType type)
			{
				const YAML::Node node = m_Map[std::string(key)];
				if (!node || node.IsNull())
					return std::nullopt;

				ValueReadContext context;
				context.ExpectedType = type;
				context.AssetFilter = AssetType::Texture2D;
				context.EnumNames = &s_AlphaModeNames;
				context.Resolver = m_Resolver;
				context.Warnings = m_Warnings;
				Result<Value> value = ReadValue(node, context);
				if (value.IsError())
				{
					Warn("{}: {}; the default was used", key, value.GetError());
					return std::nullopt;
				}
				return std::move(*value);
			}

			template<typename Vector>
			Vector Sanitize(std::string_view key, const Vector& value, const Vector& fallback)
			{
				for (int i = 0; i < Vector::length(); i++)
				{
					if (!std::isfinite(value[i]))
					{
						Warn("{}: non-finite components; the default was used", key);
						return fallback;
					}
				}
				return value;
			}

			template<typename... Args>
			void Warn(fmt::format_string<Args...> format, Args&&... args)
			{
				if (m_Warnings)
					m_Warnings->push_back(fmt::format(format, std::forward<Args>(args)...));
			}
		private:
			const YAML::Node& m_Map;
			const IAssetReferenceResolver* m_Resolver;
			std::vector<std::string>* m_Warnings;
		};

		void WriteField(YAML::Emitter& out, std::string_view key, const Value& value, const ValueWriteContext& context = {})
		{
			out << YAML::Key << std::string(key) << YAML::Value;
			WriteValue(out, value, context);
		}

	}

	std::array<glm::vec3, 2> MaterialProperties::GetUVTransformRows() const
	{
		const float radians = glm::radians(UVRotation);
		const float c = std::cos(radians);
		const float s = std::sin(radians);
		return { glm::vec3(c * Tiling.x, s * Tiling.y, Offset.x), glm::vec3(-s * Tiling.x, c * Tiling.y, Offset.y) };
	}

	std::vector<AssetHandle> MaterialProperties::GetTextureHandles() const
	{
		std::vector<AssetHandle> handles;
		for (AssetHandle handle : { BaseColorMap, MetallicRoughnessMap, NormalMap, OcclusionMap, EmissiveMap })
		{
			if (static_cast<uint64_t>(handle) != 0)
				handles.push_back(handle);
		}
		return handles;
	}

	std::string MaterialSerializer::Serialize(const MaterialProperties& properties)
	{
		ValueWriteContext alphaMode;
		alphaMode.EnumNames = &s_AlphaModeNames;

		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "FileVersion" << YAML::Value << CurrentFileVersion;
		out << YAML::Key << "Material" << YAML::Value << YAML::BeginMap;
		WriteField(out, "BaseColor", Value::Color4(properties.BaseColor));
		WriteField(out, "BaseColorMap", Value::Asset(properties.BaseColorMap));
		WriteField(out, "BaseColorMapUVSet", Value::Int(properties.BaseColorMapUVSet));
		WriteField(out, "Metallic", Value::Float(properties.Metallic));
		WriteField(out, "Roughness", Value::Float(properties.Roughness));
		WriteField(out, "MetallicRoughnessMap", Value::Asset(properties.MetallicRoughnessMap));
		WriteField(out, "MetallicRoughnessMapUVSet", Value::Int(properties.MetallicRoughnessMapUVSet));
		WriteField(out, "NormalMap", Value::Asset(properties.NormalMap));
		WriteField(out, "NormalMapUVSet", Value::Int(properties.NormalMapUVSet));
		WriteField(out, "NormalScale", Value::Float(properties.NormalScale));
		WriteField(out, "OcclusionMap", Value::Asset(properties.OcclusionMap));
		WriteField(out, "OcclusionMapUVSet", Value::Int(properties.OcclusionMapUVSet));
		WriteField(out, "OcclusionStrength", Value::Float(properties.OcclusionStrength));
		WriteField(out, "Emissive", Value::Color3(properties.Emissive));
		WriteField(out, "EmissiveIntensity", Value::Float(properties.EmissiveIntensity));
		WriteField(out, "EmissiveMap", Value::Asset(properties.EmissiveMap));
		WriteField(out, "EmissiveMapUVSet", Value::Int(properties.EmissiveMapUVSet));
		WriteField(out, "AlphaMode", Value::Enum(static_cast<int64_t>(properties.AlphaMode)), alphaMode);
		WriteField(out, "AlphaCutoff", Value::Float(properties.AlphaCutoff));
		WriteField(out, "DoubleSided", Value::Bool(properties.DoubleSided));
		WriteField(out, "Tiling", Value::Vec2(properties.Tiling));
		WriteField(out, "Offset", Value::Vec2(properties.Offset));
		WriteField(out, "UVRotation", Value::Float(properties.UVRotation));
		out << YAML::EndMap;
		out << YAML::EndMap;

		std::string text = out.c_str();
		text.push_back('\n');
		return text;
	}

	Result<MaterialProperties> MaterialSerializer::Deserialize(std::string_view yaml, const IAssetReferenceResolver* resolver, std::vector<std::string>* warnings)
	{
		YAML::Node root;
		try
		{
			root = YAML::Load(std::string(yaml));
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid YAML at line {}, column {}: {}", exception.mark.line + 1, exception.mark.column + 1, exception.msg);
		}

		try
		{
			if (!root.IsMap() || !root["Material"])
				return Error("not a Melaphyre material file (no 'Material' key)");

			const YAML::Node version = root["FileVersion"];
			int fileVersion = 1;
			if (!version)
			{
				if (warnings)
					warnings->push_back("the file has no FileVersion; version 1 was assumed");
			}
			else if (!YAML::convert<int>::decode(version, fileVersion) || fileVersion < 1)
				return Error("invalid FileVersion");
			if (fileVersion > CurrentFileVersion)
				return Error("the material was written by a newer Melaphyre (FileVersion {}, this engine reads up to {})", fileVersion, CurrentFileVersion);

			const YAML::Node map = root["Material"];
			if (!map.IsMap())
				return Error("'Material' must be a map of properties");

			for (const auto& entry : map)
			{
				const std::string key = entry.first.IsScalar() ? entry.first.Scalar() : std::string();
				if (std::find(std::begin(s_Keys), std::end(s_Keys), key) == std::end(s_Keys) && warnings)
					warnings->push_back(fmt::format("unknown material property '{}' was ignored", key));
			}

			MaterialReader reader(map, resolver, warnings);
			const MaterialProperties defaults;
			MaterialProperties properties;
			properties.BaseColor = reader.ReadColor4("BaseColor", defaults.BaseColor);
			properties.BaseColorMap = reader.ReadTexture("BaseColorMap");
			properties.BaseColorMapUVSet = reader.ReadUVSet("BaseColorMapUVSet");
			properties.Metallic = reader.ReadFloat("Metallic", defaults.Metallic, 0.0f, 1.0f);
			properties.Roughness = reader.ReadFloat("Roughness", defaults.Roughness, 0.0f, 1.0f);
			properties.MetallicRoughnessMap = reader.ReadTexture("MetallicRoughnessMap");
			properties.MetallicRoughnessMapUVSet = reader.ReadUVSet("MetallicRoughnessMapUVSet");
			properties.NormalMap = reader.ReadTexture("NormalMap");
			properties.NormalMapUVSet = reader.ReadUVSet("NormalMapUVSet");
			properties.NormalScale = reader.ReadFloat("NormalScale", defaults.NormalScale, -100.0f, 100.0f);
			properties.OcclusionMap = reader.ReadTexture("OcclusionMap");
			properties.OcclusionMapUVSet = reader.ReadUVSet("OcclusionMapUVSet");
			properties.OcclusionStrength = reader.ReadFloat("OcclusionStrength", defaults.OcclusionStrength, 0.0f, 1.0f);
			properties.Emissive = reader.ReadColor3("Emissive", defaults.Emissive);
			properties.EmissiveIntensity = reader.ReadFloat("EmissiveIntensity", defaults.EmissiveIntensity, 0.0f, 1.0e6f);
			properties.EmissiveMap = reader.ReadTexture("EmissiveMap");
			properties.EmissiveMapUVSet = reader.ReadUVSet("EmissiveMapUVSet");
			properties.AlphaMode = reader.ReadAlphaMode("AlphaMode");
			properties.AlphaCutoff = reader.ReadFloat("AlphaCutoff", defaults.AlphaCutoff, 0.0f, 1.0f);
			properties.DoubleSided = reader.ReadBool("DoubleSided", defaults.DoubleSided);
			properties.Tiling = reader.ReadVec2("Tiling", defaults.Tiling);
			properties.Offset = reader.ReadVec2("Offset", defaults.Offset);
			properties.UVRotation = reader.ReadFloat("UVRotation", defaults.UVRotation, -36000.0f, 36000.0f);
			return properties;
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid material data: {}", exception.what());
		}
	}

	Result<void> MaterialSerializer::SaveToFile(const MaterialProperties& properties, const std::filesystem::path& path)
	{
		return FileSystem::WriteTextAtomic(path, Serialize(properties));
	}

	Result<MaterialProperties> MaterialSerializer::LoadFromFile(const std::filesystem::path& path, const IAssetReferenceResolver* resolver, std::vector<std::string>* warnings)
	{
		Result<std::string> text = VirtualFileSystem::ReadText(path);
		if (text.IsError())
			return Error(text.GetError());
		Result<MaterialProperties> properties = Deserialize(*text, resolver, warnings);
		if (properties.IsError())
			return Error("{}: {}", FileSystem::ToUTF8(path), properties.GetError());
		return properties;
	}

}
