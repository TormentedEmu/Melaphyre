#include "mppch.h"
#include "ShaderCompiler.h"

#include "Melaphyre/Asset/SurfaceShader.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Renderer/ShaderSourceTable.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <exception>
#include <system_error>
#include <thread>

namespace Melaphyre {

	namespace {

#if defined(MP_PLATFORM_WINDOWS)
		constexpr std::string_view CompilerFileName = "dxc.exe";
#else
		constexpr std::string_view CompilerFileName = "dxc";
#endif
		constexpr size_t MaxParallelRuns = 8;

		bool IsFile(const std::filesystem::path& path)
		{
			std::error_code error;
			return std::filesystem::is_regular_file(path, error);
		}

		// NVRHI's Vulkan binding offsets (nvrhi::VulkanBindingOffsets) for every register space, as
		// cmake/MelaphyreShaders.cmake passes them for engine shaders.
		void AddRegisterShifts(std::vector<std::string>& arguments)
		{
			for (uint32_t space = 0; space < 8; space++)
			{
				const std::string spaceText = std::to_string(space);
				for (const auto& [option, offset] : { std::pair{ "-fvk-t-shift", "0" }, std::pair{ "-fvk-s-shift", "128" }, std::pair{ "-fvk-b-shift", "256" }, std::pair{ "-fvk-u-shift", "384" } })
				{
					arguments.emplace_back(option);
					arguments.emplace_back(offset);
					arguments.push_back(spaceText);
				}
			}
		}

		ShaderCompileJob MakeJob(std::string source, std::string entryPoint, std::vector<std::string> defines)
		{
			defines.emplace_back("MP_CUSTOM_SURFACE=1");
			std::sort(defines.begin(), defines.end());
			return ShaderCompileJob{ std::move(source), std::move(entryPoint), "ps_6_6", std::move(defines) };
		}

	}

	ShaderCompiler::ShaderCompiler(std::filesystem::path executable)
		: m_Executable(std::move(executable))
	{
	}

	Result<std::filesystem::path> ShaderCompiler::FindCompiler()
	{
		if (std::optional<std::string> configured = Platform::GetEnv("MP_DXC"); configured && !configured->empty())
		{
			if (*configured == "none")
				return Error("shader compiling is disabled (MP_DXC=none)");
			const std::filesystem::path path = FileSystem::FromUTF8(*configured);
			if (IsFile(path))
				return path;
			return Error("MP_DXC names '{}', which does not exist", *configured);
		}
		std::vector<std::string> searched;
		if (std::optional<std::string> sdk = Platform::GetEnv("VULKAN_SDK"); sdk && !sdk->empty())
		{
			for (std::string_view folder : { "Bin", "bin" })
			{
				const std::filesystem::path path = FileSystem::FromUTF8(*sdk) / folder / CompilerFileName;
				if (IsFile(path))
					return path;
			}
			searched.push_back(fmt::format("$VULKAN_SDK ({})", *sdk));
		}
		if (const std::string_view build = GetBuildShaderCompilerPath(); !build.empty())
		{
			const std::filesystem::path path = FileSystem::FromUTF8(build);
			if (IsFile(path))
				return path;
			searched.push_back(fmt::format("the build's dxc ({})", build));
		}
		if (Result<std::filesystem::path> onPath = Process::FindExecutable(std::filesystem::path(CompilerFileName)); onPath.IsOk())
			return *onPath;
		searched.emplace_back("PATH");
		return Error("no shader compiler (dxc) was found in {}; install the Vulkan SDK or set MP_DXC to dxc's path", fmt::join(searched, ", "));
	}

	uint64_t ShaderCompiler::GetEngineSourceHash()
	{
		static const uint64_t s_Hash = []() {
			uint64_t hash = Hash::FNV1a64OffsetBasis;
			for (const ShaderSourceEntry& entry : GetEngineShaderSources())
			{
				hash = Hash::FNV1a64(entry.Path, hash);
				hash = Hash::FNV1a64(std::string_view("\0", 1), hash);
				for (uint8_t byte : entry.Text)
				{
					// Checkouts with CRLF line ends compile to the same shaders.
					if (byte == '\r')
						continue;
					hash ^= byte;
					hash *= Hash::FNV1a64Prime;
				}
				hash = Hash::FNV1a64(std::string_view("\0", 1), hash);
			}
			return hash;
		}();
		return s_Hash;
	}

	Result<std::filesystem::path> ShaderCompiler::ExtractEngineSources(const std::filesystem::path& directory)
	{
		const std::filesystem::path folder = directory / "Engine" / fmt::format("{:016x}", GetEngineSourceHash());
		const std::filesystem::path marker = folder / ".complete";
		if (IsFile(marker))
			return folder;

		// Written next to the final folder and renamed, so a half-written folder is never used (another
		// process may extract the same sources at the same time).
		const std::filesystem::path staging = directory / "Engine" / fmt::format("{:016x}.{}.tmp", GetEngineSourceHash(), Process::GetCurrentProcessID());
		std::error_code error;
		std::filesystem::remove_all(staging, error);
		for (const ShaderSourceEntry& entry : GetEngineShaderSources())
		{
			const std::filesystem::path file = staging / FileSystem::FromUTF8(entry.Path);
			if (Result<void> created = FileSystem::CreateDirectories(file.parent_path()); created.IsError())
				return Error("cannot extract the engine shader sources: {}", created.GetError());
			if (Result<void> written = FileSystem::WriteBinary(file, entry.Text); written.IsError())
				return Error("cannot extract the engine shader sources: {}", written.GetError());
		}
		if (Result<void> written = FileSystem::WriteText(staging / ".complete", "complete\n"); written.IsError())
			return Error("cannot extract the engine shader sources: {}", written.GetError());

		// Another process finished first: use its folder (it may be compiling from it).
		if (IsFile(marker))
		{
			std::filesystem::remove_all(staging, error);
			return folder;
		}
		// A folder without its marker was left by an interrupted extraction.
		std::filesystem::remove_all(folder, error);
		std::filesystem::rename(staging, folder, error);
		if (error)
		{
			std::error_code ignored;
			std::filesystem::remove_all(staging, ignored);
			if (!IsFile(marker))
				return Error("cannot move the engine shader sources to '{}': {}", FileSystem::ToUTF8(folder), error.message());
		}
		return folder;
	}

	std::vector<ShaderCompileJob> ShaderCompiler::GetSurfaceJobs()
	{
		std::vector<ShaderCompileJob> jobs;
		jobs.reserve(SurfaceProgramCount);
		// Forward: Lit × {opaque, mask, blend} × {Lambert, Burley}, then Unlit × {opaque, mask, blend}.
		for (uint32_t burley = 0; burley < 2; burley++)
		{
			for (uint32_t mode = 0; mode < 3; mode++)
			{
				std::vector<std::string> defines = { fmt::format("MP_ALPHA_MODE={}", mode), "MP_SHADING_MODEL=0" };
				if (burley)
					defines.emplace_back("MP_DIFFUSE_BURLEY=1");
				jobs.push_back(MakeJob("Scene/ForwardPBR.hlsl", "MainPS", std::move(defines)));
			}
		}
		for (uint32_t mode = 0; mode < 3; mode++)
			jobs.push_back(MakeJob("Scene/ForwardPBR.hlsl", "MainPS", { fmt::format("MP_ALPHA_MODE={}", mode), "MP_SHADING_MODEL=1" }));
		jobs.push_back(MakeJob("Scene/Prepass.hlsl", "MainPS", { "MP_ALPHA_MASK=1" }));
		jobs.push_back(MakeJob("Scene/Prepass.hlsl", "MainPS", { "MP_ALPHA_MASK=1", "MP_WRITE_PICK_ID=1" }));
		jobs.push_back(MakeJob("Scene/ShadowDepth.hlsl", "MainPS", { "MP_ALPHA_MASK=1" }));
		MP_CORE_ASSERT(jobs.size() == SurfaceProgramCount, "every SurfaceProgram needs a job");
		return jobs;
	}

	std::vector<ShaderCompileOutput> ShaderCompiler::Compile(std::span<const ShaderCompileJob> jobs, const std::filesystem::path& engineSources, const std::filesystem::path& includeDirectory, const std::filesystem::path& workDirectory) const
	{
		MP_PROFILE_FUNCTION();

		std::vector<ShaderCompileOutput> outputs(jobs.size());
		if (Result<void> created = FileSystem::CreateDirectories(workDirectory); created.IsError())
		{
			for (ShaderCompileOutput& output : outputs)
				output.Messages = fmt::format("cannot create '{}': {}", FileSystem::ToUTF8(workDirectory), created.GetError());
			return outputs;
		}

		// Each worker takes the next job; dxc runs are independent processes. Exceptions (allocation) end
		// one job, never the process (a thread that throws would call std::terminate).
		std::atomic<size_t> next = 0;
		const auto work = [&]() {
			for (size_t index = next++; index < jobs.size(); index = next++)
			{
				try
				{
					outputs[index] = Run(jobs[index], engineSources, includeDirectory, workDirectory / fmt::format("Program{}.spv", index));
				}
				catch (const std::exception& exception)
				{
					outputs[index] = ShaderCompileOutput{ false, {}, fmt::format("the shader compiler could not run: {}", exception.what()) };
				}
			}
		};
		const size_t workers = std::min({ jobs.size(), MaxParallelRuns, static_cast<size_t>(std::max(std::thread::hardware_concurrency(), 1u)) });
		std::vector<std::thread> threads;
		threads.reserve(workers > 0 ? workers - 1 : 0);
		for (size_t i = 1; i < workers; i++)
		{
			try
			{
				threads.emplace_back(work);
			}
			catch (const std::system_error&)
			{
				// No more threads: the ones that started (and this one) do the rest.
				break;
			}
		}
		work();
		for (std::thread& thread : threads)
			thread.join();
		return outputs;
	}

	ShaderCompileOutput ShaderCompiler::Run(const ShaderCompileJob& job, const std::filesystem::path& engineSources, const std::filesystem::path& includeDirectory, const std::filesystem::path& output) const
	{
		ShaderCompileOutput result;
		std::vector<std::string> arguments = { "-spirv", "-fspv-target-env=vulkan1.3", "-T", job.Profile, "-E", job.EntryPoint, "-fspv-entrypoint-name=main", "-HV", "2021", "-WX", "-O3" };
		AddRegisterShifts(arguments);
		for (const std::filesystem::path& directory : { includeDirectory, engineSources, engineSources / "Include" })
		{
			arguments.emplace_back("-I");
			arguments.push_back(FileSystem::ToUTF8(directory));
		}
		for (const std::string& define : job.Defines)
		{
			arguments.emplace_back("-D");
			arguments.push_back(define);
		}
		arguments.emplace_back("-Fo");
		arguments.push_back(FileSystem::ToUTF8(output));
		arguments.push_back(FileSystem::ToUTF8(engineSources / FileSystem::FromUTF8(job.Source)));

		std::error_code ignored;
		std::filesystem::remove(output, ignored);
		Result<ProcessResult> run = Process::Run(m_Executable, arguments, {}, std::chrono::duration_cast<std::chrono::milliseconds>(Timeout));
		if (run.IsError())
		{
			result.Messages = fmt::format("cannot run '{}': {}", FileSystem::ToUTF8(m_Executable), run.GetError());
			return result;
		}
		result.Messages = run->StdErr;
		if (!run->StdOut.empty())
			result.Messages = run->StdOut + (result.Messages.empty() ? "" : "\n" + result.Messages);
		if (run->TimedOut)
		{
			result.Messages = fmt::format("the shader compiler did not finish within {} seconds", Timeout.count());
			return result;
		}
		if (run->ExitCode != 0)
		{
			if (result.Messages.empty())
				result.Messages = fmt::format("the shader compiler failed with exit code {}", run->ExitCode);
			return result;
		}

		Result<ScopedBuffer> spirv = FileSystem::ReadBinary(output);
		std::filesystem::remove(output, ignored);
		if (spirv.IsError())
		{
			result.Messages = fmt::format("the shader compiler wrote no output: {}", spirv.GetError());
			return result;
		}
		const uint64_t size = spirv->Size();
		uint32_t magic = 0;
		if (size >= sizeof(magic))
			std::memcpy(&magic, spirv->Data(), sizeof(magic));
		if (size < sizeof(uint32_t) || size % sizeof(uint32_t) != 0 || size > MaxSpirvBytes || magic != SpirvMagicNumber)
		{
			result.Messages = fmt::format("the shader compiler wrote {} bytes that are not SPIR-V", size);
			return result;
		}
		result.Spirv.resize(static_cast<size_t>(size / sizeof(uint32_t)));
		std::memcpy(result.Spirv.data(), spirv->Data(), static_cast<size_t>(size));
		result.Succeeded = true;
		return result;
	}

}
