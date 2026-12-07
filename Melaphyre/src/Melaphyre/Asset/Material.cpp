#include "mppch.h"
#include "Material.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/VirtualFileSystem.h"
#include "Melaphyre/Reflection/ValueSerialization.h"

#include <yaml-cpp/yaml.h>

#include <cctype>

namespace Melaphyre {

	namespace {

		const std::vector<std::string> s_AlphaModeNames = { "Opaque", "Mask", "Blend" };
		const std::vector<std::string> s_ShadingModelNames = { "Lit", "Unlit" };

		constexpr std::string_view s_Keys[] = {
			"ShadingModel",
			"VertexColor",
			"Shader",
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
			"Parameters",
		};

		bool IsParameterName(std::string_view name)
		{
			if (name.empty() || name.size() > 64 || !(std::isalpha(static_cast<unsigned char>(name[0])) || name[0] == '_'))
				return false;
			return std::all_of(name.begin(), name.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
		}

		// The stored shape of a parameter value read without a schema: numbers become Float, lists of two
		// to four numbers a vector, references an Asset. Null for anything else.
		std::optional<Value> NormalizeParameterValue(const Value& value)
		{
			switch (value.GetType())
			{
				case ValueType::Int:
				case ValueType::Float:
				{
					const double number = *value.ToFloat();
					return std::isfinite(number) ? std::optional<Value>(Value::Float(number)) : std::nullopt;
				}
				case ValueType::Vec2:
				case ValueType::Vec3:
				case ValueType::Vec4:
				case ValueType::Color3:
				case ValueType::Color4: return value;
				// Parameter assets are textures (the only asset property type).
				case ValueType::Asset: return Value::Asset(value.GetAsset().Handle, AssetType::Texture2D);
				case ValueType::Array:
				{
					const size_t count = value.GetArray().size();
					if (count == 2)
						return value.ToVec2().IsOk() ? std::optional<Value>(Value::Vec2(*value.ToVec2())) : std::nullopt;
					if (count == 3)
						return value.ToVec3().IsOk() ? std::optional<Value>(Value::Vec3(*value.ToVec3())) : std::nullopt;
					if (count == 4)
						return value.ToVec4().IsOk() ? std::optional<Value>(Value::Vec4(*value.ToVec4())) : std::nullopt;
					return std::nullopt;
				}
				default: return std::nullopt;
			}
		}

		bool IsFiniteParameter(const Value& value)
		{
			switch (value.GetType())
			{
				case ValueType::Float: return std::isfinite(value.GetFloat());
				case ValueType::Vec2: return std::isfinite(value.GetVec2().x) && std::isfinite(value.GetVec2().y);
				case ValueType::Vec3:
				case ValueType::Color3:
				{
					const glm::vec3 v = value.GetVec3();
					return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
				}
				case ValueType::Vec4:
				case ValueType::Color4:
				{
					const glm::vec4 v = value.GetVec4();
					return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
				}
				default: return true;
			}
		}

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

			AssetHandle ReadShader(std::string_view key)
			{
				std::optional<Value> value = Read(key, ValueType::Asset, AssetType::SurfaceShader);
				return value ? value->GetAsset().Handle : AssetHandle(0);
			}

			MaterialShadingModel ReadShadingModel(std::string_view key)
			{
				std::optional<Value> value = Read(key, ValueType::Enum, AssetType::None, &s_ShadingModelNames);
				if (!value)
					return MaterialShadingModel::Lit;
				if (value->GetEnum() < 0 || value->GetEnum() >= static_cast<int64_t>(s_ShadingModelNames.size()))
				{
					Warn("{}: {} is not a shading model; Lit was used", key, value->GetEnum());
					return MaterialShadingModel::Lit;
				}
				return static_cast<MaterialShadingModel>(value->GetEnum());
			}

			// Parameters: a map of names to numbers, number lists or texture references. Bad entries are
			// warnings and skipped; the map is read in file order and stored sorted.
			std::vector<MaterialParameter> ReadParameters(std::string_view key)
			{
				const YAML::Node node = m_Map[std::string(key)];
				std::vector<MaterialParameter> parameters;
				if (!node || node.IsNull())
					return parameters;
				if (!node.IsMap())
				{
					Warn("{}: expected a map of parameter values; it was ignored", key);
					return parameters;
				}
				MaterialProperties sorted;
				for (const auto& entry : node)
				{
					const std::string name = entry.first.IsScalar() ? entry.first.Scalar() : std::string();
					if (!IsParameterName(name))
					{
						Warn("{}: '{}' is not a parameter name (letters, digits and _, at most 64); it was ignored", key, name);
						continue;
					}
					if (sorted.FindParameter(name))
					{
						Warn("{}.{}: the parameter appears twice; the first value was kept", key, name);
						continue;
					}
					if (sorted.Parameters.size() >= MaxMaterialParameters)
					{
						Warn("{}: more than {} parameters; '{}' and the rest were ignored", key, MaxMaterialParameters, name);
						break;
					}
					if (entry.second.IsNull())
						continue;

					ValueReadContext context;
					context.Resolver = m_Resolver;
					context.Warnings = m_Warnings;
					context.AssetFilter = AssetType::Texture2D;
					Result<Value> read = ReadValue(entry.second, context);
					// A string is a text reference to a texture.
					if (read.IsOk() && read->GetType() == ValueType::String)
					{
						context.ExpectedType = ValueType::Asset;
						read = ReadValue(entry.second, context);
					}
					if (read.IsError())
					{
						Warn("{}.{}: {}; it was ignored", key, name, read.GetError());
						continue;
					}
					std::optional<Value> value = NormalizeParameterValue(*read);
					if (!value || !IsFiniteParameter(*value))
					{
						Warn("{}.{}: expected a number, a list of 2 to 4 numbers or a texture; it was ignored", key, name);
						continue;
					}
					sorted.SetParameter(name, std::move(*value));
				}
				return std::move(sorted.Parameters);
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
			std::optional<Value> Read(std::string_view key, ValueType type, AssetType assetFilter = AssetType::Texture2D, const std::vector<std::string>* enumNames = &s_AlphaModeNames)
			{
				const YAML::Node node = m_Map[std::string(key)];
				if (!node || node.IsNull())
					return std::nullopt;

				ValueReadContext context;
				context.ExpectedType = type;
				context.AssetFilter = assetFilter;
				context.EnumNames = enumNames;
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
		for (const MaterialParameter& parameter : Parameters)
		{
			if (parameter.Data.GetType() == ValueType::Asset && static_cast<uint64_t>(parameter.Data.GetAsset().Handle) != 0)
				handles.push_back(parameter.Data.GetAsset().Handle);
		}
		return handles;
	}

	const Value* MaterialProperties::FindParameter(std::string_view name) const
	{
		const auto found = std::lower_bound(Parameters.begin(), Parameters.end(), name, [](const MaterialParameter& parameter, std::string_view key) { return parameter.Name < key; });
		return found != Parameters.end() && found->Name == name ? &found->Data : nullptr;
	}

	void MaterialProperties::SetParameter(std::string_view name, Value value)
	{
		const auto found = std::lower_bound(Parameters.begin(), Parameters.end(), name, [](const MaterialParameter& parameter, std::string_view key) { return parameter.Name < key; });
		if (found != Parameters.end() && found->Name == name)
			found->Data = std::move(value);
		else
			Parameters.insert(found, MaterialParameter{ std::string(name), std::move(value) });
	}

	bool MaterialProperties::RemoveParameter(std::string_view name)
	{
		const auto found = std::lower_bound(Parameters.begin(), Parameters.end(), name, [](const MaterialParameter& parameter, std::string_view key) { return parameter.Name < key; });
		if (found == Parameters.end() || found->Name != name)
			return false;
		Parameters.erase(found);
		return true;
	}

	std::string MaterialSerializer::Serialize(const MaterialProperties& properties)
	{
		ValueWriteContext alphaMode;
		alphaMode.EnumNames = &s_AlphaModeNames;
		ValueWriteContext shadingModel;
		shadingModel.EnumNames = &s_ShadingModelNames;

		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "FileVersion" << YAML::Value << CurrentFileVersion;
		out << YAML::Key << "Material" << YAML::Value << YAML::BeginMap;
		WriteField(out, "ShadingModel", Value::Enum(static_cast<int64_t>(properties.ShadingModel)), shadingModel);
		WriteField(out, "VertexColor", Value::Bool(properties.VertexColor));
		WriteField(out, "Shader", Value::Asset(properties.Shader));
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
		out << YAML::Key << "Parameters" << YAML::Value << YAML::BeginMap;
		ValueWriteContext untyped;
		untyped.Untyped = true;
		for (const MaterialParameter& parameter : properties.Parameters)
		{
			// Memory handles never reach files.
			if (parameter.Data.GetType() == ValueType::Asset && !IsPersistentAssetHandle(parameter.Data.GetAsset().Handle) && !IsBuiltinAssetHandle(parameter.Data.GetAsset().Handle))
				continue;
			WriteField(out, parameter.Name, parameter.Data, untyped);
		}
		out << YAML::EndMap;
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
			properties.ShadingModel = reader.ReadShadingModel("ShadingModel");
			properties.VertexColor = reader.ReadBool("VertexColor", defaults.VertexColor);
			properties.Shader = reader.ReadShader("Shader");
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
			properties.Parameters = reader.ReadParameters("Parameters");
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
