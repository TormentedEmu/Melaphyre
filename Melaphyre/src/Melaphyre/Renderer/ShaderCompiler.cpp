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
#include <vector>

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

		// Unique names for folders moved aside in this process.
		std::atomic<uint32_t> s_TrashCounter = 0;

		// Whether `folder` holds exactly the embedded engine sources (extra files are ignored).
		bool MatchesEngineSources(const std::filesystem::path& folder)
		{
			for (const ShaderSourceEntry& entry : GetEngineShaderSources())
			{
				const std::filesystem::path file = folder / FileSystem::FromUTF8(entry.Path);
				std::error_code error;
				if (std::filesystem::file_size(file, error) != entry.Text.size() || error)
					return false;
				Result<ScopedBuffer> bytes = FileSystem::ReadBinary(file);
				if (bytes.IsError() || bytes->Size() != entry.Text.size() || std::memcmp(bytes->Data(), entry.Text.data(), entry.Text.size()) != 0)
					return false;
			}
			return true;
		}

		Result<void> WriteEngineSources(const std::filesystem::path& folder)
		{
			for (const ShaderSourceEntry& entry : GetEngineShaderSources())
			{
				const std::filesystem::path file = folder / FileSystem::FromUTF8(entry.Path);
				if (Result<void> created = FileSystem::CreateDirectories(file.parent_path()); created.IsError())
					return created;
				if (Result<void> written = FileSystem::WriteBinary(file, entry.Text); written.IsError())
					return written;
			}
			return {};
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
		const std::string hash = fmt::format("{:016x}", GetEngineSourceHash());
		const std::filesystem::path engine = directory / "Engine";
		const std::filesystem::path folder = engine / hash;
		if (MatchesEngineSources(folder))
			return folder;

		// A folder that does not match (it was changed or damaged) is moved aside under a name of this
		// process and only then deleted: whoever renamed it into place is done with it. It is checked
		// again first: another process may have renamed its finished folder into place since the check
		// above (the folder did not exist yet), and may be compiling from it now.
		std::error_code error;
		const ProcessID process = Process::GetCurrentProcessID();
		if (std::filesystem::exists(folder, error))
		{
			if (MatchesEngineSources(folder))
				return folder;
			const std::filesystem::path trash = engine / fmt::format("{}.trash.{}.{}", hash, process, s_TrashCounter++);
			std::filesystem::rename(folder, trash, error);
			if (!error)
				std::filesystem::remove_all(trash, error);
		}

		// Written next to the final folder and renamed, so the final folder only ever appears complete.
		const std::filesystem::path staging = engine / fmt::format("{}.{}.tmp", hash, process);
		std::filesystem::remove_all(staging, error);
		if (Result<void> written = WriteEngineSources(staging); written.IsError())
			return Error("cannot extract the engine shader sources: {}", written.GetError());
		std::filesystem::rename(staging, folder, error);
		if (!error)
			return folder;
		// Another process finished first (use its folder), or the old folder could not be moved aside
		// (it is in use): this process compiles from its own folder.
		if (MatchesEngineSources(folder))
		{
			std::filesystem::remove_all(staging, error);
			return folder;
		}
		return staging;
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
		// Masked depth and shadow programs per shading model, so a surface that branches on
		// MP_SHADING_MODEL cuts the same coverage in every pass.
		for (uint32_t model = 0; model < 2; model++)
		{
			const std::string shading = fmt::format("MP_SHADING_MODEL={}", model);
			jobs.push_back(MakeJob("Scene/Prepass.hlsl", "MainPS", { "MP_ALPHA_MASK=1", shading }));
			jobs.push_back(MakeJob("Scene/Prepass.hlsl", "MainPS", { "MP_ALPHA_MASK=1", "MP_WRITE_PICK_ID=1", shading }));
			jobs.push_back(MakeJob("Scene/ShadowDepth.hlsl", "MainPS", { "MP_ALPHA_MASK=1", shading }));
		}
		MP_CORE_ASSERT(jobs.size() == SurfaceProgramCount, "every SurfaceProgram needs a job");
		return jobs;
	}

	std::vector<std::string> ShaderCompiler::GetFixedArguments()
	{
		std::vector<std::string> arguments = { "-spirv", "-fspv-target-env=vulkan1.3", "-fspv-entrypoint-name=main", "-HV", "2021", "-WX", "-O3" };
		AddRegisterShifts(arguments);
		return arguments;
	}

	Result<void> ShaderCompiler::ValidatePixelProgram(std::span<const uint32_t> words)
	{
		// SPIR-V 1.6 (Vulkan 1.3) and the opcodes and enumerants read here (SPIR-V specification §3).
		constexpr uint32_t MaxVersion = 0x00010600;
		constexpr uint32_t MaxBound = 4 * 1024 * 1024;
		constexpr uint32_t OpEntryPoint = 15;
		constexpr uint32_t OpDecorate = 71;
		constexpr uint32_t ExecutionModelFragment = 4;
		constexpr uint32_t DecorationDescriptorSet = 34;

		if (words.size() < 5)
			return Error("{} words are shorter than a SPIR-V header", words.size());
		if (words.size() > MaxSpirvBytes / sizeof(uint32_t))
			return Error("{} words are more than a program may have", words.size());
		if (words[0] != SpirvMagicNumber)
			return Error("not SPIR-V (magic number 0x{:08X})", words[0]);
		const uint32_t version = words[1];
		if ((version & 0xFF0000FFu) != 0 || version < 0x00010000 || version > MaxVersion)
			return Error("SPIR-V version 0x{:08X} is not one Vulkan 1.3 takes", version);
		if (words[3] == 0 || words[3] > MaxBound)
			return Error("an id bound of {} is out of range", words[3]);
		if (words[4] != 0)
			return Error("the reserved header word is {}", words[4]);

		uint32_t entryPoints = 0;
		for (size_t index = 5; index < words.size();)
		{
			const uint32_t count = words[index] >> 16;
			const uint32_t opcode = words[index] & 0xFFFFu;
			if (count == 0 || count > words.size() - index)
				return Error("a truncated instruction at word {}", index);
			if (opcode == OpEntryPoint)
			{
				entryPoints++;
				if (count < 4 || words[index + 1] != ExecutionModelFragment)
					return Error("the entry point is not a fragment shader");
				// The name: a nul-terminated UTF-8 literal from the fourth word on, little-endian bytes.
				std::string name;
				bool terminated = false;
				for (size_t word = index + 3; word < index + count && !terminated; word++)
				{
					for (uint32_t shift = 0; shift < 32; shift += 8)
					{
						const char c = static_cast<char>((words[word] >> shift) & 0xFFu);
						if (c == '\0')
						{
							terminated = true;
							break;
						}
						name.push_back(c);
					}
				}
				if (!terminated || name != "main")
					return Error("the entry point is not named main");
			}
			else if (opcode == OpDecorate && count >= 4 && words[index + 2] == DecorationDescriptorSet && words[index + 3] > MaxDescriptorSet)
				return Error("a resource in descriptor set {} (the passes have sets 0 to {})", words[index + 3], MaxDescriptorSet);
			index += count;
		}
		if (entryPoints != 1)
			return Error("{} entry points (expected one)", entryPoints);
		return {};
	}

	std::vector<ShaderCompileOutput> ShaderCompiler::Compile(std::span<const ShaderCompileJob> jobs, const std::filesystem::path& engineSources, const std::filesystem::path& includeDirectory, const std::filesystem::path& workDirectory, std::chrono::milliseconds budget) const
	{
		MP_PROFILE_FUNCTION();

		std::vector<ShaderCompileOutput> outputs(jobs.size());
		if (Result<void> created = FileSystem::CreateDirectories(workDirectory); created.IsError())
		{
			for (ShaderCompileOutput& output : outputs)
				output.Messages = fmt::format("cannot create '{}': {}", FileSystem::ToUTF8(workDirectory), created.GetError());
			return outputs;
		}

		// Each worker takes the next job; dxc runs are independent processes. One deadline covers them
		// all, and after a timeout no further job starts (the others compile the same code). Exceptions
		// (allocation) end one job, never the process (a thread that throws would call std::terminate).
		const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + budget;
		std::atomic<size_t> next = 0;
		std::atomic<bool> stopped = false;
		const auto work = [&]() {
			for (size_t index = next++; index < jobs.size(); index = next++)
			{
				const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
				if (stopped || remaining.count() <= 0)
				{
					stopped = true;
					outputs[index] = ShaderCompileOutput{ false, true, {}, fmt::format("the shader compiler did not finish within {} seconds", std::chrono::duration_cast<std::chrono::seconds>(budget).count()) };
					continue;
				}
				try
				{
					outputs[index] = Run(jobs[index], engineSources, includeDirectory, workDirectory / fmt::format("Program{}.spv", index), remaining);
				}
				catch (const std::exception& exception)
				{
					outputs[index] = ShaderCompileOutput{ false, false, {}, fmt::format("the shader compiler could not run: {}", exception.what()) };
				}
				if (outputs[index].TimedOut)
				{
					stopped = true;
					outputs[index].Messages = fmt::format("the shader compiler did not finish within {} seconds", std::chrono::duration_cast<std::chrono::seconds>(budget).count());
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

	ShaderCompileOutput ShaderCompiler::Run(const ShaderCompileJob& job, const std::filesystem::path& engineSources, const std::filesystem::path& includeDirectory, const std::filesystem::path& output, std::chrono::milliseconds timeout) const
	{
		ShaderCompileOutput result;
		std::vector<std::string> arguments = GetFixedArguments();
		for (const std::string& argument : { std::string("-T"), job.Profile, std::string("-E"), job.EntryPoint })
			arguments.push_back(argument);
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
		ProcessRunOptions options;
		options.Timeout = timeout;
		options.MaxOutputBytes = MaxOutputBytes;
		options.MaxMemoryBytes = MaxMemoryBytes;
		Result<ProcessResult> run = Process::Run(m_Executable, arguments, options);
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
			result.TimedOut = true;
			return result;
		}
		if (run->ExitCode != 0)
		{
			if (result.Messages.empty())
				result.Messages = fmt::format("the shader compiler failed with exit code {}", run->ExitCode);
			return result;
		}

		// The size first: a huge output is not read to be refused.
		std::error_code sizeError;
		const uintmax_t size = std::filesystem::file_size(output, sizeError);
		if (sizeError || size > MaxSpirvBytes)
		{
			std::filesystem::remove(output, ignored);
			result.Messages = sizeError ? fmt::format("the shader compiler wrote no output: {}", sizeError.message()) : fmt::format("the shader compiler wrote {} bytes, more than a program may have", size);
			return result;
		}
		Result<ScopedBuffer> spirv = FileSystem::ReadBinary(output);
		std::filesystem::remove(output, ignored);
		if (spirv.IsError())
		{
			result.Messages = fmt::format("the shader compiler wrote no output: {}", spirv.GetError());
			return result;
		}
		if (spirv->Size() % sizeof(uint32_t) != 0)
		{
			result.Messages = fmt::format("the shader compiler wrote {} bytes, not whole SPIR-V words", spirv->Size());
			return result;
		}
		std::vector<uint32_t> words(static_cast<size_t>(spirv->Size() / sizeof(uint32_t)));
		if (!words.empty())
			std::memcpy(words.data(), spirv->Data(), static_cast<size_t>(spirv->Size()));
		if (Result<void> valid = ValidatePixelProgram(words); valid.IsError())
		{
			result.Messages = fmt::format("the shader compiler wrote an unusable program: {}", valid.GetError());
			return result;
		}
		result.Spirv = std::move(words);
		result.Succeeded = true;
		return result;
	}

}
