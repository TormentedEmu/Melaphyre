#include "mppch.h"
#include "SurfaceShaderImporter.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/VirtualFileSystem.h"
#include "Melaphyre/Renderer/ShaderCompiler.h"

#include <charconv>
#include <cstring>
#include <system_error>

namespace Melaphyre {

	namespace {

		constexpr uint32_t CacheMagic = 0x4353504D; // "MPSC"

		void Append32(std::vector<uint8_t>& out, uint32_t value)
		{
			uint8_t bytes[4];
			std::memcpy(bytes, &value, sizeof(value));
			out.insert(out.end(), bytes, bytes + 4);
		}

		void Append64(std::vector<uint8_t>& out, uint64_t value)
		{
			uint8_t bytes[8];
			std::memcpy(bytes, &value, sizeof(value));
			out.insert(out.end(), bytes, bytes + 8);
		}

		class CacheReader
		{
		public:
			explicit CacheReader(std::span<const uint8_t> data)
				: m_Data(data)
			{
			}

			template<typename T>
			bool Read(T& value)
			{
				if (m_Data.size() - m_Offset < sizeof(T))
					return false;
				std::memcpy(&value, m_Data.data() + m_Offset, sizeof(T));
				m_Offset += sizeof(T);
				return true;
			}

			bool ReadWords(std::vector<uint32_t>& words, size_t count)
			{
				if ((m_Data.size() - m_Offset) / sizeof(uint32_t) < count)
					return false;
				words.resize(count);
				std::memcpy(words.data(), m_Data.data() + m_Offset, count * sizeof(uint32_t));
				m_Offset += count * sizeof(uint32_t);
				return true;
			}

			bool AtEnd() const { return m_Offset == m_Data.size(); }
		private:
			std::span<const uint8_t> m_Data;
			size_t m_Offset = 0;
		};

		std::optional<uint32_t> ParseNumber(std::string_view text)
		{
			uint32_t value = 0;
			const std::from_chars_result parsed = std::from_chars(text.data(), text.data() + text.size(), value);
			if (parsed.ec != std::errc() || parsed.ptr != text.data() + text.size() || text.empty())
				return std::nullopt;
			return value;
		}

		std::string Trim(std::string_view text)
		{
			while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' || text.front() == '\n'))
				text.remove_prefix(1);
			while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n'))
				text.remove_suffix(1);
			return std::string(text);
		}

		Ref<Asset> MakeFailed(ImportContext& context, const SurfaceShaderSource& source, std::vector<SurfaceShaderDiagnostic> errors)
		{
			for (const SurfaceShaderDiagnostic& error : errors)
			{
				if (error.Line == 0)
					context.Fail("{}", error.Message);
				else if (error.Column == 0)
					context.Fail("line {}: {}", error.Line, error.Message);
				else
					context.Fail("line {}, column {}: {}", error.Line, error.Column, error.Message);
			}
			return CreateRef<SurfaceShader>(context.AssetPath, source.Properties, std::move(errors));
		}

	}

	std::filesystem::path SurfaceShaderImporter::GetCacheDirectory(const std::filesystem::path& projectDirectory)
	{
		return projectDirectory / "Library" / "ShaderCache";
	}

	std::filesystem::path SurfaceShaderImporter::GetCachePath(const std::filesystem::path& projectDirectory, AssetHandle handle)
	{
		return GetCacheDirectory(projectDirectory) / fmt::format("{}{}", static_cast<uint64_t>(handle), CacheExtension);
	}

	uint64_t SurfaceShaderImporter::ComputeCacheKey(std::string_view wrapper)
	{
		const std::string_view separator("\0", 1);
		uint64_t hash = Hash::FNV1a64(fmt::format("MelaphyreSurfaceShader {} {:016x} {}", CacheFormatVersion, ShaderCompiler::GetEngineSourceHash(), fmt::join(ShaderCompiler::GetFixedArguments(), " ")));
		for (const ShaderCompileJob& job : ShaderCompiler::GetSurfaceJobs())
		{
			hash = Hash::FNV1a64(fmt::format("{} {} {} {}", job.Source, job.EntryPoint, job.Profile, fmt::join(job.Defines, ",")), hash);
			hash = Hash::FNV1a64(separator, hash);
		}
		return Hash::FNV1a64(wrapper, hash);
	}

	std::vector<uint8_t> SurfaceShaderImporter::EncodeCache(uint64_t key, const SurfaceShader::ProgramArray& programs)
	{
		std::vector<uint8_t> out;
		Append32(out, CacheMagic);
		Append32(out, CacheFormatVersion);
		Append64(out, key);
		Append32(out, static_cast<uint32_t>(programs.size()));
		for (const std::vector<uint32_t>& program : programs)
		{
			Append32(out, static_cast<uint32_t>(program.size()));
			const size_t offset = out.size();
			out.resize(offset + program.size() * sizeof(uint32_t));
			if (!program.empty())
				std::memcpy(out.data() + offset, program.data(), program.size() * sizeof(uint32_t));
		}
		return out;
	}

	Result<SurfaceShader::ProgramArray> SurfaceShaderImporter::DecodeCache(std::span<const uint8_t> data, uint64_t expectedKey)
	{
		CacheReader reader(data);
		uint32_t magic = 0;
		uint32_t version = 0;
		uint64_t key = 0;
		uint32_t count = 0;
		if (!reader.Read(magic) || magic != CacheMagic)
			return Error("not a compiled surface shader");
		if (!reader.Read(version) || version != CacheFormatVersion)
			return Error("written in another cache format ({})", version);
		if (!reader.Read(key) || key != expectedKey)
			return Error("compiled from another source or engine version");
		if (!reader.Read(count) || count != SurfaceProgramCount)
			return Error("holds {} programs, expected {}", count, SurfaceProgramCount);
		SurfaceShader::ProgramArray programs;
		for (std::vector<uint32_t>& program : programs)
		{
			uint32_t words = 0;
			if (!reader.Read(words) || words == 0 || words > ShaderCompiler::MaxSpirvBytes / sizeof(uint32_t) || !reader.ReadWords(program, words))
				return Error("is truncated or damaged");
			if (Result<void> valid = ShaderCompiler::ValidatePixelProgram(program); valid.IsError())
				return Error("holds an unusable program: {}", valid.GetError());
		}
		if (!reader.AtEnd())
			return Error("has data after its programs");
		return programs;
	}

	void SurfaceShaderImporter::ParseCompilerMessages(std::string_view messages, std::string_view assetPath, std::vector<SurfaceShaderDiagnostic>& diagnostics)
	{
		bool located = false;
		size_t start = 0;
		while (start < messages.size() && diagnostics.size() < SurfaceShaderSource::MaxDiagnostics)
		{
			size_t end = messages.find('\n', start);
			if (end == std::string_view::npos)
				end = messages.size();
			std::string_view line = messages.substr(start, end - start);
			start = end + 1;
			if (line.ends_with('\r'))
				line.remove_suffix(1);

			// "<file>:<line>:<column>: error: <message>" (dxc, clang style).
			size_t marker = line.find(": error: ");
			size_t skip = 9;
			if (marker == std::string_view::npos)
			{
				marker = line.find(": fatal error: ");
				skip = 15;
			}
			if (marker == std::string_view::npos)
				continue;
			located = true;
			const std::string message = Trim(line.substr(marker + skip));
			const std::string_view location = line.substr(0, marker);
			const size_t columnColon = location.rfind(':');
			const size_t lineColon = columnColon == std::string_view::npos || columnColon == 0 ? std::string_view::npos : location.rfind(':', columnColon - 1);
			std::optional<uint32_t> lineNumber;
			std::optional<uint32_t> column;
			std::string_view file = location;
			if (lineColon != std::string_view::npos)
			{
				lineNumber = ParseNumber(location.substr(lineColon + 1, columnColon - lineColon - 1));
				column = ParseNumber(location.substr(columnColon + 1));
				if (lineNumber && column)
					file = location.substr(0, lineColon);
			}

			SurfaceShaderDiagnostic diagnostic;
			if (lineNumber && column && file == assetPath)
			{
				diagnostic.Line = *lineNumber;
				diagnostic.Column = *column;
				diagnostic.Message = message;
			}
			else
			{
				// An engine file: keep its name (without the Library folder) and position in the text.
				const std::string name = FileSystem::ToUTF8(FileSystem::FromUTF8(file).filename());
				diagnostic.Message = lineNumber && column ? fmt::format("{} ({}:{}:{})", message, name, *lineNumber, *column) : message;
			}
			if (std::find(diagnostics.begin(), diagnostics.end(), diagnostic) == diagnostics.end())
				diagnostics.push_back(std::move(diagnostic));
		}

		if (!located && diagnostics.size() < SurfaceShaderSource::MaxDiagnostics)
		{
			std::string text = Trim(messages);
			if (text.size() > 400)
				text = text.substr(0, 400) + "...";
			// Every program reports the same failure (a timeout, a missing compiler): keep one.
			SurfaceShaderDiagnostic diagnostic{ 0, 0, text.empty() ? std::string("the shader compiler failed without a message") : text };
			if (std::find(diagnostics.begin(), diagnostics.end(), diagnostic) == diagnostics.end())
				diagnostics.push_back(std::move(diagnostic));
		}
	}

	Result<Ref<Asset>> SurfaceShaderImporter::Import(ImportContext& context) const
	{
		MP_PROFILE_FUNCTION();

		// The size first: a huge file is not read to be refused. Through the VFS: an exported game has the
		// source in its archive.
		const std::optional<uint64_t> size = VirtualFileSystem::GetFileSize(context.SourcePath);
		if (!size)
			return Error("cannot read the file '{}'", FileSystem::ToUTF8(context.SourcePath));
		if (*size > SurfaceShaderSource::MaxSourceBytes)
			return MakeFailed(context, SurfaceShaderSource(), { { 0, 0, fmt::format("the file is {} bytes; surface shaders are at most {} bytes", *size, SurfaceShaderSource::MaxSourceBytes) } });
		Result<ScopedBuffer> bytes = context.ReadFile(context.SourcePath);
		if (bytes.IsError())
			return Error(bytes.GetError());
		std::string_view text(reinterpret_cast<const char*>(bytes->Data()), bytes->Size());
		if (text.starts_with("\xEF\xBB\xBF"))
			text.remove_prefix(3);
		const SurfaceShaderSource source = SurfaceShaderSource::Parse(text);
		if (!source.Errors.empty())
			return MakeFailed(context, source, source.Errors);
		if (context.ProjectDirectory.empty())
			return MakeFailed(context, source, { { 0, 0, "surface shaders compile inside a project (their cache is in Library/ShaderCache)" } });

		const std::string wrapper = source.GenerateWrapper(context.AssetPath);
		const uint64_t key = ComputeCacheKey(wrapper);
		const std::filesystem::path cachePath = GetCachePath(context.ProjectDirectory, context.Handle);
		// Through the VFS: an exported game has its compiled shaders in its archive (Library/ShaderCache).
		if (const std::optional<uint64_t> cacheSize = VirtualFileSystem::GetFileSize(cachePath); cacheSize && *cacheSize <= MaxCacheBytes)
		{
			if (Result<ScopedBuffer> cached = VirtualFileSystem::ReadBinary(cachePath); cached.IsOk())
			{
				if (Result<SurfaceShader::ProgramArray> programs = DecodeCache(cached->GetSpan(), key); programs.IsOk())
					return CreateRef<SurfaceShader>(context.AssetPath, source.Properties, std::vector<SurfaceShaderDiagnostic>(), std::move(*programs));
			}
		}

		if (!context.AllowCompilation)
			return MakeFailed(context, source, { { 0, 0, "no compiled shader for this source and engine version in Library/ShaderCache (exported games never compile shaders; export the game again)" } });
		Result<std::filesystem::path> executable = ShaderCompiler::FindCompiler();
		if (executable.IsError())
			return MakeFailed(context, source, { { 0, 0, fmt::format("cannot compile: {}", executable.GetError()) } });

		const std::filesystem::path cacheDirectory = GetCacheDirectory(context.ProjectDirectory);
		Result<std::filesystem::path> engineSources = ShaderCompiler::ExtractEngineSources(cacheDirectory);
		if (engineSources.IsError())
			return MakeFailed(context, source, { { 0, 0, engineSources.GetError() } });
		// Per process: an editor and a game player may compile the same shader at once.
		const std::filesystem::path workDirectory = cacheDirectory / "Build" / fmt::format("{}.{}", static_cast<uint64_t>(context.Handle), Process::GetCurrentProcessID());
		if (Result<void> created = FileSystem::CreateDirectories(workDirectory); created.IsError())
			return MakeFailed(context, source, { { 0, 0, created.GetError() } });
		if (Result<void> written = FileSystem::WriteText(workDirectory / "UserSurface.hlsl", wrapper); written.IsError())
			return MakeFailed(context, source, { { 0, 0, written.GetError() } });

		const std::vector<ShaderCompileJob> jobs = ShaderCompiler::GetSurfaceJobs();
		const std::vector<ShaderCompileOutput> outputs = ShaderCompiler(*executable).Compile(jobs, *engineSources, workDirectory, workDirectory);
		std::error_code ignored;
		std::filesystem::remove_all(workDirectory, ignored);
		std::vector<SurfaceShaderDiagnostic> errors;
		SurfaceShader::ProgramArray programs;
		for (size_t index = 0; index < outputs.size(); index++)
		{
			if (outputs[index].Succeeded)
				programs[index] = outputs[index].Spirv;
			else
				ParseCompilerMessages(outputs[index].Messages, context.AssetPath, errors);
		}
		if (!errors.empty())
		{
			// The asset's own lines first, in order; messages about other files (follow-on errors) last.
			std::stable_sort(errors.begin(), errors.end(), [](const SurfaceShaderDiagnostic& a, const SurfaceShaderDiagnostic& b) { return (a.Line == 0 ? UINT32_MAX : a.Line) < (b.Line == 0 ? UINT32_MAX : b.Line); });
			return MakeFailed(context, source, std::move(errors));
		}

		if (Result<void> created = FileSystem::CreateDirectories(cacheDirectory); created.IsOk())
		{
			const std::vector<uint8_t> encoded = EncodeCache(key, programs);
			if (Result<void> written = FileSystem::WriteBinaryAtomic(cachePath, encoded); written.IsError())
				context.Warn("the compiled shader could not be cached ({}); it compiles again next time", written.GetError());
		}
		return CreateRef<SurfaceShader>(context.AssetPath, source.Properties, std::vector<SurfaceShaderDiagnostic>(), std::move(programs));
	}

}
