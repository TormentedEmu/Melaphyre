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
		bool TimedOut = false;       // the run hit the compile deadline
		std::vector<uint32_t> Spirv; // validated SPIR-V words when Succeeded
		std::string Messages;        // dxc's output (errors and warnings), or why it did not run
	};

	// Runs the DirectX Shader Compiler for user surface shaders (Docs/Design/Materials.md §4.2): with the
	// arguments the build uses for engine shaders, against the engine sources embedded in the binary, one
	// process per program, several at a time, within one deadline for the whole shader. No GPU involved;
	// usable from any thread.
	class ShaderCompiler
	{
	public:
		static constexpr std::chrono::seconds Timeout = std::chrono::seconds(60); // a whole Compile()
		static constexpr size_t MaxSpirvBytes = 16 * 1024 * 1024;
		static constexpr size_t MaxOutputBytes = 1024 * 1024;                   // dxc messages kept per run
		static constexpr uint64_t MaxMemoryBytes = 4ull * 1024 * 1024 * 1024;  // per run (Windows job limit)
		// Pixel programs bind sets 0 (frame), 1 (view or shadow) and 2 (material), nothing else.
		static constexpr uint32_t MaxDescriptorSet = 2;

		explicit ShaderCompiler(std::filesystem::path executable);

		const std::filesystem::path& GetExecutable() const { return m_Executable; }

		// dxc, searched in this order: MP_DXC (a path; "none" disables compiling), $VULKAN_SDK/Bin (bin),
		// the dxc the engine was built with, dxc on PATH. The error says where it looked.
		static Result<std::filesystem::path> FindCompiler();
		// FNV-1a 64 of the embedded engine sources (paths and text, carriage returns ignored): part of
		// every cache key, so an engine update recompiles user shaders.
		static uint64_t GetEngineSourceHash();
		// The embedded engine sources in <directory>/Engine/<hash>, written once and checked against the
		// embedded bytes before every use. A folder that fails the check is moved aside, never deleted in
		// place (another process may be compiling from what it renamed there); when the folder cannot be
		// taken over, a folder of this process is used.
		static Result<std::filesystem::path> ExtractEngineSources(const std::filesystem::path& directory);
		// The dxc runs of a user surface shader, one per SurfaceProgram in program order. The wrapper
		// (UserSurface.hlsl) is found through the first include directory.
		static std::vector<ShaderCompileJob> GetSurfaceJobs();
		// The arguments every run gets besides its job, paths and outputs (part of the cache key).
		static std::vector<std::string> GetFixedArguments();
		// Checks SPIR-V before a driver sees it: the header (magic, a version up to 1.6, an id bound),
		// whole instructions, exactly one entry point, a Fragment one named "main", and descriptor sets
		// 0 to MaxDescriptorSet. Guards against damaged files and compiler faults, not hostile authors
		// (a project's Library is trusted like its code).
		static Result<void> ValidatePixelProgram(std::span<const uint32_t> words);

		// Runs every job with `includeDirectory` (the wrapper's folder) and the engine sources on the
		// include path; outputs go to files in `workDirectory`. Results are in job order. All runs share
		// one deadline (`budget`); after a run times out the remaining ones are not started (they compile
		// the same code).
		std::vector<ShaderCompileOutput> Compile(std::span<const ShaderCompileJob> jobs, const std::filesystem::path& engineSources, const std::filesystem::path& includeDirectory, const std::filesystem::path& workDirectory, std::chrono::milliseconds budget = Timeout) const;
	private:
		ShaderCompileOutput Run(const ShaderCompileJob& job, const std::filesystem::path& engineSources, const std::filesystem::path& includeDirectory, const std::filesystem::path& output, std::chrono::milliseconds timeout) const;
	private:
		std::filesystem::path m_Executable;
	};

}
