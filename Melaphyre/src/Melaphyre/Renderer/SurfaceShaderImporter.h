#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Asset/SurfaceShader.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// Imports user surface shaders (`.hlsl` under Assets/, Docs/Design/Materials.md §4): parses the
	// declarations, compiles every SurfaceProgram with dxc (ShaderCompiler) or reads them from
	// Library/ShaderCache/<handle>.mpshader when its key matches, and writes the cache after compiling.
	// Problems in the code are diagnostics of the imported shader (and import errors with the line), so
	// the import fails only when the file cannot be read. With ImportContext::AllowCompilation false
	// (exported games) only the cache is used. Registered by Engine::Initialize.
	class SurfaceShaderImporter final : public AssetImporter
	{
	public:
		static constexpr uint32_t CacheFormatVersion = 2;
		// Cache files above this size are not read (15 programs of at most ShaderCompiler::MaxSpirvBytes
		// would be more; real ones are a few hundred KiB).
		static constexpr uint64_t MaxCacheBytes = 64 * 1024 * 1024;
		static constexpr std::string_view CacheExtension = ".mpshader";

		std::string_view GetName() const override { return "SurfaceShader"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::SurfaceShader; }
		std::vector<std::string> GetExtensions() const override { return { ".hlsl" }; }
		Result<Ref<Asset>> Import(ImportContext& context) const override;

		// <project>/Library/ShaderCache and the cache file of one shader in it.
		static std::filesystem::path GetCacheDirectory(const std::filesystem::path& projectDirectory);
		static std::filesystem::path GetCachePath(const std::filesystem::path& projectDirectory, AssetHandle handle);
		// The key of a compiled shader: the cache format, the engine sources, dxc's fixed arguments, the
		// jobs and the wrapper dxc compiles (which holds the asset path and the code).
		static uint64_t ComputeCacheKey(std::string_view wrapper);
		static std::vector<uint8_t> EncodeCache(uint64_t key, const SurfaceShader::ProgramArray& programs);
		// The programs of a cache file whose key is `expectedKey`, each checked by
		// ShaderCompiler::ValidatePixelProgram; an error for any other file.
		static Result<SurfaceShader::ProgramArray> DecodeCache(std::span<const uint8_t> data, uint64_t expectedKey);
		// dxc's messages as diagnostics: lines that name `assetPath` keep their line and column, messages
		// about other files keep the file name in the text. Duplicates (every program reports the same
		// error) are dropped.
		static void ParseCompilerMessages(std::string_view messages, std::string_view assetPath, std::vector<SurfaceShaderDiagnostic>& diagnostics);
	};

}
