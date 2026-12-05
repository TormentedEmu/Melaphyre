#pragma once

#include "Commands/CommandError.h"
#include "Editor/EditorSelection.h"
#include "Editor/PlayInput.h"
#include "Editor/UndoSystem.h"

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Timestep.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class EditorAssetManager;
	class IHttpClient;
	class IViewportService;
	class Project;
	class Scene;
	class ScriptSystem;

	enum class EditorMode
	{
		Gui = 0,
		Headless
	};

	enum class PlayState
	{
		Edit = 0,
		Playing,
		Simulating // physics without scripts
	};

	enum class SceneTemplate
	{
		Empty = 0,
		Basic // camera, directional light, sky light, post-processing
	};

	enum class ProjectTemplate
	{
		Empty = 0,  // one empty scene
		Starter3D   // one Basic scene
	};

	// What to do with unsaved changes when a command would discard them.
	enum class UnsavedChangesPolicy
	{
		Error = 0,
		Save,
		Discard
	};

	struct RecoveryFile
	{
		std::string Scene;   // project-relative path of the scene ("" for an untitled scene)
		std::string File;    // project-relative path of the recovery file
		std::string SavedAt; // ISO 8601
	};

	// A request to end the editor, made by editor.quit and handled by the application layer after
	// the current frame (so the response can be sent first).
	struct QuitRequest
	{
		bool WriteRecovery = false; // forced quit with unsaved changes
	};

	// The editor's state without any UI (Docs/Design/Editor.md §4): the open project and scene, the
	// selection, undo, and the play-mode state machine. The command handlers, the future UI panels
	// and the tests all work through it. Main thread only.
	class EditorContext
	{
	public:
		explicit EditorContext(EditorMode mode = EditorMode::Headless);
		~EditorContext();

		EditorContext(const EditorContext&) = delete;
		EditorContext& operator=(const EditorContext&) = delete;

		EditorMode GetMode() const { return m_Mode; }

		// --- Project ------------------------------------------------------------------------
		// Opens the project at `path` (its folder or .mproj file): activates it, scans its assets and
		// opens its start scene (or an empty scene). Closes the current project first.
		std::optional<CommandError> OpenProject(const std::filesystem::path& path);
		// Creates a project in `directory` (which must not contain one yet) from a template and opens it.
		std::optional<CommandError> CreateProject(const std::filesystem::path& directory, const std::string& name, ProjectTemplate projectTemplate);
		void CloseProject();
		bool HasProject() const { return m_Project != nullptr; }
		const Ref<Project>& GetProject() const { return m_Project; }
		std::filesystem::path GetProjectDirectory() const;
		// The editor's asset database, or null without a project.
		EditorAssetManager* GetAssetManager() const;
		// Writes the project settings file.
		std::optional<CommandError> SaveProjectSettings();
		// Applies project settings that live outside the .mproj (none yet; physics reads them live).
		void OnProjectSettingsChanged();

		// --- Scenes -------------------------------------------------------------------------
		// The scene being edited (also while playing: the runtime scene is a copy).
		Scene& GetEditScene() { return *m_EditScene; }
		const Scene& GetEditScene() const { return *m_EditScene; }
		// The scene commands act on: the runtime scene while playing, else the edit scene.
		Scene& GetActiveScene();
		const Scene& GetActiveScene() const;
		// Project-relative path of the open scene, "" while it was never saved.
		const std::string& GetScenePath() const { return m_ScenePath; }
		AssetHandle GetSceneHandle() const { return m_SceneHandle; }

		void NewScene(SceneTemplate sceneTemplate);
		std::optional<CommandError> OpenScene(AssetHandle scene);
		// Saves the edit scene to `path` (project-relative; empty: its current path) and registers it.
		std::optional<CommandError> SaveScene(const std::string& path);
		bool IsSceneDirty() const;
		// Handles unsaved changes before a command replaces the scene or project.
		std::optional<CommandError> ResolveUnsavedChanges(UnsavedChangesPolicy policy);
		// Fills a scene from a template (Basic: camera, light, sky, post-processing).
		static void PopulateScene(Scene& scene, SceneTemplate sceneTemplate);
		// A Lua state bound to the edit scene (lua.exec in edit mode); recreated with the scene.
		ScriptSystem& GetEditScripts();

		// --- Selection and undo ---------------------------------------------------------------
		EditorSelection& GetSelection() { return m_Selection; }
		const EditorSelection& GetSelection() const { return m_Selection; }
		// The undo history of the active scene (a separate one while playing).
		UndoSystem& GetUndo() { return IsPlaying() ? m_PlayUndo : m_EditUndo; }
		UndoSystem& GetEditUndo() { return m_EditUndo; }

		// --- Play mode (Docs/Design/Editor.md §8) ------------------------------------------------
		PlayState GetPlayState() const { return m_PlayState; }
		bool IsPlaying() const { return m_PlayState != PlayState::Edit; }
		bool IsPaused() const;
		// Copies the edit scene and starts it (scripts and physics, or physics only).
		std::optional<CommandError> StartPlay(bool simulate, bool paused);
		// Ends play mode; the edit scene is exactly as before Play.
		std::optional<CommandError> StopPlay();
		void SetPaused(bool paused);
		// Pauses, then runs `frames` frames back to back, each one fixed step long.
		void StepFrames(uint32_t frames);
		// One editor frame: runs a play frame unless paused. Headless editors always advance by the
		// fixed step (deterministic); the GUI passes the real frame time.
		void Update(Timestep timestep);
		// Frames run since Play started, and the scene's play time.
		uint64_t GetPlayFrame() const { return m_PlayFrame; }
		double GetPlayTime() const;
		float GetFixedTimestep() const;
		PlayInput& GetPlayInput() { return m_PlayInput; }
		// Schedules injected input `frameOffset` frames after the next frame; returns that frame.
		uint64_t ScheduleInput(const InjectedInput& input, uint64_t frameOffset = 0);
		// Stops play mode if a script called Application.Quit() outside a frame (lua.exec, a
		// play.wait condition); returns whether it did. The registry calls it after each top-level
		// command.
		bool HandleScriptStopRequest();
		bool IsScriptStopRequested() const { return m_StopRequestedByScript && IsPlaying(); }

		// While alive in play mode, scripts read the game's injected input (as during frames) —
		// commands that run game code between frames use it. Outside play mode it does nothing.
		class GameInputScope
		{
		public:
			explicit GameInputScope(EditorContext& editor);
			~GameInputScope();

			GameInputScope(const GameInputScope&) = delete;
			GameInputScope& operator=(const GameInputScope&) = delete;
		private:
			InputState* m_Previous = nullptr;
			bool m_Active = false;
		};

		// Called with a project's folder before it opens; an error stops the opening (remote control
		// uses it to take the project lock first, so two editors never share a project).
		using ProjectGuard = std::function<std::optional<CommandError>(const std::filesystem::path& projectDirectory)>;
		void SetProjectGuard(ProjectGuard guard) { m_ProjectGuard = std::move(guard); }

		// --- Services -------------------------------------------------------------------------
		void SetViewportService(IViewportService* service) { m_Viewport = service; }
		IViewportService* GetViewportService() const { return m_Viewport; }
		// The HTTP client of the Poly Haven commands (tests install a fake one).
		void SetHttpClient(Ref<IHttpClient> client);
		IHttpClient& GetHttpClient();
		// Where downloaded catalogues are cached (default: <user data>/Cache/PolyHaven).
		void SetCacheDirectory(std::filesystem::path directory) { m_CacheDirectory = std::move(directory); }
		std::filesystem::path GetCacheDirectory() const;

		// --- Quit and recovery ------------------------------------------------------------------
		void RequestQuit(QuitRequest request) { m_QuitRequest = request; }
		const std::optional<QuitRequest>& GetQuitRequest() const { return m_QuitRequest; }
		// Writes Library/Recovery/<scene>.scene for an unsaved scene (forced quit, idle timeout,
		// parent exit). No effect for a clean scene.
		void WriteRecoveryFile();
		std::vector<RecoveryFile> ListRecoveryFiles() const;
		std::optional<CommandError> RestoreRecoveryFile(const RecoveryFile& file);
		void DeleteRecoveryFile(const RecoveryFile& file);

		// Bumped by every change of the scene structure, selection, play state or project, so callers
		// can cache derived data.
		uint64_t GetStateVersion() const { return m_StateVersion; }
		void BumpStateVersion() { m_StateVersion++; }
	private:
		void ReplaceEditScene(Ref<Scene> scene, std::string path, AssetHandle handle);
		void RunPlayFrame(float deltaTime);
		void ConnectScriptQuitHandler();
	private:
		EditorMode m_Mode;
		Ref<Project> m_Project;
		Ref<Scene> m_EditScene;
		Ref<Scene> m_RuntimeScene;
		Scope<ScriptSystem> m_EditScripts; // bound to m_EditScene
		std::string m_ScenePath;
		AssetHandle m_SceneHandle = 0;
		bool m_SceneDirtyOverride = false; // changes without undo entries (a restored recovery file)

		EditorSelection m_Selection;
		SelectionState m_SelectionBeforePlay;
		UndoSystem m_EditUndo;
		UndoSystem m_PlayUndo;

		PlayState m_PlayState = PlayState::Edit;
		uint64_t m_PlayFrame = 0;
		PlayInput m_PlayInput;
		bool m_StopRequestedByScript = false;

		ProjectGuard m_ProjectGuard;
		IViewportService* m_Viewport = nullptr;
		Ref<IHttpClient> m_HttpClient;
		std::filesystem::path m_CacheDirectory;
		std::optional<QuitRequest> m_QuitRequest;
		uint64_t m_StateVersion = 0;
	};

	std::string_view PlayStateName(const EditorContext& editor);

}
