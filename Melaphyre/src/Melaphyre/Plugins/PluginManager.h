#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class PluginRegistry;
	class Scene;

	struct PluginManagerSpecification
	{
		// Load the active project's plugins (LoadProjectPlugins) and follow their changes (Update). Off:
		// plugins load only through LoadAssembly.
		bool ProjectPlugins = true;
		// Edit mode: build every Plugins/<Name>/<Name>.csproj of the project with `dotnet build` and
		// rebuild plugins whose sources change. Off (exported games): load the prebuilt
		// Library/Plugins/<Name>/<Name>.dll files.
		bool BuildFromSource = true;
		// Melaphyre.ScriptCore.dll and its runtime configuration; empty: <executable directory>/DotNet.
		std::filesystem::path DotNetDirectory;
		std::string BuildConfiguration = "Release";
		std::chrono::milliseconds BuildTimeout = std::chrono::minutes(5);
		// How often Update() looks for changed plugin sources.
		std::chrono::milliseconds ChangeCheckInterval = std::chrono::seconds(1);
	};

	enum class PluginStatus : uint8_t
	{
		NotLoaded = 0,
		Loaded,
		BuildFailed, // the last build failed; an older build may still be loaded (IsLoaded())
		LoadFailed,
		Unavailable // the .NET runtime is not available
	};

	std::string_view PluginStatusToString(PluginStatus status);

	// A plugin of the active project.
	struct PluginInfo
	{
		std::string Name;
		std::filesystem::path ProjectFile;  // Plugins/<Name>/<Name>.csproj (empty for prebuilt plugins)
		std::filesystem::path AssemblyPath; // Library/Plugins/<Name>/<Name>.dll
		PluginStatus Status = PluginStatus::NotLoaded;
		std::string Error;    // the last build or load failure
		std::string BuildLog; // the output of the last `dotnet build`
		int32_t ID = 0;       // the plugin's ID while it is loaded
		uint64_t SourceFingerprint = 0;

		bool IsLoaded() const { return ID != 0; }
	};

	// Discovers, builds, loads and reloads C# plugins (Docs/Design/CSharpPlugins.md §6) and owns the
	// PluginRegistry of their editor commands and script functions. Initialize() is cheap: the .NET
	// runtime starts only when a plugin is loaded. Main thread only.
	class PluginManager
	{
	public:
		// Registers the "Plugins" scene system and the Plugins Lua module.
		static void Initialize(const PluginManagerSpecification& specification = {});
		// Unloads every plugin (the runtime itself stays until the process exits).
		static void Shutdown();
		static bool IsInitialized();
		static const PluginManagerSpecification& GetSpecification();
		// Replaces the specification (for example after the editor opened another project); it applies
		// from the next LoadProjectPlugins(). The runtime keeps the ScriptCore it started with.
		static void SetSpecification(const PluginManagerSpecification& specification);

		// Starts the .NET host with ScriptCore from the DotNet directory (once per process).
		static Result<void> StartHost();
		static bool IsHostRunning();
		static std::filesystem::path GetDotNetDirectory();

		// The active project's plugins: unloads every plugin, then (with ProjectPlugins) discovers, builds
		// (BuildFromSource) and loads them. Failures are logged per plugin and kept in GetPlugins(); a
		// missing runtime is reported once.
		static void LoadProjectPlugins();
		// Rebuilds and reloads project plugins whose sources changed, loads new ones and unloads removed
		// ones (BuildFromSource only, never while a scene plays). A failed build keeps the loaded
		// version. True when anything was rebuilt, loaded or unloaded.
		static bool ReloadChangedPlugins();
		// Per frame (EngineLayer): ReloadChangedPlugins() at most every ChangeCheckInterval.
		static void Update();
		static void UnloadAllPlugins();
		static const std::vector<PluginInfo>& GetPlugins();

		// Loads an assembly as a plugin outside the project list (tests, tools); returns its ID.
		static Result<int32_t> LoadAssembly(const std::filesystem::path& assembly, std::string_view name);
		// Unloads a plugin; the value is true when its load context was collected (false: something
		// still references it, a warning names the plugin).
		static Result<bool> UnloadAssembly(int32_t id);
		static bool HasLoadedPlugins();
		// The name of a loaded (or loading) plugin; empty for unknown IDs.
		static std::string GetPluginName(int32_t id);

		static PluginRegistry& GetRegistry();

		// --- The scene plugins act on -------------------------------------------------------------
		// The editor's edit scene (not kept alive by the manager).
		static void SetEditScene(const Ref<Scene>& scene);
		// The scene of the running callback (ContextSceneScope), else the most recently started
		// playing scene, else the edit scene; null when there is none.
		static Scene* GetContextScene();
		// Called by the plugin scene system.
		static void OnSceneStarted(Scene& scene);
		static void OnSceneStopped(Scene& scene);
		static bool IsAnySceneRunning();

		// Makes `scene` the context scene for a scope (nested scopes restore the previous one).
		class ContextSceneScope
		{
		public:
			explicit ContextSceneScope(Scene* scene);
			~ContextSceneScope();

			ContextSceneScope(const ContextSceneScope&) = delete;
			ContextSceneScope& operator=(const ContextSceneScope&) = delete;
		};

		// --- Interop (called by the NativeApi functions) -----------------------------------------
		static bool IsMainThread();
		// Registers a managed handler of a loaded plugin in the registry.
		static Result<void> RegisterManagedEditorCommand(int32_t pluginId, std::string_view action, std::string_view description, std::string_view parameterSchemaJson, int32_t handlerId);
		static Result<void> RegisterManagedScriptFunction(int32_t pluginId, std::string_view name, std::string_view description, int32_t handlerId);
	};

}
