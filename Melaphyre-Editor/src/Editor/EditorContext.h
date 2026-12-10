#pragma once

#include "Commands/CommandError.h"
#include "Editor/EditorSelection.h"
#include "Editor/NotificationCenter.h"
#include "Editor/PlayInput.h"
#include "Editor/ProfilerSession.h"
#include "Editor/UndoSystem.h"

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Audio/AudioEngine.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Timestep.h"
#include "Melaphyre/Particles/ParticlePreview.h"
#include "Melaphyre/Scripting/ScriptEngine.h"

#include <glm/glm.hpp>

#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	class AssetManagerBase;
	class EditorAssetManager;
	class EditorDebugger;
	struct DebugRunResult;
	class IEditorUiService;
	class IHttpClient;
	class IViewportService;
	class Prefab;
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
		Empty = 0,    // one empty scene
		Starter3D,    // one Basic scene
		Platformer3D  // a small playable level (Resources/Editor/Templates/3DPlatformer)
	};

	// The templates' names in commands and on the command line, and what a menu says about them.
	struct ProjectTemplateInfo
	{
		ProjectTemplate Template;
		const char* Name;
		const char* Label;
	};

	inline constexpr std::array<ProjectTemplateInfo, 3> ProjectTemplates = { {
		{ ProjectTemplate::Empty, "Empty", "Empty" },
		{ ProjectTemplate::Starter3D, "3DStarter", "3D Starter (camera, light, sky)" },
		{ ProjectTemplate::Platformer3D, "3DPlatformer", "3D Platformer (a playable level)" },
	} };

	std::vector<std::string> GetProjectTemplateNames();
	std::optional<ProjectTemplate> ProjectTemplateFromString(std::string_view name);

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

	// An Animator posed in edit mode (animation.preview; Docs/Design/Animation.md §9): view state, never
	// saved or undone.
	struct AnimationPreviewState
	{
		UUID Entity = 0;
		std::string State; // empty: the controller's default state
		float Time = 0.0f; // seconds into the state
		bool Playing = false;
	};

	// The most frames one debug run steps (with only a time limit, at the fixed step).
	inline constexpr uint64_t MaxDebugRunFrames = 1000000;

	// Frames the debug.* commands ask for: run back to back until the game stops in the debugger, the
	// frames or the game time are used up, or play ends.
	struct DebugRunRequest
	{
		uint64_t Frames = 0;  // 0: no frame limit (Seconds bounds the run)
		double Seconds = 0.0; // game time; 0: no time limit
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
		// Why no project named `name` can be created in `directory` (AlreadyExists: a file or a folder that
		// is not empty; InvalidValue: a name a project file cannot have); nullopt when it can. Also for
		// tools that create projects through a new editor (the CLI's `melaphyre new`).
		static std::optional<CommandError> CheckNewProject(const std::filesystem::path& directory, std::string_view name);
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
		// fixed step (deterministic); the GUI passes the real frame time. A paused play scene's network
		// session still answers its peers (NetworkSystem::KeepAlive).
		void Update(Timestep timestep);
		// Whether the play scene has a network session (a paused headless editor then wakes often).
		bool HasNetworkSession() const;
		// Frames run since Play started, and the scene's play time.
		uint64_t GetPlayFrame() const { return m_PlayFrame; }
		double GetPlayTime() const;
		float GetFixedTimestep() const;
		PlayInput& GetPlayInput() { return m_PlayInput; }
		// Schedules injected input `frameOffset` frames after the next frame; returns that frame.
		uint64_t ScheduleInput(const InjectedInput& input, uint64_t frameOffset = 0);
		// Handles what game scripts asked for outside a frame (lua.exec, a play.wait condition):
		// Application.Quit() stops play mode, Scene.Load switches the play scene. Returns whether play
		// mode stopped. The registry calls it after each top-level command.
		bool HandleScriptStopRequest();
		bool IsScriptStopRequested() const { return m_StopRequestedByScript && IsPlaying(); }
		// How the last play session ended; nullopt while playing and before the first.
		struct PlayEnd
		{
			bool Quit = false;    // the game called Application.Quit (otherwise it was stopped)
			int32_t ExitCode = 0; // its argument
			double Time = 0.0;    // game time
		};
		const std::optional<PlayEnd>& GetPlayEnd() const { return m_PlayEnd; }
		// The scene a Scene.Load call asked for, switched to after the current frame (0: none).
		AssetHandle GetPendingSceneLoad() const { return m_PendingSceneLoad ? m_PendingSceneLoad->Scene : AssetHandle(0); }

		// --- Lua debugger (Docs/Design/LuaDebugger.md §7) ---------------------------------------------
		EditorDebugger& GetDebugger() { return *m_Debugger; }
		// Game scripts are on the stack (the debugger stopped the game, or a command runs its code): play
		// cannot stop or switch scenes now. StopPlay() then ends those scripts first (the debugger's abort)
		// and play stops as soon as they have unwound.
		bool IsGameCodeRunning() const;
		bool IsStopPlayPending() const { return m_StopRequestedByDebugger && IsPlaying(); }
		// Frames for a debug.* command that waits: run by the next Update(), back to back.
		void RequestDebugRun(const DebugRunRequest& request) { m_DebugRun = request; }
		void CancelDebugRun() { m_DebugRun.reset(); }
		bool HasDebugRun() const { return m_DebugRun.has_value(); }
		// Runs the frames now (between frames only: never while game code runs). Pauses for the run and
		// resumes afterwards if the game was running.
		DebugRunResult RunDebugFrames(const DebugRunRequest& request);
		// While the game is stopped: other game processes keep their connection (NetworkSystem::KeepAlive).
		void KeepAliveWhileStopped();

		// --- Animation preview (edit mode) ----------------------------------------------------
		// Sets or clears the posed Animator; play mode and scene changes clear it.
		void SetAnimationPreview(std::optional<AnimationPreviewState> preview);
		const std::optional<AnimationPreviewState>& GetAnimationPreview() const { return m_AnimationPreview; }
		// Poses the previewed Animator in `scene` (the edit scene, after its world transforms were
		// updated); ends the preview when the entity or its controller went away.
		void ApplyAnimationPreview(Scene& scene);
		// An entity's world matrix as the views show it: in edit mode bones, and what is attached to them, stand
		// where the pose puts them (since the last ApplyAnimationPreview).
		glm::mat4 GetShownWorldTransform(Entity entity) const;
		// The edit-mode particle preview (Docs/Design/Particles.md §7.2): the selected particle systems and
		// those started by particles.* simulate with the editor's frames, without changing the scene.
		ParticlePreview& GetParticlePreview() { return m_ParticlePreview; }

		// --- Play host: what the game sees of the editor (Docs/Design/Editor.md §16) ------------
		// The Game view's size in pixels: what scripts see as Screen.width/height (and the pixels of
		// Input.mousePosition) while playing, and the default size of Game view screenshots. 0 x 0:
		// the project's player resolution.
		void SetGameViewSize(uint32_t width, uint32_t height);
		// The size in effect (never 0).
		glm::uvec2 GetGameViewSize() const;
		// The size without one set: the project's player resolution, else 1280 x 720.
		glm::uvec2 GetDefaultGameViewSize() const;
		// Receives the cursor state game scripts ask for (Screen.cursorVisible, cursorLockMode) while
		// playing, and the default state when play stops. The GUI's Game view applies it to the window.
		using CursorListener = std::function<void(const CursorState&)>;
		void SetCursorListener(CursorListener listener) { m_CursorListener = std::move(listener); }
		const CursorState& GetGameCursor() const { return m_GameCursor; }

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
		// Toasts for the person at the editor (logged too; the headless editor only logs).
		NotificationCenter& GetNotifications() { return m_Notifications; }
		// The Profiler panel's view and stepped captures (Docs/Design/Profiler.md §8).
		ProfilerSession& GetProfilerSession() { return m_ProfilerSession; }
		void SetViewportService(IViewportService* service) { m_Viewport = service; }
		IViewportService* GetViewportService() const { return m_Viewport; }
		// The windowed editor's UI (GUI-only commands); null in the headless editor.
		void SetUiService(IEditorUiService* service) { m_Ui = service; }
		IEditorUiService* GetUiService() const { return m_Ui; }
		// The HTTP client of the Poly Haven commands (tests install a fake one).
		void SetHttpClient(Ref<IHttpClient> client);
		IHttpClient& GetHttpClient();
		// Where downloaded catalogues are cached (default: <user data>/Cache/PolyHaven).
		void SetCacheDirectory(std::filesystem::path directory) { m_CacheDirectory = std::move(directory); }
		std::filesystem::path GetCacheDirectory() const;

		// The executable of the last successful build.export of this session (build.run's default).
		const std::filesystem::path& GetLastExportExecutable() const { return m_LastExportExecutable; }
		void SetLastExportExecutable(std::filesystem::path executable) { m_LastExportExecutable = std::move(executable); }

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

		// --- Prefabs ----------------------------------------------------------------------------
		// Updates the edit scene's instances of prefabs that were re-imported (edited outside the editor,
		// written by asset.write), as one undo step. Waits while the game plays or a command runs.
		void UpdateChangedPrefabs();
		// Forgets the re-imports waiting for that, of one prefab or all: whoever caused them has brought
		// the scene up to date (prefab.apply, undo).
		void ForgetChangedPrefabs(AssetHandle prefab = 0);
	private:
		void ListenToAssets();
		void ReplaceEditScene(Ref<Scene> scene, std::string path, AssetHandle handle);
		void RunPlayFrame(float deltaTime);
		void ConnectScriptQuitHandler();
		void LoadProjectPlugins();
		// The ScriptEngine host services of play mode, installed by StartPlay and removed by StopPlay.
		void InstallPlayHost();
		void RemovePlayHost();
		void ApplyScreenSize();
		Result<void> RequestPlaySceneLoad(const SceneLoadRequest& request);
		// Switches the play scene to a pending Scene.Load request (between frames only).
		void ApplyPendingSceneLoad();
	private:
		EditorMode m_Mode;
		// Play frames advance an offline audio engine (RunPlayFrame): play.step and play.wait run many
		// frames in one application frame, so the application's frames cannot.
		AudioGameClock m_AudioClock;
		Ref<Project> m_Project;
		Ref<Scene> m_EditScene;
		Ref<Scene> m_RuntimeScene;
		Scope<ScriptSystem> m_EditScripts; // bound to m_EditScene
		std::string m_ScenePath;
		AssetHandle m_SceneHandle = 0;
		bool m_SceneDirtyOverride = false; // changes without undo entries (a restored recovery file)

		// Re-imported prefabs whose instances in the edit scene are not updated yet, as they were before.
		std::vector<std::pair<AssetHandle, Ref<Prefab>>> m_ChangedPrefabs;
		std::weak_ptr<AssetManagerBase> m_ListenedAssets;
		uint64_t m_AssetListener = 0;

		EditorSelection m_Selection;
		SelectionState m_SelectionBeforePlay;
		UndoSystem m_EditUndo;
		UndoSystem m_PlayUndo;

		PlayState m_PlayState = PlayState::Edit;
		uint64_t m_PlayFrame = 0;
		PlayInput m_PlayInput;
		bool m_StopRequestedByScript = false;
		int32_t m_QuitExitCode = 0; // of the Application.Quit() that requested it
		std::optional<PlayEnd> m_PlayEnd;
		std::optional<SceneLoadRequest> m_PendingSceneLoad;
		bool m_StopRequestedByDebugger = false; // play.stop while scripts were on the stack
		bool m_StoppingPlay = false;
		std::optional<DebugRunRequest> m_DebugRun;
		Scope<EditorDebugger> m_Debugger;
		glm::uvec2 m_GameViewSize = glm::uvec2(0);
		CursorState m_GameCursor;
		CursorListener m_CursorListener;

		NotificationCenter m_Notifications;
		ProfilerSession m_ProfilerSession{ *this };
		ProjectGuard m_ProjectGuard;
		IViewportService* m_Viewport = nullptr;
		IEditorUiService* m_Ui = nullptr;
		Ref<IHttpClient> m_HttpClient;
		std::filesystem::path m_CacheDirectory;
		std::optional<QuitRequest> m_QuitRequest;
		std::filesystem::path m_LastExportExecutable;
		uint64_t m_StateVersion = 0;
		std::optional<AnimationPreviewState> m_AnimationPreview;
		std::unordered_set<UUID> m_PosedAnimators; // the edit scene's, as of the last ApplyAnimationPreview
		ParticlePreview m_ParticlePreview;
	};

	std::string_view PlayStateName(const EditorContext& editor);

}
