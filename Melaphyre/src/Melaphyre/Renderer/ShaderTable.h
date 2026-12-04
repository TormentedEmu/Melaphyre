#pragma once

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <span>
#include <string_view>

namespace Melaphyre {

	// One compiled shader permutation embedded in the binary. Tables are generated at build time by
	// mp_add_shader_library() (cmake/MelaphyreShaders.cmake) from a shader manifest.
	struct ShaderTableEntry
	{
		std::string_view Name;           // "ImGui"
		nvrhi::ShaderType Stage = nvrhi::ShaderType::None;
		std::string_view PermutationKey; // canonical: "NAME=VALUE" pairs in byte order, joined with ','; "" = default
		std::string_view SourcePath;     // relative to the manifest (diagnostics)
		std::string_view EntryPoint;     // the HLSL function (diagnostics); the SPIR-V entry point is always "main"
		std::span<const uint8_t> Spirv;  // 4-byte aligned SPIR-V words
	};

	// The engine's shaders (Melaphyre/shaders/ShaderManifest.cmake).
	std::span<const ShaderTableEntry> GetEngineShaderTable();

}
