#include "mppch.h"
#include "PluginBuilder.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/StringUtils.h"

namespace Melaphyre {

	namespace {

		constexpr size_t MaxPluginNameLength = 64;
		// Lines of a failed build's output reported when it printed no error lines.
		constexpr size_t FailureTailLines = 20;

		// Build output and IDE folders, never sources.
		bool IsIgnoredFolder(std::string_view name)
		{
			return name == "bin" || name == "obj" || name.starts_with('.');
		}

		bool IsProjectFile(const std::filesystem::path& path)
		{
			return StringUtils::EqualsIgnoreCase(FileSystem::ToUTF8(path.extension()), ".csproj");
		}

		std::vector<std::string_view> SplitLines(std::string_view text)
		{
			std::vector<std::string_view> lines;
			while (!text.empty())
			{
				const size_t end = text.find('\n');
				std::string_view line = text.substr(0, end);
				while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
					line.remove_suffix(1);
				while (!line.empty() && line.front() == ' ')
					line.remove_prefix(1);
				if (!line.empty())
					lines.push_back(line);
				if (end == std::string_view::npos)
					break;
				text.remove_prefix(end + 1);
			}
			return lines;
		}

		// MSBuild prints errors as "<file>(<line>,<column>): error <code>: <text> [<project>]" (also in its
		// summary, so duplicates are dropped).
		std::string CollectErrors(std::string_view log)
		{
			const std::vector<std::string_view> lines = SplitLines(log);
			std::vector<std::string_view> errors;
			for (std::string_view line : lines)
			{
				if ((line.find(": error ") != std::string_view::npos || line.starts_with("error ")) && std::find(errors.begin(), errors.end(), line) == errors.end())
					errors.push_back(line);
			}
			if (errors.empty())
			{
				const size_t first = lines.size() > FailureTailLines ? lines.size() - FailureTailLines : 0;
				errors.assign(lines.begin() + static_cast<std::ptrdiff_t>(first), lines.end());
			}
			std::string text;
			for (std::string_view error : errors)
			{
				if (!text.empty())
					text.push_back('\n');
				text.append(error);
			}
			return text;
		}

		std::string ReplaceAll(std::string text, std::string_view from, std::string_view to)
		{
			size_t position = 0;
			while ((position = text.find(from, position)) != std::string::npos)
			{
				text.replace(position, from.size(), to);
				position += to.size();
			}
			return text;
		}

		Result<void> CopyTemplate(const std::filesystem::path& source, const std::filesystem::path& target, std::string_view name)
		{
			std::error_code error;
			std::filesystem::recursive_directory_iterator iterator(source, error);
			for (const std::filesystem::recursive_directory_iterator end; !error && iterator != end; iterator.increment(error))
			{
				const std::filesystem::path& path = iterator->path();
				std::error_code entryError;
				if (iterator->is_directory(entryError))
				{
					if (IsIgnoredFolder(FileSystem::ToUTF8(path.filename())))
						iterator.disable_recursion_pending();
					continue;
				}
				if (!iterator->is_regular_file(entryError))
					continue;

				const std::string relative = ReplaceAll(FileSystem::ToUTF8(std::filesystem::relative(path, source, entryError)), PluginBuilder::TemplateToken, name);
				if (entryError)
					return Error("Cannot copy '{}': {}", path, entryError.message());
				Result<std::string> text = FileSystem::ReadText(path);
				if (text.IsError())
					return Error(text.GetError());
				const std::filesystem::path destination = target / FileSystem::FromUTF8(relative);
				if (Result<void> created = FileSystem::CreateDirectories(destination.parent_path()); created.IsError())
					return created;
				if (Result<void> written = FileSystem::WriteText(destination, ReplaceAll(std::move(*text), PluginBuilder::TemplateToken, name)); written.IsError())
					return written;
			}
			if (error)
				return Error("Cannot read the template '{}': {}", source, error.message());
			return {};
		}

	}

	Result<void> PluginBuilder::ValidatePluginName(std::string_view name)
	{
		if (name.empty() || name.size() > MaxPluginNameLength)
			return Error("plugin names have 1 to {} characters (got {})", MaxPluginNameLength, name.size());
		for (size_t i = 0; i < name.size(); i++)
		{
			const char character = name[i];
			const bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || character == '_';
			const bool digit = character >= '0' && character <= '9';
			if (!letter && !(digit && i > 0))
				return Error("'{}' is not a valid plugin name: use a C# identifier (letters, digits and '_', not starting with a digit)", name);
		}
		return {};
	}

	Result<std::vector<PluginProject>> PluginBuilder::Discover(const std::filesystem::path& pluginsDirectory)
	{
		std::vector<PluginProject> projects;
		std::error_code error;
		if (!std::filesystem::exists(pluginsDirectory, error))
		{
			if (error)
				return Error("Cannot read '{}': {}", pluginsDirectory, error.message());
			return projects;
		}
		if (!std::filesystem::is_directory(pluginsDirectory, error))
			return Error("'{}' is not a directory", pluginsDirectory);

		std::vector<std::filesystem::path> folders;
		std::filesystem::directory_iterator folder(pluginsDirectory, error);
		for (const std::filesystem::directory_iterator end; !error && folder != end; folder.increment(error))
		{
			std::error_code entryError;
			if (folder->is_directory(entryError) && !IsIgnoredFolder(FileSystem::ToUTF8(folder->path().filename())))
				folders.push_back(folder->path());
		}
		if (error)
			return Error("Cannot list '{}': {}", pluginsDirectory, error.message());
		std::sort(folders.begin(), folders.end());

		for (const std::filesystem::path& directory : folders)
		{
			std::vector<std::filesystem::path> files;
			std::filesystem::directory_iterator file(directory, error);
			for (const std::filesystem::directory_iterator end; !error && file != end; file.increment(error))
			{
				std::error_code entryError;
				if (file->is_regular_file(entryError) && IsProjectFile(file->path()))
					files.push_back(file->path());
			}
			if (error)
				return Error("Cannot list '{}': {}", directory, error.message());
			std::sort(files.begin(), files.end());

			for (const std::filesystem::path& projectFile : files)
			{
				PluginProject project;
				project.Name = FileSystem::ToUTF8(projectFile.stem());
				project.ProjectFile = projectFile;
				project.Directory = directory;
				const auto sameName = [&project](const PluginProject& other) { return StringUtils::EqualsIgnoreCase(other.Name, project.Name); };
				if (std::any_of(projects.begin(), projects.end(), sameName))
				{
					MP_CORE_WARN("Plugin project '{}' is ignored: another plugin is already named '{}'", projectFile, project.Name);
					continue;
				}
				projects.push_back(std::move(project));
			}
		}
		return projects;
	}

	uint64_t PluginBuilder::ComputeSourceFingerprint(const std::filesystem::path& directory)
	{
		struct SourceFile
		{
			std::string Path;
			uintmax_t Size = 0;
			int64_t Time = 0;

			bool operator<(const SourceFile& other) const { return Path < other.Path; }
		};

		std::vector<SourceFile> files;
		std::error_code error;
		std::filesystem::recursive_directory_iterator iterator(directory, std::filesystem::directory_options::skip_permission_denied, error);
		for (const std::filesystem::recursive_directory_iterator end; !error && iterator != end; iterator.increment(error))
		{
			std::error_code entryError;
			if (iterator->is_directory(entryError))
			{
				if (IsIgnoredFolder(FileSystem::ToUTF8(iterator->path().filename())))
					iterator.disable_recursion_pending();
				continue;
			}
			if (!iterator->is_regular_file(entryError))
				continue;
			SourceFile file;
			file.Path = FileSystem::ToUTF8(iterator->path().lexically_relative(directory));
			std::replace(file.Path.begin(), file.Path.end(), '\\', '/');
			file.Size = iterator->file_size(entryError);
			file.Time = static_cast<int64_t>(iterator->last_write_time(entryError).time_since_epoch().count());
			if (entryError)
				return 0;
			files.push_back(std::move(file));
		}
		if (error)
			return 0;

		// The iteration order depends on the file system: hash in path order.
		std::sort(files.begin(), files.end());
		uint64_t hash = Hash::FNV1a64OffsetBasis;
		for (const SourceFile& file : files)
		{
			hash = Hash::FNV1a64(file.Path, hash);
			hash = Hash::FNV1a64(std::span(reinterpret_cast<const uint8_t*>(&file.Size), sizeof(file.Size)), hash);
			hash = Hash::FNV1a64(std::span(reinterpret_cast<const uint8_t*>(&file.Time), sizeof(file.Time)), hash);
		}
		return hash != 0 ? hash : 1;
	}

	Result<std::filesystem::path> PluginBuilder::FindDotNetExecutable()
	{
		if (const std::optional<std::string> root = Platform::GetEnv("DOTNET_ROOT"); root && !root->empty())
		{
			Result<std::filesystem::path> found = Process::FindExecutable(FileSystem::FromUTF8(*root) / "dotnet");
			if (found)
				return found;
		}
		Result<std::filesystem::path> found = Process::FindExecutable("dotnet");
		if (found.IsError())
			return Error("the dotnet CLI was not found (install the .NET SDK 10 or newer and add it to PATH): {}", found.GetError());
		return found;
	}

	Result<PluginBuildResult> PluginBuilder::Build(const PluginProject& project, const PluginBuildSettings& settings)
	{
		MP_PROFILE_FUNCTION();

		Result<std::filesystem::path> dotnet = FindDotNetExecutable();
		if (dotnet.IsError())
			return Error(dotnet.GetError());

		// No build servers: they would outlive the build (Process::Run ends what a child leaves running).
		const std::vector<std::string> arguments = {
			"build",
			FileSystem::ToUTF8(project.ProjectFile),
			"--nologo",
			"--configuration",
			settings.Configuration,
			"--output",
			FileSystem::ToUTF8(settings.OutputDirectory),
			"--artifacts-path",
			FileSystem::ToUTF8(settings.IntermediateDirectory),
			"--disable-build-servers",
			"-consoleLoggerParameters:NoSummary",
			fmt::format("-property:MelaphyreDotNetDirectory={}", FileSystem::ToUTF8(settings.DotNetDirectory)),
		};
		MP_CORE_INFO("Building plugin '{}' ({})", project.Name, project.ProjectFile);
		Result<ProcessResult> run = Process::Run(*dotnet, arguments, project.Directory, settings.Timeout);
		if (run.IsError())
			return Error("dotnet build could not run: {}", run.GetError());
		if (run->TimedOut)
			return Error("dotnet build of '{}' did not finish within {} seconds", project.Name, std::chrono::duration_cast<std::chrono::seconds>(settings.Timeout).count());

		PluginBuildResult result;
		result.Assembly = settings.OutputDirectory / FileSystem::FromUTF8(project.Name + ".dll");
		result.Log = run->StdOut;
		if (!run->StdErr.empty())
			result.Log += run->StdErr;
		if (run->ExitCode != 0)
		{
			result.Errors = CollectErrors(result.Log);
			return result;
		}
		if (!FileSystem::Exists(result.Assembly))
		{
			result.Errors = fmt::format("the build succeeded but did not produce '{}' (a plugin's assembly is named after its project file; remove a different AssemblyName)", result.Assembly);
			return result;
		}
		result.Succeeded = true;
		return result;
	}

	Result<PluginProject> PluginBuilder::CreateFromTemplate(const std::filesystem::path& templateDirectory, const std::filesystem::path& pluginsDirectory, std::string_view name)
	{
		if (Result<void> valid = ValidatePluginName(name); valid.IsError())
			return Error(valid.GetError());
		if (!FileSystem::IsDirectory(templateDirectory))
			return Error("the plugin template '{}' does not exist", templateDirectory);

		const std::filesystem::path target = pluginsDirectory / FileSystem::FromUTF8(name);
		if (FileSystem::Exists(target))
			return Error("'{}' already exists", target);
		if (Result<void> copied = CopyTemplate(templateDirectory, target, name); copied.IsError())
		{
			std::error_code ignored;
			std::filesystem::remove_all(target, ignored);
			return Error("Cannot create plugin '{}': {}", name, copied.GetError());
		}

		PluginProject project;
		project.Name = std::string(name);
		project.Directory = target;
		project.ProjectFile = target / FileSystem::FromUTF8(project.Name + ".csproj");
		if (!FileSystem::Exists(project.ProjectFile))
		{
			std::error_code ignored;
			std::filesystem::remove_all(target, ignored);
			return Error("the plugin template '{}' has no {}.csproj", templateDirectory, TemplateToken);
		}
		return project;
	}

}
