#pragma once

#include "Melaphyre/Core/Result.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// A plugin project of a game: Plugins/<Folder>/<Name>.csproj. The plugin is named after its project
	// file, which is also the name of the assembly it builds.
	struct PluginProject
	{
		std::string Name;
		std::filesystem::path ProjectFile;
		std::filesystem::path Directory;
	};

	struct PluginBuildSettings
	{
		std::filesystem::path OutputDirectory;       // the assembly and its .deps.json, .pdb
		std::filesystem::path IntermediateDirectory; // obj/ files (keeps the plugin's folder clean)
		std::filesystem::path DotNetDirectory;       // where Melaphyre.ScriptCore.dll lives
		std::string Configuration = "Release";
		std::chrono::milliseconds Timeout = std::chrono::minutes(5);
	};

	struct PluginBuildResult
	{
		bool Succeeded = false;
		std::filesystem::path Assembly; // OutputDirectory/<Name>.dll
		std::string Log;                // what dotnet build printed
		std::string Errors;             // its error lines (compiler and MSBuild), one per line
	};

	// Finds, fingerprints, builds and creates C# plugin projects (Docs/Design/CSharpPlugins.md §6). The
	// functions do not need the .NET runtime, only the dotnet CLI for Build().
	class PluginBuilder
	{
	public:
		// Names of new plugins: a C# identifier (a letter or '_', then letters, digits and '_'), at most
		// 64 characters.
		static Result<void> ValidatePluginName(std::string_view name);

		// The *.csproj files directly inside each folder of `pluginsDirectory`, sorted by folder and file
		// name; a missing directory has none. Errors (an unreadable directory) are errors, never a
		// shorter list, so callers do not mistake them for removed plugins.
		static Result<std::vector<PluginProject>> Discover(const std::filesystem::path& pluginsDirectory);

		// Changes when a file below `directory` is added, removed, resized or modified (bin/, obj/ and
		// hidden folders are ignored). 0 when the directory cannot be read completely: callers treat it
		// as "unknown" rather than as a change.
		static uint64_t ComputeSourceFingerprint(const std::filesystem::path& directory);

		// The dotnet CLI: DOTNET_ROOT's dotnet when that variable is set, else dotnet on PATH.
		static Result<std::filesystem::path> FindDotNetExecutable();

		// Runs `dotnet build`. A build with errors is a result with Succeeded false and the errors; an
		// error means dotnet could not run at all (not installed, timed out).
		static Result<PluginBuildResult> Build(const PluginProject& project, const PluginBuildSettings& settings);

		// Creates Plugins/<name>/ from a template folder: files are copied with "MyPlugin" replaced by
		// `name` in their names and text. Fails when the folder exists.
		static Result<PluginProject> CreateFromTemplate(const std::filesystem::path& templateDirectory, const std::filesystem::path& pluginsDirectory, std::string_view name);

		// The token CreateFromTemplate() replaces.
		static constexpr std::string_view TemplateToken = "MyPlugin";
	};

}
