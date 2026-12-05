#include "mppch.h"
#include "PluginManager.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Plugins/DotNetHost.h"
#include "Melaphyre/Plugins/NativeApi.h"
#include "Melaphyre/Plugins/PluginBuilder.h"
#include "Melaphyre/Plugins/PluginLuaBindings.h"
#include "Melaphyre/Plugins/PluginRegistry.h"
#include "Melaphyre/Plugins/PluginSystem.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/SceneSystem.h"
#include "Melaphyre/Scripting/ScriptEngine.h"

#include <thread>

namespace Melaphyre {

	namespace {

		constexpr std::string_view LuaModuleName = "Plugins";

		struct PluginManagerData
		{
			bool Initialized = false;
			PluginManagerSpecification Specification;
			std::thread::id MainThread = std::this_thread::get_id();
			PluginRegistry Registry;
			std::vector<PluginInfo> Plugins;                       // the active project's plugins
			std::unordered_map<int32_t, std::string> LoadedNames; // every loaded plugin by ID
			int32_t NextPluginID = 1;
			bool HostFailureReported = false;
			std::weak_ptr<Scene> EditScene;
			std::vector<Scene*> RunningScenes;
			std::vector<Scene*> ContextOverrides;
			double NextChangeCheck = 0.0;
		};

		PluginManagerData& GetData()
		{
			static PluginManagerData s_Data;
			return s_Data;
		}

		Scope<ISceneSystem> CreatePluginSystem(Scene& scene)
		{
			return CreateScope<PluginSystem>(scene);
		}

		// The managed handler behind a registry entry: arguments go to ManagedApi::InvokeHandler as JSON
		// text; the result (or the {"exception", "message"} failure) comes back as JSON text.
		PluginCallResult InvokeManagedHandler(int32_t handlerId, std::string_view argumentsJson)
		{
			if (!DotNetHost::IsRunning())
				return PluginCallResult::Failure("the .NET runtime is not running");
			std::string output;
			const int32_t status = DotNetHost::GetManagedApi().InvokeHandler(handlerId, Interop::ToInteropString(argumentsJson), &output, &Interop::AppendToString);
			nlohmann::json json = nlohmann::json::parse(output, nullptr, false);
			if (status == 1)
			{
				if (json.is_discarded())
					return PluginCallResult::Failure("the plugin returned a result that is not valid JSON");
				return PluginCallResult::Success(std::move(json));
			}
			if (json.is_object() && json.contains("message") && json["message"].is_string())
			{
				std::string exception = json.contains("exception") && json["exception"].is_string() ? json["exception"].get<std::string>() : std::string();
				return PluginCallResult::Failure(json["message"].get<std::string>(), std::move(exception));
			}
			return PluginCallResult::Failure(output.empty() ? std::string("the plugin handler failed") : output);
		}

		struct ManagedHandler
		{
			int32_t HandlerID = 0;

			PluginCallResult operator()(std::string_view argumentsJson) const { return InvokeManagedHandler(HandlerID, argumentsJson); }
		};

		std::filesystem::path PluginOutputDirectory(const Project& project, std::string_view name)
		{
			return project.GetLibraryDirectory() / "Plugins" / FileSystem::FromUTF8(name);
		}

		std::filesystem::path PluginIntermediateDirectory(const Project& project, std::string_view name)
		{
			return project.GetLibraryDirectory() / "PluginBuild" / FileSystem::FromUTF8(name);
		}

		PluginInfo* FindPlugin(std::string_view name)
		{
			for (PluginInfo& plugin : GetData().Plugins)
			{
				if (plugin.Name == name)
					return &plugin;
			}
			return nullptr;
		}

		bool ContainsPlugin(const std::vector<PluginInfo>& plugins, std::string_view name)
		{
			for (const PluginInfo& plugin : plugins)
			{
				if (plugin.Name == name)
					return true;
			}
			return false;
		}

		bool IsBefore(const PluginInfo& a, const PluginInfo& b)
		{
			return a.Name < b.Name;
		}

		// Unloads a project plugin (keeping its entry).
		void UnloadProjectPlugin(PluginInfo& plugin)
		{
			if (!plugin.IsLoaded())
				return;
			if (Result<bool> unloaded = PluginManager::UnloadAssembly(plugin.ID); unloaded.IsError())
				MP_CORE_ERROR("Plugin '{}' could not be unloaded: {}", plugin.Name, unloaded.GetError());
			plugin.ID = 0;
		}

		void LoadProjectPlugin(PluginInfo& plugin)
		{
			Result<int32_t> loaded = PluginManager::LoadAssembly(plugin.AssemblyPath, plugin.Name);
			if (loaded.IsError())
			{
				plugin.Status = PluginStatus::LoadFailed;
				plugin.Error = loaded.GetError();
				MP_CORE_ERROR("Plugin '{}' failed to load: {}", plugin.Name, plugin.Error);
				return;
			}
			plugin.ID = *loaded;
			plugin.Status = PluginStatus::Loaded;
			plugin.Error.clear();
			MP_CORE_INFO("Plugin '{}' loaded", plugin.Name);
		}

		// Builds a plugin project into Library/Plugins/<Name>/. False (with the error recorded) when the
		// build failed; a loaded older build stays loaded.
		bool BuildProjectPlugin(const Project& project, PluginInfo& plugin, const PluginProject& source)
		{
			const PluginManagerSpecification& specification = GetData().Specification;
			PluginBuildSettings settings;
			settings.OutputDirectory = PluginOutputDirectory(project, plugin.Name);
			settings.IntermediateDirectory = PluginIntermediateDirectory(project, plugin.Name);
			settings.DotNetDirectory = PluginManager::GetDotNetDirectory();
			settings.Configuration = specification.BuildConfiguration;
			settings.Timeout = specification.BuildTimeout;

			// Fingerprint first: an edit during the build triggers another one.
			plugin.SourceFingerprint = PluginBuilder::ComputeSourceFingerprint(source.Directory);
			Result<PluginBuildResult> build = PluginBuilder::Build(source, settings);
			if (build.IsError() || !build->Succeeded)
			{
				plugin.Status = PluginStatus::BuildFailed;
				plugin.Error = build.IsError() ? build.GetError() : build->Errors;
				plugin.BuildLog = build.IsError() ? std::string() : build->Log;
				MP_CORE_ERROR("Plugin '{}' failed to build{}:\n{}", plugin.Name, plugin.IsLoaded() ? " (the previous build stays loaded)" : "", plugin.Error);
				return false;
			}
			plugin.BuildLog = build->Log;
			plugin.AssemblyPath = build->Assembly;
			return true;
		}

		// The project's plugins as they are on disk: projects (BuildFromSource) or prebuilt assemblies.
		Result<std::vector<PluginInfo>> DiscoverProjectPlugins(const Project& project)
		{
			std::vector<PluginInfo> plugins;
			if (GetData().Specification.BuildFromSource)
			{
				Result<std::vector<PluginProject>> projects = PluginBuilder::Discover(project.GetPluginsDirectory());
				if (projects.IsError())
					return Error(projects.GetError());
				for (const PluginProject& source : *projects)
				{
					PluginInfo& plugin = plugins.emplace_back();
					plugin.Name = source.Name;
					plugin.ProjectFile = source.ProjectFile;
					plugin.AssemblyPath = PluginOutputDirectory(project, source.Name) / FileSystem::FromUTF8(source.Name + ".dll");
				}
				return plugins;
			}

			// Prebuilt: Library/Plugins/<Name>/<Name>.dll.
			const std::filesystem::path directory = project.GetLibraryDirectory() / "Plugins";
			std::error_code error;
			if (!std::filesystem::is_directory(directory, error))
				return plugins;
			std::vector<std::filesystem::path> folders;
			std::filesystem::directory_iterator folder(directory, error);
			for (const std::filesystem::directory_iterator end; !error && folder != end; folder.increment(error))
			{
				std::error_code entryError;
				if (folder->is_directory(entryError))
					folders.push_back(folder->path());
			}
			if (error)
				return Error("Cannot list '{}': {}", directory, error.message());
			std::sort(folders.begin(), folders.end());
			for (const std::filesystem::path& path : folders)
			{
				const std::string name = FileSystem::ToUTF8(path.filename());
				const std::filesystem::path assembly = path / FileSystem::FromUTF8(name + ".dll");
				if (!FileSystem::Exists(assembly))
					continue;
				PluginInfo& plugin = plugins.emplace_back();
				plugin.Name = name;
				plugin.AssemblyPath = assembly;
			}
			return plugins;
		}

		std::optional<PluginProject> ToProject(const PluginInfo& plugin)
		{
			if (plugin.ProjectFile.empty())
				return std::nullopt;
			return PluginProject{ plugin.Name, plugin.ProjectFile, plugin.ProjectFile.parent_path() };
		}

		// Starts the host for the project's plugins; reports a failure once and marks them unavailable.
		bool EnsureHostForPlugins(std::vector<PluginInfo>& plugins)
		{
			Result<void> started = PluginManager::StartHost();
			if (started.IsOk())
				return true;
			PluginManagerData& data = GetData();
			std::string names;
			for (PluginInfo& plugin : plugins)
			{
				plugin.Status = PluginStatus::Unavailable;
				plugin.Error = started.GetError();
				names += names.empty() ? plugin.Name : ", " + plugin.Name;
			}
			if (!data.HostFailureReported)
				MP_CORE_ERROR("C# plugins are unavailable: {}. Not loaded: {}", started.GetError(), names);
			data.HostFailureReported = true;
			return false;
		}

	}

	std::string_view PluginStatusToString(PluginStatus status)
	{
		switch (status)
		{
			case PluginStatus::NotLoaded: return "NotLoaded";
			case PluginStatus::Loaded: return "Loaded";
			case PluginStatus::BuildFailed: return "BuildFailed";
			case PluginStatus::LoadFailed: return "LoadFailed";
			case PluginStatus::Unavailable: return "Unavailable";
		}
		return "Unknown";
	}

	void PluginManager::Initialize(const PluginManagerSpecification& specification)
	{
		PluginManagerData& data = GetData();
		if (data.Initialized)
			return;

		data.Specification = specification;
		data.MainThread = std::this_thread::get_id();
		data.HostFailureReported = false;
		data.NextChangeCheck = 0.0;

		SceneSystemDescriptor descriptor;
		descriptor.Name = std::string(PluginSystem::SystemName);
		descriptor.Order = PluginSystem::SystemOrder;
		descriptor.RunsInSimulation = false;
		descriptor.Create = &CreatePluginSystem;
		SceneSystemRegistry::Register(std::move(descriptor));
		ScriptEngine::AddBindingModule({ std::string(LuaModuleName), &RegisterPluginLuaBindings });
		data.Initialized = true;
	}

	void PluginManager::Shutdown()
	{
		PluginManagerData& data = GetData();
		if (!data.Initialized)
			return;

		UnloadAllPlugins();
		data.Plugins.clear();
		data.Registry.Clear();
		ScriptEngine::RemoveBindingModule(LuaModuleName);
		SceneSystemRegistry::Unregister(PluginSystem::SystemName);
		data.EditScene.reset();
		data.Initialized = false;
	}

	bool PluginManager::IsInitialized()
	{
		return GetData().Initialized;
	}

	const PluginManagerSpecification& PluginManager::GetSpecification()
	{
		return GetData().Specification;
	}

	void PluginManager::SetSpecification(const PluginManagerSpecification& specification)
	{
		PluginManagerData& data = GetData();
		data.Specification = specification;
		data.HostFailureReported = false;
		data.NextChangeCheck = 0.0;
	}

	std::filesystem::path PluginManager::GetDotNetDirectory()
	{
		const PluginManagerSpecification& specification = GetData().Specification;
		if (!specification.DotNetDirectory.empty())
			return specification.DotNetDirectory;
		Result<std::filesystem::path> executable = FileSystem::GetExecutableDirectory();
		return executable ? *executable / "DotNet" : std::filesystem::path("DotNet");
	}

	Result<void> PluginManager::StartHost()
	{
		if (DotNetHost::IsRunning())
			return {};
		DotNetHostSpecification host;
		host.ScriptCoreAssembly = GetDotNetDirectory() / "Melaphyre.ScriptCore.dll";
		return DotNetHost::Start(host, Interop::GetNativeApi());
	}

	bool PluginManager::IsHostRunning()
	{
		return DotNetHost::IsRunning();
	}

	void PluginManager::LoadProjectPlugins()
	{
		MP_PROFILE_FUNCTION();

		PluginManagerData& data = GetData();
		UnloadAllPlugins();
		data.Plugins.clear();
		data.HostFailureReported = false;

		const Ref<Project>& project = Project::GetActive();
		if (!project || !data.Specification.ProjectPlugins)
			return;
		Result<std::vector<PluginInfo>> discovered = DiscoverProjectPlugins(*project);
		if (discovered.IsError())
		{
			MP_CORE_ERROR("The project's plugins could not be listed: {}", discovered.GetError());
			return;
		}
		data.Plugins = std::move(*discovered);
		if (data.Plugins.empty() || !EnsureHostForPlugins(data.Plugins))
			return;

		for (PluginInfo& plugin : data.Plugins)
		{
			if (std::optional<PluginProject> source = ToProject(plugin); source && !BuildProjectPlugin(*project, plugin, *source))
				continue;
			LoadProjectPlugin(plugin);
		}
	}

	bool PluginManager::ReloadChangedPlugins()
	{
		MP_PROFILE_FUNCTION();

		PluginManagerData& data = GetData();
		const Ref<Project>& project = Project::GetActive();
		if (!data.Initialized || !data.Specification.ProjectPlugins || !data.Specification.BuildFromSource || !project || IsAnySceneRunning())
			return false;

		Result<std::vector<PluginInfo>> discovered = DiscoverProjectPlugins(*project);
		if (discovered.IsError())
			return false; // a failed listing is not "every plugin was removed"

		bool changed = false;
		// Plugins whose project is gone.
		const auto isRemoved = [&discovered](const PluginInfo& plugin) { return !ContainsPlugin(*discovered, plugin.Name); };
		for (PluginInfo& plugin : data.Plugins)
		{
			if (!isRemoved(plugin))
				continue;
			MP_CORE_INFO("Plugin '{}' was removed from the project", plugin.Name);
			UnloadProjectPlugin(plugin);
			changed = true;
		}
		std::erase_if(data.Plugins, isRemoved);

		// New projects (a zero fingerprint marks them as never built).
		for (PluginInfo& found : *discovered)
		{
			if (PluginInfo* plugin = FindPlugin(found.Name))
				plugin->ProjectFile = found.ProjectFile;
			else
				data.Plugins.push_back(std::move(found));
		}
		std::sort(data.Plugins.begin(), data.Plugins.end(), &IsBefore);

		// What is new or changed. The pointers stay valid: data.Plugins does not change from here on.
		std::vector<PluginInfo*> pending;
		for (PluginInfo& plugin : data.Plugins)
		{
			const uint64_t fingerprint = PluginBuilder::ComputeSourceFingerprint(plugin.ProjectFile.parent_path());
			if (plugin.SourceFingerprint == 0 || (fingerprint != 0 && fingerprint != plugin.SourceFingerprint))
				pending.push_back(&plugin);
		}
		if (pending.empty() || !EnsureHostForPlugins(data.Plugins))
			return changed;

		for (PluginInfo* plugin : pending)
		{
			const std::optional<PluginProject> source = ToProject(*plugin);
			if (!source || !BuildProjectPlugin(*project, *plugin, *source))
			{
				changed = true;
				continue;
			}
			UnloadProjectPlugin(*plugin);
			LoadProjectPlugin(*plugin);
			changed = true;
		}
		return changed;
	}

	void PluginManager::Update()
	{
		PluginManagerData& data = GetData();
		// Without a runtime nothing could be loaded; LoadProjectPlugins() tries again.
		if (!data.Initialized || !data.Specification.ProjectPlugins || !data.Specification.BuildFromSource || !Project::GetActive() || data.HostFailureReported || IsAnySceneRunning())
			return;
		const double now = Platform::GetTime();
		if (now < data.NextChangeCheck)
			return;
		data.NextChangeCheck = now + std::chrono::duration<double>(data.Specification.ChangeCheckInterval).count();
		ReloadChangedPlugins();
	}

	void PluginManager::UnloadAllPlugins()
	{
		PluginManagerData& data = GetData();
		if (DotNetHost::IsRunning() && !data.LoadedNames.empty())
		{
			if (DotNetHost::GetManagedApi().UnloadAllPlugins() != 1)
				MP_CORE_WARN("Some plugins are still referenced after unloading (see the warnings above)");
		}
		for (const auto& [id, name] : data.LoadedNames)
			data.Registry.UnregisterPlugin(id);
		data.LoadedNames.clear();
		for (PluginInfo& plugin : data.Plugins)
		{
			plugin.ID = 0;
			if (plugin.Status == PluginStatus::Loaded)
				plugin.Status = PluginStatus::NotLoaded;
		}
	}

	const std::vector<PluginInfo>& PluginManager::GetPlugins()
	{
		return GetData().Plugins;
	}

	Result<int32_t> PluginManager::LoadAssembly(const std::filesystem::path& assembly, std::string_view name)
	{
		MP_PROFILE_FUNCTION();
		MP_CORE_ASSERT(IsMainThread(), "PluginManager::LoadAssembly() off the main thread");

		if (Result<void> started = StartHost(); started.IsError())
			return Error(started.GetError());

		PluginManagerData& data = GetData();
		if (data.NextPluginID == std::numeric_limits<int32_t>::max())
			return Error("too many plugins were loaded in this process");
		const int32_t id = data.NextPluginID++;
		const std::string pluginName = name.empty() ? FileSystem::ToUTF8(assembly.stem()) : std::string(name);
		data.LoadedNames[id] = pluginName;

		std::string error;
		const std::string path = FileSystem::ToUTF8(assembly);
		const int32_t loaded = DotNetHost::GetManagedApi().LoadPlugin(id, Interop::ToInteropString(path), Interop::ToInteropString(pluginName), &error, &Interop::AppendToString);
		if (loaded != 1)
		{
			data.LoadedNames.erase(id);
			data.Registry.UnregisterPlugin(id);
			return Error(error.empty() ? fmt::format("Plugin '{}' failed to load", pluginName) : error);
		}
		return id;
	}

	Result<bool> PluginManager::UnloadAssembly(int32_t id)
	{
		MP_CORE_ASSERT(IsMainThread(), "PluginManager::UnloadAssembly() off the main thread");
		PluginManagerData& data = GetData();
		if (!data.LoadedNames.contains(id) || !DotNetHost::IsRunning())
			return Error("no plugin with ID {} is loaded", id);
		const int32_t unloaded = DotNetHost::GetManagedApi().UnloadPlugin(id);
		data.Registry.UnregisterPlugin(id);
		data.LoadedNames.erase(id);
		if (unloaded < 0)
			return Error("the plugin runtime does not know plugin {}", id);
		return unloaded == 1;
	}

	bool PluginManager::HasLoadedPlugins()
	{
		return !GetData().LoadedNames.empty();
	}

	std::string PluginManager::GetPluginName(int32_t id)
	{
		const auto& names = GetData().LoadedNames;
		const auto found = names.find(id);
		return found != names.end() ? found->second : std::string();
	}

	PluginRegistry& PluginManager::GetRegistry()
	{
		return GetData().Registry;
	}

	void PluginManager::SetEditScene(const Ref<Scene>& scene)
	{
		GetData().EditScene = scene;
	}

	Scene* PluginManager::GetContextScene()
	{
		PluginManagerData& data = GetData();
		if (!data.ContextOverrides.empty())
			return data.ContextOverrides.back();
		if (!data.RunningScenes.empty())
			return data.RunningScenes.back();
		return data.EditScene.lock().get();
	}

	void PluginManager::OnSceneStarted(Scene& scene)
	{
		std::vector<Scene*>& scenes = GetData().RunningScenes;
		if (std::find(scenes.begin(), scenes.end(), &scene) == scenes.end())
			scenes.push_back(&scene);
	}

	void PluginManager::OnSceneStopped(Scene& scene)
	{
		std::erase(GetData().RunningScenes, &scene);
		// A scope of a stopped scene cannot outlive its callback; drop it in case one leaked.
		std::erase(GetData().ContextOverrides, &scene);
	}

	bool PluginManager::IsAnySceneRunning()
	{
		return !GetData().RunningScenes.empty();
	}

	PluginManager::ContextSceneScope::ContextSceneScope(Scene* scene)
	{
		GetData().ContextOverrides.push_back(scene);
	}

	PluginManager::ContextSceneScope::~ContextSceneScope()
	{
		std::vector<Scene*>& overrides = GetData().ContextOverrides;
		if (!overrides.empty())
			overrides.pop_back();
	}

	bool PluginManager::IsMainThread()
	{
		return std::this_thread::get_id() == GetData().MainThread;
	}

	Result<void> PluginManager::RegisterManagedEditorCommand(int32_t pluginId, std::string_view action, std::string_view description, std::string_view parameterSchemaJson, int32_t handlerId)
	{
		std::string pluginName = GetPluginName(pluginId);
		if (pluginName.empty())
			return Error("plugin {} is not loaded", pluginId);
		return GetData().Registry.RegisterEditorCommand(action, std::string(description), parameterSchemaJson, pluginId, std::move(pluginName), ManagedHandler{ handlerId });
	}

	Result<void> PluginManager::RegisterManagedScriptFunction(int32_t pluginId, std::string_view name, std::string_view description, int32_t handlerId)
	{
		std::string pluginName = GetPluginName(pluginId);
		if (pluginName.empty())
			return Error("plugin {} is not loaded", pluginId);
		return GetData().Registry.RegisterScriptFunction(name, std::string(description), pluginId, std::move(pluginName), ManagedHandler{ handlerId });
	}

}
