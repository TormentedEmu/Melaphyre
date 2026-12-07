#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Reflection/Value.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	struct MaterialProperties;

	// The type of a surface shader property (`#pragma property <type> ...`, Docs/Design/Materials.md §2.3).
	enum class SurfacePropertyType : uint8_t
	{
		Float = 0,
		Float2,
		Float3,
		Float4,
		Color,  // float4 in HLSL; stored sRGB like every engine colour, linear on the GPU (alpha linear)
		Texture // Texture2D<float4> plus <Name>Sampler
	};

	// What a texture property shows when the material has no texture for it.
	enum class SurfaceTextureDefault : uint8_t
	{
		White = 0,
		Black,
		Normal // a flat tangent-space normal
	};

	std::string_view SurfacePropertyTypeToString(SurfacePropertyType type);

	// One declared property.
	struct SurfaceProperty
	{
		std::string Name;
		SurfacePropertyType Type = SurfacePropertyType::Float;
		glm::vec4 Default = glm::vec4(0.0f); // unused components are 0; colours are sRGB
		SurfaceTextureDefault TextureDefault = SurfaceTextureDefault::White;
		std::optional<glm::vec2> Range;      // floats only: inclusive bounds
		uint32_t Line = 0;                   // the declaration's line (1-based)
		uint32_t Slot = 0;                   // the 16-byte constant slot, or the texture slot (0-3)

		bool IsTexture() const { return Type == SurfacePropertyType::Texture; }
		// Components of a value property (1-4); 0 for textures.
		uint32_t GetComponentCount() const;
		// The engine value type of the property's values: Float, Vec2, Vec3, Vec4, Color4 or Asset.
		ValueType GetValueType() const;
		Value GetDefaultValue() const;
		// A value from a command or a script, converted to the property's type: numbers for floats, lists
		// or vectors of the right size, colours with three or four components, texture assets (the caller
		// checks the asset's type). Errors explain what was expected; values outside the range are errors.
		Result<Value> Validate(const Value& value) const;
		// A stored value for rendering (Docs/Design/Materials.md §2.1): the default for a missing or
		// unusable value, clamped to the range. `problem` receives why the stored value was not used as it
		// is (empty when it was). Colours stay sRGB; textures give 0 here.
		glm::vec4 Resolve(const Value* value, std::string* problem = nullptr) const;
		// The texture of a stored value; 0 (the property's default) when there is none or it is not an asset.
		AssetHandle ResolveTexture(const Value* value, std::string* problem = nullptr) const;
	};

	// The pixel programs a surface shader compiles to (Docs/Design/Materials.md §4.1).
	enum class SurfaceProgram : uint8_t
	{
		ForwardLitOpaque = 0,
		ForwardLitMask,
		ForwardLitBlend,
		ForwardLitOpaqueBurley,
		ForwardLitMaskBurley,
		ForwardLitBlendBurley,
		ForwardUnlitOpaque,
		ForwardUnlitMask,
		ForwardUnlitBlend,
		PrepassMask, // the masked depth and shadow programs of Lit materials,
		PrepassMaskPick,
		ShadowMask,
		PrepassMaskUnlit, // and of Unlit ones (MP_SHADING_MODEL is the same in every pass)
		PrepassMaskPickUnlit,
		ShadowMaskUnlit,
		Count
	};

	inline constexpr size_t SurfaceProgramCount = static_cast<size_t>(SurfaceProgram::Count);

	// A problem in a surface shader, at a line of its file (0 = the whole file).
	struct SurfaceShaderDiagnostic
	{
		uint32_t Line = 0;
		uint32_t Column = 0;
		std::string Message;

		// "Assets/Shaders/Glow.hlsl:12:5: message" (the column and line only when known).
		std::string Format(std::string_view assetPath) const;
		bool operator==(const SurfaceShaderDiagnostic&) const = default;
	};

	// A surface shader's source as the engine reads it, before any compiler runs: the declared properties,
	// the problems found in the declarations and the code, and the code dxc compiles (Body: the file with
	// its `#pragma property` lines blanked, so line numbers stay).
	struct SurfaceShaderSource
	{
		static constexpr size_t MaxSourceBytes = 256 * 1024;
		static constexpr size_t MaxValueProperties = 32;
		static constexpr size_t MaxTextureProperties = 4;
		static constexpr size_t MaxNameLength = 64;
		static constexpr size_t MaxDiagnostics = 64;
		static constexpr uint32_t ConstantSlotSize = 16;

		std::vector<SurfaceProperty> Properties; // in declaration order
		std::vector<SurfaceShaderDiagnostic> Errors;
		std::string Body;

		// Parses a file's text. Never fails: problems are Errors (at most MaxDiagnostics).
		static SurfaceShaderSource Parse(std::string_view text);

		const SurfaceProperty* Find(std::string_view name) const;
		// The HLSL dxc compiles as UserSurface.hlsl: the property declarations (each after a `#line` to its
		// declaration), then `#line 1` and Body, so messages name the asset's file and lines.
		std::string GenerateWrapper(std::string_view assetPath) const;
	};

	// The size of the parameter buffer of a list of properties: 16 bytes per value property, at least 16.
	uint32_t GetSurfaceConstantSize(std::span<const SurfaceProperty> properties);

	// A user surface shader (Docs/Design/Materials.md §2.2): a `.hlsl` file under Assets/ with a Surface()
	// function and `#pragma property` declarations, compiled to SPIR-V for every SurfaceProgram. A shader
	// with errors still imports (its properties as far as they parsed, no programs); materials using it
	// draw magenta until it compiles. CPU data only.
	class SurfaceShader : public Asset
	{
	public:
		MP_ASSET_TYPE(SurfaceShader)

		using ProgramArray = std::array<std::vector<uint32_t>, SurfaceProgramCount>;

		SurfaceShader(std::string assetPath, std::vector<SurfaceProperty> properties, std::vector<SurfaceShaderDiagnostic> errors, ProgramArray programs = {});

		const std::string& GetAssetPath() const { return m_AssetPath; }
		const std::vector<SurfaceProperty>& GetProperties() const { return m_Properties; }
		const SurfaceProperty* FindProperty(std::string_view name) const;
		const std::vector<SurfaceShaderDiagnostic>& GetErrors() const { return m_Errors; }
		// The SPIR-V words of a program; empty when the shader did not compile.
		std::span<const uint32_t> GetProgram(SurfaceProgram program) const { return m_Programs[static_cast<size_t>(program)]; }
		// Compiled without errors: every program exists.
		bool IsCompiled() const;
		uint32_t GetConstantSize() const { return GetSurfaceConstantSize(m_Properties); }

		// The errors as "file:line:column: message" lines.
		std::vector<std::string> FormatErrors() const;
		// The material's parameter buffer (16 bytes per value property, colours converted to linear) and
		// the textures of the texture properties (0 = the property's default). Problems with the stored
		// values (unknown names, wrong shapes, out of range) are appended to `problems`.
		std::vector<uint8_t> BuildConstants(const MaterialProperties& properties, std::vector<std::string>* problems = nullptr) const;
		std::vector<AssetHandle> GetTextures(const MaterialProperties& properties, std::vector<std::string>* problems = nullptr) const;
	private:
		std::string m_AssetPath;
		std::vector<SurfaceProperty> m_Properties;
		std::vector<SurfaceShaderDiagnostic> m_Errors;
		ProgramArray m_Programs;
	};

	// A material's surface shader parameters by name, for scripts and commands (Docs/Design/Materials.md
	// §7), through the active asset manager.
	class MaterialParameters
	{
	public:
		// The surface shader asset `shader` names; null when it is 0, missing or another kind of asset.
		static Ref<SurfaceShader> FindShader(AssetHandle shader);
		// The value of a declared property: the stored one when it is valid, else the default (a texture
		// property without a texture is an Asset with handle 0). Errors name the problem (no shader, an
		// unknown name with the declared ones).
		static Result<Value> Get(const MaterialProperties& properties, std::string_view name);
		// Validates and stores a value; a None value (or a texture property's handle 0) removes the stored
		// value so the default applies. Textures must be Texture2D assets.
		static Result<void> Set(MaterialProperties& properties, std::string_view name, const Value& value);
	private:
		static Result<const SurfaceProperty*> FindProperty(const SurfaceShader* shader, const MaterialProperties& properties, std::string_view name);
	};

}
