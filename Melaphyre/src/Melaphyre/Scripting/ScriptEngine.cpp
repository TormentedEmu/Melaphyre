#include "mppch.h"
#include "ScriptEngine.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/SceneSystem.h"
#include "Melaphyre/Scripting/ScriptAssetProvider.h"
#include "Melaphyre/Scripting/ScriptDefinitionCache.h"
#include "Melaphyre/Scripting/ScriptPrefs.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

namespace Melaphyre {

	namespace {

		constexpr std::string_view SystemName = "Scripting";
		constexpr uint32_t DefaultScreenWidth = 1280;
		constexpr uint32_t DefaultScreenHeight = 720;

		struct ScriptEngineData
		{
			bool Initialized = false;
			Ref<IScriptAssetProvider> Assets;
			ScriptSettings Settings;
			std::vector<ScriptBindingModule> BindingModules;
			std::function<void(int32_t)> QuitHandler;
			bool IsEditor = false;
			std::optional<ScriptScreenSize> ScreenSize;
			CursorState Cursor;
			std::function<void(const CursorState&)> CursorHandler;
			bool Fullscreen = false;
			std::function<void(bool)> FullscreenHandler;
			std::function<Result<void>(const SceneLoadRequest&)> SceneLoadHandler;
			int32_t TargetFrameRate = UncappedFrameRate;
			ScriptPrefs Prefs;
			std::optional<std::filesystem::path> PrefsFile;
			Scope<ScriptDefinitionCache> Definitions;
			uint32_t RunningSystems = 0;
			uint64_t Faults = 0;
		};

		ScriptEngineData& GetData()
		{
			static ScriptEngineData s_Data;
			return s_Data;
		}

		Scope<ISceneSystem> CreateScriptSystem(Scene& scene)
		{
			return CreateScope<ScriptSystem>(scene);
		}

		// Project names become file names: anything but letters, digits, '-', '_' and '.' is replaced.
		std::string SanitizeFileName(std::string_view name)
		{
			std::string result;
			for (const char character : name)
			{
				const bool safe = (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') || character == '-' || character == '_' || character == '.';
				result.push_back(safe ? character : '_');
			}
			if (result.empty() || result.front() == '.')
				result.insert(result.begin(), '_');
			return result;
		}

	}

	void ScriptEngine::Initialize()
	{
		ScriptEngineData& data = GetData();
		if (data.Initialized)
			return;

		SceneSystemDescriptor descriptor;
		descriptor.Name = std::string(SystemName);
		descriptor.Order = ScriptSystemOrder;
		descriptor.RunsInSimulation = false;
		descriptor.Create = &CreateScriptSystem;
		SceneSystemRegistry::Register(std::move(descriptor));

		data.Definitions = CreateScope<ScriptDefinitionCache>();
		data.Definitions->SetAssetProvider(data.Assets);
		data.Initialized = true;
	}

	void ScriptEngine::Shutdown()
	{
		ScriptEngineData& data = GetData();
		if (!data.Initialized)
			return;

		SceneSystemRegistry::Unregister(SystemName);
		if (data.Prefs.IsDirty())
		{
			if (Result<void> saved = data.Prefs.Save(); saved.IsError())
				MP_CORE_ERROR("Prefs could not be saved: {}", saved.GetError());
		}
		data.Definitions.reset();
		data.Initialized = false;
	}

	bool ScriptEngine::IsInitialized()
	{
		return GetData().Initialized;
	}

	void ScriptEngine::SetAssetProvider(Ref<IScriptAssetProvider> provider)
	{
		ScriptEngineData& data = GetData();
		data.Assets = std::move(provider);
		if (data.Definitions)
			data.Definitions->SetAssetProvider(data.Assets);
	}

	const Ref<IScriptAssetProvider>& ScriptEngine::GetAssetProvider()
	{
		return GetData().Assets;
	}

	const ScriptSettings& ScriptEngine::GetSettings()
	{
		return GetData().Settings;
	}

	void ScriptEngine::SetSettings(const ScriptSettings& settings)
	{
		GetData().Settings = settings;
		if (GetData().Definitions)
			GetData().Definitions->Clear();
	}

	void ScriptEngine::ApplyProjectSettings(const ScriptingSettings& settings)
	{
		ScriptSettings applied = GetSettings();
		applied.MemoryLimit = static_cast<size_t>(static_cast<uint64_t>(settings.MemoryLimitMB) * 1024 * 1024);
		applied.InstructionBudget = settings.InstructionBudget;
		applied.DefinitionBudget = settings.DefinitionBudget;
		SetSettings(applied);
	}

	void ScriptEngine::AddBindingModule(ScriptBindingModule module)
	{
		MP_CORE_ASSERT(module.Register, "Lua binding module '{}' has no Register function", module.Name);
		RemoveBindingModule(module.Name);
		GetData().BindingModules.push_back(std::move(module));
		if (GetData().Definitions)
			GetData().Definitions->Clear();
	}

	void ScriptEngine::RemoveBindingModule(std::string_view name)
	{
		std::erase_if(GetData().BindingModules, [name](const ScriptBindingModule& module) { return module.Name == name; });
	}

	const std::vector<ScriptBindingModule>& ScriptEngine::GetBindingModules()
	{
		return GetData().BindingModules;
	}

	void ScriptEngine::SetQuitHandler(std::function<void(int32_t exitCode)> handler)
	{
		GetData().QuitHandler = std::move(handler);
	}

	void ScriptEngine::RequestQuit(int32_t exitCode)
	{
		if (const auto& handler = GetData().QuitHandler)
			handler(exitCode);
		else
			MP_CORE_INFO("Application.Quit({}) was called; no quit handler is set, so it is ignored", exitCode);
	}

	void ScriptEngine::SetEditor(bool isEditor)
	{
		GetData().IsEditor = isEditor;
	}

	bool ScriptEngine::IsEditor()
	{
		return GetData().IsEditor;
	}

	void ScriptEngine::SetScreenSize(std::optional<ScriptScreenSize> size)
	{
		GetData().ScreenSize = size;
	}

	ScriptScreenSize ScriptEngine::GetScreenSize()
	{
		if (const std::optional<ScriptScreenSize>& size = GetData().ScreenSize)
			return *size;
		if (const Ref<Project>& project = Project::GetActive())
		{
			const PlayerSettings& player = project->GetSettings().Player;
			return { player.Width, player.Height };
		}
		return { DefaultScreenWidth, DefaultScreenHeight };
	}

	void ScriptEngine::SetCursorHandler(std::function<void(const CursorState&)> handler)
	{
		GetData().CursorHandler = std::move(handler);
	}

	const CursorState& ScriptEngine::GetCursorState()
	{
		return GetData().Cursor;
	}

	void ScriptEngine::RequestCursorState(const CursorState& state)
	{
		ScriptEngineData& data = GetData();
		if (data.Cursor == state)
			return;
		data.Cursor = state;
		if (data.CursorHandler)
			data.CursorHandler(state);
	}

	void ScriptEngine::SetFullscreenHandler(std::function<void(bool fullscreen)> handler)
	{
		GetData().FullscreenHandler = std::move(handler);
	}

	bool ScriptEngine::IsFullscreen()
	{
		return GetData().Fullscreen;
	}

	void ScriptEngine::RequestFullscreen(bool fullscreen)
	{
		ScriptEngineData& data = GetData();
		if (data.Fullscreen == fullscreen)
			return;
		data.Fullscreen = fullscreen;
		if (data.FullscreenHandler)
			data.FullscreenHandler(fullscreen);
	}

	void ScriptEngine::SetFullscreenState(bool fullscreen)
	{
		GetData().Fullscreen = fullscreen;
	}

	void ScriptEngine::SetSceneLoadHandler(std::function<Result<void>(const SceneLoadRequest&)> handler)
	{
		GetData().SceneLoadHandler = std::move(handler);
	}

	bool ScriptEngine::HasSceneLoadHandler()
	{
		return static_cast<bool>(GetData().SceneLoadHandler);
	}

	Result<void> ScriptEngine::RequestSceneLoad(const SceneLoadRequest& request)
	{
		const auto& handler = GetData().SceneLoadHandler;
		if (!handler)
			return Error("no scene host is installed (scenes are switched by the runtime player and by the editor in Play mode)");
		return handler(request);
	}

	void ScriptEngine::SetTargetFrameRate(int32_t framesPerSecond)
	{
		GetData().TargetFrameRate = framesPerSecond;
	}

	int32_t ScriptEngine::GetTargetFrameRate()
	{
		return GetData().TargetFrameRate;
	}

	void ScriptEngine::ResetHostRequests()
	{
		RequestCursorState(CursorState());
		GetData().TargetFrameRate = UncappedFrameRate;
		GetData().Fullscreen = false;
	}

	ScriptPrefs& ScriptEngine::GetPrefs()
	{
		ScriptEngineData& data = GetData();
		data.Prefs.Bind(GetPrefsFile());
		return data.Prefs;
	}

	void ScriptEngine::SetPrefsFile(std::optional<std::filesystem::path> file)
	{
		GetData().PrefsFile = std::move(file);
	}

	std::filesystem::path ScriptEngine::GetPrefsFile()
	{
		ScriptEngineData& data = GetData();
		if (data.PrefsFile)
			return *data.PrefsFile;
		Result<std::filesystem::path> directory = FileSystem::GetUserDataDirectory();
		if (directory.IsError())
			return {};
		const Ref<Project>& project = Project::GetActive();
		const std::string name = SanitizeFileName(project ? project->GetSettings().Name : std::string("Default"));
		const std::filesystem::path folder = *directory / "Prefs";
		// Play mode tests a game; the records somebody set playing it are not the editor's to change.
		return (data.IsEditor ? folder / "Editor" : folder) / (name + ".prefs.yaml");
	}

	ScriptDefinitionCache& ScriptEngine::GetDefinitions()
	{
		ScriptEngineData& data = GetData();
		MP_CORE_ASSERT(data.Definitions, "ScriptEngine::GetDefinitions() before ScriptEngine::Initialize()");
		return *data.Definitions;
	}

	uint32_t ScriptEngine::GetRunningSystemCount()
	{
		return GetData().RunningSystems;
	}

	void ScriptEngine::OnSystemStarted()
	{
		GetData().RunningSystems++;
	}

	void ScriptEngine::OnSystemStopped()
	{
		ScriptEngineData& data = GetData();
		if (data.RunningSystems > 0)
			data.RunningSystems--;
	}

	uint64_t ScriptEngine::GetFaultCount()
	{
		return GetData().Faults;
	}

	void ScriptEngine::OnInstanceFaulted()
	{
		GetData().Faults++;
	}

}
