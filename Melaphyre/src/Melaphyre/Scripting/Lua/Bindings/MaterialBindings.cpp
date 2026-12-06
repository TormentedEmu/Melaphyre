#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/SurfaceShader.h"
#include "Melaphyre/Core/Unicode.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaComponentProxy.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"
#include "Melaphyre/Scripting/Lua/LuaValue.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

#include <array>
#include <utility>

// Material: the properties of a material asset (Asset/Material.h) and its surface shader parameters,
// Assets.CreateMaterial and the MeshRenderer material slots. Changes go through the asset system: the material is edited in place
// and its version bumped (AssetManagerBase::MarkAssetModified), so the renderer rebuilds what it
// derived from it. Project and built-in materials are read-only from scripts (Play-mode edits must
// not leak into the project); scripts change copies: renderer:GetMaterialInstance (Unity's
// renderer.material) or Assets.CreateMaterial. Those copies belong to the scene and are removed
// when it stops.

namespace Melaphyre {

	namespace {

		constexpr std::string_view MeshRendererName = "MeshRenderer";
		constexpr size_t MaxNameLength = 1024;

		enum class FieldKind : uint8_t
		{
			Float = 0,
			Color4,
			Color3,
			Vec2,
			Texture,
			UVSet,
			AlphaMode,
			Bool,
			ShadingModel,
			Shader
		};

		// One PBR property of MaterialProperties as Lua sees it. Ranges match the .mat reader
		// (MaterialSerializer), so every value a script sets can be saved and loaded again.
		struct MaterialField
		{
			const char* Name;
			const char* Type;
			const char* Description;
			FieldKind Kind;
			float MaterialProperties::* Float = nullptr;
			float Min = 0.0f;
			float Max = 0.0f;
			glm::vec4 MaterialProperties::* Vec4 = nullptr;
			glm::vec3 MaterialProperties::* Vec3 = nullptr;
			glm::vec2 MaterialProperties::* Vec2 = nullptr;
			AssetHandle MaterialProperties::* Texture = nullptr;
			uint32_t MaterialProperties::* UVSet = nullptr;
			MaterialAlphaMode MaterialProperties::* AlphaMode = nullptr;
			bool MaterialProperties::* Bool = nullptr;
			MaterialShadingModel MaterialProperties::* ShadingModel = nullptr;
		};

		constexpr MaterialField FloatField(const char* name, const char* description, float MaterialProperties::* member, float min, float max)
		{
			MaterialField field{ name, "number", description, FieldKind::Float };
			field.Float = member;
			field.Min = min;
			field.Max = max;
			return field;
		}

		constexpr MaterialField TextureField(const char* name, const char* description, AssetHandle MaterialProperties::* member)
		{
			MaterialField field{ name, "Asset|nil", description, FieldKind::Texture };
			field.Texture = member;
			return field;
		}

		constexpr MaterialField UVSetField(const char* name, const char* description, uint32_t MaterialProperties::* member)
		{
			MaterialField field{ name, "integer", description, FieldKind::UVSet };
			field.UVSet = member;
			return field;
		}

		constexpr MaterialField Color4Field(const char* name, const char* description, glm::vec4 MaterialProperties::* member)
		{
			MaterialField field{ name, "Color", description, FieldKind::Color4 };
			field.Vec4 = member;
			return field;
		}

		constexpr MaterialField Color3Field(const char* name, const char* description, glm::vec3 MaterialProperties::* member)
		{
			MaterialField field{ name, "Color", description, FieldKind::Color3 };
			field.Vec3 = member;
			return field;
		}

		constexpr MaterialField Vec2Field(const char* name, const char* description, glm::vec2 MaterialProperties::* member)
		{
			MaterialField field{ name, "Vec2", description, FieldKind::Vec2 };
			field.Vec2 = member;
			return field;
		}

		constexpr MaterialField AlphaModeField()
		{
			MaterialField field{ "alphaMode", "\"Opaque\"|\"Mask\"|\"Blend\"", "How alpha is used: Opaque ignores it, Mask cuts pixels below alphaCutoff, Blend is transparent.", FieldKind::AlphaMode };
			field.AlphaMode = &MaterialProperties::AlphaMode;
			return field;
		}

		constexpr MaterialField BoolField(const char* name, const char* description, bool MaterialProperties::* member)
		{
			MaterialField field{ name, "boolean", description, FieldKind::Bool };
			field.Bool = member;
			return field;
		}

		constexpr MaterialField ShadingModelField()
		{
			MaterialField field{ "shadingModel", "\"Lit\"|\"Unlit\"", "Lit: physically based lighting. Unlit: the colour as it is (base colour, vertex colour, emission), no lighting.", FieldKind::ShadingModel };
			field.ShadingModel = &MaterialProperties::ShadingModel;
			return field;
		}

		constexpr MaterialField ShaderField()
		{
			MaterialField field{ "shader", "Asset|nil", "The surface shader (a .hlsl SurfaceShader asset) whose Surface() edits the surface, or nil for the built-in surface.", FieldKind::Shader };
			field.Texture = &MaterialProperties::Shader;
			return field;
		}

		constexpr MaterialField Fields[] = {
			ShadingModelField(),
			BoolField("vertexColor", "Multiply the base colour by the mesh's vertex colour.", &MaterialProperties::VertexColor),
			ShaderField(),
			Color4Field("baseColor", "Base colour (sRGB like every Color; alpha is the opacity for Mask and Blend).", &MaterialProperties::BaseColor),
			TextureField("baseColorMap", "Base colour texture (Texture2D) multiplied with baseColor, or nil.", &MaterialProperties::BaseColorMap),
			UVSetField("baseColorMapUVSet", "UV set (0 or 1) baseColorMap samples.", &MaterialProperties::BaseColorMapUVSet),
			FloatField("metallic", "Metalness, 0 to 1.", &MaterialProperties::Metallic, 0.0f, 1.0f),
			FloatField("roughness", "Roughness, 0 (mirror) to 1 (matte).", &MaterialProperties::Roughness, 0.0f, 1.0f),
			TextureField("metallicRoughnessMap", "Texture with roughness in G and metalness in B, or nil.", &MaterialProperties::MetallicRoughnessMap),
			UVSetField("metallicRoughnessMapUVSet", "UV set (0 or 1) metallicRoughnessMap samples.", &MaterialProperties::MetallicRoughnessMapUVSet),
			TextureField("normalMap", "Tangent-space normal map, or nil.", &MaterialProperties::NormalMap),
			UVSetField("normalMapUVSet", "UV set (0 or 1) normalMap samples.", &MaterialProperties::NormalMapUVSet),
			FloatField("normalScale", "Strength of the normal map, -100 to 100.", &MaterialProperties::NormalScale, -100.0f, 100.0f),
			TextureField("occlusionMap", "Ambient occlusion texture (R channel), or nil.", &MaterialProperties::OcclusionMap),
			UVSetField("occlusionMapUVSet", "UV set (0 or 1) occlusionMap samples.", &MaterialProperties::OcclusionMapUVSet),
			FloatField("occlusionStrength", "Strength of the occlusion map, 0 to 1.", &MaterialProperties::OcclusionStrength, 0.0f, 1.0f),
			Color3Field("emissive", "Emitted colour (sRGB; alpha is ignored).", &MaterialProperties::Emissive),
			FloatField("emissiveIntensity", "Multiplier of the emitted colour, 0 to 1000000 (above 1 for HDR glow).", &MaterialProperties::EmissiveIntensity, 0.0f, 1.0e6f),
			TextureField("emissiveMap", "Emission texture multiplied with emissive, or nil.", &MaterialProperties::EmissiveMap),
			UVSetField("emissiveMapUVSet", "UV set (0 or 1) emissiveMap samples.", &MaterialProperties::EmissiveMapUVSet),
			AlphaModeField(),
			FloatField("alphaCutoff", "Alpha below which Mask materials discard pixels, 0 to 1.", &MaterialProperties::AlphaCutoff, 0.0f, 1.0f),
			BoolField("doubleSided", "Draw back faces too.", &MaterialProperties::DoubleSided),
			Vec2Field("tiling", "UV scale of every texture.", &MaterialProperties::Tiling),
			Vec2Field("offset", "UV offset of every texture.", &MaterialProperties::Offset),
			FloatField("uvRotation", "UV rotation of every texture in degrees (counter-clockwise), -36000 to 36000.", &MaterialProperties::UVRotation, -36000.0f, 36000.0f),
		};

		constexpr std::string_view AlphaModeNames[] = { "Opaque", "Mask", "Blend" };
		constexpr std::string_view ShadingModelNames[] = { "Lit", "Unlit" };

		// "Material.metallic" for error messages, formatted without allocating (property access may
		// run every frame).
		class MemberName
		{
		public:
			MemberName(std::string_view owner, std::string_view member)
			{
				const auto result = fmt::format_to_n(m_Buffer.data(), m_Buffer.size(), "{}.{}", owner, member);
				m_Length = std::min(result.size, m_Buffer.size());
			}

			std::string_view View() const { return std::string_view(m_Buffer.data(), m_Length); }
		private:
			std::array<char, 96> m_Buffer{};
			size_t m_Length = 0;
		};

		// Range bounds as written in the documentation (1000000, not 1e+06).
		std::string FormatBound(float value)
		{
			const double rounded = std::round(static_cast<double>(value));
			if (rounded == static_cast<double>(value) && std::abs(rounded) < 1e15)
				return fmt::format("{}", static_cast<int64_t>(rounded));
			return fmt::format("{}", value);
		}

		// --- Access -------------------------------------------------------------------------------

		Ref<Material> FindMaterial(AssetHandle handle)
		{
			AssetManagerBase& manager = AssetManager::GetActive();
			if (manager.GetAssetType(handle) != AssetType::Material)
				return nullptr;
			return manager.GetAsset<Material>(handle);
		}

		Ref<Material> RequireMaterial(lua_State* L, const ScriptMaterial& self, std::string_view what)
		{
			Ref<Material> material = FindMaterial(self.Handle);
			if (!material)
				ScriptRaise(L, "{}: material {} does not exist any more", what, static_cast<uint64_t>(self.Handle));
			return material;
		}

		std::string DisplayName(AssetHandle handle, const Material& material)
		{
			if (!material.GetName().empty())
				return material.GetName();
			const std::string path = AssetManager::GetActive().GetReferenceText(handle);
			return path.empty() ? fmt::format("{}", static_cast<uint64_t>(handle)) : path;
		}

		// Memory materials only: project and built-in materials are shared with the edited project.
		Ref<Material> RequireWritableMaterial(lua_State* L, const ScriptMaterial& self, std::string_view what)
		{
			Ref<Material> material = RequireMaterial(L, self, what);
			if (!IsMemoryAssetHandle(self.Handle))
				ScriptRaise(L, "{}: '{}' is a {} material and read-only from scripts; change a copy from renderer:GetMaterialInstance() or Assets.CreateMaterial(material)", what, DisplayName(self.Handle, *material), IsBuiltinAssetHandle(self.Handle) ? "built-in" : "project");
			return material;
		}

		float ToFloat(lua_State* L, const MaterialField& field, int index, std::string_view what)
		{
			if (lua_type(L, index) != LUA_TNUMBER)
				ScriptRaise(L, "{} expects a number (got {})", what, LuaTypeName(L, index));
			const double value = lua_tonumber(L, index);
			if (!std::isfinite(value) || value < field.Min || value > field.Max)
				ScriptRaise(L, "{} must be between {} and {} (got {})", what, FormatBound(field.Min), FormatBound(field.Max), value);
			return static_cast<float>(value);
		}

		glm::vec4 ToColor(lua_State* L, int index, std::string_view what)
		{
			if (lua_type(L, index) != LUA_TUSERDATA || !sol::stack::check<ScriptColor>(L, index, &sol::no_panic))
				ScriptRaise(L, "{} expects a Color (got {})", what, LuaTypeName(L, index));
			const ScriptColor& color = sol::stack::get<const ScriptColor&>(L, index);
			const glm::vec4 value(color.r, color.g, color.b, color.a);
			if (!Math::IsFinite(glm::vec3(value)) || !std::isfinite(value.a))
				ScriptRaise(L, "{} must be a finite colour", what);
			return value;
		}

		glm::vec2 ToVec2(lua_State* L, int index, std::string_view what)
		{
			if (lua_type(L, index) != LUA_TUSERDATA || !sol::stack::check<glm::vec2>(L, index, &sol::no_panic))
				ScriptRaise(L, "{} expects a Vec2 (got {})", what, LuaTypeName(L, index));
			const glm::vec2 value = sol::stack::get<const glm::vec2&>(L, index);
			if (!std::isfinite(value.x) || !std::isfinite(value.y))
				ScriptRaise(L, "{} must be finite", what);
			return value;
		}

		AssetHandle ToTexture(lua_State* L, int index, std::string_view what)
		{
			if (lua_isnoneornil(L, index))
				return 0;
			std::optional<AssetHandle> handle = ResolveAssetArgument(L, index, AssetType::Texture2D, what);
			if (!handle)
				ScriptRaise(L, "{}: no texture at '{}'", what, LuaStringView(L, index));
			const AssetType type = AssetManager::GetActive().GetAssetType(*handle);
			if (type != AssetType::Texture2D)
				ScriptRaise(L, "{} expects a Texture2D (got {})", what, type == AssetType::None ? std::string("an unknown asset") : fmt::format("a {}", AssetTypeToString(type)));
			return *handle;
		}

		AssetHandle ToShader(lua_State* L, int index, std::string_view what)
		{
			if (lua_isnoneornil(L, index))
				return 0;
			std::optional<AssetHandle> handle = ResolveAssetArgument(L, index, AssetType::SurfaceShader, what);
			if (!handle)
				ScriptRaise(L, "{}: no surface shader at '{}'", what, LuaStringView(L, index));
			const AssetType type = AssetManager::GetActive().GetAssetType(*handle);
			if (type != AssetType::SurfaceShader)
				ScriptRaise(L, "{} expects a SurfaceShader (got {})", what, type == AssetType::None ? std::string("an unknown asset") : fmt::format("a {}", AssetTypeToString(type)));
			return *handle;
		}

		MaterialShadingModel ToShadingModel(lua_State* L, int index, std::string_view what)
		{
			if (lua_type(L, index) == LUA_TSTRING)
			{
				const std::string_view name = LuaStringView(L, index);
				for (size_t i = 0; i < std::size(ShadingModelNames); i++)
				{
					if (ShadingModelNames[i] == name)
						return static_cast<MaterialShadingModel>(i);
				}
				ScriptRaise(L, "{}: '{}' is not one of \"Lit\", \"Unlit\"", what, name);
			}
			ScriptRaise(L, "{} expects \"Lit\" or \"Unlit\" (got {})", what, LuaTypeName(L, index));
		}

		MaterialAlphaMode ToAlphaMode(lua_State* L, int index, std::string_view what)
		{
			if (lua_type(L, index) == LUA_TSTRING)
			{
				const std::string_view name = LuaStringView(L, index);
				for (size_t i = 0; i < std::size(AlphaModeNames); i++)
				{
					if (AlphaModeNames[i] == name)
						return static_cast<MaterialAlphaMode>(i);
				}
				ScriptRaise(L, "{}: '{}' is not one of \"Opaque\", \"Mask\", \"Blend\"", what, name);
			}
			if (lua_isinteger(L, index))
			{
				const lua_Integer value = lua_tointeger(L, index);
				if (value >= 0 && value < static_cast<lua_Integer>(std::size(AlphaModeNames)))
					return static_cast<MaterialAlphaMode>(value);
				ScriptRaise(L, "{}: {} is not an alpha mode (0 to 2)", what, value);
			}
			ScriptRaise(L, "{} expects \"Opaque\", \"Mask\" or \"Blend\" (got {})", what, LuaTypeName(L, index));
		}

		// Converts the Lua value at `index` and stores it in `properties`; raises for invalid values
		// without changing anything.
		void ApplyField(lua_State* L, const MaterialField& field, MaterialProperties& properties, int index, std::string_view what)
		{
			switch (field.Kind)
			{
				case FieldKind::Float: properties.*field.Float = ToFloat(L, field, index, what); break;
				case FieldKind::Color4: properties.*field.Vec4 = ToColor(L, index, what); break;
				case FieldKind::Color3: properties.*field.Vec3 = glm::vec3(ToColor(L, index, what)); break;
				case FieldKind::Vec2: properties.*field.Vec2 = ToVec2(L, index, what); break;
				case FieldKind::Texture: properties.*field.Texture = ToTexture(L, index, what); break;
				case FieldKind::UVSet:
				{
					if (!lua_isinteger(L, index) || (lua_tointeger(L, index) != 0 && lua_tointeger(L, index) != 1))
						ScriptRaise(L, "{} must be 0 or 1 (got {})", what, lua_isinteger(L, index) ? std::to_string(lua_tointeger(L, index)) : LuaTypeName(L, index));
					properties.*field.UVSet = static_cast<uint32_t>(lua_tointeger(L, index));
					break;
				}
				case FieldKind::AlphaMode: properties.*field.AlphaMode = ToAlphaMode(L, index, what); break;
				case FieldKind::ShadingModel: properties.*field.ShadingModel = ToShadingModel(L, index, what); break;
				case FieldKind::Shader: properties.*field.Texture = ToShader(L, index, what); break;
				case FieldKind::Bool:
				{
					if (lua_type(L, index) != LUA_TBOOLEAN)
						ScriptRaise(L, "{} expects a boolean (got {})", what, LuaTypeName(L, index));
					properties.*field.Bool = lua_toboolean(L, index) != 0;
					break;
				}
			}
		}

		void PushField(lua_State* L, const MaterialField& field, const MaterialProperties& properties)
		{
			switch (field.Kind)
			{
				case FieldKind::Float: lua_pushnumber(L, static_cast<lua_Number>(properties.*field.Float)); break;
				case FieldKind::Color4:
				{
					const glm::vec4& color = properties.*field.Vec4;
					sol::stack::push(L, ScriptColor{ color.r, color.g, color.b, color.a });
					break;
				}
				case FieldKind::Color3:
				{
					const glm::vec3& color = properties.*field.Vec3;
					sol::stack::push(L, ScriptColor{ color.r, color.g, color.b, 1.0f });
					break;
				}
				case FieldKind::Vec2: sol::stack::push(L, properties.*field.Vec2); break;
				case FieldKind::Texture: PushAssetReference(L, properties.*field.Texture, AssetType::Texture2D); break;
				case FieldKind::UVSet: lua_pushinteger(L, static_cast<lua_Integer>(properties.*field.UVSet)); break;
				case FieldKind::AlphaMode:
				{
					const std::string_view name = AlphaModeNames[static_cast<size_t>(properties.*field.AlphaMode) % std::size(AlphaModeNames)];
					lua_pushlstring(L, name.data(), name.size());
					break;
				}
				case FieldKind::Bool: lua_pushboolean(L, properties.*field.Bool ? 1 : 0); break;
				case FieldKind::ShadingModel:
				{
					const std::string_view name = ShadingModelNames[static_cast<size_t>(properties.*field.ShadingModel) % std::size(ShadingModelNames)];
					lua_pushlstring(L, name.data(), name.size());
					break;
				}
				case FieldKind::Shader: PushAssetReference(L, properties.*field.Texture, AssetType::SurfaceShader); break;
			}
		}

		const MaterialField* FindField(std::string_view name)
		{
			for (const MaterialField& field : Fields)
			{
				if (name == field.Name)
					return &field;
			}
			return nullptr;
		}

		std::vector<std::string> FieldNames()
		{
			std::vector<std::string> names;
			for (const MaterialField& field : Fields)
				names.emplace_back(field.Name);
			names.emplace_back("name");
			return names;
		}

		// --- Material members -----------------------------------------------------------------------

		template<size_t Index>
		sol::stack_count GetField(const ScriptMaterial& self, sol::this_state state)
		{
			const MaterialField& field = Fields[Index];
			Ref<Material> material = RequireMaterial(state, self, MemberName("Material", field.Name).View());
			PushField(state, field, material->GetProperties());
			return sol::stack_count(1);
		}

		template<size_t Index>
		void SetField(const ScriptMaterial& self, sol::stack_object value, sol::this_state state)
		{
			const MaterialField& field = Fields[Index];
			const MemberName what("Material", field.Name);
			Ref<Material> material = RequireWritableMaterial(state, self, what.View());
			// Converted into a copy first: an invalid value leaves the material unchanged.
			MaterialProperties properties = material->GetProperties();
			ApplyField(state, field, properties, value.stack_index(), what.View());
			material->GetProperties() = properties;
			AssetManager::GetActive().MarkAssetModified(self.Handle);
		}

		template<size_t... Indices>
		void BindFields(LuaTypeBinder<ScriptMaterial>& type, std::index_sequence<Indices...>)
		{
			(type.Property(Fields[Indices].Name, Fields[Indices].Type, Fields[Indices].Description, &GetField<Indices>, &SetField<Indices>), ...);
		}

		std::string MaterialID(const ScriptMaterial& self)
		{
			return fmt::format("{}", static_cast<uint64_t>(self.Handle));
		}

		std::string MaterialName(const ScriptMaterial& self, sol::this_state state)
		{
			return RequireMaterial(state, self, "Material.name")->GetName();
		}

		std::string MaterialPath(const ScriptMaterial& self)
		{
			return AssetManager::GetActive().GetReferenceText(self.Handle);
		}

		bool MaterialIsValid(const ScriptMaterial& self)
		{
			return FindMaterial(self.Handle) != nullptr;
		}

		bool MaterialIsReadOnly(const ScriptMaterial& self)
		{
			return !IsMemoryAssetHandle(self.Handle);
		}

		// --- Surface shader parameters --------------------------------------------------------------

		// The Lua type a property's values convert from and to.
		LuaValueType ParameterType(const MaterialProperties& properties, std::string_view name)
		{
			LuaValueType type;
			if (const Ref<SurfaceShader> shader = MaterialParameters::FindShader(properties.Shader))
			{
				if (const SurfaceProperty* property = shader->FindProperty(name))
				{
					type.Type = property->GetValueType();
					if (property->IsTexture())
						type.AssetFilter = AssetType::Texture2D;
				}
			}
			return type;
		}

		sol::stack_count MaterialGetParameter(const ScriptMaterial& self, const std::string& name, sol::this_state state)
		{
			lua_State* L = state;
			Ref<Material> material = RequireMaterial(L, self, "Material:GetParameter");
			Result<Value> value = MaterialParameters::Get(material->GetProperties(), name);
			if (value.IsError())
				ScriptRaise(L, "Material:GetParameter: {}", value.GetError());
			if (value->GetType() == ValueType::Asset && static_cast<uint64_t>(value->GetAsset().Handle) == 0)
				lua_pushnil(L);
			else
				LuaValue::Push(L, *value, ParameterType(material->GetProperties(), name));
			return sol::stack_count(1);
		}

		void MaterialSetParameter(const ScriptMaterial& self, const std::string& name, sol::stack_object value, sol::this_state state)
		{
			lua_State* L = state;
			constexpr std::string_view what = "Material:SetParameter";
			Ref<Material> material = RequireWritableMaterial(L, self, what);
			// Converted into a copy first: an invalid value leaves the material unchanged.
			MaterialProperties properties = material->GetProperties();
			Value converted;
			if (value.valid() && value.get_type() != sol::type::lua_nil)
			{
				Result<Value> read = LuaValue::ToValue(L, value.stack_index(), ParameterType(properties, name));
				if (read.IsError())
					ScriptRaise(L, "{}({}): {}", what, name, read.GetError());
				converted = std::move(*read);
			}
			if (Result<void> set = MaterialParameters::Set(properties, name, converted); set.IsError())
				ScriptRaise(L, "{}: {}", what, set.GetError());
			material->GetProperties() = std::move(properties);
			AssetManager::GetActive().MarkAssetModified(self.Handle);
		}

		bool MaterialHasParameter(const ScriptMaterial& self, const std::string& name, sol::this_state state)
		{
			Ref<Material> material = RequireMaterial(state, self, "Material:HasParameter");
			const Ref<SurfaceShader> shader = MaterialParameters::FindShader(material->GetProperties().Shader);
			return shader && shader->FindProperty(name);
		}

		sol::stack_count MaterialGetParameterNames(const ScriptMaterial& self, sol::this_state state)
		{
			lua_State* L = state;
			Ref<Material> material = RequireMaterial(L, self, "Material:GetParameterNames");
			const Ref<SurfaceShader> shader = MaterialParameters::FindShader(material->GetProperties().Shader);
			const size_t count = shader ? shader->GetProperties().size() : 0;
			lua_createtable(L, static_cast<int>(count), 0);
			for (size_t i = 0; i < count; i++)
			{
				const std::string& name = shader->GetProperties()[i].Name;
				lua_pushlstring(L, name.data(), name.size());
				lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
			}
			return sol::stack_count(1);
		}

		bool MaterialEqual(sol::stack_object a, sol::stack_object b)
		{
			const std::optional<ScriptAsset> left = ToAssetReference(a.lua_state(), a.stack_index());
			const std::optional<ScriptAsset> right = ToAssetReference(b.lua_state(), b.stack_index());
			return left && right && left->Handle == right->Handle;
		}

		std::string MaterialToString(const ScriptMaterial& self)
		{
			Ref<Material> material = FindMaterial(self.Handle);
			if (!material)
				return fmt::format("Material(missing, {})", static_cast<uint64_t>(self.Handle));
			return fmt::format("Material('{}', {})", material->GetName(), static_cast<uint64_t>(self.Handle));
		}

		// --- Assets.CreateMaterial ----------------------------------------------------------------

		ScriptSystem& RequireSystem(lua_State* L, std::string_view what)
		{
			LuaContext::RequireScene(L, what);
			ScriptSystem* system = LuaContext::From(L).GetScriptSystem();
			if (!system)
				ScriptRaise(L, "{} requires a running scene", what);
			return *system;
		}

		std::string ValidateName(lua_State* L, int index, std::string_view what)
		{
			if (lua_type(L, index) != LUA_TSTRING)
				ScriptRaise(L, "{} expects a string (got {})", what, LuaTypeName(L, index));
			const std::string_view name = LuaStringView(L, index);
			if (name.size() > MaxNameLength || !Unicode::IsValidUTF8(name))
				ScriptRaise(L, "{} must be valid UTF-8 of at most {} bytes", what, MaxNameLength);
			return std::string(name);
		}

		sol::stack_count CreateMaterial(sol::stack_object source, sol::this_state state)
		{
			lua_State* L = state;
			ScriptSystem& system = RequireSystem(L, "Assets.CreateMaterial");
			MaterialProperties properties;
			std::string name = "Material";
			const int index = source.stack_index();
			if (std::optional<ScriptAsset> reference = ToAssetReference(L, index); reference && reference->Type == AssetType::Material)
			{
				Ref<Material> material = RequireMaterial(L, ScriptMaterial{ reference->Handle }, "Assets.CreateMaterial");
				properties = material->GetProperties();
				if (!material->GetName().empty())
					name = material->GetName();
			}
			else if (lua_type(L, index) == LUA_TTABLE)
			{
				// Raw iteration: no metamethods of the script's table run.
				lua_pushnil(L);
				while (lua_next(L, index))
				{
					if (lua_type(L, -2) != LUA_TSTRING)
						ScriptRaise(L, "Assets.CreateMaterial: property names must be strings (found a {} key)", LuaTypeName(L, -2));
					const std::string key(LuaStringView(L, -2));
					const std::string what = fmt::format("Assets.CreateMaterial: {}", key);
					if (key == "name")
						name = ValidateName(L, lua_gettop(L), what);
					else if (const MaterialField* field = FindField(key))
						ApplyField(L, *field, properties, lua_gettop(L), what);
					else
						ScriptRaise(L, "Assets.CreateMaterial: Material has no property '{}'{}", key, LuaBinding::Suggest(key, FieldNames()));
					lua_pop(L, 1);
				}
			}
			else if (!lua_isnoneornil(L, index))
				ScriptRaise(L, "Assets.CreateMaterial expects a table of properties or a Material (got {})", LuaTypeName(L, index));

			PushAssetReference(L, system.GetMaterials().Create(properties, std::move(name)), AssetType::Material);
			return sol::stack_count(1);
		}

		// --- MeshRenderer material slots ------------------------------------------------------------

		const ComponentInfo& MeshRendererInfo()
		{
			const ComponentInfo* info = ComponentRegistry::Find(entt::type_hash<MeshRendererComponent>::value());
			MP_CORE_ASSERT(info, "the MeshRenderer component is not registered");
			return *info;
		}

		// Slots: one per submesh of the mesh, or more when more materials are assigned (at least one).
		size_t SlotCount(const MeshRendererComponent& renderer)
		{
			size_t count = std::max<size_t>(renderer.Materials.size(), 1);
			AssetManagerBase& manager = AssetManager::GetActive();
			if (manager.GetAssetType(renderer.Mesh) == AssetType::StaticMesh)
			{
				if (Ref<StaticMesh> mesh = manager.GetAsset<StaticMesh>(renderer.Mesh))
					count = std::max(count, mesh->GetSubmeshes().size());
			}
			return count;
		}

		// The 0-based slot of a 1-based Lua index (default 1).
		size_t ToSlot(lua_State* L, const sol::optional<int64_t>& index, const MeshRendererComponent& renderer, std::string_view what)
		{
			const int64_t slot = index.value_or(1);
			const size_t count = SlotCount(renderer);
			if (slot < 1 || static_cast<uint64_t>(slot) > count)
				ScriptRaise(L, "{}: slot {} does not exist (the renderer has {} material slot{})", what, slot, count, count == 1 ? "" : "s");
			return static_cast<size_t>(slot - 1);
		}

		void AssignSlot(Entity entity, size_t slot, AssetHandle material)
		{
			auto& renderer = entity.GetComponent<MeshRendererComponent>();
			if (renderer.Materials.size() <= slot)
				renderer.Materials.resize(slot + 1, AssetHandle(0));
			renderer.Materials[slot] = material;
			entity.GetScene()->NotifyComponentChanged(entity, MeshRendererInfo());
		}

		sol::stack_count GetMaterial(sol::stack_object self, sol::optional<int64_t> index, sol::this_state state)
		{
			Entity entity = ResolveComponentProxy(state, self.stack_index(), MeshRendererName, "MeshRenderer:GetMaterial");
			const auto& renderer = entity.GetComponent<MeshRendererComponent>();
			const size_t slot = ToSlot(state, index, renderer, "MeshRenderer:GetMaterial");
			PushAssetReference(state, slot < renderer.Materials.size() ? renderer.Materials[slot] : AssetHandle(0), AssetType::Material);
			return sol::stack_count(1);
		}

		sol::stack_count GetMaterialInstance(sol::stack_object self, sol::optional<int64_t> index, sol::this_state state)
		{
			constexpr std::string_view what = "MeshRenderer:GetMaterialInstance";
			Entity entity = ResolveComponentProxy(state, self.stack_index(), MeshRendererName, what);
			ScriptSystem& system = RequireSystem(state, what);
			const size_t slot = ToSlot(state, index, entity.GetComponent<MeshRendererComponent>(), what);
			PushAssetReference(state, system.GetMaterials().GetInstance(entity, slot), AssetType::Material);
			return sol::stack_count(1);
		}

		void SetMaterial(sol::stack_object self, int64_t index, sol::stack_object material, sol::this_state state)
		{
			constexpr std::string_view what = "MeshRenderer:SetMaterial";
			Entity entity = ResolveComponentProxy(state, self.stack_index(), MeshRendererName, what);
			const size_t slot = ToSlot(state, index, entity.GetComponent<MeshRendererComponent>(), what);
			AssetHandle handle = 0;
			if (material.valid() && material.get_type() != sol::type::lua_nil)
			{
				std::optional<AssetHandle> resolved = ResolveAssetArgument(state, material.stack_index(), AssetType::Material, what);
				if (!resolved)
					ScriptRaise(state, "{}: no material at '{}'", what, LuaStringView(state, material.stack_index()));
				const AssetType type = AssetManager::GetActive().GetAssetType(*resolved);
				if (type != AssetType::Material)
					ScriptRaise(state, "{} expects a Material or nil (got {})", what, type == AssetType::None ? std::string("an unknown asset") : fmt::format("a {}", AssetTypeToString(type)));
				handle = *resolved;
			}
			AssignSlot(entity, slot, handle);
		}

	}

	void RegisterMaterialBindings(LuaApiBinder& binder)
	{
		auto type = binder.Type<ScriptMaterial>("Material",
			"A material asset and its PBR properties (metallic-roughness). Project and built-in materials are read-only from scripts; change a copy from renderer:GetMaterialInstance() or Assets.CreateMaterial(). Every change is seen by the renderer at once.");
		type.Property("id", "string", "The asset handle as a decimal string.", &MaterialID);
		type.Property("name", "string", "The material's name.", &MaterialName);
		type.Property("path", "string", "The asset path (\"Assets/Materials/Red.mat\", \"Builtin/DefaultMaterial\"); empty for materials made at run time.", &MaterialPath);
		type.Property("isValid", "boolean", "False once the material no longer exists.", &MaterialIsValid);
		type.Property("isReadOnly", "boolean", "True for project and built-in materials (scripts change copies).", &MaterialIsReadOnly);
		BindFields(type, std::make_index_sequence<std::size(Fields)>());
		type.Method("GetParameter", "(name: string): any",
			"The value of a surface shader property: number, Vec2, Vec3, Vec4, Color or Asset by its declaration (the stored value, else the default; nil for a texture property without a texture).", &MaterialGetParameter);
		type.Method("SetParameter", "(name: string, value: any)",
			"Sets a surface shader property (checked against the shader's declaration and range); nil resets it to the default. Raises for project and built-in materials, like every property.", &MaterialSetParameter);
		type.Method("HasParameter", "(name: string): boolean", "True when the material's surface shader declares the property.", &MaterialHasParameter);
		type.Method("GetParameterNames", "(): string[]", "The properties the material's surface shader declares, in declaration order (empty without a shader).", &MaterialGetParameterNames);
		type.Operator(sol::meta_function::equal_to, "__eq", "(other: Material|Asset): boolean", "True for the same material asset.", &MaterialEqual);
		type.Operator(sol::meta_function::to_string, "__tostring", "(): string", "Text such as \"Material('Red', 1234)\".", &MaterialToString);
		type.Finish();

		binder.Namespace("Assets", "The project's assets.")
			.Function("CreateMaterial", "(properties?: table|Material): Material",
				"A new material owned by the running scene (removed when it stops): a copy of a Material, or the defaults with the given properties ({ baseColor = Color(1, 0, 0), metallic = 0.5, name = \"Red\" }).", &CreateMaterial);

		binder.ComponentMethod(MeshRendererName, "GetMaterial", "(slot?: integer): Material|nil",
			"The material of a slot (1 = first submesh, the default), shared with everything that uses it; nil for an empty slot (drawn with the default material).", &GetMaterial);
		binder.ComponentMethod(MeshRendererName, "GetMaterialInstance", "(slot?: integer): Material",
			"This renderer's own copy of a slot's material (Unity's renderer.material): made on first use from the slot's material (or the default material) and assigned to the slot, so changes affect only this renderer.", &GetMaterialInstance);
		binder.ComponentMethod(MeshRendererName, "SetMaterial", "(slot: integer, material: Material|string|nil)",
			"Assigns a material (a Material, an asset path or id) to a slot; nil empties it (the default material).", &SetMaterial);
	}

}
