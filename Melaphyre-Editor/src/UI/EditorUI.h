#pragma once

#include "Editor/CommandQueue.h"
#include "Editor/EditorPreferences.h"
#include "Editor/EditorState.h"
#include "Editor/EditorUiService.h"
#include "UI/ShortcutRegistry.h"

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/UUID.h"

#include <imgui.h>
#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Melaphyre {

	class BuildPanel;
	class CommandRegistry;
	class ComponentPresenceCache;
	class ConsolePanel;
	class DebuggerPanel;
	class EditorContext;
	class EditorPanel;
	class EditorViewportService;
	class Event;
	class FileDialog;
	class GameViewPanel;
	class LayoutManager;
	class ProjectBrowserPanel;
	class ProjectLauncherPanel;
	struct AssetDropLookups;
	struct AssetDropPlan;
	class ThumbnailCache;

	// What the window system gives the editor UI; the windowed editor implements it on the ImGui layer
	// and the window, the headless UI harness with null textures.
	class IEditorUiHost
	{
	public:
		virtual ~IEditorUiHost() = default;

		// An ImTextureID for a texture drawn this frame (0 without a renderer: images are skipped).
		virtual ImTextureID RegisterTexture(nvrhi::ITexture* texture) = 0;
		// The last frame as drawn, read back (editor.screenshot).
		virtual Result<ViewportImage> CaptureFrame() = 0;
		// The style provider's inputs changed (UI scale, play-mode tint).
		virtual void RefreshStyle() = 0;
		// Hides and captures the cursor (camera fly, game cursor lock) or restores it.
		virtual void SetCursorCaptured(bool captured) = 0;
		virtual void RequestClose() = 0;
	};

	// The roles of the editor's fonts (Docs/Design/Editor.md §9.4); null entries fall back to the
	// default font.
	struct EditorFonts
	{
		ImFont* Regular = nullptr;
		ImFont* SemiBold = nullptr;
		ImFont* Bold = nullptr;
		ImFont* Mono = nullptr;
	};

	// Remote control activity for the status bar (RemoteControl.md §6.8).
	struct RemoteActivity
	{
		uint32_t Connections = 0;
		std::vector<std::string> RecentCommands; // newest last, at most 5
		uint64_t CommandCount = 0;               // remote commands run so far: a change starts the pulse
	};

	// The windowed editor's UI (Docs/Design/Editor.md): the main menu, toolbar and status bar, the dock
	// layout, every panel, shortcuts, file dialogs, prompts and notifications. Panels read EditorContext
	// and submit every change through the command registry: scene and asset edits are queued and run
	// after all panels drew (Flush at the end of Draw), selection changes run at once. Implements
	// IEditorUiService (editor.screenshot, editor.openWindow, editor.setLayout). Main thread only.
	class EditorUI final : public IEditorUiService
	{
	public:
		// `preferencesFile`: the user's Preferences.yaml (EditorPreferences::GetDefaultFile(); tests pass
		// a temporary file, empty keeps the preferences in memory). Needs the ImGui context it draws into
		// as the current one: it sets the editor's input behaviour there (ConfigureImGui).
		EditorUI(EditorContext& editor, CommandRegistry& commands, EditorViewportService* viewports, IEditorUiHost& host, EditorFonts fonts, std::filesystem::path preferencesFile);
		~EditorUI() override;

		EditorUI(const EditorUI&) = delete;
		EditorUI& operator=(const EditorUI&) = delete;

		// Per frame before drawing: console polling, notifications, autosave of view state and layout.
		void OnUpdate(float deltaTime);
		// The whole UI, inside an ImGui frame.
		void Draw();
		// Runs the commands the panels queued while drawing (Docs/Design/Editor.md §5.3), outside the ImGui
		// frame: at the start of the next update (and in the Lua debugger's stop loop), so game scripts a
		// command runs can stop in the debugger while the UI keeps drawing.
		void FlushCommands();
		// Window events: game input routing while the Game view owns input, file drops.
		void OnEvent(Event& event);
		// The project changed (open, create, close): saves the previous project's layout and view state,
		// loads the new one's.
		void OnProjectChanged();
		// Saves the project's layout and view state now (shutdown, project switch); preferences are saved
		// when they change.
		void SaveAll();
		// Quits like File > Exit (Docs/Design/Editor.md §4.2): play mode stops, unsaved changes are saved
		// or discarded through the prompt, then the host closes (IEditorUiHost::RequestClose).
		// Cancelling the prompt (or the Save As dialog of an untitled scene) keeps the editor open.
		// Runs nothing of the game itself (it is called from the window's close event, inside the
		// platform's event callback): play.stop is queued, and the quit goes on once play has ended, also
		// when the game was stopped in the Lua debugger.
		void RequestQuit();
		// Whether a quit waits for the person: its prompt or Save As dialog is open, or its save is queued.
		bool IsQuitPending() const { return m_QuitPending; }

		// --- For panels -------------------------------------------------------------------------------
		EditorContext& GetEditor() { return m_Editor; }
		CommandRegistry& GetCommands() { return m_Commands; }
		EditorViewportService* GetViewports() { return m_Viewports; }
		IEditorUiHost& GetHost() { return m_Host; }
		const EditorFonts& GetFonts() const { return m_Fonts; }
		EditorState& GetState() { return m_State; }
		EditorPreferences& GetPreferences() { return m_Preferences; }
		void SavePreferences();
		// Applies what changed in GetPreferences() since `previous` (the style, the Scene camera's fly
		// speed); the Preferences window calls it while an edit is in progress and saves when it ends.
		void ApplyPreferences(const EditorPreferences& previous);
		// Starts or stops the Lua debug adapter server as Preferences > Network says.
		void ApplyDebugAdapterPreference();
		ShortcutRegistry& GetShortcuts() { return m_Shortcuts; }
		FileDialog& GetFileDialog() { return *m_FileDialog; }
		ThumbnailCache* GetThumbnails() { return m_Thumbnails.get(); }
		CommandQueue& GetQueue() { return m_Queue; }
		double GetTime() const { return m_Time; }
		float GetDeltaTime() const { return m_DeltaTime; }

		// Runs a command now (selection, view state) and returns its result.
		CommandResult Execute(std::string_view name, const Json& params);
		// Runs a command now; failures are logged and notified.
		void Run(std::string_view name, const Json& params);
		// Queues a scene or asset edit for the end of the frame; `mergeKey` joins a merge session.
		void Enqueue(std::string name, Json params, std::string mergeKey = {}, CommandQueue::Completion completion = {});
		// A merge session for one continuous edit (a drag); End closes it after the queue flushed.
		std::string BeginMergeSession();
		void EndMergeSession(const std::string& key);
		// Selects entities (replacing the selection), or clears it.
		void SelectEntities(const std::vector<UUID>& entities, std::string_view mode = "replace");
		// The "2D Object" and "UI" create menus of the main menu and the Hierarchy. UI elements go under
		// `parent` when it is a canvas or a UI element, else into the scene's first canvas (ui.create).
		void DrawCreateUIMenus(UUID parent);
		// The ui.create parameters of those menus: the element is selected; `parent` is passed on only when
		// it can hold UI.
		Json MakeCreateUIParams(std::string_view kind, UUID parent) const;
		void SelectAssets(const std::vector<UUID>& assets);
		// Where the Create menus put new assets: the Project browser's folder, Assets while it searches.
		std::string GetAssetCreateFolder() const;

		// What dropping the dragged payload where the mouse is would do (Docs/Design/Editor.md §14.1): drop
		// targets set it in every frame a payload hovers them, drag sources show it in their tooltip under their
		// own line (DrawDropFeedback), so every target words its drops the same way, wherever the drag started.
		struct DropFeedback
		{
			std::string Actions;  // what releasing there does, one line per action
			std::string Refusals; // what cannot be dropped there and why, one line each

			bool CanDrop() const { return !Actions.empty(); }
		};
		void SetDropFeedback(DropFeedback feedback);
		// The feedback set in this frame or the last one (a target drawn after the source sets it a frame
		// late); nullopt when no target took the payload.
		std::optional<DropFeedback> GetDropFeedback() const;
		// The feedback in a drag source's tooltip, between BeginDragDropSource and EndDragDropSource.
		void DrawDropFeedback() const;
		// An asset drop's label (its actions and refusals) as the feedback.
		void SetDropFeedback(const AssetDropPlan& plan);
		// What drop plans looked up on disk during this drag (AssetDropContext::Lookups): emptied when no drag runs or
		// the scene changes.
		AssetDropLookups* GetDropLookups() { return m_DropLookups.get(); }
		// Queues what an asset drop does: one command, or one atomic batch (one undo entry); nothing when it
		// cannot drop. Failures are notified like every queued command's.
		void EnqueueDrop(const AssetDropPlan& plan);

		// Changes when the active scene object changes (Play/Stop, scene open): drag payloads from another
		// scene are refused.
		uint64_t GetSceneGeneration() const { return m_SceneGeneration; }
		// Flashes and scrolls to an entity in the Hierarchy (selection from the Scene view, object fields).
		void PingEntity(UUID entity);
		UUID GetPingedEntity() const { return m_PingEntity; }
		void PingAsset(UUID asset);
		UUID GetPingedAsset() const { return m_PingAsset; }
		bool IsPingActive() const;

		EditorPanel* FindPanel(std::string_view id);
		// Opens and focuses a panel by its ID (known IDs only).
		void ShowWindow(std::string_view id);
		// The cascade step of a utility window placed for the first time this frame: past every window that
		// floated last frame and every one placed before it (EditorPanel::GetDefaultFloatingSize).
		int TakeCascadeSlot() { return m_CascadeSlot++; }
		GameViewPanel* GetGameView() { return m_GameView; }
		void RequestAddComponentPopup() { m_AddComponentRequested = true; }
		bool ConsumeAddComponentRequest();
		// Edit > Rename and its shortcut (F2 by default): the focused Hierarchy or Project panel consumes
		// the request. It lasts this frame and the next (a menu click gives the panel its focus back a
		// frame later), then it is dropped: a panel focused later must not start renaming.
		void RequestRename();
		bool ConsumeRenameRequest();
		// Shows a script in the Debugger window at a line (double-click on a script or a console error).
		void ShowInDebugger(std::string script, int line);
		// A source location of a log line (double-click in the Console): a Lua script shows in the
		// Debugger window, other files (C# errors) open in the script editor.
		void OpenSourceLocation(const std::string& file, uint32_t line);
		DebuggerPanel* GetDebugger() { return m_Debugger; }
		// Opens a script in the external editor (Preferences > External Tools) at a line. Without a
		// configured editor, or when it is not found (a hint names the fix), the script opens with the
		// system's default program.
		void OpenScriptEditor(const std::filesystem::path& file, uint32_t line);
		// The external editor's arguments from the template: split at spaces (double quotes group), then
		// {file} and {line} are replaced in one pass, so a path with spaces stays one argument and a
		// placeholder inside the substituted path stays as it is. Without {file} the file comes last.
		static std::vector<std::string> BuildScriptEditorArguments(std::string_view argumentTemplate, const std::filesystem::path& file, uint32_t line);
		void OpenProjectDialog();
		void NewProjectDialog();
		// Opens a project at the end of the frame, after the unsaved-changes prompt. Success moves it to
		// the front of the recent projects; a failure is notified, for entries of that list with an
		// action that removes them.
		void OpenProject(std::string path, bool fromRecentList = false);
		// Save As; `then` runs once the scene was saved (not when the dialog is cancelled or saving fails).
		void SaveSceneAs(std::function<void()> then = {});
		// "Save changes?" before replacing the scene; runs `then` with the decision (not when cancelled).
		void PromptUnsavedChanges(std::function<void(std::string_view policy)> then);
		// The remote state for the status bar; a new command count starts the activity pulse.
		void SetRemoteActivity(RemoteActivity activity);
		// Whether a remote command ran within the last second of UI time (and activity is shown).
		bool HasRecentRemoteActivity() const;
		// The status bar showed background imports in its last frame.
		bool IsShowingImportProgress() const { return m_ImportsRunning; }
		bool IsRemotePaused() const { return m_RemotePaused; }
		// Global shortcuts skip the next frame: the Preferences window calls it every frame while it
		// captures keys for a shortcut.
		void SuspendGlobalShortcuts() { m_ShortcutsSuspended = true; }
		// The style's inputs: the play-mode tint while playing (white otherwise) and the UI scale
		// preference (multiplied by the monitor's content scale).
		ImVec4 GetStyleTint() const;
		float GetUiScalePreference() const { return m_Preferences.UiScale; }

		// Screen rectangles of buttons drawn in the last frame (tests click them): a decision of the
		// unsaved-changes prompt ("save", "discard", "cancel") and a notification's action.
		std::optional<std::pair<ImVec2, ImVec2>> GetPromptButtonRect(std::string_view decision) const;
		std::optional<std::pair<ImVec2, ImVec2>> GetNotificationActionRect(uint64_t notification, size_t action) const;
		// The toolbar's play controls ("play", "pause", "step").
		std::optional<std::pair<ImVec2, ImVec2>> GetToolbarButtonRect(std::string_view id) const;
		// An item of the main menu's Assets and Component menus drawn in the last frame (tests click them and
		// read their state; the other menus are not recorded). A Component item's tooltip is recorded only while
		// it shows (the mouse rested on the item; EditorMenuUiTests' HoveredTooltip). Paths are the menus' and
		// items' texts:
		// "Assets", "Assets/Create", "Assets/Create/Material", "Component", "Component/Animation",
		// "Component/Animation/Animator".
		struct MenuItemRecord
		{
			ImVec2 Min;
			ImVec2 Max;
			bool Enabled = true;
			bool Checked = false;
			std::string Tooltip;
		};
		std::optional<MenuItemRecord> GetMenuItem(std::string_view path) const;

		// --- Cursor capture ---------------------------------------------------------------------------
		// What hides and captures the cursor: the Scene view's right-button look and the game's cursor lock.
		enum class CursorClient : uint8_t
		{
			SceneCamera = 0,
			Game
		};
		// The cursor stays captured while any client holds it; the host hears only when that changes, so
		// one client never frees another's capture. During the game's lock ImGui also ignores the mouse
		// (ImGuiConfigFlags_NoMouse, Docs/Design/Editor.md §16.2), and during any capture the mouse
		// buttons and wheel are claimed each frame (ClaimCapturedMouse): the hidden, unbounded cursor must
		// not click, focus or scroll other windows.
		void SetCursorCapture(CursorClient client, bool captured);
		bool IsCursorCapturedBy(CursorClient client) const;
		bool IsCursorCaptured() const { return m_CursorClients != 0; }

		// A popup that stands for one of Unity's tool windows (the Inspector's colour picker): a left press
		// outside it closes it and still reaches what it was aimed at, so a Project browser tile pressed with
		// the picker open starts its drag. ImGui spends such a press on closing the popup (an open popup
		// leaves every other window unhoverable), which made the first drag after a colour change do nothing
		// at all. Mark the popup in every frame it is open (by the ID OpenPopup and BeginPopup use).
		void SetClickThroughPopup(ImGuiID popup);

		// --- IEditorUiService -------------------------------------------------------------------------
		Result<ViewportImage> CaptureWindow() override;
		Result<void> OpenWindow(std::string_view window, bool focus) override;
		Result<void> SetLayout(std::string_view name) override;
		std::vector<std::string> GetLayoutNames() const override;
	private:
		// The editor's input behaviour in an ImGui context, Unity's where ImGui's defaults differ: a click
		// without moving the mouse types into a number (drag) field with its value selected (Enter or Tab
		// applies, Escape cancels; dragging still scrubs), and windows move only by their title bars.
		static void ConfigureImGui(ImGuiIO& io);
		void RegisterShortcuts();
		void DrawMainMenu();
		// Records the last item for GetMenuItem.
		void RecordMenuItem(std::string_view path, bool enabled, bool checked = false, std::string tooltip = {});
		void DrawToolbar();
		void DrawStatusBar();
		// Background imports (Docs/Design/AssetPipeline.md §3.4): files left and a progress bar.
		void DrawImportProgress();
		void DrawNotifications();
		void DrawPrompts();
		void DrawAbout();
		void DrawCreateEntityMenu(UUID parent);
		void OnPlayStateChanged();
		void LoadProjectState();
		void SaveProjectState();
		void TrackSceneGeneration();
		// Called before anything draws: see SetCursorCapture.
		void ClaimCapturedMouse();
		// Called before anything draws: see SetClickThroughPopup.
		void PassClickThroughPopup();
		// The dock layout of the loaded project (`force`: also when ImGui saw no change).
		void SaveLayout(bool force);
		// A modal is up (a prompt, the file dialog, About, a panel's modal popup): global shortcuts wait.
		bool IsModalOpen() const;
		// project.open / project.create at the end of the frame; the completion updates the recent
		// projects or reports the failure.
		void EnqueueProjectCommand(std::string command, Json params, std::string path, bool fromRecentList);
		// Commands for menus and shortcuts.
		void NewScene();
		void OpenSceneDialog();
		void SaveScene();
		// Queued, like every UI action that can run game scripts: they run between frames, where the game
		// may stop in the Lua debugger (never inside the UI frame).
		void TogglePlay();
		void TogglePause();
		void Step();
		// The unsaved-changes prompt of a quit, once play mode has ended.
		void PromptQuit();
		void DuplicateSelection();
		void DeleteSelection();
		void CopySelection();
		void PasteClipboard();
		void FrameSelection();
		void CreateEntity(std::string_view preset, UUID parent);
		void MoveSelectionToView();
		void AlignSelectionWithView();
		void ToggleActiveState();
	private:
		EditorContext& m_Editor;
		CommandRegistry& m_Commands;
		EditorViewportService* m_Viewports = nullptr;
		IEditorUiHost& m_Host;
		EditorFonts m_Fonts;

		EditorPreferences m_Preferences;
		std::filesystem::path m_PreferencesFile;
		EditorState m_State;
		ShortcutRegistry m_Shortcuts;
		CommandQueue m_Queue;
		std::vector<std::string> m_MergeKeysToClose;
		uint64_t m_NextMergeKey = 1;
		Scope<FileDialog> m_FileDialog;
		Scope<LayoutManager> m_Layout;
		Scope<ThumbnailCache> m_Thumbnails;

		std::vector<Scope<EditorPanel>> m_Panels;
		int m_CascadeSlot = 0;
		GameViewPanel* m_GameView = nullptr;
		ConsolePanel* m_Console = nullptr;
		DebuggerPanel* m_Debugger = nullptr;
		ProjectBrowserPanel* m_Browser = nullptr;
		BuildPanel* m_Build = nullptr;
		Scope<ProjectLauncherPanel> m_Launcher;

		// Seconds since the UI started (double: a float stops advancing after days).
		double m_Time = 0.0;
		// The "script editor not found" hint is shown once per session.
		bool m_ScriptEditorHintShown = false;
		float m_DeltaTime = 1.0f / 60.0f;
		uint64_t m_SceneGeneration = 1;
		const void* m_LastActiveScene = nullptr;
		bool m_WasPlaying = false;
		std::filesystem::path m_LoadedProject;
		float m_StateSaveTimer = 0.0f;

		DropFeedback m_DropFeedback;
		Scope<AssetDropLookups> m_DropLookups;
		uint64_t m_DropLookupsVersion = 0; // the undo and state versions they were made at
		int m_DropFeedbackFrame = -1; // the ImGui frame that set it
		UUID m_PingEntity = 0;
		UUID m_PingAsset = 0;
		double m_PingTime = -10.0;
		bool m_AddComponentRequested = false;
		int m_RenameRequestFrame = -1; // ImGui frame of the rename request; -1: none
		std::string m_Clipboard; // entity.copy YAML

		struct UnsavedPrompt
		{
			std::function<void(std::string_view policy)> Then;
		};
		std::optional<UnsavedPrompt> m_UnsavedPrompt;
		bool m_UnsavedPromptOpen = false;
		bool m_ShowAbout = false;
		bool m_QuitPending = false;
		bool m_QuitAfterPlay = false; // a quit waits for its queued play.stop to end play mode
		bool m_ShortcutsSuspended = false;
		using ButtonRect = std::pair<ImVec2, ImVec2>;
		std::map<std::string, ButtonRect, std::less<>> m_PromptButtons;
		std::map<std::pair<uint64_t, size_t>, ButtonRect> m_NotificationButtons;
		std::map<std::string, ButtonRect, std::less<>> m_ToolbarButtons;
		struct RecordedMenuItem
		{
			MenuItemRecord Item;
			int Frame = -1; // the ImGui frame that drew it
		};
		std::map<std::string, RecordedMenuItem, std::less<>> m_MenuItems;
		int m_MenuFrame = -1; // the ImGui frame of the last main menu
		Scope<ComponentPresenceCache> m_ComponentMenuPresence; // the Component menu's

		RemoteActivity m_Remote;
		double m_RemoteCommandTime = -1000.0; // m_Time of the last remote command seen
		bool m_RemotePaused = false;
		// Imports completed when the current run of background imports began (the progress bar's zero).
		uint64_t m_ImportProgressStart = 0;
		bool m_ImportsRunning = false;
		uint32_t m_CursorClients = 0; // a bit per CursorClient holding the capture
		// SetClickThroughPopup's popups: marked this frame, and those of the last frame (read before anything draws).
		std::vector<ImGuiID> m_ClickThroughMarked;
		std::vector<ImGuiID> m_ClickThroughPopups;
	};

}
