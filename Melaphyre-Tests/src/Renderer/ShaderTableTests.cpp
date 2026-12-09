#include <doctest/doctest.h>

#include "Melaphyre/Renderer/ShaderLibrary.h"
#include "Melaphyre/Renderer/ShaderTable.h"
#include "Renderer/GpuTestEnvironment.h"

#include <algorithm>
#include <array>
#include <cstring>

using namespace Melaphyre;

namespace {

	bool Contains(std::span<const ShaderTableEntry> table, std::string_view name, nvrhi::ShaderType stage, std::string_view key)
	{
		return std::any_of(table.begin(), table.end(), [&](const ShaderTableEntry& entry) { return entry.Name == name && entry.Stage == stage && entry.PermutationKey == key; });
	}

	// A word-aligned buffer of SPIR-V-like words for hand-made table entries.
	alignas(4) constexpr std::array<uint8_t, 8> ValidSpirv = { 0x03, 0x02, 0x23, 0x07, 0x00, 0x00, 0x01, 0x00 };
	alignas(4) constexpr std::array<uint8_t, 8> NotSpirv = { 0x7F, 0x45, 0x4C, 0x46, 0x00, 0x00, 0x00, 0x00 };

}

TEST_SUITE("Renderer")
{
	TEST_CASE("Shaders: permutation keys are canonical")
	{
		CHECK(ShaderLibrary::MakePermutationKey({}) == "");

		const ShaderDefine one[] = { { "MP_IMGUI_SRGB_TARGET" } };
		CHECK(ShaderLibrary::MakePermutationKey(one) == "MP_IMGUI_SRGB_TARGET=1");

		// Order-independent; a define without a value (or with an empty one) means 1.
		const ShaderDefine forward[] = { { "B", "2" }, { "A" } };
		const ShaderDefine backward[] = { { "A", "1" }, { "B", "2" } };
		const ShaderDefine emptyValue[] = { { "B", "2" }, { "A", "" } };
		CHECK(ShaderLibrary::MakePermutationKey(forward) == "A=1,B=2");
		CHECK(ShaderLibrary::MakePermutationKey(backward) == "A=1,B=2");
		CHECK(ShaderLibrary::MakePermutationKey(emptyValue) == "A=1,B=2");

		// Byte order of the NAME=VALUE pairs, exactly like the build (cmake/MelaphyreShaders.cmake).
		const ShaderDefine prefixes[] = { { "A" }, { "A0" } };
		CHECK(ShaderLibrary::MakePermutationKey(prefixes) == "A0=1,A=1");
	}

	TEST_CASE("Shaders: the embedded tables are valid SPIR-V with unique keys")
	{
		const Result<void> engine = ShaderLibrary::ValidateTable(GetEngineShaderTable());
		CHECK_MESSAGE(engine.IsOk(), (engine ? std::string() : engine.GetError()));
		const Result<void> tests = ShaderLibrary::ValidateTable(GetTestShaderTable());
		CHECK_MESSAGE(tests.IsOk(), (tests ? std::string() : tests.GetError()));

		for (const ShaderTableEntry& entry : GetEngineShaderTable())
		{
			CHECK(entry.Spirv.size() % 4 == 0);
			CHECK(reinterpret_cast<uintptr_t>(entry.Spirv.data()) % 4 == 0);
			uint32_t magic = 0;
			std::memcpy(&magic, entry.Spirv.data(), sizeof(magic));
			CHECK(magic == 0x07230203u);
			CHECK_FALSE(entry.SourcePath.empty());
			CHECK_FALSE(entry.EntryPoint.empty());
		}
	}

	TEST_CASE("Shaders: every manifest entry is embedded")
	{
		const std::span<const ShaderTableEntry> engine = GetEngineShaderTable();
		// ImGui and mips (6) plus the scene renderer's 61 permutations (with the skinning shader, the unlit
		// shading model's 3 and the editor's override picking), the 2D renderer's 4 and the particle renderer's 2.
		CHECK(engine.size() == 73);
		CHECK(Contains(engine, "ForwardPBR", nvrhi::ShaderType::Pixel, "MP_SHADING_MODEL=1"));
		CHECK(Contains(engine, "ForwardPBR", nvrhi::ShaderType::Pixel, "MP_ALPHA_MODE=1,MP_SHADING_MODEL=1"));
		CHECK(Contains(engine, "ForwardPBR", nvrhi::ShaderType::Pixel, "MP_ALPHA_MODE=2,MP_SHADING_MODEL=1"));
		CHECK(Contains(engine, "ImGui", nvrhi::ShaderType::Vertex, ""));
		CHECK(Contains(engine, "ImGui", nvrhi::ShaderType::Pixel, ""));
		CHECK(Contains(engine, "ImGui", nvrhi::ShaderType::Pixel, "MP_IMGUI_SRGB_TARGET=1"));
		CHECK(Contains(engine, "MipDownsample", nvrhi::ShaderType::Vertex, ""));
		CHECK(Contains(engine, "MipDownsample", nvrhi::ShaderType::Pixel, ""));
		CHECK(Contains(engine, "MipDownsample", nvrhi::ShaderType::Pixel, "MP_MIP_ARRAY=1"));
		CHECK(Contains(engine, "ForwardPBR", nvrhi::ShaderType::Pixel, "MP_ALPHA_MODE=2,MP_DIFFUSE_BURLEY=1"));
		CHECK(Contains(engine, "Prepass", nvrhi::ShaderType::Pixel, "MP_ALPHA_MASK=1,MP_WRITE_PICK_ID=1"));
		CHECK(Contains(engine, "ShadowDepth", nvrhi::ShaderType::Vertex, "MP_ALPHA_MASK=1"));
		CHECK(Contains(engine, "Composite", nvrhi::ShaderType::Pixel, "MP_TONEMAPPER=4"));
		CHECK(Contains(engine, "SHReduce", nvrhi::ShaderType::Compute, ""));
		CHECK(Contains(engine, "Skinning", nvrhi::ShaderType::Compute, ""));
		CHECK(Contains(engine, "Text", nvrhi::ShaderType::Vertex, "MP_WORLD_SPACE=1"));
		CHECK(Contains(engine, "Icon", nvrhi::ShaderType::Pixel, "MP_WRITE_PICK_ID=1"));
		CHECK(Contains(engine, "OverlayPick", nvrhi::ShaderType::Vertex, ""));
		CHECK(Contains(engine, "OverlayPick", nvrhi::ShaderType::Pixel, ""));
		CHECK(Contains(engine, "Sprite", nvrhi::ShaderType::Vertex, ""));
		CHECK(Contains(engine, "Sprite", nvrhi::ShaderType::Pixel, ""));
		CHECK(Contains(engine, "UI", nvrhi::ShaderType::Vertex, ""));
		CHECK(Contains(engine, "UI", nvrhi::ShaderType::Pixel, ""));
		CHECK(Contains(engine, "Particles", nvrhi::ShaderType::Vertex, ""));
		CHECK(Contains(engine, "Particles", nvrhi::ShaderType::Pixel, ""));

		const std::span<const ShaderTableEntry> tests = GetTestShaderTable();
		CHECK(Contains(tests, "TestFill", nvrhi::ShaderType::Compute, ""));
		// The manifest writes "MP_TEST_RED|MP_TEST_GREEN=51"; the build canonicalizes it.
		CHECK(Contains(tests, "TestPermutation", nvrhi::ShaderType::Pixel, "MP_TEST_GREEN=51,MP_TEST_RED=1"));
		CHECK(Contains(tests, "TestPermutation", nvrhi::ShaderType::Pixel, ""));
	}

	TEST_CASE("Shaders: table validation rejects broken entries")
	{
		const ShaderTableEntry valid = { "Valid", nvrhi::ShaderType::Pixel, "", "Valid.hlsl", "MainPS", ValidSpirv };
		const ShaderTableEntry duplicates[] = { valid, valid };
		CHECK(ShaderLibrary::ValidateTable(std::span<const ShaderTableEntry>(&valid, 1)).IsOk());
		CHECK(ShaderLibrary::ValidateTable(duplicates).IsError());

		const ShaderTableEntry wrongMagic = { "Wrong", nvrhi::ShaderType::Pixel, "", "Wrong.hlsl", "MainPS", NotSpirv };
		CHECK(ShaderLibrary::ValidateTable(std::span<const ShaderTableEntry>(&wrongMagic, 1)).IsError());

		const ShaderTableEntry partialWord = { "Partial", nvrhi::ShaderType::Pixel, "", "Partial.hlsl", "MainPS", std::span<const uint8_t>(ValidSpirv.data(), 6) };
		CHECK(ShaderLibrary::ValidateTable(std::span<const ShaderTableEntry>(&partialWord, 1)).IsError());

		const ShaderTableEntry misaligned = { "Misaligned", nvrhi::ShaderType::Pixel, "", "Misaligned.hlsl", "MainPS", std::span<const uint8_t>(ValidSpirv.data() + 1, 4) };
		CHECK(ShaderLibrary::ValidateTable(std::span<const ShaderTableEntry>(&misaligned, 1)).IsError());

		const ShaderTableEntry noStage = { "NoStage", nvrhi::ShaderType::None, "", "NoStage.hlsl", "Main", ValidSpirv };
		CHECK(ShaderLibrary::ValidateTable(std::span<const ShaderTableEntry>(&noStage, 1)).IsError());

		// The same name in another stage or permutation is a different entry.
		const ShaderTableEntry variants[] = { valid, { "Valid", nvrhi::ShaderType::Vertex, "", "Valid.hlsl", "MainVS", ValidSpirv }, { "Valid", nvrhi::ShaderType::Pixel, "A=1", "Valid.hlsl", "MainPS", ValidSpirv } };
		CHECK(ShaderLibrary::ValidateTable(variants).IsOk());
		CHECK(ShaderTypeToString(nvrhi::ShaderType::Compute) == "CS");
	}
}
