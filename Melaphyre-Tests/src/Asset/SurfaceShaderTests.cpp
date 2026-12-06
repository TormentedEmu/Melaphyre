#include <doctest/doctest.h>

#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/SurfaceShader.h"
#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Renderer/SurfaceShaderImporter.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace Melaphyre;

// Surface shader sources, parameters and the materials that use them, without a compiler
// (Docs/Design/Materials.md §2, §10).

namespace {

	constexpr std::string_view Dissolve = R"hlsl(// A dissolve effect.
#pragma property float Progress = 0.5 range(0, 1)
  #pragma   property color EdgeColor = (1, 0.5, 0.25)   // a comment
#pragma property float2 Scroll = (0.1, -2)
#pragma property float3 Axis = 1
#pragma property float4 Extra
#pragma property texture NoiseMap = normal
#pragma property texture Ramp

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	output.Alpha = NoiseMap.Sample(NoiseMapSampler, input.UV).r - Progress;
}
)hlsl";

	class TextResolver final : public IAssetReferenceResolver
	{
	public:
		std::optional<AssetHandle> Resolve(std::string_view reference, AssetType expectedType) const override
		{
			if (reference == "Assets/Shaders/Glow.hlsl" && expectedType == AssetType::SurfaceShader)
				return AssetHandle(5000);
			if (reference == "Assets/Textures/Noise.png" && expectedType == AssetType::Texture2D)
				return AssetHandle(6000);
			return std::nullopt;
		}
	};

	SurfaceShader MakeShader(std::string_view source)
	{
		SurfaceShaderSource parsed = SurfaceShaderSource::Parse(source);
		return SurfaceShader("Assets/Test.hlsl", parsed.Properties, parsed.Errors);
	}

	glm::vec4 ReadSlot(const std::vector<uint8_t>& constants, uint32_t slot)
	{
		float values[4] = {};
		std::memcpy(values, constants.data() + slot * 16, sizeof(values));
		return glm::vec4(values[0], values[1], values[2], values[3]);
	}

}

TEST_SUITE("Asset")
{
	TEST_CASE("SurfaceShaderSource: declarations give types, defaults, ranges, lines and slots")
	{
		const SurfaceShaderSource source = SurfaceShaderSource::Parse(Dissolve);
		const std::string firstError = source.Errors.empty() ? std::string() : source.Errors[0].Format("Dissolve.hlsl");
		INFO(firstError);
		REQUIRE(source.Errors.empty());
		REQUIRE(source.Properties.size() == 7);

		const SurfaceProperty* progress = source.Find("Progress");
		REQUIRE(progress);
		CHECK(progress->Type == SurfacePropertyType::Float);
		CHECK(progress->Default.x == 0.5f);
		REQUIRE(progress->Range);
		CHECK(*progress->Range == glm::vec2(0.0f, 1.0f));
		CHECK(progress->Line == 2);
		CHECK(progress->Slot == 0);

		const SurfaceProperty* edge = source.Find("EdgeColor");
		REQUIRE(edge);
		CHECK(edge->Type == SurfacePropertyType::Color);
		CHECK(edge->Default == glm::vec4(1.0f, 0.5f, 0.25f, 1.0f)); // three numbers: alpha 1
		CHECK(edge->Line == 3);
		CHECK(edge->Slot == 1);
		CHECK(source.Find("Scroll")->Default == glm::vec4(0.1f, -2.0f, 0.0f, 0.0f));
		CHECK(source.Find("Axis")->Default == glm::vec4(1.0f, 1.0f, 1.0f, 0.0f)); // one number fills the vector
		CHECK(source.Find("Extra")->Default == glm::vec4(0.0f));
		CHECK(source.Find("Extra")->Slot == 4);

		const SurfaceProperty* noise = source.Find("NoiseMap");
		REQUIRE(noise);
		CHECK(noise->IsTexture());
		CHECK(noise->TextureDefault == SurfaceTextureDefault::Normal);
		CHECK(noise->Slot == 0);
		CHECK(source.Find("Ramp")->TextureDefault == SurfaceTextureDefault::White);
		CHECK(source.Find("Ramp")->Slot == 1);
		CHECK(GetSurfaceConstantSize(source.Properties) == 5 * 16);

		// Declarations are blanked, everything else stays on its line.
		CHECK(std::count(source.Body.begin(), source.Body.end(), '\n') == std::count(Dissolve.begin(), Dissolve.end(), '\n'));
		CHECK(source.Body.find("#pragma") == std::string::npos);
		CHECK(source.Body.starts_with(Dissolve.substr(0, Dissolve.find('\n'))));
		CHECK(source.Body.find("output.Alpha = NoiseMap.Sample") != std::string::npos);
	}

	TEST_CASE("SurfaceShaderSource: bad declarations, include lines and a missing Surface report their lines")
	{
		const std::string_view text = R"hlsl(#pragma property vector Speed = 1
#pragma property float speed = 1
#pragma property float Speed = 2 range(0, 1)
#pragma property float Rate = 1 range(3, 1)
#pragma property color Tint = (1, 0)
#pragma property texture Mask = grey
#pragma property float2 Size = (1, 2, 3)
#pragma property float Ok = 0.5
#pragma property float Ok = 0.5
#pragma property texture Map
#pragma property float MapSampler
#pragma property float Junk = 1 extra
#pragma property float2 Wide = 1 range(0, 1)
#include "Other.hlsli"
void NotSurface(SurfaceInput input, inout SurfaceOutput output) {}
)hlsl";
		const SurfaceShaderSource source = SurfaceShaderSource::Parse(text);
		std::vector<uint32_t> lines;
		for (const SurfaceShaderDiagnostic& error : source.Errors)
			lines.push_back(error.Line);
		CHECK(lines == std::vector<uint32_t>{ 1, 2, 3, 4, 5, 6, 7, 9, 11, 12, 13, 14, 0 });
		CHECK(source.Errors[0].Message.find("unknown property type 'vector'") != std::string::npos);
		CHECK(source.Errors[1].Message.find("upper-case") != std::string::npos);
		CHECK(source.Errors[2].Message.find("outside range(0, 1)") != std::string::npos);
		CHECK(source.Errors[7].Message.find("already used") != std::string::npos);
		CHECK(source.Errors[8].Message.find("already used") != std::string::npos); // MapSampler is the texture's sampler
		CHECK(source.Errors[11].Message.find("#include") != std::string::npos);
		CHECK(source.Errors.back().Message.find("void Surface(") != std::string::npos);
		CHECK(source.Errors[0].Format("Assets/Bad.hlsl").starts_with("Assets/Bad.hlsl:1: "));
		// Only the valid declarations remain.
		REQUIRE(source.Properties.size() == 2);
		CHECK(source.Properties[0].Name == "Ok");
		CHECK(source.Properties[1].Name == "Map");

		// A Surface function spread over lines is found; one in a word is not.
		CHECK(SurfaceShaderSource::Parse("void\nSurface (SurfaceInput i, inout SurfaceOutput o) {}").Errors.empty());
		CHECK(SurfaceShaderSource::Parse("void MySurface(SurfaceInput i, inout SurfaceOutput o) {}").Errors.size() == 1);
		CHECK(SurfaceShaderSource::Parse("avoid Surface(SurfaceInput i, inout SurfaceOutput o) {}").Errors.size() == 1);

		// The preprocessor's spellings of a directive are recognized; commented-out declarations are not.
		const SurfaceShaderSource spaced = SurfaceShaderSource::Parse("#  include \"A.hlsli\"\n# pragma property float Spaced = 1\n/* #pragma property float Hidden = 1\n#include \"B.hlsli\" */ // #include\n#pragma property float After = 2 // \"/*\"\nvoid Surface(SurfaceInput i, inout SurfaceOutput o) {}\n");
		REQUIRE(spaced.Errors.size() == 1);
		CHECK(spaced.Errors[0].Line == 1);
		REQUIRE(spaced.Properties.size() == 2);
		CHECK(spaced.Properties[0].Name == "Spaced");
		CHECK(spaced.Properties[1].Name == "After");
		CHECK(spaced.Body.find("Hidden") != std::string::npos); // left to the compiler as a comment
	}

	TEST_CASE("SurfaceShaderSource: property counts, names and the file size are bounded")
	{
		std::string many;
		for (int i = 0; i < 34; i++)
			many += fmt::format("#pragma property float Value{}\n", i);
		for (int i = 0; i < 5; i++)
			many += fmt::format("#pragma property texture Map{}\n", i);
		many += "void Surface(SurfaceInput input, inout SurfaceOutput output) {}\n";
		const SurfaceShaderSource source = SurfaceShaderSource::Parse(many);
		CHECK(source.Properties.size() == SurfaceShaderSource::MaxValueProperties + SurfaceShaderSource::MaxTextureProperties);
		REQUIRE(source.Errors.size() == 3);
		CHECK(source.Errors[0].Line == 33);
		CHECK(source.Errors[2].Line == 39);
		CHECK(source.Errors[2].Message.find("at most 4 texture") != std::string::npos);

		const std::string longName = "#pragma property float A" + std::string(64, 'b') + "\nvoid Surface(SurfaceInput i, inout SurfaceOutput o) {}";
		CHECK(SurfaceShaderSource::Parse(longName).Errors.size() == 1);

		const std::string huge(SurfaceShaderSource::MaxSourceBytes + 1, ' ');
		const SurfaceShaderSource tooLarge = SurfaceShaderSource::Parse(huge);
		REQUIRE(tooLarge.Errors.size() == 1);
		CHECK(tooLarge.Errors[0].Line == 0);
		CHECK(SurfaceShaderSource::Parse(std::string("void Surface(\0", 14)).Errors[0].Message.find("NUL") != std::string::npos);
		CHECK(SurfaceShaderSource::Parse("#pragma property float X = 1e400\nvoid Surface(SurfaceInput i, inout SurfaceOutput o) {}").Errors.size() == 1);
	}

	TEST_CASE("SurfaceShaderSource: the wrapper declares the properties and maps every line back to the asset")
	{
		const SurfaceShaderSource source = SurfaceShaderSource::Parse(Dissolve);
		const std::string wrapper = source.GenerateWrapper("Assets/Shaders/Dissolve.hlsl");
		CHECK(wrapper.find("cbuffer SurfaceParameters : register(b1, space2)") != std::string::npos);
		CHECK(wrapper.find("#line 2 \"Assets/Shaders/Dissolve.hlsl\"\n\tfloat Progress; float MP_Padding0_1; float MP_Padding0_2; float MP_Padding0_3;") != std::string::npos);
		CHECK(wrapper.find("\tfloat4 EdgeColor;\n") != std::string::npos);
		CHECK(wrapper.find("\tfloat3 Axis; float MP_Padding3_3;\n") != std::string::npos);
		CHECK(wrapper.find("#line 7 \"Assets/Shaders/Dissolve.hlsl\"\nTexture2D<float4> NoiseMap : register(t5, space2);\nSamplerState NoiseMapSampler : register(s5, space2);") != std::string::npos);
		CHECK(wrapper.find("Texture2D<float4> Ramp : register(t6, space2);") != std::string::npos);
		const size_t body = wrapper.find("#line 1 \"Assets/Shaders/Dissolve.hlsl\"\n");
		REQUIRE(body != std::string::npos);
		CHECK(wrapper.substr(body + 39).starts_with("// A dissolve effect.\n\n"));

		// Quotes and backslashes in paths are escaped; no properties means no buffer.
		const SurfaceShaderSource plain = SurfaceShaderSource::Parse("void Surface(SurfaceInput i, inout SurfaceOutput o) {}");
		const std::string quoted = plain.GenerateWrapper("Assets/A \"B\"\\C.hlsl");
		CHECK(quoted.find("#line 1 \"Assets/A \\\"B\\\"\\\\C.hlsl\"") != std::string::npos);
		CHECK(quoted.find("cbuffer") == std::string::npos);
		CHECK(GetSurfaceConstantSize(plain.Properties) == 16);
	}

	TEST_CASE("SurfaceShader: parameter constants take 16 bytes per property, linear colours, clamped values and defaults")
	{
		const SurfaceShader shader = MakeShader(Dissolve);
		MaterialProperties material;
		material.SetParameter("Progress", Value::Float(4.0));              // clamped to 1
		material.SetParameter("EdgeColor", Value::Vec3(glm::vec3(0.5f)));  // sRGB, alpha 1
		material.SetParameter("Scroll", Value::Vec4(glm::vec4(1, 2, 3, 4))); // the first two components
		material.SetParameter("Axis", Value::Float(1.0));                   // does not fit: the default
		material.SetParameter("NoiseMap", Value::Asset(6000));
		material.SetParameter("Ramp", Value::Float(2.0));                   // not a texture: the default
		material.SetParameter("Unknown", Value::Float(1.0));
		std::vector<std::string> problems;
		const std::vector<uint8_t> constants = shader.BuildConstants(material, &problems);
		REQUIRE(constants.size() == 5 * 16);
		CHECK(ReadSlot(constants, 0).x == 1.0f);
		const glm::vec4 edge = ReadSlot(constants, 1);
		CHECK(edge.r == doctest::Approx(0.21404f).epsilon(0.001));
		CHECK(edge.a == 1.0f);
		CHECK(ReadSlot(constants, 2) == glm::vec4(1.0f, 2.0f, 0.0f, 0.0f));
		CHECK(ReadSlot(constants, 3) == glm::vec4(1.0f, 1.0f, 1.0f, 0.0f));
		CHECK(ReadSlot(constants, 4) == glm::vec4(0.0f));
		const std::vector<AssetHandle> textures = shader.GetTextures(material, &problems);
		CHECK(textures == std::vector<AssetHandle>{ AssetHandle(6000), AssetHandle(0) });
		CHECK(problems.size() == 4); // Progress clamped, Axis, Unknown, Ramp

		// Non-finite stored values use the default.
		MaterialProperties broken;
		broken.SetParameter("Progress", Value::Float(std::nan("")));
		CHECK(ReadSlot(shader.BuildConstants(broken), 0).x == 0.5f);
	}

	TEST_CASE("SurfaceProperty: values from commands and scripts are converted or refused")
	{
		const SurfaceShader shader = MakeShader(Dissolve);
		const SurfaceProperty& progress = *shader.FindProperty("Progress");
		CHECK(progress.Validate(Value::Int(1))->GetFloat() == 1.0);
		CHECK(progress.Validate(Value::Float(1.5)).IsError());
		CHECK(progress.Validate(Value::Vec2(glm::vec2(0.0f))).IsError());
		CHECK(progress.GetValueType() == ValueType::Float);

		const SurfaceProperty& edge = *shader.FindProperty("EdgeColor");
		Result<Value> rgb = edge.Validate(Value::Array({ Value::Float(1.0), Value::Float(0.0), Value::Float(0.0) }));
		REQUIRE(rgb.IsOk());
		CHECK(rgb->GetType() == ValueType::Color4);
		CHECK(rgb->GetVec4() == glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
		CHECK(edge.Validate(Value::Float(1.0)).IsError());
		CHECK(edge.Validate(Value::Vec4(glm::vec4(std::numeric_limits<float>::infinity()))).IsError());

		const SurfaceProperty& scroll = *shader.FindProperty("Scroll");
		CHECK(scroll.Validate(Value::Array({ Value::Float(1.0), Value::Int(2) }))->GetVec2() == glm::vec2(1.0f, 2.0f));
		CHECK(scroll.Validate(Value::Vec3(glm::vec3(1.0f))).IsError());
		CHECK(shader.FindProperty("Axis")->Validate(Value::Color3(glm::vec3(0.5f)))->GetType() == ValueType::Vec3);
		CHECK(shader.FindProperty("Extra")->Validate(Value::Vec4(glm::vec4(1.0f))).IsOk());

		const SurfaceProperty& noise = *shader.FindProperty("NoiseMap");
		CHECK(noise.Validate(Value::Asset(6000))->GetAsset().Handle == AssetHandle(6000));
		CHECK(noise.Validate(Value::String("Assets/Noise.png")).IsError());
		CHECK(noise.GetDefaultValue().GetType() == ValueType::Asset);
		CHECK(edge.GetDefaultValue().GetVec4() == glm::vec4(1.0f, 0.5f, 0.25f, 1.0f));
	}

	TEST_CASE("Material: version 2 round-trips the shading model, shader and parameters, version 1 still loads")
	{
		MaterialProperties properties;
		properties.ShadingModel = MaterialShadingModel::Unlit;
		properties.VertexColor = false;
		properties.Shader = 5000;
		properties.SetParameter("Progress", Value::Float(0.25));
		properties.SetParameter("EdgeColor", Value::Vec4(glm::vec4(1.0f, 0.5f, 0.0f, 1.0f)));
		properties.SetParameter("Scroll", Value::Vec2(glm::vec2(1.0f, 2.0f)));
		properties.SetParameter("NoiseMap", Value::Asset(6000, AssetType::Texture2D));
		properties.SetParameter("Whole", Value::Float(2.0));
		properties.SetParameter("Runtime", Value::Asset(AssetHandle(MemoryAssetHandleBit | 7))); // never written
		CHECK(properties.Parameters.front().Name == "EdgeColor"); // sorted by name

		const std::string text = MaterialSerializer::Serialize(properties);
		CHECK(text.find("ShadingModel: Unlit\n  VertexColor: false\n  Shader: 5000\n") != std::string::npos);
		CHECK(text.find("  Parameters:\n    EdgeColor: [1, 0.5, 0, 1]\n    NoiseMap: !asset 6000\n    Progress: 0.25\n    Scroll: [1, 2]\n    Whole: 2.0\n") != std::string::npos);
		CHECK(text.find("Runtime") == std::string::npos);

		std::vector<std::string> warnings;
		Result<MaterialProperties> read = MaterialSerializer::Deserialize(text, nullptr, &warnings);
		REQUIRE(read.IsOk());
		CHECK(warnings.empty());
		properties.RemoveParameter("Runtime");
		CHECK(*read == properties);
		CHECK(MaterialSerializer::Serialize(*read) == text);

		// Text references for the shader and textures.
		const TextResolver resolver;
		Result<MaterialProperties> references = MaterialSerializer::Deserialize("FileVersion: 2\nMaterial:\n  Shader: Assets/Shaders/Glow.hlsl\n  Parameters:\n    NoiseMap: Assets/Textures/Noise.png\n    Quoted: \"Assets/Textures/Noise.png\"\n", &resolver, &warnings);
		REQUIRE(references.IsOk());
		CHECK(references->Shader == AssetHandle(5000));
		CHECK(references->FindParameter("NoiseMap")->GetAsset().Handle == AssetHandle(6000));
		CHECK(references->FindParameter("Quoted")->GetAsset().Handle == AssetHandle(6000));

		// Version 1: the new fields keep their defaults.
		Result<MaterialProperties> old = MaterialSerializer::Deserialize("FileVersion: 1\nMaterial:\n  Roughness: 0.2\n", nullptr, &warnings);
		REQUIRE(old.IsOk());
		CHECK(old->ShadingModel == MaterialShadingModel::Lit);
		CHECK(old->VertexColor);
		CHECK(old->Shader == AssetHandle(0));
		CHECK(old->Parameters.empty());
	}

	TEST_CASE("Material: malformed parameters and shading models are warnings and skipped")
	{
		std::vector<std::string> warnings;
		Result<MaterialProperties> properties = MaterialSerializer::Deserialize(
			"FileVersion: 2\nMaterial:\n  ShadingModel: Toon\n  Parameters:\n    Good: 1\n    bad name: 1\n    Text: { a: 1 }\n    Long: [1, 2, 3, 4, 5]\n    Nan: .nan\n    Unset: ~\n    Good2: [true, 1]\n",
			nullptr, &warnings);
		REQUIRE(properties.IsOk());
		CHECK(properties->ShadingModel == MaterialShadingModel::Lit);
		REQUIRE(properties->Parameters.size() == 1);
		CHECK(properties->Parameters[0].Name == "Good");
		CHECK(properties->Parameters[0].Data == Value::Float(1.0));
		const std::string all = fmt::format("{}", fmt::join(warnings, "\n"));
		INFO(all);
		CHECK(warnings.size() == 6); // Toon, bad name, Text, Long, Nan, Good2

		CHECK(MaterialSerializer::Deserialize("FileVersion: 2\nMaterial:\n  Parameters: [1, 2]\n", nullptr, &warnings).IsOk());
		std::string many = "FileVersion: 2\nMaterial:\n  Parameters:\n";
		for (size_t i = 0; i < MaxMaterialParameters + 3; i++)
			many += fmt::format("    P{}: {}\n", i, i);
		warnings.clear();
		Result<MaterialProperties> limited = MaterialSerializer::Deserialize(many, nullptr, &warnings);
		REQUIRE(limited.IsOk());
		CHECK(limited->Parameters.size() == MaxMaterialParameters);
		CHECK(warnings.size() == 1);

		MaterialProperties edits;
		edits.SetParameter("B", Value::Float(1.0));
		edits.SetParameter("A", Value::Float(2.0));
		edits.SetParameter("B", Value::Float(3.0));
		CHECK(edits.Parameters.size() == 2);
		CHECK(edits.FindParameter("B")->GetFloat() == 3.0);
		CHECK(edits.RemoveParameter("A"));
		CHECK(!edits.RemoveParameter("A"));
		CHECK(edits.FindParameter("A") == nullptr);
	}

	TEST_CASE("SurfaceShaderImporter: the cache round-trips and refuses other keys and damaged files")
	{
		SurfaceShader::ProgramArray programs;
		for (size_t i = 0; i < programs.size(); i++)
			programs[i] = { 0x07230203u, static_cast<uint32_t>(i), 7u };
		const std::vector<uint8_t> encoded = SurfaceShaderImporter::EncodeCache(42, programs);
		Result<SurfaceShader::ProgramArray> decoded = SurfaceShaderImporter::DecodeCache(encoded, 42);
		REQUIRE(decoded.IsOk());
		CHECK(*decoded == programs);
		CHECK(SurfaceShaderImporter::DecodeCache(encoded, 43).IsError());
		for (size_t size : { size_t(0), size_t(3), size_t(20), encoded.size() - 1 })
			CHECK(SurfaceShaderImporter::DecodeCache(std::span<const uint8_t>(encoded.data(), size), 42).IsError());
		std::vector<uint8_t> extra = encoded;
		extra.push_back(0);
		CHECK(SurfaceShaderImporter::DecodeCache(extra, 42).IsError());
		std::vector<uint8_t> huge = encoded;
		const uint32_t words = 0x7FFFFFFF;
		std::memcpy(huge.data() + 20, &words, sizeof(words));
		CHECK(SurfaceShaderImporter::DecodeCache(huge, 42).IsError());
		std::vector<uint8_t> notSpirv = encoded;
		notSpirv[24] = 0;
		CHECK(SurfaceShaderImporter::DecodeCache(notSpirv, 42).IsError());

		// The key follows the code.
		CHECK(SurfaceShaderImporter::ComputeCacheKey("a") == SurfaceShaderImporter::ComputeCacheKey("a"));
		CHECK(SurfaceShaderImporter::ComputeCacheKey("a") != SurfaceShaderImporter::ComputeCacheKey("b"));
	}

	TEST_CASE("SurfaceShaderImporter: compiler messages keep the asset's lines and drop duplicates")
	{
		const std::string messages =
			"Assets/Shaders/Glow.hlsl:12:5: error: use of undeclared identifier 'Foo'\n"
			"    output.Albedo = Foo;\n"
			"                    ^\n"
			"Assets/Shaders/Glow.hlsl:12:5: error: use of undeclared identifier 'Foo'\n"
			"C:/Project/Library/ShaderCache/Engine/1/Include/Surface.hlsli:150:2: error: no matching function\n"
			"warning: something else\n";
		std::vector<SurfaceShaderDiagnostic> diagnostics;
		SurfaceShaderImporter::ParseCompilerMessages(messages, "Assets/Shaders/Glow.hlsl", diagnostics);
		REQUIRE(diagnostics.size() == 2);
		CHECK(diagnostics[0] == SurfaceShaderDiagnostic{ 12, 5, "use of undeclared identifier 'Foo'" });
		CHECK(diagnostics[1].Line == 0);
		CHECK(diagnostics[1].Message == "no matching function (Surface.hlsli:150:2)");
		CHECK(diagnostics[0].Format("Assets/Shaders/Glow.hlsl") == "Assets/Shaders/Glow.hlsl:12:5: use of undeclared identifier 'Foo'");

		// Output without locations is kept as text.
		std::vector<SurfaceShaderDiagnostic> crashed;
		SurfaceShaderImporter::ParseCompilerMessages("dxc crashed\n", "Assets/A.hlsl", crashed);
		REQUIRE(crashed.size() == 1);
		CHECK(crashed[0].Message == "dxc crashed");
		std::vector<SurfaceShaderDiagnostic> silent;
		SurfaceShaderImporter::ParseCompilerMessages("", "Assets/A.hlsl", silent);
		CHECK(silent.size() == 1);
	}
}
