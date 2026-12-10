#include "EditorContext.h"

#include "Editor/EditorDebugger.h"
#include "Editor/HttpClient.h"

#include "Melaphyre/Animation/AnimationPreview.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Audio/AudioMixer.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/Input.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Engine/Engine.h"
#include "Melaphyre/Engine/EngineProfiling.h"
#include "Melaphyre/Input/InputBindingOverrides.h"
#include "Melaphyre/Networking/NetworkSystem.h"
#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/PrefabInstance.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scene/SceneSerializer.h"
#include "Melaphyre/Scripting/Debug/LuaDebugger.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/Scripting/ScriptSystem.h"
#include "Melaphyre/UI/UISystem.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>

namespace Melaphyre {

	namespace {

		constexpr std::string_view DefaultScenePath = "Assets/Scenes/Main.scene";
		constexpr std::string_view RecoveryFolder = "Library/Recovery";

		// Runs scene callbacks with the game's input state active, so scripts read injected input.
		class ScopedGameInput
		{
		public:
			explicit ScopedGameInput(InputState& state)
				: m_Previous(Input::GetActiveState())
			{
				Input::SetActiveState(&state);
			}

			~ScopedGameInput() { Input::SetActiveState(m_Previous); }

			ScopedGameInput(const ScopedGameInput&) = delete;
			ScopedGameInput& operator=(const ScopedGameInput&) = delete;
		private:
			InputState* m_Previous;
		};

		std::filesystem::path ProjectFile(const std::filesystem::path& projectDirectory, std::string_view relativePath)
		{
			return AssetPath::ToAbsolute(projectDirectory, relativePath);
		}

		// The script host hooks are process-wide: the newest context owns the quit handler, and
		// the editor flag stays on while any context lives (tests create several).
		EditorContext* s_QuitHandlerOwner = nullptr;
		uint32_t s_LiveContexts = 0;
		// The newest context also owns the UI host size: canvases are laid out at its Game view's size in
		// edit mode as in Play, so component methods (RectTransform.GetScreenRect, ScrollRect positions)
		// agree with ui.layout and the Inspector. Without a context: the scripting host's size.
		EditorContext* s_UIHostOwner = nullptr;

		glm::uvec2 GetEditorUIScreenSize()
		{
			if (s_UIHostOwner)
				return s_UIHostOwner->GetGameViewSize();
			const ScriptScreenSize size = ScriptEngine::GetScreenSize();
			return glm::uvec2(size.Width, size.Height);
		}

		std::string RecoveryStem(const std::string& scenePath)
		{
			const std::string stem = scenePath.empty() ? std::string("Untitled") : AssetPath::GetStem(scenePath);
			return fmt::format("{}-{:08x}", stem, static_cast<uint32_t>(Hash::FNV1a64(scenePath) & 0xFFFFFFFFu));
		}

	}

	EditorContext::EditorContext(EditorMode mode)
		: m_Mode(mode), m_EditScene(CreateRef<Scene>("Untitled"))
	{
		// Play mode has saved data (Prefs, rebound controls) of its own, apart from the player's.
		ScriptEngine::SetEditor(true);
		InputBindingOverrides::SetEditor(true);
		s_LiveContexts++;
		ConnectScriptQuitHandler();
		s_UIHostOwner = this;
		UISystem::SetScreenSizeProvider(GetEditorUIScreenSize);
		if (PluginManager::IsInitialized())
			PluginManager::SetEditScene(m_EditScene);
		m_Debugger = CreateScope<EditorDebugger>(*this);
	}

	EditorContext::~EditorContext()
	{
		if (IsPlaying())
			static_cast<void>(StopPlay());
		CloseProject();
		if (const Ref<AssetManagerBase> assets = m_ListenedAssets.lock())
			assets->RemoveListener(m_AssetListener);
		m_EditScripts.reset();
		if (s_QuitHandlerOwner == this)
		{
			ScriptEngine::SetQuitHandler(nullptr);
			s_QuitHandlerOwner = nullptr;
		}
		if (s_UIHostOwner == this)
			s_UIHostOwner = nullptr;
		if (--s_LiveContexts == 0)
		{
			ScriptEngine::SetEditor(false);
			InputBindingOverrides::SetEditor(false);
		}
		m_Debugger.reset();
	}

	void EditorContext::ConnectScriptQuitHandler()
	{
		// Application.Quit() in play mode stops playing, like in Unity's editor (play.wait reports the exit
		// code). The request is handled after the frame: stopping would
		// destroy the scene the script is running in.
		auto onQuit = [this](int32_t exitCode) {
			if (!IsPlaying())
				return;
			m_StopRequestedByScript = true;
			m_QuitExitCode = exitCode;
		};
		ScriptEngine::SetQuitHandler(onQuit);
		s_QuitHandlerOwner = this;
	}

	std::optional<CommandError> EditorContext::OpenProject(const std::filesystem::path& path)
	{
		std::error_code error;
		if (!std::filesystem::exists(path, error))
			return CommandError::Make(ErrorCode::NotFound, fmt::format("No project at '{}'", FileSystem::ToUTF8(path)), "Pass the project folder (the one that contains the .mproj file) or create one with project.create.");
		Result<Ref<Project>> project = Project::Load(path);
		if (project.IsError())
			return CommandError::Make(ErrorCode::InvalidFile, fmt::format("Cannot open the project: {}", project.GetError()));
		if (m_ProjectGuard)
		{
			if (std::optional<CommandError> refused = m_ProjectGuard((*project)->GetProjectDirectory()))
				return refused;
		}

		if (IsPlaying())
			static_cast<void>(StopPlay());
		CloseProject();

		m_Project = *project;
		Project::SetActive(m_Project);
		if (Result<void> assets = Engine::OpenProjectAssets(); assets.IsError())
		{
			CommandError failure = CommandError::Make(ErrorCode::IoError, fmt::format("Cannot open the assets of '{}': {}", m_Project->GetSettings().Name, assets.GetError()));
			CloseProject();
			return failure;
		}
		ListenToAssets();
		if (Result<void> library = FileSystem::CreateDirectories(m_Project->GetLibraryDirectory()); library.IsError())
			MP_WARN("{}", library.GetError());
		LoadProjectPlugins();

		// The start scene, else an empty one.
		NewScene(SceneTemplate::Empty);
		const std::string startScene = AssetPath::ToGenericUTF8(m_Project->GetSettings().StartScene);
		if (!startScene.empty())
		{
			Result<AssetHandle> handle = AssetManager::GetActive().ResolveReference(startScene, AssetType::Scene);
			if (handle.IsOk())
			{
				if (std::optional<CommandError> opened = OpenScene(*handle))
					MP_WARN("The start scene '{}' could not be opened: {}", startScene, opened->Message);
			}
			else
				MP_WARN("The start scene '{}' was not found: {}", startScene, handle.GetError());
		}
		MP_INFO("Opened project '{}' ({})", m_Project->GetSettings().Name, FileSystem::ToUTF8(m_Project->GetProjectDirectory()));
		m_StateVersion++;
		return std::nullopt;
	}

	std::optional<CommandError> EditorContext::CheckNewProject(const std::filesystem::path& directory, std::string_view name)
	{
		if (name.empty() || name.find_first_of("/\\:*?<>|\"") != std::string_view::npos)
			return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' is not a valid project name", name), "Pass \"name\", or a path that ends in the project folder's name.").WithData("field", "name");
		std::error_code error;
		if (std::filesystem::exists(directory, error))
		{
			if (!std::filesystem::is_directory(directory, error))
				return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("'{}' is a file", FileSystem::ToUTF8(directory))).WithData("path", FileSystem::ToUTF8(directory));
			if (!std::filesystem::is_empty(directory, error))
				return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("'{}' is not empty", FileSystem::ToUTF8(directory)), "Choose a new or empty folder, or open the existing project with project.open.").WithData("path", FileSystem::ToUTF8(directory));
		}
		return std::nullopt;
	}

	std::vector<std::string> GetProjectTemplateNames()
	{
		std::vector<std::string> names;
		for (const ProjectTemplateInfo& info : ProjectTemplates)
			names.push_back(info.Name);
		return names;
	}

	std::optional<ProjectTemplate> ProjectTemplateFromString(std::string_view name)
	{
		for (const ProjectTemplateInfo& info : ProjectTemplates)
		{
			if (name == info.Name)
				return info.Template;
		}
		return std::nullopt;
	}

	std::optional<CommandError> EditorContext::CreateProject(const std::filesystem::path& directory, const std::string& name, ProjectTemplate projectTemplate)
	{
		if (std::optional<CommandError> refused = CheckNewProject(directory, name))
			return refused;

		Result<Ref<Project>> project = Project::Create(directory, name);
		if (project.IsError())
			return CommandError::Make(ErrorCode::IoError, fmt::format("Cannot create the project: {}", project.GetError()));

		// The template's scene, made before the project is opened so it becomes the start scene.
		if (projectTemplate == ProjectTemplate::Platformer3D)
		{
			Result<std::filesystem::path> resources = FileSystem::GetResourcesDirectory();
			if (resources.IsError())
				return CommandError::Make(ErrorCode::IoError, resources.GetError());
			const std::filesystem::path files = *resources / "Editor" / "Templates" / "3DPlatformer";
			std::error_code error;
			std::filesystem::copy(files, (*project)->GetProjectDirectory(), std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, error);
			if (error)
				return CommandError::Make(ErrorCode::IoError, fmt::format("Cannot copy the template '{}': {}", FileSystem::ToUTF8(files), error.message()));
		}
		else
		{
			Scene scene(AssetPath::GetStem(DefaultScenePath));
			PopulateScene(scene, projectTemplate == ProjectTemplate::Starter3D ? SceneTemplate::Basic : SceneTemplate::Empty);
			const std::filesystem::path sceneFile = ProjectFile((*project)->GetProjectDirectory(), DefaultScenePath);
			if (Result<void> folder = FileSystem::CreateDirectories(sceneFile.parent_path()); folder.IsError())
				return CommandError::Make(ErrorCode::IoError, folder.GetError());
			if (Result<void> saved = SceneSerializer::SaveToFile(scene, sceneFile); saved.IsError())
				return CommandError::Make(ErrorCode::IoError, saved.GetError());
		}
		(*project)->GetSettings().StartScene = std::string(DefaultScenePath);
		// New projects compress their textures; projects made before this setting keep theirs as they are.
		(*project)->GetSettings().Assets.TextureCompression = TextureCompressionQuality::Fast;
		if (Result<void> saved = (*project)->Save(); saved.IsError())
			return CommandError::Make(ErrorCode::IoError, saved.GetError());
		// Machine-local caches stay out of version control.
		if (Result<void> ignore = FileSystem::WriteTextAtomic((*project)->GetProjectDirectory() / ".gitignore", "Library/\n"); ignore.IsError())
			MP_WARN("{}", ignore.GetError());

		MP_INFO("Created project '{}' in {}", name, FileSystem::ToUTF8(directory));
		return OpenProject((*project)->GetProjectDirectory());
	}

	void EditorContext::CloseProject()
	{
		if (IsPlaying())
			static_cast<void>(StopPlay());
		if (!m_Project)
			return;
		m_EditUndo.Clear();
		m_Selection.Clear();
		ReplaceEditScene(CreateRef<Scene>("Untitled"), {}, 0);
		m_Project.reset();
		Project::SetActive(nullptr);
		// Plugin commands and functions belong to the project that loaded them.
		if (PluginManager::IsInitialized())
			PluginManager::LoadProjectPlugins();
		if (Result<void> assets = Engine::OpenProjectAssets(); assets.IsError())
			MP_ERROR("Cannot reset the asset manager: {}", assets.GetError());
		ListenToAssets();
		m_StateVersion++;
	}

	void EditorContext::LoadProjectPlugins()
	{
		// The engine initialized the plugin manager before the editor opened a project: build and
		// load this project's plugins from source (the editor always edits source projects).
		if (!PluginManager::IsInitialized())
			return;
		PluginManagerSpecification specification = PluginManager::GetSpecification();
		if (!specification.ProjectPlugins)
			return;
		specification.BuildFromSource = true;
		PluginManager::SetSpecification(specification);
		PluginManager::LoadProjectPlugins();
	}

	std::filesystem::path EditorContext::GetProjectDirectory() const
	{
		return m_Project ? m_Project->GetProjectDirectory() : std::filesystem::path();
	}

	EditorAssetManager* EditorContext::GetAssetManager() const
	{
		if (!m_Project)
			return nullptr;
		return dynamic_cast<EditorAssetManager*>(AssetManager::GetActiveRef().get());
	}

	std::optional<CommandError> EditorContext::SaveProjectSettings()
	{
		if (!m_Project)
			return CommandError::Make(ErrorCode::NoProject, "No project is open");
		if (Result<void> saved = m_Project->Save(); saved.IsError())
			return CommandError::Make(ErrorCode::IoError, saved.GetError());
		return std::nullopt;
	}

	void EditorContext::OnProjectSettingsChanged()
	{
		if (m_Project)
		{
			if (m_RuntimeScene)
				m_RuntimeScene->SetFixedTimestep(m_Project->GetSettings().Physics.FixedTimestep);
			// Lua states created from now on (the next Play, edit-mode script previews) use the limits;
			// running ones keep theirs.
			ScriptEngine::ApplyProjectSettings(m_Project->GetSettings().Scripting);
			// The mixer follows its settings at once; rebuilding it resets runtime volumes (a playing game's sliders).
			if (m_Project->GetSettings().Audio != AudioMixer::GetSettings())
				AudioMixer::Configure(m_Project->GetSettings().Audio);
			// The views' quality settings at once (project.setSettings is refused during Play).
			Engine::ApplyProjectRenderSettings();
			AssetManager::GetActive().SetImportDefaults(m_Project->GetSettings().Assets);
		}
		m_StateVersion++;
	}

	Scene& EditorContext::GetActiveScene()
	{
		return m_RuntimeScene ? *m_RuntimeScene : *m_EditScene;
	}

	const Scene& EditorContext::GetActiveScene() const
	{
		return m_RuntimeScene ? *m_RuntimeScene : *m_EditScene;
	}

	ScriptSystem& EditorContext::GetEditScripts()
	{
		if (!m_EditScripts)
			m_EditScripts = CreateScope<ScriptSystem>(*m_EditScene);
		return *m_EditScripts;
	}

	void EditorContext::ReplaceEditScene(Ref<Scene> scene, std::string path, AssetHandle handle)
	{
		// The edit Lua state refers to the scene it was made for.
		m_EditScripts.reset();
		m_EditScene = std::move(scene);
		// Plugin commands outside play mode act on the edited scene.
		if (PluginManager::IsInitialized())
			PluginManager::SetEditScene(m_EditScene);
		m_ScenePath = std::move(path);
		m_SceneHandle = handle;
		m_EditUndo.Clear();
		m_ChangedPrefabs.clear();
		m_SceneDirtyOverride = false; // a restored recovery file sets it again afterwards
		m_Selection.Clear();
		m_AnimationPreview.reset(); // it poses an entity of the previous scene
		m_ParticlePreview.Reset();  // its particles went with the previous scene
		m_StateVersion++;
	}

	void EditorContext::NewScene(SceneTemplate sceneTemplate)
	{
		Ref<Scene> scene = CreateRef<Scene>("Untitled");
		PopulateScene(*scene, sceneTemplate);
		ReplaceEditScene(std::move(scene), {}, 0);
	}

	void EditorContext::PopulateScene(Scene& scene, SceneTemplate sceneTemplate)
	{
		if (sceneTemplate != SceneTemplate::Basic)
			return;

		Entity camera = scene.CreateEntity("Main Camera");
		camera.GetComponent<EntityInfoComponent>().Tag = "MainCamera";
		camera.GetTransform().Translation = { 0.0f, 1.0f, 10.0f };
		camera.AddComponent<CameraComponent>();

		Entity light = scene.CreateEntity("Directional Light");
		light.GetTransform().SetRotationEuler({ -50.0f, -30.0f, 0.0f });
		light.AddComponent<LightComponent>();

		Entity sky = scene.CreateEntity("Sky Light");
		sky.AddComponent<SkyLightComponent>().Environment = BuiltinAssets::DefaultSky;

		Entity post = scene.CreateEntity("Post-processing");
		post.AddComponent<PostProcessComponent>();
	}

	std::optional<CommandError> EditorContext::OpenScene(AssetHandle sceneHandle)
	{
		if (!m_Project)
			return CommandError::Make(ErrorCode::NoProject, "No project is open");
		const std::optional<AssetMetadata> metadata = AssetManager::GetActive().GetMetadata(sceneHandle);
		if (!metadata || metadata->Type != AssetType::Scene || metadata->IsSubAsset())
			return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("Asset {} is not a scene", sceneHandle));

		std::vector<std::string> warnings;
		SceneLoadOptions options;
		options.Resolver = &AssetManager::GetActive();
		options.Warnings = &warnings;
		Result<Ref<Scene>> scene = SceneSerializer::LoadFromFile(ProjectFile(GetProjectDirectory(), metadata->Path), options);
		if (scene.IsError())
			return CommandError::Make(ErrorCode::InvalidFile, fmt::format("Cannot open '{}': {}", metadata->Path, scene.GetError())).WithData("path", metadata->Path);
		for (const std::string& warning : warnings)
			MP_WARN("{}: {}", metadata->Path, warning);
		(*scene)->SetName(AssetPath::GetStem(metadata->Path));
		if (const size_t updated = PrefabInstance::UpdateAll(**scene); updated > 0)
			MP_INFO("{}: {} prefab instance(s) updated: their prefabs changed since the scene was saved", metadata->Path, updated);
		ReplaceEditScene(*scene, metadata->Path, sceneHandle);
		m_SceneDirtyOverride = false;
		MP_INFO("Opened scene '{}'", metadata->Path);
		return std::nullopt;
	}

	std::optional<CommandError> EditorContext::SaveScene(const std::string& path)
	{
		if (!m_Project)
			return CommandError::Make(ErrorCode::NoProject, "No project is open");
		EditorAssetManager* assets = GetAssetManager();
		if (!assets)
			return CommandError::Make(ErrorCode::Unsupported, "The project's assets are read-only (an exported game)");

		std::string target = path.empty() ? m_ScenePath : path;
		if (target.empty())
			return CommandError::Make(ErrorCode::InvalidValue, "The scene has never been saved; pass a path", "Example: {\"path\": \"Assets/Scenes/Main.scene\"}");
		Result<std::string> normalized = AssetPath::Normalize(target);
		if (normalized.IsError())
			return CommandError::Make(ErrorCode::PathOutsideProject, normalized.GetError()).WithData("path", target);
		target = *normalized;
		if (!target.starts_with(assets->GetAssetPathPrefix()))
			return CommandError::Make(ErrorCode::PathOutsideProject, fmt::format("'{}' is not inside {}", target, assets->GetAssetPathPrefix())).WithData("path", target);
		if (AssetPath::GetExtension(target) != ".scene")
			target += ".scene";

		UpdateChangedPrefabs();
		PrefabInstance::RecordAll(*m_EditScene);
		m_EditScene->SetName(AssetPath::GetStem(target));
		const std::filesystem::path file = ProjectFile(GetProjectDirectory(), target);
		if (Result<void> folder = FileSystem::CreateDirectories(file.parent_path()); folder.IsError())
			return CommandError::Make(ErrorCode::IoError, folder.GetError()).WithData("path", target);
		if (Result<void> saved = SceneSerializer::SaveToFile(*m_EditScene, file); saved.IsError())
			return CommandError::Make(ErrorCode::IoError, saved.GetError()).WithData("path", target);
		Result<AssetHandle> handle = assets->ImportAsset(target);
		if (handle.IsError())
			return CommandError::Make(ErrorCode::ImportFailed, handle.GetError()).WithData("path", target);

		// The previous recovery file of this scene is obsolete now.
		for (const RecoveryFile& recovery : ListRecoveryFiles())
		{
			if (recovery.Scene == m_ScenePath || recovery.Scene == target)
				DeleteRecoveryFile(recovery);
		}

		m_ScenePath = target;
		m_SceneHandle = *handle;
		m_SceneDirtyOverride = false;
		m_EditUndo.CloseAllMergeSessions();
		m_EditUndo.MarkSaved();
		if (UndoTransaction* transaction = m_EditUndo.GetCurrentTransaction())
			transaction->NoteSceneSaved();
		m_StateVersion++;
		MP_INFO("Saved scene '{}'", target);
		return std::nullopt;
	}

	bool EditorContext::IsSceneDirty() const
	{
		return m_SceneDirtyOverride || m_EditUndo.IsSceneDirty();
	}

	std::optional<CommandError> EditorContext::ResolveUnsavedChanges(UnsavedChangesPolicy policy)
	{
		if (!IsSceneDirty() || policy == UnsavedChangesPolicy::Discard)
			return std::nullopt;
		if (policy == UnsavedChangesPolicy::Save)
			return SaveScene({});
		Json scenes = Json::array({ m_ScenePath.empty() ? std::string("(untitled)") : m_ScenePath });
		return CommandError::Make(ErrorCode::UnsavedChanges, fmt::format("The scene '{}' has unsaved changes", m_ScenePath.empty() ? std::string("(untitled)") : m_ScenePath),
			"Pass \"unsavedChanges\": \"save\" or \"discard\", or call scene.save first.")
			.WithData("scenes", std::move(scenes));
	}

	bool EditorContext::IsPaused() const
	{
		return m_RuntimeScene && m_RuntimeScene->IsPaused();
	}

	float EditorContext::GetFixedTimestep() const
	{
		if (m_RuntimeScene)
			return m_RuntimeScene->GetFixedTimestep();
		return m_Project ? m_Project->GetSettings().Physics.FixedTimestep : 1.0f / 60.0f;
	}

	double EditorContext::GetPlayTime() const
	{
		return m_RuntimeScene ? m_RuntimeScene->GetTime() : 0.0;
	}

	std::optional<CommandError> EditorContext::StartPlay(bool simulate, bool paused)
	{
		if (IsPlaying())
			return CommandError::Make(ErrorCode::WrongPlayMode, "The editor is already in play mode", "Call play.stop first.").WithData("state", std::string(PlayStateName(*this)));

		UpdateChangedPrefabs();
		m_EditUndo.CloseAllMergeSessions();
		m_SelectionBeforePlay = m_Selection.Get();
		m_AnimationPreview.reset();
		m_ParticlePreview.Clear(*m_EditScene);
		m_RuntimeScene = Scene::Copy(*m_EditScene);
		m_RuntimeScene->SetFixedTimestep(GetFixedTimestep());
		m_PlayUndo.Clear();
		m_PlayInput.Reset();
		m_PlayFrame = 0;
		m_StopRequestedByScript = false;
		m_PlayEnd.reset();
		m_PlayState = simulate ? PlayState::Simulating : PlayState::Playing;
		m_PendingSceneLoad.reset();
		// Scripts may read Screen.width or request the cursor from their first callbacks.
		InstallPlayHost();
		{
			ScopedGameInput input(m_PlayInput.GetState());
			if (simulate)
				m_RuntimeScene->OnSimulationStart();
			else
				m_RuntimeScene->OnRuntimeStart();
		}
		if (paused)
			m_RuntimeScene->SetPaused(true);
		m_StateVersion++;
		MP_INFO("Entered {} mode{}", simulate ? "simulate" : "play", paused ? " (paused)" : "");
		return std::nullopt;
	}

	std::optional<CommandError> EditorContext::StopPlay()
	{
		if (!IsPlaying())
			return CommandError::Make(ErrorCode::WrongPlayMode, "The editor is not in play mode").WithData("state", "edit");
		if (IsGameCodeRunning())
		{
			// The scene cannot be destroyed under the scripts on the stack (stopped in the debugger, or run
			// by a command): they end without running another line, and play stops once they have unwound.
			if (!m_StopRequestedByDebugger)
				MP_INFO("Stopping play mode once the stopped scripts have ended");
			LuaDebugger::Get().RequestAbort();
			m_StopRequestedByDebugger = true;
			return std::nullopt;
		}
		if (m_StoppingPlay)
			return std::nullopt;
		m_StoppingPlay = true;
		m_PlayEnd = PlayEnd{ .Quit = m_StopRequestedByScript, .ExitCode = m_StopRequestedByScript ? m_QuitExitCode : 0, .Time = GetPlayTime() };

		{
			ScopedGameInput input(m_PlayInput.GetState());
			if (m_PlayState == PlayState::Simulating)
				m_RuntimeScene->OnSimulationStop();
			else
				m_RuntimeScene->OnRuntimeStop();
		}
		m_RuntimeScene.reset();
		m_PlayState = PlayState::Edit;
		// A game's mixer changes (volume sliders, fades, muffled buses) end with play, like its scene.
		if (m_Project)
			AudioMixer::Configure(m_Project->GetSettings().Audio);
		m_PlayUndo.Clear();
		m_PlayInput.Reset();
		m_StopRequestedByScript = false;
		m_StopRequestedByDebugger = false;
		m_StoppingPlay = false;
		m_DebugRun.reset();
		m_PendingSceneLoad.reset();
		// The scripts the debugger ended are gone with their scene.
		LuaDebugger::Get().EndAbort();
		m_Debugger->OnPlayStopped();
		RemovePlayHost();
		m_Selection.Set(m_SelectionBeforePlay);
		m_Selection.Prune(*m_EditScene);
		m_StateVersion++;
		MP_INFO("Exited play mode after {} frame(s)", m_PlayFrame);
		return std::nullopt;
	}

	void EditorContext::SetPaused(bool paused)
	{
		if (m_RuntimeScene && m_RuntimeScene->IsPaused() != paused)
		{
			m_RuntimeScene->SetPaused(paused);
			m_StateVersion++;
		}
	}

	void EditorContext::StepFrames(uint32_t frames)
	{
		if (!m_RuntimeScene)
			return;
		SetPaused(true);
		const float fixedTimestep = m_RuntimeScene->GetFixedTimestep();
		const uint64_t stops = LuaDebugger::Get().GetStopCount();
		for (uint32_t i = 0; i < frames && m_RuntimeScene; i++)
		{
			// A pending Scene.Load switches first, so the step runs in the new scene.
			ApplyPendingSceneLoad();
			m_RuntimeScene->Step(1);
			RunPlayFrame(fixedTimestep);
			// A stop in the Lua debugger ends a run of frames (whoever asked was answered at the stop).
			if (LuaDebugger::Get().GetStopCount() != stops)
				break;
		}
	}

	bool EditorContext::IsGameCodeRunning() const
	{
		if (LuaDebugger::Get().IsStopped())
			return true;
		const ScriptSystem* scripts = m_RuntimeScene ? m_RuntimeScene->GetSystem<ScriptSystem>() : nullptr;
		return scripts && scripts->IsRunningScripts();
	}

	DebugRunResult EditorContext::RunDebugFrames(const DebugRunRequest& request)
	{
		DebugRunResult result;
		if (!m_RuntimeScene || m_PlayState != PlayState::Playing || IsGameCodeRunning())
		{
			result.PlayEnded = !IsPlaying();
			return result;
		}
		const uint64_t stops = LuaDebugger::Get().GetStopCount();
		const bool wasPaused = IsPaused();
		const double start = GetPlayTime();
		const uint64_t limit = request.Frames > 0 ? request.Frames : MaxDebugRunFrames;
		while (result.Frames < limit && m_RuntimeScene && m_PlayState == PlayState::Playing)
		{
			if (request.Seconds > 0.0 && GetPlayTime() - start + 1e-9 >= request.Seconds)
			{
				result.Seconds = true;
				break;
			}
			StepFrames(1);
			result.Frames++;
			if (LuaDebugger::Get().GetStopCount() != stops)
			{
				result.Stopped = true;
				break;
			}
		}
		if (request.Seconds > 0.0 && !result.Stopped && IsPlaying() && GetPlayTime() - start + 1e-9 >= request.Seconds)
			result.Seconds = true;
		// A game that was running keeps running (the run itself steps paused, fixed frames).
		if (IsPlaying() && !wasPaused && !LuaDebugger::Get().IsStopped())
			SetPaused(false);
		result.PlayEnded = !IsPlaying();
		return result;
	}

	void EditorContext::KeepAliveWhileStopped()
	{
		if (NetworkSystem* network = m_RuntimeScene ? NetworkSystem::Get(*m_RuntimeScene) : nullptr)
			network->KeepAlive();
	}

	void EditorContext::Update(Timestep timestep)
	{
		// Play stopped while scripts were on the stack: they have unwound by now.
		if (m_StopRequestedByDebugger && !IsGameCodeRunning())
			HandleScriptStopRequest();
		// The profiler's counters and script entity names come from the scene the editor shows.
		EngineProfiling::SetScene(m_RuntimeScene ? m_RuntimeScene : m_EditScene);
		// Frames a waiting debug.* command asked for run first, back to back.
		if (m_DebugRun && m_RuntimeScene && !IsGameCodeRunning())
		{
			const DebugRunRequest request = *m_DebugRun;
			m_DebugRun.reset();
			const DebugRunResult result = RunDebugFrames(request);
			m_Debugger->OnDebugRunFinished(result);
			return;
		}
		if (!m_RuntimeScene)
		{
			UpdateChangedPrefabs();
			m_EditScene->OnUpdateEditor(timestep);
			if (m_AnimationPreview && m_AnimationPreview->Playing)
				m_AnimationPreview->Time += std::max(timestep.GetSeconds(), 0.0f);
			m_ParticlePreview.Update(*m_EditScene, m_Selection.Get().Entities, timestep.GetSeconds());
			return;
		}
		if (m_RuntimeScene->IsPaused())
		{
			// Other game processes keep talking to a paused game: answering them keeps the session.
			if (NetworkSystem* network = NetworkSystem::Get(*m_RuntimeScene))
				network->KeepAlive();
			return;
		}
		RunPlayFrame(m_Mode == EditorMode::Headless ? m_RuntimeScene->GetFixedTimestep() : timestep.GetSeconds());
	}

	bool EditorContext::HasNetworkSession() const
	{
		NetworkSystem* network = m_RuntimeScene ? NetworkSystem::Get(*m_RuntimeScene) : nullptr;
		return network && network->GetRole() != NetworkRole::Offline;
	}

	void EditorContext::SetAnimationPreview(std::optional<AnimationPreviewState> preview)
	{
		m_AnimationPreview = std::move(preview);
	}

	void EditorContext::ApplyAnimationPreview(Scene& scene)
	{
		if (IsPlaying() || &scene != m_EditScene.get())
			return;
		m_PosedAnimators.clear();
		const Entity previewed = m_AnimationPreview ? scene.GetEntityByUUID(m_AnimationPreview->Entity) : Entity();
		// Every character stands as the game will start it, not in its model's bind pose.
		for (const Entity& animator : AnimationPreview::ApplyDefaultPoses(scene, previewed, m_Selection.Get().Entities))
			m_PosedAnimators.insert(animator.GetUUID());
		if (!m_AnimationPreview)
			return;
		Result<void> posed = previewed ? AnimationPreview::Apply(scene, previewed, m_AnimationPreview->State, m_AnimationPreview->Time) : Result<void>(Error("the entity no longer exists"));
		if (posed.IsError())
		{
			MP_WARN("Animation preview ended: {}", posed.GetError());
			m_AnimationPreview.reset();
			return;
		}
		m_PosedAnimators.insert(previewed.GetUUID());
	}

	glm::mat4 EditorContext::GetShownWorldTransform(Entity entity) const
	{
		const Scene& scene = *entity.GetScene();
		if (!IsPlaying() && &scene == m_EditScene.get() && !m_PosedAnimators.empty())
		{
			for (Entity parent = entity.GetParent(); parent; parent = parent.GetParent())
			{
				if (m_PosedAnimators.contains(parent.GetUUID()))
					return entity.GetComponent<WorldTransformComponent>().Matrix;
			}
		}
		return scene.GetWorldTransform(entity);
	}

	void EditorContext::RunPlayFrame(float deltaTime)
	{
		// A Scene.Load requested between frames (lua.exec, a play.wait condition) applies first.
		ApplyPendingSceneLoad();
		if (!m_RuntimeScene)
			return;
		Profiler::MarkGameFrame();
		EngineProfiling::SetScene(m_RuntimeScene);
		m_PlayInput.BeginFrame(m_PlayFrame);
		{
			ScopedGameInput input(m_PlayInput.GetState());
			if (m_PlayState == PlayState::Simulating)
				m_RuntimeScene->OnUpdateSimulation(deltaTime);
			else
				m_RuntimeScene->OnUpdateRuntime(deltaTime);
		}
		m_PlayInput.EndFrame();
		m_PlayFrame++;
		// Sounds advance with game time, frame by frame (an offline engine; a device plays in real time).
		AudioEngine::AdvanceGameClock(Timestep(deltaTime));

		HandleScriptStopRequest();
	}

	bool EditorContext::HandleScriptStopRequest()
	{
		if (!IsPlaying())
		{
			m_StopRequestedByDebugger = false;
			return false;
		}
		// Never under running scripts (a command run while the debugger is stopped): later, once they unwound.
		if (IsGameCodeRunning())
			return false;
		if (m_StopRequestedByDebugger)
		{
			static_cast<void>(StopPlay());
			return true;
		}
		if (!m_StopRequestedByScript)
		{
			ApplyPendingSceneLoad();
			return false;
		}
		MP_INFO("Application.Quit() was called: stopping play mode");
		static_cast<void>(StopPlay());
		return true;
	}

	void EditorContext::SetGameViewSize(uint32_t width, uint32_t height)
	{
		const glm::uvec2 size = width > 0 && height > 0 ? glm::uvec2(width, height) : glm::uvec2(0);
		if (size == m_GameViewSize)
			return;
		m_GameViewSize = size;
		if (IsPlaying())
			ApplyScreenSize();
	}

	glm::uvec2 EditorContext::GetGameViewSize() const
	{
		if (m_GameViewSize.x > 0 && m_GameViewSize.y > 0)
			return m_GameViewSize;
		return GetDefaultGameViewSize();
	}

	glm::uvec2 EditorContext::GetDefaultGameViewSize() const
	{
		if (m_Project && m_Project->GetSettings().Player.Width > 0 && m_Project->GetSettings().Player.Height > 0)
			return { m_Project->GetSettings().Player.Width, m_Project->GetSettings().Player.Height };
		return { 1280u, 720u };
	}

	void EditorContext::ApplyScreenSize()
	{
		const glm::uvec2 size = GetGameViewSize();
		ScriptEngine::SetScreenSize(ScriptScreenSize{ size.x, size.y });
	}

	void EditorContext::InstallPlayHost()
	{
		ApplyScreenSize();
		m_GameCursor = ScriptEngine::GetCursorState();
		auto onCursor = [this](const CursorState& state) {
			m_GameCursor = state;
			if (m_CursorListener)
				m_CursorListener(state);
		};
		auto onSceneLoad = [this](const SceneLoadRequest& request) { return RequestPlaySceneLoad(request); };
		ScriptEngine::SetCursorHandler(onCursor);
		ScriptEngine::SetSceneLoadHandler(onSceneLoad);
	}

	void EditorContext::RemovePlayHost()
	{
		// Requests made during play (cursor lock, frame-rate cap) end with it; the handler still
		// sees the reset, so the window gets its cursor back. Quality settings scripts changed
		// (Graphics.*) go back to the project's.
		ScriptEngine::ResetHostRequests();
		Engine::ApplyProjectRenderSettings();
		ScriptEngine::SetCursorHandler(nullptr);
		ScriptEngine::SetSceneLoadHandler(nullptr);
		ScriptEngine::SetScreenSize(std::nullopt);
		m_GameCursor = CursorState();
	}

	Result<void> EditorContext::RequestPlaySceneLoad(const SceneLoadRequest& request)
	{
		if (!m_Project || !IsPlaying())
			return Error("the editor is not in play mode");
		const std::optional<AssetMetadata> metadata = AssetManager::GetActive().GetMetadata(request.Scene);
		if (!metadata || metadata->Type != AssetType::Scene || metadata->IsSubAsset())
			return Error("asset {} is not a scene", request.Scene);
		// The switch happens between frames: the requesting scene is still running.
		m_PendingSceneLoad = request;
		return {};
	}

	void EditorContext::ApplyPendingSceneLoad()
	{
		if (!m_PendingSceneLoad || !m_RuntimeScene)
			return;
		const SceneLoadRequest request = *m_PendingSceneLoad;
		m_PendingSceneLoad.reset();

		const std::optional<AssetMetadata> metadata = AssetManager::GetActive().GetMetadata(request.Scene);
		if (!metadata)
		{
			MP_ERROR("Scene.Load: the scene {} no longer exists", request.Scene);
			return;
		}
		std::vector<std::string> warnings;
		SceneLoadOptions options;
		options.Resolver = &AssetManager::GetActive();
		options.Warnings = &warnings;
		Result<Ref<Scene>> loaded = SceneSerializer::LoadFromFile(ProjectFile(GetProjectDirectory(), metadata->Path), options);
		if (loaded.IsError())
		{
			// The game keeps running in its current scene, like a failed load in a player.
			MP_ERROR("Scene.Load('{}') failed: {}", metadata->Path, loaded.GetError());
			return;
		}
		for (const std::string& warning : warnings)
			MP_WARN("{}: {}", metadata->Path, warning);

		// The edit scene is never touched: only the play copy is replaced.
		const bool simulate = m_PlayState == PlayState::Simulating;
		const bool paused = m_RuntimeScene->IsPaused();
		{
			ScopedGameInput input(m_PlayInput.GetState());
			if (simulate)
				m_RuntimeScene->OnSimulationStop();
			else
				m_RuntimeScene->OnRuntimeStop();
		}
		(*loaded)->SetName(AssetPath::GetStem(metadata->Path));
		static_cast<void>(PrefabInstance::UpdateAll(**loaded));
		m_RuntimeScene = *loaded;
		m_RuntimeScene->SetFixedTimestep(m_Project->GetSettings().Physics.FixedTimestep);
		m_PlayUndo.Clear();
		m_Selection.Clear();
		{
			ScopedGameInput input(m_PlayInput.GetState());
			if (simulate)
				m_RuntimeScene->OnSimulationStart();
			else
				m_RuntimeScene->OnRuntimeStart();
		}
		if (paused)
			m_RuntimeScene->SetPaused(true);
		m_StateVersion++;
		MP_INFO("Scene.Load: switched the play scene to '{}'", metadata->Path);
	}

	EditorContext::GameInputScope::GameInputScope(EditorContext& editor)
		: m_Previous(Input::GetActiveState()), m_Active(editor.IsPlaying())
	{
		if (m_Active)
			Input::SetActiveState(&editor.m_PlayInput.GetState());
	}

	EditorContext::GameInputScope::~GameInputScope()
	{
		if (m_Active)
			Input::SetActiveState(m_Previous);
	}

	uint64_t EditorContext::ScheduleInput(const InjectedInput& input, uint64_t frameOffset)
	{
		const uint64_t frame = m_PlayFrame + frameOffset;
		m_PlayInput.Schedule(frame, input);
		return frame;
	}

	void EditorContext::SetHttpClient(Ref<IHttpClient> client)
	{
		m_HttpClient = std::move(client);
	}

	IHttpClient& EditorContext::GetHttpClient()
	{
		if (!m_HttpClient)
			m_HttpClient = CreateRef<CurlHttpClient>();
		return *m_HttpClient;
	}

	std::filesystem::path EditorContext::GetCacheDirectory() const
	{
		if (!m_CacheDirectory.empty())
			return m_CacheDirectory;
		if (Result<std::filesystem::path> userData = FileSystem::GetUserDataDirectory(); userData)
			return *userData / "Cache" / "PolyHaven";
		return {};
	}

	void EditorContext::WriteRecoveryFile()
	{
		if (!m_Project || !IsSceneDirty())
			return;
		const std::string stem = RecoveryStem(m_ScenePath);
		const std::filesystem::path folder = ProjectFile(GetProjectDirectory(), RecoveryFolder);
		if (Result<void> created = FileSystem::CreateDirectories(folder); created.IsError())
		{
			MP_ERROR("Cannot write a recovery file: {}", created.GetError());
			return;
		}
		PrefabInstance::RecordAll(*m_EditScene);
		if (Result<void> saved = SceneSerializer::SaveToFile(*m_EditScene, folder / (stem + ".scene")); saved.IsError())
		{
			MP_ERROR("Cannot write a recovery file: {}", saved.GetError());
			return;
		}
		Json info = Json::object();
		info["fileVersion"] = 1;
		info["scene"] = m_ScenePath;
		info["savedAt"] = FormatUtcTimestamp();
		if (Result<void> saved = FileSystem::WriteTextAtomic(folder / (stem + ".json"), JsonUtils::DumpPretty(info) + "\n"); saved.IsError())
			MP_ERROR("Cannot write a recovery file: {}", saved.GetError());
		else
			MP_INFO("Unsaved changes of '{}' were written to {}/{}.scene", m_ScenePath.empty() ? std::string("(untitled)") : m_ScenePath, RecoveryFolder, stem);
	}

	std::vector<RecoveryFile> EditorContext::ListRecoveryFiles() const
	{
		std::vector<RecoveryFile> files;
		if (!m_Project)
			return files;
		const std::filesystem::path folder = ProjectFile(GetProjectDirectory(), RecoveryFolder);
		std::error_code error;
		if (!std::filesystem::is_directory(folder, error))
			return files;
		for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
		{
			if (it->path().extension() != ".json")
				continue;
			Result<std::string> text = FileSystem::ReadText(it->path());
			if (text.IsError())
				continue;
			Result<Json> info = JsonUtils::Parse(*text);
			if (info.IsError())
				continue;
			std::filesystem::path sceneFile = it->path();
			sceneFile.replace_extension(".scene");
			if (!FileSystem::Exists(sceneFile))
				continue;
			RecoveryFile file;
			file.Scene = JsonUtils::GetString(*info, "scene").value_or("");
			file.SavedAt = JsonUtils::GetString(*info, "savedAt").value_or("");
			file.File = fmt::format("{}/{}", RecoveryFolder, FileSystem::ToUTF8(sceneFile.filename()));
			files.push_back(std::move(file));
		}
		std::sort(files.begin(), files.end(), [](const RecoveryFile& left, const RecoveryFile& right) { return left.File < right.File; });
		return files;
	}

	std::optional<CommandError> EditorContext::RestoreRecoveryFile(const RecoveryFile& file)
	{
		if (!m_Project)
			return CommandError::Make(ErrorCode::NoProject, "No project is open");
		if (IsPlaying())
			return CommandError::Make(ErrorCode::WrongPlayMode, "Stop play mode first");
		std::vector<std::string> warnings;
		SceneLoadOptions options;
		options.Resolver = &AssetManager::GetActive();
		options.Warnings = &warnings;
		Result<Ref<Scene>> scene = SceneSerializer::LoadFromFile(ProjectFile(GetProjectDirectory(), file.File), options);
		if (scene.IsError())
			return CommandError::Make(ErrorCode::InvalidFile, fmt::format("Cannot read the recovery file '{}': {}", file.File, scene.GetError()));
		AssetHandle handle = 0;
		if (!file.Scene.empty())
		{
			if (Result<AssetHandle> resolved = AssetManager::GetActive().ResolveReference(file.Scene, AssetType::Scene); resolved.IsOk())
				handle = *resolved;
		}
		static_cast<void>(PrefabInstance::UpdateAll(**scene));
		(*scene)->SetName(file.Scene.empty() ? std::string("Untitled") : AssetPath::GetStem(file.Scene));
		ReplaceEditScene(*scene, handle ? file.Scene : std::string(), handle);
		// The restored changes are not saved yet.
		m_SceneDirtyOverride = true;
		DeleteRecoveryFile(file);
		return std::nullopt;
	}

	void EditorContext::ListenToAssets()
	{
		if (const Ref<AssetManagerBase> previous = m_ListenedAssets.lock())
			previous->RemoveListener(m_AssetListener);
		const Ref<AssetManagerBase>& assets = AssetManager::GetActiveRef();
		m_ListenedAssets = assets;
		m_ChangedPrefabs.clear();
		if (!assets)
			return;
		const auto onEvent = [this](AssetEvent event, AssetHandle handle) {
			if (event != AssetEvent::Reloaded)
				return;
			const Ref<AssetManagerBase> manager = m_ListenedAssets.lock();
			Ref<Prefab> before = manager ? std::dynamic_pointer_cast<Prefab>(manager->GetReplacedAsset()) : nullptr;
			// Re-imported again before the scene was updated: the instances still are as before the first.
			const bool known = std::ranges::any_of(m_ChangedPrefabs, [handle](const auto& change) { return change.first == handle; });
			if (before && !known)
				m_ChangedPrefabs.emplace_back(handle, std::move(before));
		};
		m_AssetListener = assets->AddListener(onEvent);
	}

	void EditorContext::UpdateChangedPrefabs()
	{
		if (m_ChangedPrefabs.empty() || IsPlaying() || m_EditUndo.HasOpenTransaction())
			return;
		MP_PROFILE_FUNCTION();

		const std::vector<std::pair<AssetHandle, Ref<Prefab>>> changes = std::exchange(m_ChangedPrefabs, {});
		for (const auto& [handle, before] : changes)
		{
			const Ref<Prefab> prefab = AssetManager::GetAsset<Prefab>(handle);
			const std::vector<Entity> roots = PrefabInstance::FindRoots(*m_EditScene, handle);
			if (roots.empty() || !prefab || !prefab->GetRootEntity() || !before->GetRootEntity())
				continue;
			UndoTransaction& transaction = m_EditUndo.Begin("Update prefab instances", CommandOptions(), m_Selection.Get());
			for (Entity root : roots)
			{
				// An instance inside another one that was updated may be gone.
				if (!root.IsValid())
					continue;
				const PrefabInstance instance(root, before);
				PrefabInstance updated(root, prefab);
				// A file replaced by another prefab: its instances keep what they have.
				if (!instance.IsLinked() || !updated.IsLinked())
					continue;
				transaction.TouchEntitySubtree(*m_EditScene, root.GetUUID());
				for (Entity created : updated.Update(instance.CollectOverrides()).Created)
				{
					std::vector<Entity> stack = { created };
					while (!stack.empty())
					{
						const Entity entity = stack.back();
						stack.pop_back();
						transaction.MarkCreated(entity.GetUUID());
						const std::vector<Entity> children = entity.GetChildren();
						stack.insert(stack.end(), children.begin(), children.end());
					}
				}
			}
			m_EditUndo.Commit(*this);
		}
		m_Selection.Prune(*m_EditScene);
		m_StateVersion++;
	}

	void EditorContext::ForgetChangedPrefabs(AssetHandle prefab)
	{
		std::erase_if(m_ChangedPrefabs, [prefab](const auto& change) { return prefab == 0 || change.first == prefab; });
	}

	void EditorContext::DeleteRecoveryFile(const RecoveryFile& file)
	{
		const std::filesystem::path sceneFile = ProjectFile(GetProjectDirectory(), file.File);
		std::filesystem::path infoFile = sceneFile;
		infoFile.replace_extension(".json");
		std::error_code error;
		std::filesystem::remove(sceneFile, error);
		std::filesystem::remove(infoFile, error);
	}

	std::string_view PlayStateName(const EditorContext& editor)
	{
		switch (editor.GetPlayState())
		{
			case PlayState::Edit: return "edit";
			case PlayState::Playing: return editor.IsPaused() ? "paused" : "playing";
			case PlayState::Simulating: return editor.IsPaused() ? "simulatingPaused" : "simulating";
		}
		return "edit";
	}

}
