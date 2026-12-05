#include "Export/GameExporter.h"

#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/RuntimeAssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Core/Version.h"
#include "Melaphyre/Debug/Instrumentor.h"
#include "Melaphyre/Plugins/PluginBuilder.h"
#include "Melaphyre/Project/Project.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <system_error>

namespace Melaphyre {

	namespace {

		constexpr std::string_view ResourcesFolderName = "Resources";
		constexpr std::string_view EditorResourcesFolderName = "Editor";
		constexpr std::string_view DotNetFolderName = "DotNet";
		constexpr std::string_view PluginBuildConfiguration = "Release";
		// What a game needs of the engine's DotNet folder (not the .pdb, the XML docs or the dev config).
		constexpr std::array<std::string_view, 3> DotNetFiles = { "Melaphyre.ScriptCore.dll", "Melaphyre.ScriptCore.runtimeconfig.json", "Melaphyre.ScriptCore.deps.json" };
		// Folder names next to the executable, which the executable must not take (POSIX has no ".exe").
		constexpr std::array<std::string_view, 3> ReservedNames = { "Game", "Resources", "DotNet" };
		// Windows device names cannot be file names, with or without an extension.
		constexpr std::array<std::string_view, 22> WindowsDeviceNames = { "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" };

		bool IsInvalidFileNameCharacter(char character)
		{
			const auto code = static_cast<unsigned char>(character);
			return code < 0x20 || code == 0x7F || std::string_view("<>:\"/\\|?*").find(character) != std::string_view::npos;
		}

		bool IsSharedLibrary(const std::filesystem::path& path)
		{
#if defined(MP_PLATFORM_WINDOWS)
			return path.extension() == ".dll";
#elif defined(MP_PLATFORM_MACOS)
			return path.extension() == ".dylib";
#else
			const std::string name = FileSystem::ToUTF8(path.filename());
			return name.ends_with(".so") || name.find(".so.") != std::string::npos;
#endif
		}

		bool IsMetaFile(const std::filesystem::path& path)
		{
			const std::string name = FileSystem::ToUTF8(path.filename());
			return name.ends_with(".meta") || name.ends_with(".meta.corrupt");
		}

		void AppendLines(std::string_view text, std::vector<std::string>& lines)
		{
			while (!text.empty())
			{
				const size_t end = text.find('\n');
				std::string_view line = text.substr(0, end);
				if (!line.empty() && line.back() == '\r')
					line.remove_suffix(1);
				lines.emplace_back(line);
				if (end == std::string_view::npos)
					break;
				text.remove_prefix(end + 1);
			}
		}

		// True when `inner` is `outer` or lies below it (existing parts compared with
		// std::filesystem::equivalent, so case and links do not matter).
		bool IsWithin(const std::filesystem::path& inner, const std::filesystem::path& outer)
		{
			std::error_code error;
			const std::filesystem::path canonicalOuter = std::filesystem::weakly_canonical(outer, error);
			if (error)
				return false;
			std::filesystem::path current = std::filesystem::weakly_canonical(inner, error);
			if (error)
				return false;
			while (true)
			{
				std::error_code compareError;
				if (current == canonicalOuter || (std::filesystem::exists(current, compareError) && std::filesystem::exists(canonicalOuter, compareError) && std::filesystem::equivalent(current, canonicalOuter, compareError)))
					return true;
				if (!current.has_relative_path())
					return false;
				current = current.parent_path();
			}
		}

		// A folder of the system's temporary directory for plugin build intermediates, removed with
		// the object.
		class ScratchDirectory
		{
		public:
			ScratchDirectory() = default;
			~ScratchDirectory()
			{
				if (m_Path.empty())
					return;
				std::error_code error;
				std::filesystem::remove_all(m_Path, error);
			}

			ScratchDirectory(const ScratchDirectory&) = delete;
			ScratchDirectory& operator=(const ScratchDirectory&) = delete;

			Result<std::filesystem::path> Get()
			{
				if (!m_Path.empty())
					return m_Path;
				std::error_code error;
				const std::filesystem::path temporary = std::filesystem::temp_directory_path(error);
				if (error)
					return Error("no temporary directory: {}", error.message());
				const std::filesystem::path path = temporary / fmt::format("Melaphyre-Export-{:016x}", static_cast<uint64_t>(UUID()));
				if (Result<void> created = FileSystem::CreateDirectories(path); created.IsError())
					return Error(created.GetError());
				m_Path = path;
				return m_Path;
			}
		private:
			std::filesystem::path m_Path;
		};

		// One export: the steps share the paths and report failures with their kind and step.
		class ExportJob
		{
		public:
			ExportJob(const Project& project, const ExportOptions& options, ExportFailure* failure)
				: m_Project(project), m_Options(options), m_Failure(failure)
			{
			}

			Result<ExportReport> Run()
			{
				MP_PROFILE_FUNCTION();

				const double start = Platform::GetTime();
				struct Step
				{
					std::string_view Name;
					Result<void> (ExportJob::*Function)();
				};
				constexpr std::array<Step, 8> steps = { {
					{ "validate", &ExportJob::Validate },
					{ "prepare", &ExportJob::PrepareOutput },
					{ "runtime", &ExportJob::CopyRuntime },
					{ "resources", &ExportJob::CopyResources },
					{ "project", &ExportJob::CopyProject },
					{ "assets", &ExportJob::CopyAssets },
					{ "registry", &ExportJob::WriteRegistry },
					{ "plugins", &ExportJob::BuildPlugins },
				} };
				for (size_t i = 0; i < steps.size(); i++)
				{
					m_Step = steps[i].Name;
					Progress(static_cast<float>(i) / static_cast<float>(steps.size() + 1));
					if (Result<void> result = CheckCancelled(); result.IsError())
						return Error(result.GetError());
					if (Result<void> result = (this->*steps[i].Function)(); result.IsError())
						return Error(result.GetError());
				}

				m_Step = "verify";
				Progress(static_cast<float>(steps.size()) / static_cast<float>(steps.size() + 1));
				m_Report.OutputDirectory = m_Output;
				m_Report.Configuration = m_Options.Configuration;
				MeasureOutput();
				if (m_Options.Verify)
				{
					Result<ExportVerification> verification = Verify();
					if (verification.IsError())
						return Error(verification.GetError());
					m_Report.Verification = std::move(*verification);
				}
				m_Report.DurationSeconds = Platform::GetTime() - start;
				Progress(1.0f);
				MP_INFO("Exported '{}' to '{}' ({} files, {} bytes, {:.1f} s){}", m_Project.GetSettings().Name, m_Output, m_Report.FileCount, m_Report.SizeBytes, m_Report.DurationSeconds,
					m_Report.Verification ? (m_Report.Verification->Passed ? ", verified" : ", verification FAILED") : "");
				return std::move(m_Report);
			}
		private:
			Error Fail(ExportErrorKind kind, std::string message, const std::filesystem::path& path = {}, std::string log = {})
			{
				if (m_Failure)
				{
					m_Failure->Kind = kind;
					m_Failure->Step = std::string(m_Step);
					m_Failure->Path = path;
					m_Failure->Log = std::move(log);
				}
				return Error("{}", message);
			}

			void Progress(float fraction) const
			{
				if (m_Options.OnProgress)
					m_Options.OnProgress(m_Step, fraction);
			}

			Result<void> CheckCancelled()
			{
				if (m_Options.IsCancelled && m_Options.IsCancelled())
					return Fail(ExportErrorKind::Cancelled, "the export was cancelled");
				return {};
			}

			Result<void> Validate()
			{
				if (m_Options.OutputDirectory.empty())
					return Fail(ExportErrorKind::NotAllowed, "no output folder was given");
				if (m_Options.Verify && (m_Options.VerifyFrames < 1 || m_Options.VerifyFrames > GameExporter::MaxVerifyFrames))
					return Fail(ExportErrorKind::NotAllowed, fmt::format("verifyFrames must be between 1 and {} (got {})", GameExporter::MaxVerifyFrames, m_Options.VerifyFrames));

				std::error_code error;
				m_Output = std::filesystem::absolute(m_Options.OutputDirectory, error).lexically_normal();
				if (error)
					return Fail(ExportErrorKind::IoError, fmt::format("the output folder '{}' is not a valid path: {}", m_Options.OutputDirectory, error.message()), m_Options.OutputDirectory);
				if (m_Output.filename().empty())
					m_Output = m_Output.parent_path();

				const std::filesystem::path projectDirectory = m_Project.GetProjectDirectory();
				if (IsWithin(m_Output, projectDirectory))
					return Fail(ExportErrorKind::NotAllowed, fmt::format("the output folder '{}' is inside the project '{}': choose a folder outside it", m_Output, projectDirectory), m_Output);
				if (IsWithin(projectDirectory, m_Output))
					return Fail(ExportErrorKind::NotAllowed, fmt::format("the output folder '{}' contains the project '{}': choose a folder outside it", m_Output, projectDirectory), m_Output);

				if (m_Options.RuntimeDirectory.empty())
				{
					Result<std::filesystem::path> runtime = GameExporter::FindRuntimeDirectory(m_Options.Configuration);
					if (runtime.IsError())
						return Fail(ExportErrorKind::BuildFailed, runtime.GetError());
					m_Runtime = *runtime;
				}
				else
					m_Runtime = std::filesystem::absolute(m_Options.RuntimeDirectory, error).lexically_normal();
				if (!FileSystem::Exists(m_Runtime / GameExporter::GetRuntimeFileName()))
					return Fail(ExportErrorKind::BuildFailed, fmt::format("'{}' holds no {}: build the runtime first", m_Runtime, GameExporter::GetRuntimeFileName()), m_Runtime);
				if (!FileSystem::IsDirectory(m_Runtime / ResourcesFolderName))
					return Fail(ExportErrorKind::BuildFailed, fmt::format("'{}' holds no {} folder: build the runtime first", m_Runtime, ResourcesFolderName), m_Runtime);
				if (IsWithin(m_Runtime, m_Output))
					return Fail(ExportErrorKind::NotAllowed, fmt::format("the output folder '{}' contains the engine build '{}'", m_Output, m_Runtime), m_Output);

				if (Result<std::vector<PluginProject>> plugins = PluginBuilder::Discover(m_Project.GetPluginsDirectory()); plugins.IsOk())
					m_Plugins = std::move(*plugins);
				else
					return Fail(ExportErrorKind::IoError, plugins.GetError(), m_Project.GetPluginsDirectory());
				if (!m_Plugins.empty() && !FileSystem::Exists(m_Runtime / DotNetFolderName / DotNetFiles[0]))
					return Fail(ExportErrorKind::BuildFailed, fmt::format("the project has C# plugins, but the engine build '{}' has no C# plugin support ({}/{} is missing)", m_Runtime, DotNetFolderName, DotNetFiles[0]), m_Runtime);
				return {};
			}

			Result<void> PrepareOutput()
			{
				std::error_code error;
				const bool exists = std::filesystem::exists(m_Output, error);
				if (error)
					return Fail(ExportErrorKind::IoError, fmt::format("cannot read '{}': {}", m_Output, error.message()), m_Output);
				if (exists)
				{
					if (!std::filesystem::is_directory(m_Output, error))
						return Fail(ExportErrorKind::NotAllowed, fmt::format("the output '{}' is a file, not a folder", m_Output), m_Output);
					const bool marked = FileSystem::Exists(m_Output / GameExporter::MarkerFileName);
					const bool empty = std::filesystem::is_empty(m_Output, error);
					if (error)
						return Fail(ExportErrorKind::IoError, fmt::format("cannot list '{}': {}", m_Output, error.message()), m_Output);
					if (!marked && !empty)
						return Fail(ExportErrorKind::NotAllowed, fmt::format("the output folder '{}' is not empty and holds no earlier export ({} is missing): choose an empty folder", m_Output, GameExporter::MarkerFileName), m_Output);
					if (marked && m_Options.Clean)
					{
						if (Result<void> cleaned = RemoveContents(m_Output); cleaned.IsError())
							return cleaned;
					}
				}
				else if (Result<void> created = FileSystem::CreateDirectories(m_Output); created.IsError())
					return Fail(ExportErrorKind::IoError, created.GetError(), m_Output);

				// First, so a failed export can be cleaned by the next one.
				YAML::Emitter marker;
				marker << YAML::BeginMap;
				marker << YAML::Key << "FileVersion" << YAML::Value << 1;
				marker << YAML::Key << "Game" << YAML::Value << m_Project.GetSettings().Name;
				marker << YAML::Key << "Engine" << YAML::Value << std::string(VersionString);
				marker << YAML::Key << "Configuration" << YAML::Value << std::string(ExportConfigurationToString(m_Options.Configuration));
				marker << YAML::EndMap;
				if (Result<void> written = FileSystem::WriteTextAtomic(m_Output / GameExporter::MarkerFileName, std::string(marker.c_str()) + "\n"); written.IsError())
					return Fail(ExportErrorKind::IoError, written.GetError(), m_Output / GameExporter::MarkerFileName);
				return {};
			}

			Result<void> RemoveContents(const std::filesystem::path& directory)
			{
				std::error_code error;
				std::vector<std::filesystem::path> children;
				for (std::filesystem::directory_iterator it(directory, error); !error && it != std::filesystem::directory_iterator(); it.increment(error))
					children.push_back(it->path());
				if (error)
					return Fail(ExportErrorKind::IoError, fmt::format("cannot list '{}': {}", directory, error.message()), directory);
				for (const std::filesystem::path& child : children)
				{
					std::filesystem::remove_all(child, error);
					if (error)
						return Fail(ExportErrorKind::IoError, fmt::format("cannot delete '{}' from the earlier export: {}", child, error.message()), child);
				}
				return {};
			}

			Result<void> Copy(const std::filesystem::path& from, const std::filesystem::path& to)
			{
				if (Result<void> created = FileSystem::CreateDirectories(to.parent_path()); created.IsError())
					return Fail(ExportErrorKind::IoError, created.GetError(), to.parent_path());
				std::error_code error;
				std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, error);
				if (error)
					return Fail(ExportErrorKind::IoError, fmt::format("cannot copy '{}' to '{}': {}", from, to, error.message()), from);
				return {};
			}

			// Copies the regular files below `from` to the same places below `to`; `skip` sees the path
			// relative to `from` (a true result leaves out the file, or the whole directory).
			Result<void> CopyTree(const std::filesystem::path& from, const std::filesystem::path& to, const std::function<bool(const std::filesystem::path&, bool isDirectory)>& skip)
			{
				std::error_code error;
				std::filesystem::recursive_directory_iterator it(from, error);
				for (; !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
				{
					const std::filesystem::path relative = it->path().lexically_relative(from);
					std::error_code typeError;
					const bool isDirectory = it->is_directory(typeError);
					if (skip && skip(relative, isDirectory))
					{
						if (isDirectory)
							it.disable_recursion_pending();
						continue;
					}
					if (isDirectory || !it->is_regular_file(typeError))
						continue;
					if (Result<void> cancelled = CheckCancelled(); cancelled.IsError())
						return cancelled;
					if (Result<void> copied = Copy(it->path(), to / relative); copied.IsError())
						return copied;
				}
				if (error)
					return Fail(ExportErrorKind::IoError, fmt::format("cannot list '{}': {}", from, error.message()), from);
				return {};
			}

			Result<void> CopyRuntime()
			{
				m_Report.Executable = m_Output / GameExporter::GetExecutableName(m_Project.GetSettings().Name);
				if (Result<void> copied = Copy(m_Runtime / GameExporter::GetRuntimeFileName(), m_Report.Executable); copied.IsError())
					return copied;
				// Shared libraries the runtime loads from its folder (nethost before .NET 11, ...).
				std::error_code error;
				for (std::filesystem::directory_iterator it(m_Runtime, error); !error && it != std::filesystem::directory_iterator(); it.increment(error))
				{
					std::error_code typeError;
					if (!it->is_regular_file(typeError) || !IsSharedLibrary(it->path()))
						continue;
					if (Result<void> copied = Copy(it->path(), m_Output / it->path().filename()); copied.IsError())
						return copied;
				}
				if (error)
					return Fail(ExportErrorKind::IoError, fmt::format("cannot list '{}': {}", m_Runtime, error.message()), m_Runtime);
				return {};
			}

			Result<void> CopyResources()
			{
				auto skipEditor = [](const std::filesystem::path& relative, bool isDirectory) {
					return isDirectory && relative == EditorResourcesFolderName;
				};
				return CopyTree(m_Runtime / ResourcesFolderName, m_Output / ResourcesFolderName, skipEditor);
			}

			Result<void> CopyProject()
			{
				m_Game = m_Output / GameExporter::GameFolderName;
				return Copy(m_Project.GetProjectFile(), m_Game / m_Project.GetProjectFile().filename());
			}

			Result<void> CopyAssets()
			{
				const std::filesystem::path assets = m_Project.GetAssetDirectory();
				if (!FileSystem::IsDirectory(assets))
					return Fail(ExportErrorKind::IoError, fmt::format("the project has no asset folder '{}'", assets), assets);
				// The runtime reads AssetRegistry.yaml, never .meta files.
				auto skipMeta = [](const std::filesystem::path& relative, bool isDirectory) {
					return !isDirectory && IsMetaFile(relative);
				};
				return CopyTree(assets, m_Game / m_Project.GetSettings().AssetDirectory, skipMeta);
			}

			Result<void> WriteRegistry()
			{
				const std::filesystem::path file = m_Game / RuntimeAssetManager::RegistryFileName;
				Result<void> written;
				if (m_Options.Assets)
					written = m_Options.Assets->WriteRegistry(file);
				else
				{
					EditorAssetManagerSpecification specification;
					specification.ProjectDirectory = m_Project.GetProjectDirectory();
					specification.AssetDirectory = m_Project.GetSettings().AssetDirectory;
					specification.WatchFiles = false;
					EditorAssetManager assets(specification);
					const AssetScanResult scan = assets.Scan();
					if (scan.Failed > 0)
						MP_WARN("Export: {} file(s) of '{}' could not be registered and are not in the game's asset registry (see the log)", scan.Failed, m_Project.GetSettings().Name);
					written = assets.WriteRegistry(file);
				}
				if (written.IsError())
					return Fail(ExportErrorKind::IoError, fmt::format("cannot write the asset registry: {}", written.GetError()), file);
				return {};
			}

			Result<void> BuildPlugins()
			{
				if (m_Plugins.empty())
					return {};

				ScratchDirectory intermediates;
				for (const PluginProject& plugin : m_Plugins)
				{
					if (Result<void> cancelled = CheckCancelled(); cancelled.IsError())
						return cancelled;
					Result<std::filesystem::path> scratch = intermediates.Get();
					if (scratch.IsError())
						return Fail(ExportErrorKind::IoError, scratch.GetError());

					PluginBuildSettings settings;
					settings.OutputDirectory = m_Game / "Library" / "Plugins" / FileSystem::FromUTF8(plugin.Name);
					// Intermediates of their own: an editor or runtime building the same project uses Library/PluginBuild.
					settings.IntermediateDirectory = *scratch / FileSystem::FromUTF8(plugin.Name);
					settings.DotNetDirectory = m_Runtime / DotNetFolderName;
					settings.Configuration = std::string(PluginBuildConfiguration);
					MP_INFO("Export: building plugin '{}'", plugin.Name);
					Result<PluginBuildResult> build = PluginBuilder::Build(plugin, settings);
					if (build.IsError())
						return Fail(ExportErrorKind::BuildFailed, fmt::format("the plugin '{}' could not be built: {}", plugin.Name, build.GetError()), plugin.ProjectFile);
					if (!build->Succeeded)
						return Fail(ExportErrorKind::BuildFailed, fmt::format("the plugin '{}' did not build:\n{}", plugin.Name, build->Errors), plugin.ProjectFile, build->Log);
					m_Report.Plugins.push_back(plugin.Name);
				}

				for (std::string_view file : DotNetFiles)
				{
					if (Result<void> copied = Copy(m_Runtime / DotNetFolderName / file, m_Output / DotNetFolderName / file); copied.IsError())
						return copied;
				}
				return {};
			}

			void MeasureOutput()
			{
				std::error_code error;
				for (std::filesystem::recursive_directory_iterator it(m_Output, error); !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
				{
					std::error_code fileError;
					if (!it->is_regular_file(fileError))
						continue;
					const uintmax_t size = it->file_size(fileError);
					if (!fileError)
						m_Report.SizeBytes += size;
					m_Report.FileCount++;
				}
			}

			Result<ExportVerification> Verify()
			{
				ExportVerification verification;
				verification.Frames = m_Options.VerifyFrames;
				Result<GameRunResult> run = GameExporter::RunGame(m_Report.Executable, { "--headless", "--frames", std::to_string(m_Options.VerifyFrames) }, m_Options.VerifyTimeout);
				if (run.IsError())
					return Fail(ExportErrorKind::IoError, fmt::format("the exported game could not be started: {}", run.GetError()), m_Report.Executable);
				verification.Run = std::move(*run);
				verification.Passed = verification.Run.ExitCode == 0 && !verification.Run.TimedOut;
				return verification;
			}
		private:
			const Project& m_Project;
			const ExportOptions& m_Options;
			ExportFailure* m_Failure = nullptr;
			std::string_view m_Step = "validate";
			std::filesystem::path m_Output;
			std::filesystem::path m_Runtime;
			std::filesystem::path m_Game;
			std::vector<PluginProject> m_Plugins;
			ExportReport m_Report;
		};

	}

	std::string_view ExportConfigurationToString(ExportConfiguration configuration)
	{
		switch (configuration)
		{
			case ExportConfiguration::Dist: return "Dist";
			case ExportConfiguration::Release: return "Release";
			case ExportConfiguration::Debug: return "Debug";
		}
		return "Dist";
	}

	std::optional<ExportConfiguration> ExportConfigurationFromString(std::string_view text)
	{
		for (ExportConfiguration configuration : { ExportConfiguration::Dist, ExportConfiguration::Release, ExportConfiguration::Debug })
		{
			if (text == ExportConfigurationToString(configuration))
				return configuration;
		}
		return std::nullopt;
	}

	std::string_view ExportErrorKindToString(ExportErrorKind kind)
	{
		switch (kind)
		{
			case ExportErrorKind::None: return "None";
			case ExportErrorKind::NotAllowed: return "NotAllowed";
			case ExportErrorKind::IoError: return "IoError";
			case ExportErrorKind::BuildFailed: return "BuildFailed";
			case ExportErrorKind::Cancelled: return "Cancelled";
		}
		return "None";
	}

	Result<ExportReport> GameExporter::Export(const Project& project, const ExportOptions& options, ExportFailure* failure)
	{
		if (failure)
			*failure = ExportFailure();
		ExportJob job(project, options, failure);
		Result<ExportReport> report = job.Run();
		if (report.IsError())
			MP_ERROR("Export of '{}' failed: {}", project.GetSettings().Name, report.GetError());
		return report;
	}

	Result<std::filesystem::path> GameExporter::FindRuntimeDirectory(ExportConfiguration configuration)
	{
		Result<std::filesystem::path> executableDirectory = FileSystem::GetExecutableDirectory();
		if (executableDirectory.IsError())
			return Error("cannot find the engine build: {}", executableDirectory.GetError());

		// Builds live in build/<preset>/bin/<Configuration>/: this executable's folder is one of them.
		const std::string_view name = ExportConfigurationToString(configuration);
		const std::filesystem::path candidate = executableDirectory->parent_path() / name;
		for (const std::filesystem::path& directory : { candidate, *executableDirectory })
		{
			if (directory.filename() == name && FileSystem::Exists(directory / GetRuntimeFileName()))
				return directory;
		}
		return Error("the {0} runtime is not built (looked in '{1}'): build it with 'python Scripts/build.py --config {0} --target Melaphyre-Runtime'", name, candidate);
	}

	std::string GameExporter::GetRuntimeFileName()
	{
#if defined(MP_PLATFORM_WINDOWS)
		return "Melaphyre-Runtime.exe";
#else
		return "Melaphyre-Runtime";
#endif
	}

	std::string GameExporter::GetExecutableName(std::string_view gameName)
	{
		std::string name(gameName);
		std::replace_if(name.begin(), name.end(), IsInvalidFileNameCharacter, '_');
		// Windows drops trailing dots and spaces; leading ones hide files or confuse shells.
		const size_t first = name.find_first_not_of(" .");
		name = first == std::string::npos ? std::string() : name.substr(first, name.find_last_not_of(" .") - first + 1);
		if (name.empty())
			name = "Game";
		// "CON" and "con.game" alike: the part before the first dot counts.
		const size_t stemLength = std::min(name.find('.'), name.size());
		for (std::string_view reserved : WindowsDeviceNames)
		{
			if (StringUtils::EqualsIgnoreCase(std::string_view(name).substr(0, stemLength), reserved))
				name.insert(stemLength, "_");
		}
		for (std::string_view reserved : ReservedNames)
		{
			if (StringUtils::EqualsIgnoreCase(name, reserved))
				name += '_';
		}
#if defined(MP_PLATFORM_WINDOWS)
		name += ".exe";
#endif
		return name;
	}

	Result<GameRunResult> GameExporter::RunGame(const std::filesystem::path& executable, const std::vector<std::string>& arguments, std::chrono::seconds timeout)
	{
		if (!FileSystem::Exists(executable))
			return Error("'{}' does not exist", executable);
		Result<ProcessResult> process = Process::Run(executable, arguments, executable.parent_path(), timeout);
		if (process.IsError())
			return Error(process.GetError());

		GameRunResult result;
		result.ExitCode = process->ExitCode;
		result.TimedOut = process->TimedOut;
		AppendLines(process->StdOut, result.Log);
		AppendLines(process->StdErr, result.Log);
		if (result.Log.size() > MaxLogLines)
			result.Log.erase(result.Log.begin(), result.Log.end() - static_cast<std::ptrdiff_t>(MaxLogLines));
		return result;
	}

}
