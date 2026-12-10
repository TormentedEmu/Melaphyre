#include "Export/GameExporter.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/RuntimeAssetManager.h"
#include "Melaphyre/Core/BuildInfo.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/PackageArchive.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Core/Version.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Engine/VerificationReport.h"
#include "Melaphyre/Plugins/DotNetHost.h"
#include "Melaphyre/Plugins/PluginBuilder.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Renderer/SurfaceShaderImporter.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <system_error>
#include <unordered_set>

namespace Melaphyre {

	namespace {

		constexpr std::string_view ResourcesFolderName = "Resources";
		constexpr std::string_view EditorResourcesFolderName = "Editor";
		constexpr std::string_view ScriptingResourcesFolderName = "Scripting";
		constexpr std::string_view DotNetFolderName = "DotNet";
		constexpr std::string_view PluginBuildConfiguration = "Release";
		// Marker version 2 adds the runtime's build identity.
		constexpr int MarkerFileVersion = 2;
		// `--version` prints and exits; a runtime that hangs is not one we can ship.
		constexpr std::chrono::seconds VersionQueryTimeout{ 60 };
		constexpr std::string_view LogFileOption = "--log-file";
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

		// Formats that are compressed already gain nothing from zstd.
		bool IsWorthCompressing(std::string_view path)
		{
			static constexpr std::array<std::string_view, 8> Compressed = { ".png", ".jpg", ".jpeg", ".ogg", ".mp3", ".flac", ".glb", ".zip" };
			const std::string extension = AssetPath::GetExtension(path); // lower case
			return std::find(Compressed.begin(), Compressed.end(), extension) == Compressed.end();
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

		void KeepLastLines(std::vector<std::string>& lines)
		{
			if (lines.size() > GameExporter::MaxLogLines)
				lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(GameExporter::MaxLogLines));
		}

		// The log file a run's arguments name (--log-file PATH or --log-file=PATH), relative paths from
		// the game's folder (its working directory).
		std::optional<std::filesystem::path> FindLogFileArgument(const std::vector<std::string>& arguments, const std::filesystem::path& workingDirectory)
		{
			for (size_t i = 0; i < arguments.size(); i++)
			{
				std::string value;
				if (arguments[i] == LogFileOption && i + 1 < arguments.size())
					value = arguments[i + 1];
				else if (arguments[i].starts_with(std::string(LogFileOption) + "="))
					value = arguments[i].substr(LogFileOption.size() + 1);
				else
					continue;
				const std::filesystem::path path = FileSystem::FromUTF8(value);
				return path.has_root_path() ? path : workingDirectory / path;
			}
			return std::nullopt;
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
					{ "shaders", &ExportJob::CompileShaders },
					{ "assets", &ExportJob::WriteArchive },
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
			Error Fail(ExportErrorKind kind, std::string message, const std::filesystem::path& path = {}, std::string log = {}, std::string hint = {})
			{
				if (m_Failure)
				{
					m_Failure->Kind = kind;
					m_Failure->Step = std::string(m_Step);
					m_Failure->Path = path;
					m_Failure->Log = std::move(log);
					m_Failure->Hint = std::move(hint);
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
				if (Result<void> identity = CheckRuntimeIdentity(); identity.IsError())
					return identity;

				if (Result<std::vector<PluginProject>> plugins = PluginBuilder::Discover(m_Project.GetPluginsDirectory()); plugins.IsOk())
					m_Plugins = std::move(*plugins);
				else
					return Fail(ExportErrorKind::IoError, plugins.GetError(), m_Project.GetPluginsDirectory());
				if (!m_Plugins.empty() && !FileSystem::Exists(m_Runtime / DotNetFolderName / DotNetFiles[0]))
					return Fail(ExportErrorKind::BuildFailed, fmt::format("the project has C# plugins, but the engine build '{}' has no C# plugin support ({}/{} is missing)", m_Runtime, DotNetFolderName, DotNetFiles[0]), m_Runtime);
				return {};
			}

			// The runtime must be built from the editor's sources: a stale or foreign build would ship (and
			// verify) something else than what the editor runs.
			Result<void> CheckRuntimeIdentity()
			{
				const std::filesystem::path runtime = m_Runtime / GameExporter::GetRuntimeFileName();
				const std::string_view configuration = ExportConfigurationToString(m_Options.Configuration);
				const std::string rebuild = GameExporter::GetRebuildCommand(m_Options.Configuration);
				const std::string hint = fmt::format("Rebuild the runtime: {}", rebuild);
				Result<ReportedBuild> reported = GameExporter::QueryRuntimeBuild(runtime);
				if (reported.IsError())
				{
					return Fail(ExportErrorKind::BuildFailed,
						fmt::format("the {} runtime '{}' has no usable build identity ({}); it is older than this editor: rebuild it with '{}'", configuration, runtime, reported.GetError(), rebuild),
						runtime, {}, hint);
				}

				const BuildInfo& editor = GetBuildInfo();
				if (reported->Identity != editor.Identity)
				{
					return Fail(ExportErrorKind::BuildFailed,
						fmt::format("the {} runtime '{}' was built from other sources than this editor (runtime {}, editor {}): rebuild it with '{}' (if the editor is the older build, rebuild and restart the editor too)",
							configuration, runtime, reported->Identity, editor.Identity, rebuild),
						runtime, {}, hint);
				}
				if (!editor.HasRevision())
					MP_WARN("Export: this editor and the runtime were built without a source revision (git was unavailable): the runtime's identity {} matches only by version", editor.Identity);
				m_Report.Identity = reported->Identity;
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
				marker << YAML::Key << "FileVersion" << YAML::Value << MarkerFileVersion;
				marker << YAML::Key << "Game" << YAML::Value << m_Project.GetSettings().Name;
				marker << YAML::Key << "Engine" << YAML::Value << std::string(VersionString);
				marker << YAML::Key << "Identity" << YAML::Value << m_Report.Identity;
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
				// What only people writing games use stays behind: the editor's own resources, the Lua annotations
				// and notes about files. Licences go along.
				auto skip = [](const std::filesystem::path& relative, bool isDirectory) {
					return isDirectory ? relative == EditorResourcesFolderName || relative == ScriptingResourcesFolderName : relative.extension() == ".md";
				};
				return CopyTree(m_Runtime / ResourcesFolderName, m_Output / ResourcesFolderName, skip);
			}

			Result<void> CopyProject()
			{
				m_Game = m_Output / GameExporter::GameFolderName;
				return Copy(m_Project.GetProjectFile(), m_Game / m_Project.GetProjectFile().filename());
			}

			// The open asset database, or one opened on the project for the export.
			EditorAssetManager* GetAssets()
			{
				if (m_Options.Assets)
					return m_Options.Assets;
				if (!m_Assets)
				{
					EditorAssetManagerSpecification specification;
					specification.ProjectDirectory = m_Project.GetProjectDirectory();
					specification.AssetDirectory = m_Project.GetSettings().AssetDirectory;
					specification.WatchFiles = false;
					m_Assets = CreateScope<EditorAssetManager>(specification);
					m_Assets->SetImportDefaults(m_Project.GetSettings().Assets);
					const AssetScanResult scan = m_Assets->Scan();
					if (scan.Failed > 0)
						MP_WARN("Export: {} file(s) of '{}' could not be registered and are not in the game's asset registry (see the log)", scan.Failed, m_Project.GetSettings().Name);
				}
				return m_Assets.get();
			}

			// Counts what the archive grew by towards a file of Assets/.
			void AddExportedBytes(const std::string& path, AssetType type, uint64_t bytes)
			{
				auto [position, added] = m_ExportedAssets.try_emplace(path);
				ExportedAsset& asset = position->second;
				if (added)
				{
					asset.Path = path;
					asset.Type = type;
				}
				asset.Bytes += bytes;
			}

			// Game/Assets.mpak (Docs/Design/AssetPipeline.md §5.1): the registry, the cooked artifact of every
			// asset that has one, the compiled surface shaders, and every file under Assets/ except .meta files
			// and the sources of files whose assets are all cooked.
			Result<void> WriteArchive()
			{
				const std::filesystem::path assetDirectory = m_Project.GetAssetDirectory();
				if (!FileSystem::IsDirectory(assetDirectory))
					return Fail(ExportErrorKind::IoError, fmt::format("the project has no asset folder '{}'", assetDirectory), assetDirectory);
				EditorAssetManager& assets = *GetAssets();
				const std::filesystem::path file = m_Game / RuntimeAssetManager::ArchiveFileName;
				PackageArchiveWriter writer;
				if (Result<void> begun = writer.Begin(file); begun.IsError())
					return Fail(ExportErrorKind::IoError, begun.GetError(), file);

				const std::string registry = assets.GetRegistry().Serialize();
				if (Result<void> added = writer.Add(RuntimeAssetManager::RegistryFileName, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(registry.data()), registry.size()), true); added.IsError())
					return Fail(ExportErrorKind::IoError, added.GetError(), file);

				// Cooked artifacts; a file is left out only when every one of its assets was cooked.
				std::unordered_set<std::string> cookedFiles;
				for (const AssetRecord* record : assets.GetRegistry().GetRecords())
				{
					const AssetImporter* importer = AssetImporterRegistry::FindForFile(record->Path, record->Type);
					if (!importer || !importer->UsesImportCache())
						continue;
					std::vector<AssetHandle> handles = { record->Handle };
					for (const SubAssetEntry& entry : record->SubAssets)
						handles.push_back(entry.Handle);
					bool complete = true;
					for (AssetHandle handle : handles)
					{
						if (Result<void> cancelled = CheckCancelled(); cancelled.IsError())
							return cancelled;
						Result<std::vector<uint8_t>> artifact = assets.CookAsset(handle);
						if (artifact.IsError())
						{
							complete = false;
							MP_INFO("Export: {} (its source is shipped instead)", artifact.GetError());
							continue;
						}
						const std::string entry = fmt::format("{}/{:016x}.mpa", RuntimeAssetManager::CookedFolderName, static_cast<uint64_t>(handle));
						const uint64_t before = writer.GetStoredBytes();
						if (Result<void> added = writer.Add(entry, *artifact, true); added.IsError())
							return Fail(ExportErrorKind::IoError, added.GetError(), file);
						AddExportedBytes(record->Path, record->Type, writer.GetStoredBytes() - before);
						m_Report.CookedAssets++;
					}
					if (complete)
						cookedFiles.insert(record->Path);
				}

				// Compiled surface shaders, where the game's importer looks for them: <game>/Library/ShaderCache.
				for (const auto& [handle, path] : m_Shaders)
				{
					const std::filesystem::path cached = SurfaceShaderImporter::GetCachePath(m_Project.GetProjectDirectory(), handle);
					Result<ScopedBuffer> bytes = FileSystem::ReadBinary(cached);
					if (bytes.IsError())
						return Fail(ExportErrorKind::IoError, bytes.GetError(), cached);
					const std::string entry = AssetPath::ToGenericUTF8(SurfaceShaderImporter::GetCachePath(m_Game, handle).lexically_relative(m_Game));
					const uint64_t before = writer.GetStoredBytes();
					if (Result<void> added = writer.Add(entry, bytes->GetSpan(), true); added.IsError())
						return Fail(ExportErrorKind::IoError, added.GetError(), cached);
					AddExportedBytes(path, AssetType::SurfaceShader, writer.GetStoredBytes() - before);
				}

				// The files of Assets/ (a game may read any of them by path), without .meta files.
				const std::string prefix = AssetPath::ToGenericUTF8(m_Project.GetSettings().AssetDirectory) + "/";
				std::error_code error;
				std::filesystem::recursive_directory_iterator it(assetDirectory, error);
				for (; !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
				{
					std::error_code typeError;
					if (!it->is_regular_file(typeError) || IsMetaFile(it->path()))
						continue;
					const std::string path = prefix + AssetPath::ToGenericUTF8(it->path().lexically_relative(assetDirectory));
					if (cookedFiles.contains(path))
						continue;
					if (Result<void> cancelled = CheckCancelled(); cancelled.IsError())
						return cancelled;
					Result<ScopedBuffer> bytes = FileSystem::ReadBinary(it->path());
					if (bytes.IsError())
						return Fail(ExportErrorKind::IoError, bytes.GetError(), it->path());
					const uint64_t before = writer.GetStoredBytes();
					if (Result<void> added = writer.Add(path, bytes->GetSpan(), IsWorthCompressing(path)); added.IsError())
						return Fail(ExportErrorKind::IoError, added.GetError(), it->path());
					const AssetRecord* record = assets.GetRegistry().FindByExactPath(path);
					AddExportedBytes(path, record ? record->Type : AssetType::None, writer.GetStoredBytes() - before);
					m_Report.ArchivedFiles++;
				}
				if (error)
					return Fail(ExportErrorKind::IoError, fmt::format("cannot list '{}': {}", assetDirectory, error.message()), assetDirectory);
				if (Result<void> finished = writer.Finish(); finished.IsError())
					return Fail(ExportErrorKind::IoError, finished.GetError(), file);
				m_Report.ArchiveBytes = writer.GetStoredBytes();
				for (auto& [path, asset] : m_ExportedAssets)
					m_Report.Assets.push_back(std::move(asset));
				// The map's order (paths) decides between equal sizes.
				std::stable_sort(m_Report.Assets.begin(), m_Report.Assets.end(), [](const ExportedAsset& a, const ExportedAsset& b) { return a.Bytes > b.Bytes; });
				MP_INFO("Export: {} ({} files, {} cooked assets, {} bytes from {})", FileSystem::ToUTF8(file), m_Report.ArchivedFiles, m_Report.CookedAssets, writer.GetStoredBytes(), writer.GetOriginalBytes());
				return {};
			}

			void CollectShaders(const AssetRegistry& registry)
			{
				m_Shaders.clear();
				for (const AssetRecord* record : registry.GetRecords())
				{
					if (record->Type == AssetType::SurfaceShader)
						m_Shaders.emplace_back(record->Handle, record->Path);
				}
			}

			// Surface shaders (Docs/Design/Materials.md §8): compiled now when their cache is stale, and their
			// compiled programs packed into the archive (WriteArchive), so the game never needs a compiler. A
			// shader with errors fails the export with its first errors.
			Result<void> CompileShaders()
			{
				CollectShaders(GetAssets()->GetRegistry());
				const SurfaceShaderImporter importer;
				for (const auto& [handle, path] : m_Shaders)
				{
					if (Result<void> cancelled = CheckCancelled(); cancelled.IsError())
						return cancelled;
					ImportContext context;
					context.SourcePath = m_Project.GetProjectDirectory() / FileSystem::FromUTF8(path);
					context.AssetPath = path;
					context.ProjectDirectory = m_Project.GetProjectDirectory();
					context.Handle = handle;
					Result<Ref<Asset>> imported = importer.RunImport(context);
					if (imported.IsError())
						return Fail(ExportErrorKind::BuildFailed, fmt::format("the surface shader '{}' could not be read: {}", path, imported.GetError()), context.SourcePath);
					const Ref<SurfaceShader> shader = std::static_pointer_cast<SurfaceShader>(*imported);
					if (!shader->IsCompiled())
					{
						std::vector<std::string> errors = shader->FormatErrors();
						if (errors.size() > 3)
							errors.resize(3);
						return Fail(ExportErrorKind::BuildFailed, fmt::format("the surface shader '{}' does not compile: {}", path, fmt::join(errors, "; ")), context.SourcePath);
					}
				}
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
					// Players have no use for debug symbols; the other configurations keep them, so that a crash's
					// stack trace names its lines.
					if (m_Options.Configuration == ExportConfiguration::Dist)
					{
						if (Result<void> removed = RemoveDebugSymbols(settings.OutputDirectory); removed.IsError())
							return removed;
					}
					m_Report.Plugins.push_back(plugin.Name);
				}

				for (std::string_view file : DotNetFiles)
				{
					if (Result<void> copied = Copy(m_Runtime / DotNetFolderName / file, m_Output / DotNetFolderName / file); copied.IsError())
						return copied;
				}
				return m_Options.BundleDotNet ? BundleDotNet() : Result<void>();
			}

			// The .NET runtime the plugins run with on this machine, laid out like its installation, where the
			// game looks first (DotNetHost).
			Result<void> BundleDotNet()
			{
				Result<std::filesystem::path> hostFxr = DotNetHost::FindHostFxr(m_Runtime / DotNetFolderName / DotNetFiles[0]);
				if (hostFxr.IsError())
					return Fail(ExportErrorKind::BuildFailed, fmt::format("the .NET runtime cannot be bundled: {}", hostFxr.GetError()));
				// <root>/host/fxr/<version>/hostfxr.dll; the framework of the same version is the one it picks.
				const std::filesystem::path versionFolder = hostFxr->parent_path();
				const std::filesystem::path root = versionFolder.parent_path().parent_path().parent_path();
				const std::filesystem::path fxr = std::filesystem::path("host") / "fxr" / versionFolder.filename();
				const std::filesystem::path framework = std::filesystem::path("shared") / "Microsoft.NETCore.App" / versionFolder.filename();
				if (!FileSystem::IsDirectory(root / framework))
					return Fail(ExportErrorKind::BuildFailed, fmt::format("the .NET runtime cannot be bundled: '{}' has no {} (an incomplete installation?)", root, FileSystem::ToUTF8(framework)), root);
				const std::filesystem::path target = m_Output / DotNetFolderName / DotNetHost::BundledRuntimeFolder;
				for (const std::filesystem::path& folder : { fxr, framework })
				{
					if (Result<void> copied = CopyTree(root / folder, target / folder, nullptr); copied.IsError())
						return copied;
				}
				// Its licence (MIT) travels with it, where the installation has the files.
				for (const char* file : { "LICENSE.txt", "ThirdPartyNotices.txt" })
				{
					if (!FileSystem::Exists(root / file))
						continue;
					if (Result<void> copied = Copy(root / file, target / file); copied.IsError())
						return copied;
				}
				m_Report.DotNetVersion = FileSystem::ToUTF8(versionFolder.filename());
				MP_INFO("Export: the .NET runtime {} goes along", m_Report.DotNetVersion);
				return {};
			}

			Result<void> RemoveDebugSymbols(const std::filesystem::path& directory)
			{
				std::error_code error;
				std::vector<std::filesystem::path> symbols;
				for (std::filesystem::recursive_directory_iterator it(directory, error); !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
				{
					if (it->path().extension() == ".pdb")
						symbols.push_back(it->path());
				}
				for (const std::filesystem::path& file : symbols)
				{
					if (!error)
						std::filesystem::remove(file, error);
				}
				if (error)
					return Fail(ExportErrorKind::IoError, fmt::format("cannot remove the debug symbols from '{}': {}", directory, error.message()), directory);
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

			// A headless run that has to prove the game ran: an exit code of 0 is not enough (a runtime that
			// predates the game player once "passed" without loading anything), so the game's own report
			// must show it.
			Result<ExportVerification> Verify()
			{
				ExportVerification verification;
				verification.Frames = m_Options.VerifyFrames;
				ScratchDirectory scratch;
				Result<std::filesystem::path> directory = scratch.Get();
				if (directory.IsError())
					return Fail(ExportErrorKind::IoError, fmt::format("cannot verify the game: {}", directory.GetError()));
				const std::filesystem::path reportFile = *directory / "VerificationReport.json";

				GameRunOptions options;
				options.Timeout = m_Options.VerifyTimeout;
				// As fast as the game runs: the project's headless frame rate would only make the check slower.
				const std::vector<std::string> arguments = { "--headless", "--frames", std::to_string(m_Options.VerifyFrames), "--frame-rate", "0", "--verify-report", FileSystem::ToUTF8(reportFile) };
				Result<GameRunResult> run = GameExporter::RunGame(m_Report.Executable, arguments, options);
				if (run.IsError())
					return Fail(ExportErrorKind::IoError, fmt::format("the exported game could not be started: {}", run.GetError()), m_Report.Executable);
				verification.Run = std::move(*run);

				std::vector<std::string>& problems = verification.Problems;
				if (verification.Run.TimedOut)
					problems.push_back(fmt::format("the game did not finish within {} s", m_Options.VerifyTimeout.count()));
				else if (verification.Run.ExitCode != 0)
					problems.push_back(fmt::format("the game exited with code {}", verification.Run.ExitCode));

				if (!FileSystem::Exists(reportFile))
				{
					problems.push_back(fmt::format("the game wrote no verification report: it did not start, crashed, or its runtime predates --verify-report (rebuild it with '{}')", GameExporter::GetRebuildCommand(m_Options.Configuration)));
				}
				else
				{
					Result<std::string> text = FileSystem::ReadText(reportFile);
					Result<VerificationReport> report = text.IsOk() ? ParseVerificationReport(*text) : Result<VerificationReport>(Error(text.GetError()));
					if (report.IsError())
					{
						problems.push_back(fmt::format("the verification report is incomplete: {}", report.GetError()));
					}
					else
					{
						CheckReport(*report, problems);
						verification.Report = std::move(*report);
					}
				}
				verification.Passed = problems.empty();
				return verification;
			}

			void CheckReport(const VerificationReport& report, std::vector<std::string>& problems) const
			{
				if (report.Build.Identity != m_Report.Identity)
					problems.push_back(fmt::format("the game ran another build (identity {}, exported {})", report.Build.Identity, m_Report.Identity));
				if (report.Game != m_Project.GetSettings().Name)
					problems.push_back(fmt::format("the game reported '{}', not '{}'", report.Game, m_Project.GetSettings().Name));
				if (!report.StartSceneLoaded)
					problems.push_back(report.StartScene.empty() ? std::string("no start scene ran (the project names none)") : fmt::format("the start scene '{}' did not load", report.StartScene));
				if (report.Frames < m_Options.VerifyFrames)
				{
					const std::string quit = report.QuitRequested ? fmt::format(": it called Application.Quit({})", report.QuitExitCode) : std::string();
					problems.push_back(fmt::format("the game ran {} of {} frames{}", report.Frames, m_Options.VerifyFrames, quit));
				}
				if (report.ScriptFaults > 0)
					problems.push_back(fmt::format("{} script fault(s) (see the log)", report.ScriptFaults));
				if (report.EngineErrors > 0)
					problems.push_back(fmt::format("{} engine error(s) (see the log)", report.EngineErrors));
				if (report.RuntimeFailures > 0)
					problems.push_back(fmt::format("{} runtime failure(s) (see the log)", report.RuntimeFailures));
				if (report.ValidationMessages > 0)
					problems.push_back(fmt::format("{} graphics validation message(s)", report.ValidationMessages));
			}
		private:
			const Project& m_Project;
			const ExportOptions& m_Options;
			ExportFailure* m_Failure = nullptr;
			std::string_view m_Step = "validate";
			Scope<EditorAssetManager> m_Assets; // when ExportOptions::Assets is not given
			std::filesystem::path m_Output;
			std::filesystem::path m_Runtime;
			std::filesystem::path m_Game;
			std::vector<PluginProject> m_Plugins;
			std::vector<std::pair<AssetHandle, std::string>> m_Shaders; // surface shaders: handle, project path
			std::map<std::string, ExportedAsset> m_ExportedAssets;       // by path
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
		return Error("the {} runtime is not built (looked in '{}'): build it with '{}'", name, candidate, GetRebuildCommand(configuration));
	}

	std::string GameExporter::GetRebuildCommand(ExportConfiguration configuration)
	{
		return fmt::format("python Scripts/build.py --config {} --target Melaphyre-Runtime", ExportConfigurationToString(configuration));
	}

	Result<ReportedBuild> GameExporter::QueryRuntimeBuild(const std::filesystem::path& runtime)
	{
		if (!FileSystem::Exists(runtime))
			return Error("'{}' does not exist", runtime);
		Result<ProcessResult> process = Process::Run(runtime, { "--version" }, runtime.parent_path(), std::chrono::duration_cast<std::chrono::milliseconds>(VersionQueryTimeout));
		if (process.IsError())
			return Error("it could not be started: {}", process.GetError());
		if (process->TimedOut)
			return Error("'--version' did not finish within {} s", VersionQueryTimeout.count());
		if (process->ExitCode != 0)
		{
			std::vector<std::string> lines;
			AppendLines(process->StdErr, lines);
			return Error("'--version' failed with exit code {}{}{}", process->ExitCode, lines.empty() ? "" : ": ", lines.empty() ? std::string() : lines.front());
		}
		return ParseVersionOutput(process->StdOut);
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

	Result<GameRunResult> GameExporter::RunGame(const std::filesystem::path& executable, const std::vector<std::string>& arguments, const GameRunOptions& options)
	{
		if (!FileSystem::Exists(executable))
			return Error("'{}' does not exist", executable);

		// The game's log is the only output a Dist game has: capture it in a file of our own, unless the
		// caller named one.
		std::vector<std::string> runArguments = arguments;
		ScratchDirectory scratch;
		std::optional<std::filesystem::path> logFile;
		if (options.CaptureLog)
		{
			logFile = FindLogFileArgument(arguments, executable.parent_path());
			if (!logFile)
			{
				Result<std::filesystem::path> directory = scratch.Get();
				if (directory.IsError())
					return Error("cannot capture the game's log: {}", directory.GetError());
				logFile = *directory / "Game.log";
				runArguments.insert(runArguments.end(), { std::string(LogFileOption), FileSystem::ToUTF8(*logFile) });
			}
		}

		Result<ProcessResult> process = Process::Run(executable, runArguments, executable.parent_path(), options.Timeout);
		if (process.IsError())
			return Error(process.GetError());

		GameRunResult result;
		result.ExitCode = process->ExitCode;
		result.TimedOut = process->TimedOut;
		AppendLines(process->StdOut, result.Output);
		AppendLines(process->StdErr, result.Output);
		KeepLastLines(result.Output);
		if (logFile)
		{
			// A game that never started writes no log: an empty one, not an error.
			std::vector<std::string> log;
			if (Result<std::string> text = FileSystem::ReadText(*logFile); text.IsOk())
				AppendLines(*text, log);
			KeepLastLines(log);
			result.Log = std::move(log);
		}
		return result;
	}

	std::optional<std::filesystem::path> GameExporter::GetLogFile(const std::filesystem::path& executable, const std::vector<std::string>& arguments)
	{
		if (std::optional<std::filesystem::path> given = FindLogFileArgument(arguments, executable.parent_path()))
			return given;
		return Log::GetDefaultFilePath(FileSystem::ToUTF8(executable.stem()));
	}

	Result<ExportMarker> GameExporter::ReadMarker(const std::filesystem::path& directory)
	{
		const std::filesystem::path file = directory / MarkerFileName;
		Result<std::string> text = FileSystem::ReadText(file);
		if (text.IsError())
			return Error(text.GetError());
		try
		{
			const YAML::Node root = YAML::Load(*text);
			if (!root.IsMap())
				return Error("'{}' is not an export marker", file);
			ExportMarker marker;
			auto read = [&root](const char* key) {
				const YAML::Node node = root[key];
				return node && node.IsScalar() ? node.as<std::string>() : std::string();
			};
			marker.Game = read("Game");
			marker.Engine = read("Engine");
			marker.Identity = read("Identity");
			marker.Configuration = read("Configuration");
			return marker;
		}
		catch (const YAML::Exception& error)
		{
			return Error("'{}' could not be read: {}", file, error.what());
		}
	}

}
