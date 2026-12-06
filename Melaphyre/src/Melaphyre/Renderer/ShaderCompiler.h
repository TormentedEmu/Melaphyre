#pragma once

#include "Melaphyre/Core/Result.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace Melaphyre {

	inline constexpr uint32_t SpirvMagicNumber = 0x07230203;

	// One dxc run: an engine template (relative to the engine shader sources), its entry point, profile
	// and defines ("NAME=VALUE").
	struct ShaderCompileJob
	{
		std::string Source;
		std::string EntryPoint;
		std::string Profile;
		std::vector<std::string> Defines;
	};

	struct ShaderCompileOutput
	{
		bool Succeeded = false;
		std::vector<uint32_t> Spirv; // validated SPIR-V words when Succeeded
		std::string Messages;        // dxc's output (errors and warnings), or why it did not run
	};

	// Runs the DirectX Shader Compiler for user surface shaders (Docs/Design/Materials.md §4.2): with the
	// arguments the build uses for engine shaders, against the engine sources embedded in the binary, one
	// process per program, several at a time. No GPU involved; usable from any thread.
	class ShaderCompiler
	{
	public:
		static constexpr std::chrono::seconds Timeout = std::chrono::seconds(60);
		static constexpr size_t MaxSpirvBytes = 16 * 1024 * 1024;

		explicit ShaderCompiler(std::filesystem::path executable);

		const std::filesystem::path& GetExecutable() const { return m_Executable; }

		// dxc, searched in this order: MP_DXC (a path; "none" disables compiling), $VULKAN_SDK/Bin (bin),
		// the dxc the engine was built with, dxc on PATH. The error says where it looked.
		static Result<std::filesystem::path> FindCompiler();
		// FNV-1a 64 of the embedded engine sources (paths and text, carriage returns ignored): part of
		// every cache key, so an engine update recompiles user shaders.
		static uint64_t GetEngineSourceHash();
		// Writes the embedded engine sources once to <directory>/Engine/<hash> and returns that folder.
		static Result<std::filesystem::path> ExtractEngineSources(const std::filesystem::path& directory);
		// The dxc runs of a user surface shader, one per SurfaceProgram in program order. The wrapper
		// (UserSurface.hlsl) is found through the first include directory.
		static std::vector<ShaderCompileJob> GetSurfaceJobs();

		// Runs every job with `includeDirectory` (the wrapper's folder) and the engine sources on the
		// include path; outputs go to files in `workDirectory`. Results are in job order.
		std::vector<ShaderCompileOutput> Compile(std::span<const ShaderCompileJob> jobs, const std::filesystem::path& engineSources, const std::filesystem::path& includeDirectory, const std::filesystem::path& workDirectory) const;
	private:
		ShaderCompileOutput Run(const ShaderCompileJob& job, const std::filesystem::path& engineSources, const std::filesystem::path& includeDirectory, const std::filesystem::path& output) const;
	private:
		std::filesystem::path m_Executable;
	};

}
