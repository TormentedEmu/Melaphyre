#include "EditorUI.h"

#include "Commands/CommandRegistry.h"
#include "Editor/EditorContext.h"
#include "Editor/EditorDebugger.h"

#include "Melaphyre/Scripting/Debug/LuaDebugger.h"
#include "Panels/BuildPanel.h"
#include "Panels/ConsolePanel.h"
#include "Panels/DebuggerPanel.h"
#include "Panels/GameViewPanel.h"
#include "Panels/HierarchyPanel.h"
#include "Panels/InspectorPanel.h"
#include "Panels/LightingPanel.h"
#include "Panels/Models/AssetDropModel.h"
#include "Panels/Models/HierarchyModel.h"
#include "Panels/Models/InspectorModel.h"
#include "Panels/Models/ProjectBrowserModel.h"
#include "Panels/PolyHavenPanel.h"
#include "Panels/PreferencesPanel.h"
#include "Panels/ProfilerPanel.h"
#include "Panels/ProjectBrowserPanel.h"
#include "Panels/ProjectLauncherPanel.h"
#include "Panels/ProjectSettingsPanel.h"
#include "Panels/SceneViewPanel.h"
#include "Panels/ShortcutsPanel.h"
#include "Panels/UndoHistoryPanel.h"
#include "Thumbnails/ThumbnailCache.h"
#include "UI/FileDialog.h"
#include "UI/Icons.h"
#include "UI/LayoutManager.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"
#include "Viewport/EditorViewportService.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Events/ApplicationEvent.h"
#include "Melaphyre/Events/Event.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIComponents.h"

#include <ImGuizmo.h>
#include <imgui_internal.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <deque>
#include <system_error>

namespace Melaphyre {

	namespace {

		constexpr float StateSaveInterval = 3.0f;
		constexpr float PingSeconds = 1.0f;
		constexpr float RemotePulseSeconds = 1.0f;

		std::string IdText(UUID id)
		{
			return std::to_string(static_cast<uint64_t>(id));
		}

		// An entity or asset ID as commands write it (decimal text); nullopt for anything else.
		std::optional<UUID> ParseId(std::string_view text)
		{
			uint64_t value = 0;
			const char* end = text.data() + text.size();
			const auto [last, error] = std::from_chars(text.data(), end, value);
			if (error != std::errc() || last != end || value == 0)
				return std::nullopt;
			return UUID(value);
		}

		// Files the editor opens with the system's default program when no script editor is set: only
		// scripts (the shell would run program files).
		bool IsScriptFile(const std::filesystem::path& file)
		{
			std::string extension = FileSystem::ToUTF8(file.extension());
			std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return extension == ".lua" || extension == ".cs";
		}

		Json IdArray(const std::vector<UUID>& ids)
		{
			Json array = Json::array();
			for (UUID id : ids)
				array.push_back(IdText(id));
			return array;
		}

		Json Vector(const glm::vec3& value)
		{
			return Json::array({ JsonUtils::Number(value.x), JsonUtils::Number(value.y), JsonUtils::Number(value.z) });
		}

		// The project-relative path of a file inside the project ('/' separators), or empty.
		std::string ToProjectPath(const std::filesystem::path& projectDirectory, const std::filesystem::path& file)
		{
			std::error_code error;
			const std::filesystem::path relative = std::filesystem::relative(file, projectDirectory, error);
			if (error || relative.empty() || *relative.begin() == "..")
				return {};
			return AssetPath::ToGenericUTF8(relative);
		}

		// A toolbar button that keeps the toolbar's flat look.
		bool ToolbarIcon(const char* id, const char* icon, bool active, const char* tooltip, bool enabled = true)
		{
			ImGui::BeginDisabled(!enabled);
			const float size = ImGui::GetFrameHeight() * 1.05f;
			const bool pressed = Widgets::IconButton(id, icon, active, tooltip, ImVec2(size * 1.15f, size));
			ImGui::EndDisabled();
			if (!enabled && tooltip)
				ImGui::SetItemTooltip("%s", tooltip);
			return pressed;
		}

	}

	EditorUI::EditorUI(EditorContext& editor, CommandRegistry& commands, EditorViewportService* viewports, IEditorUiHost& host, EditorFonts fonts, std::filesystem::path preferencesFile)
		: m_Editor(editor), m_Commands(commands), m_Viewports(viewports), m_Host(host), m_Fonts(fonts), m_PreferencesFile(std::move(preferencesFile)), m_DropLookups(CreateScope<AssetDropLookups>()), m_ComponentMenuPresence(CreateScope<ComponentPresenceCache>())
	{
		ConfigureImGui(ImGui::GetIO());
		m_Preferences = EditorPreferences::Load(m_PreferencesFile);
		RegisterShortcuts();
		for (const std::string& warning : m_Shortcuts.LoadOverrides(m_Preferences.Shortcuts))
			MP_WARN("Preferences: {}", warning);

		m_FileDialog = CreateScope<FileDialog>();
		if (viewports)
			m_Thumbnails = CreateScope<ThumbnailCache>();
		m_Panels.push_back(CreateScope<SceneViewPanel>(*this));
		auto game = CreateScope<GameViewPanel>(*this);
		m_GameView = game.get();
		m_Panels.push_back(std::move(game));
		m_Panels.push_back(CreateScope<HierarchyPanel>(*this));
		m_Panels.push_back(CreateScope<InspectorPanel>(*this));
		auto browser = CreateScope<ProjectBrowserPanel>(*this);
		m_Browser = browser.get();
		m_Panels.push_back(std::move(browser));
		auto console = CreateScope<ConsolePanel>(*this);
		m_Console = console.get();
		m_Panels.push_back(std::move(console));
		m_Panels.push_back(CreateScope<LightingPanel>(*this));
		m_Panels.push_back(CreateScope<ProjectSettingsPanel>(*this));
		auto build = CreateScope<BuildPanel>(*this);
		m_Build = build.get();
		m_Panels.push_back(std::move(build));
		m_Panels.push_back(CreateScope<PolyHavenPanel>(*this));
		m_Panels.push_back(CreateScope<PreferencesPanel>(*this));
		m_Panels.push_back(CreateScope<UndoHistoryPanel>(*this));
		m_Panels.push_back(CreateScope<ProfilerPanel>(*this));
		m_Panels.push_back(CreateScope<ShortcutsPanel>(*this));
		auto debugger = CreateScope<DebuggerPanel>(*this);
		m_Debugger = debugger.get();
		m_Panels.push_back(std::move(debugger));
		m_Launcher = CreateScope<ProjectLauncherPanel>(*this);

		auto resolve = [this](std::string_view id) -> std::string {
			EditorPanel* panel = FindPanel(id);
			return panel ? panel->GetWindowName() : std::string();
		};
		m_Layout = CreateScope<LayoutManager>(resolve);

		m_Editor.SetUiService(this);
		GameViewPanel* gameView = m_GameView;
		m_Editor.SetCursorListener([gameView](const CursorState& state) { gameView->OnCursorRequest(state); });
		OnProjectChanged();
		if (m_Preferences.LuaDebugAdapterEnabled)
			ApplyDebugAdapterPreference();
	}

	void EditorUI::ConfigureImGui(ImGuiIO& io)
	{
		// ImGui turns a drag field into text input only on Ctrl+click or a double-click.
		io.ConfigDragClickToInputText = true;
		io.ConfigWindowsMoveFromTitleBarOnly = true;
	}

	EditorUI::~EditorUI()
	{
		// Toast actions call into this UI, but the toasts live in the EditorContext, which outlives it
		// (a later UI over the same context would offer them).
		std::vector<uint64_t> withActions;
		for (const Notification& notification : m_Editor.GetNotifications().GetActive())
		{
			if (!notification.Specification.Actions.empty())
				withActions.push_back(notification.ID);
		}
		for (uint64_t id : withActions)
			m_Editor.GetNotifications().Dismiss(id);
		SaveAll();
		if (m_GameView)
			m_GameView->ReleaseInput();
		m_Editor.SetCursorListener(nullptr);
		if (m_Editor.GetUiService() == this)
			m_Editor.SetUiService(nullptr);
	}

	EditorPanel* EditorUI::FindPanel(std::string_view id)
	{
		for (const Scope<EditorPanel>& panel : m_Panels)
		{
			if (panel->GetID() == id)
				return panel.get();
		}
		return nullptr;
	}

	void EditorUI::ShowWindow(std::string_view id)
	{
		if (EditorPanel* panel = FindPanel(id))
			panel->Focus();
		else
			MP_WARN("There is no editor window '{}'", id);
	}

	ImVec4 EditorUI::GetStyleTint() const
	{
		if (!m_Editor.IsPlaying())
			return ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
		return ImVec4(m_Preferences.PlayModeTint.r, m_Preferences.PlayModeTint.g, m_Preferences.PlayModeTint.b, 1.0f);
	}

	void EditorUI::SavePreferences()
	{
		m_Preferences.Shortcuts = m_Shortcuts.SaveOverrides();
		if (m_PreferencesFile.empty())
			return;
		if (Result<void> saved = m_Preferences.Save(m_PreferencesFile); saved.IsError())
			MP_WARN("The editor preferences were not saved: {}", saved.GetError());
	}

	void EditorUI::ApplyPreferences(const EditorPreferences& previous)
	{
		// The tint shows only while playing (GetStyleTint).
		const bool tintShown = m_Editor.IsPlaying() && m_Preferences.PlayModeTint != previous.PlayModeTint;
		if (m_Preferences.UiScale != previous.UiScale || tintShown)
			m_Host.RefreshStyle();
		if (m_Viewports && m_Preferences.FlySpeed != previous.FlySpeed)
			m_Viewports->GetCamera().SetFlySpeed(m_Preferences.FlySpeed);
		if (m_Preferences.LuaDebugAdapterEnabled != previous.LuaDebugAdapterEnabled || m_Preferences.LuaDebugAdapterPort != previous.LuaDebugAdapterPort)
			ApplyDebugAdapterPreference();
	}

	void EditorUI::ApplyDebugAdapterPreference()
	{
		EditorDebugger& debugger = m_Editor.GetDebugger();
		if (!m_Preferences.LuaDebugAdapterEnabled)
		{
			debugger.StopAdapter();
			return;
		}
		if (Result<uint16_t> started = debugger.StartAdapter(m_Preferences.LuaDebugAdapterPort); started.IsError())
		{
			NotificationSpecification notification;
			notification.Severity = NotificationSeverity::Warning;
			notification.Title = "The Lua debug adapter cannot start";
			notification.Message = fmt::format("{}\nChoose another port in Preferences > Network.", started.GetError());
			m_Editor.GetNotifications().Post(std::move(notification));
		}
	}

	void EditorUI::ShowInDebugger(std::string script, int line)
	{
		if (m_Debugger)
			m_Debugger->ShowScript(std::move(script), line);
	}

	void EditorUI::OpenSourceLocation(const std::string& file, uint32_t line)
	{
		if (std::filesystem::path(file).extension() == ".lua")
			ShowInDebugger(file, static_cast<int>(line));
		else if (m_Editor.HasProject())
			OpenScriptEditor(AssetPath::ToAbsolute(m_Editor.GetProjectDirectory(), file), line);
	}

	void EditorUI::SetRemoteActivity(RemoteActivity activity)
	{
		// The pulse is timed on the UI's own clock (GetTime), the one the status bar reads.
		if (activity.CommandCount != m_Remote.CommandCount)
			m_RemoteCommandTime = m_Time;
		m_Remote = std::move(activity);
	}

	bool EditorUI::HasRecentRemoteActivity() const
	{
		return m_Preferences.ShowRemoteActivity && m_Time - m_RemoteCommandTime < RemotePulseSeconds;
	}

	bool EditorUI::IsModalOpen() const
	{
		// The flags cover the frame a modal is requested in: ImGui lists it from the next frame on.
		return ImGui::GetTopMostPopupModal() != nullptr || m_FileDialog->IsOpen() || m_UnsavedPrompt.has_value() || m_UnsavedPromptOpen || m_ShowAbout;
	}

	std::optional<std::pair<ImVec2, ImVec2>> EditorUI::GetToolbarButtonRect(std::string_view id) const
	{
		const auto it = m_ToolbarButtons.find(id);
		if (it == m_ToolbarButtons.end())
			return std::nullopt;
		return it->second;
	}

	std::string EditorUI::GetAssetCreateFolder() const
	{
		return m_Browser ? m_Browser->GetTargetFolder() : m_State.BrowserFolder;
	}

	std::optional<EditorUI::MenuItemRecord> EditorUI::GetMenuItem(std::string_view path) const
	{
		const auto it = m_MenuItems.find(path);
		if (it == m_MenuItems.end() || it->second.Frame != m_MenuFrame)
			return std::nullopt;
		return it->second.Item;
	}

	void EditorUI::RecordMenuItem(std::string_view path, bool enabled, bool checked, std::string tooltip)
	{
		// Updated in place: the closed menus' items record every frame without allocating.
		auto it = m_MenuItems.find(path);
		if (it == m_MenuItems.end())
			it = m_MenuItems.emplace(std::string(path), RecordedMenuItem()).first;
		it->second.Item = MenuItemRecord{ ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), enabled, checked, std::move(tooltip) };
		it->second.Frame = m_MenuFrame;
	}

	std::optional<std::pair<ImVec2, ImVec2>> EditorUI::GetPromptButtonRect(std::string_view decision) const
	{
		const auto it = m_PromptButtons.find(decision);
		if (it == m_PromptButtons.end())
			return std::nullopt;
		return it->second;
	}

	std::optional<std::pair<ImVec2, ImVec2>> EditorUI::GetNotificationActionRect(uint64_t notification, size_t action) const
	{
		const auto it = m_NotificationButtons.find({ notification, action });
		if (it == m_NotificationButtons.end())
			return std::nullopt;
		return it->second;
	}

	// --- Commands ------------------------------------------------------------------------------------

	CommandResult EditorUI::Execute(std::string_view name, const Json& params)
	{
		return m_Commands.Execute(name, params);
	}

	void EditorUI::Run(std::string_view name, const Json& params)
	{
		const CommandResult result = m_Commands.Execute(name, params);
		if (result.IsOk())
			return;
		NotificationSpecification notification;
		notification.Severity = NotificationSeverity::Warning;
		notification.Title = fmt::format("{} failed", name);
		notification.Message = CommandQueue::DescribeFailure(result.GetError());
		m_Editor.GetNotifications().Post(std::move(notification));
	}

	void EditorUI::Enqueue(std::string name, Json params, std::string mergeKey, CommandQueue::Completion completion)
	{
		CommandOptions options;
		options.Source = CommandSource::UI;
		options.MergeKey = std::move(mergeKey);
		m_Queue.Enqueue(std::move(name), std::move(params), std::move(options), std::move(completion));
	}

	std::string EditorUI::BeginMergeSession()
	{
		return fmt::format("ui:{}", m_NextMergeKey++);
	}

	void EditorUI::EndMergeSession(const std::string& key)
	{
		if (!key.empty())
			m_MergeKeysToClose.push_back(key);
	}

	void EditorUI::SelectEntities(const std::vector<UUID>& entities, std::string_view mode)
	{
		Json params = Json{ { "mode", std::string(mode) } };
		if (!entities.empty() || mode != "replace")
			params["entities"] = IdArray(entities);
		Run("editor.select", params);
	}

	void EditorUI::SelectAssets(const std::vector<UUID>& assets)
	{
		Run("editor.select", Json{ { "assets", IdArray(assets) } });
	}

	void EditorUI::SetDropFeedback(DropFeedback feedback)
	{
		m_DropFeedback = std::move(feedback);
		m_DropFeedbackFrame = ImGui::GetFrameCount();
	}

	std::optional<EditorUI::DropFeedback> EditorUI::GetDropFeedback() const
	{
		if (m_DropFeedbackFrame < 0 || ImGui::GetFrameCount() - m_DropFeedbackFrame > 1)
			return std::nullopt;
		return m_DropFeedback;
	}

	void EditorUI::DrawDropFeedback() const
	{
		const std::optional<DropFeedback> feedback = GetDropFeedback();
		if (!feedback || (feedback->Actions.empty() && feedback->Refusals.empty()))
			return;
		ImGui::Separator();
		// One row per line: an arrow before what happens, a cross before what cannot.
		auto lines = [](std::string_view text, const char* icon, const ImVec4& color) {
			while (!text.empty())
			{
				const size_t end = text.find('\n');
				Widgets::IconText(icon, text.substr(0, end), color);
				text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
			}
		};
		lines(feedback->Actions, Icons::ChevronRight, Theme::Accent);
		lines(feedback->Refusals, Icons::Error, Theme::Error);
	}

	void EditorUI::SetDropFeedback(const AssetDropPlan& plan)
	{
		SetDropFeedback(DropFeedback{ plan.GetActionsText(), plan.GetRefusalsText() });
	}

	void EditorUI::EnqueueDrop(const AssetDropPlan& plan)
	{
		if (std::optional<AssetDropCommand> command = plan.ToCommand())
			Enqueue(std::move(command->Name), std::move(command->Params));
	}

	void EditorUI::PingEntity(UUID entity)
	{
		m_PingEntity = entity;
		m_PingAsset = 0;
		m_PingTime = m_Time;
	}

	void EditorUI::PingAsset(UUID asset)
	{
		m_PingAsset = asset;
		m_PingEntity = 0;
		m_PingTime = m_Time;
		if (m_Browser)
		{
			if (const std::optional<AssetMetadata> metadata = AssetManager::GetActive().GetMetadata(asset); metadata && !metadata->Path.empty())
			{
				m_Browser->SetFolder(ProjectBrowserModel::GetParentFolder(metadata->Path));
				m_Browser->Focus();
			}
		}
	}

	bool EditorUI::IsPingActive() const
	{
		return m_Time - m_PingTime < PingSeconds;
	}

	bool EditorUI::ConsumeAddComponentRequest()
	{
		const bool requested = m_AddComponentRequested;
		m_AddComponentRequested = false;
		return requested;
	}

	void EditorUI::RequestRename()
	{
		m_RenameRequestFrame = ImGui::GetCurrentContext() != nullptr ? ImGui::GetFrameCount() : 0;
	}

	bool EditorUI::ConsumeRenameRequest()
	{
		const bool requested = m_RenameRequestFrame >= 0 && ImGui::GetCurrentContext() != nullptr && ImGui::GetFrameCount() - m_RenameRequestFrame <= 1;
		m_RenameRequestFrame = -1;
		return requested;
	}

	std::vector<std::string> EditorUI::BuildScriptEditorArguments(std::string_view argumentTemplate, const std::filesystem::path& file, uint32_t line)
	{
		// Split first: substituted values never split, whatever spaces they hold.
		std::vector<std::string> tokens;
		std::string current;
		bool quoted = false;
		bool hasToken = false; // "" is an (empty) argument too
		for (char c : argumentTemplate)
		{
			if (c == '"')
			{
				quoted = !quoted;
				hasToken = true;
			}
			else if ((c == ' ' || c == '\t') && !quoted)
			{
				if (hasToken)
					tokens.push_back(std::move(current));
				current.clear();
				hasToken = false;
			}
			else
			{
				current += c;
				hasToken = true;
			}
		}
		if (hasToken)
			tokens.push_back(std::move(current));

		// One pass per token: text that a placeholder put in is never searched again.
		const std::string fileText = FileSystem::ToUTF8(file);
		const std::string lineText = std::to_string(std::max(line, 1u));
		constexpr std::string_view FilePlaceholder = "{file}";
		constexpr std::string_view LinePlaceholder = "{line}";
		bool hasFile = false;
		std::vector<std::string> arguments;
		arguments.reserve(tokens.size() + 1);
		for (const std::string& token : tokens)
		{
			std::string argument;
			const std::string_view rest(token);
			for (size_t position = 0; position < rest.size();)
			{
				if (rest.substr(position).starts_with(FilePlaceholder))
				{
					argument += fileText;
					position += FilePlaceholder.size();
					hasFile = true;
				}
				else if (rest.substr(position).starts_with(LinePlaceholder))
				{
					argument += lineText;
					position += LinePlaceholder.size();
				}
				else
				{
					argument += rest[position];
					position++;
				}
			}
			arguments.push_back(std::move(argument));
		}
		if (!hasFile)
			arguments.push_back(fileText);
		return arguments;
	}

	void EditorUI::OpenScriptEditor(const std::filesystem::path& file, uint32_t line)
	{
		const std::string& command = m_Preferences.ScriptEditorCommand;
		if (!command.empty())
		{
			if (Result<std::filesystem::path> executable = Process::FindExecutable(FileSystem::FromUTF8(command)); executable.IsOk())
			{
				if (Result<ProcessID> started = Process::Spawn(*executable, BuildScriptEditorArguments(m_Preferences.ScriptEditorArguments, file, line)); started.IsError())
				{
					NotificationSpecification notification;
					notification.Severity = NotificationSeverity::Warning;
					notification.Title = "Cannot start the script editor";
					notification.Message = fmt::format("{}\nSet the editor's program (its .exe on Windows) in Preferences > External Tools.", started.GetError());
					notification.Actions.push_back({ "Preferences", [this] { ShowWindow("Preferences"); } });
					m_Editor.GetNotifications().Post(std::move(notification));
				}
				return;
			}
			// Not on PATH (VS Code's "code" is a batch file on Windows, which is never run): the script
			// still opens, and the hint names the fix, once per session.
			if (!m_ScriptEditorHintShown)
			{
				m_ScriptEditorHintShown = true;
				NotificationSpecification hint;
				hint.Severity = NotificationSeverity::Info;
				hint.Title = "Script editor not found";
				hint.Message = fmt::format("'{}' is not on PATH, so scripts open in the system's editor. Set the editor's full path (for VS Code on Windows: ...\\Microsoft VS Code\\Code.exe) in Preferences > External Tools, or clear it to always use the system's editor.", command);
				hint.Actions.push_back({ "Preferences", [this] { ShowWindow("Preferences"); } });
				m_Editor.GetNotifications().Post(std::move(hint));
			}
		}
		if (!IsScriptFile(file))
		{
			m_Editor.GetNotifications().Post({ NotificationSeverity::Warning, "Cannot open the script", fmt::format("'{}' is not a script", FileSystem::ToUTF8(file)), 0.0f, {}, true });
			return;
		}
		if (Result<void> opened = Platform::OpenForEditing(file); opened.IsError())
			m_Editor.GetNotifications().Post({ NotificationSeverity::Warning, "Cannot open the script", opened.GetError(), 0.0f, {}, true });
	}

	void EditorUI::PromptUnsavedChanges(std::function<void(std::string_view policy)> then)
	{
		if (!m_Editor.IsSceneDirty() || m_Editor.IsPlaying())
		{
			then("error");
			return;
		}
		m_UnsavedPrompt = UnsavedPrompt{ std::move(then) };
		m_UnsavedPromptOpen = true;
	}

	// --- Scene, play and selection actions ------------------------------------------------------------

	void EditorUI::NewScene()
	{
		// Like the menu item: the shortcut does nothing in play mode.
		if (!m_Editor.HasProject() || m_Editor.IsPlaying())
			return;
		PromptUnsavedChanges([this](std::string_view policy) { Enqueue("scene.new", Json{ { "template", "Basic" }, { "unsavedChanges", std::string(policy) } }); });
	}

	void EditorUI::OpenSceneDialog()
	{
		if (!m_Editor.HasProject() || m_Editor.IsPlaying())
			return;
		FileDialogSpecification dialog;
		dialog.Mode = FileDialogMode::OpenFile;
		dialog.Title = "Open Scene";
		dialog.InitialDirectory = m_Editor.GetProjectDirectory() / "Assets";
		dialog.Filters = { { "Scenes", { ".scene" } } };
		dialog.RootLock = m_Editor.GetProjectDirectory();
		m_FileDialog->Open(dialog, [this](const std::filesystem::path& file) {
			const std::string path = ToProjectPath(m_Editor.GetProjectDirectory(), file);
			PromptUnsavedChanges([this, path](std::string_view policy) { Enqueue("scene.open", Json{ { "scene", path }, { "unsavedChanges", std::string(policy) } }); });
		});
	}

	void EditorUI::SaveScene()
	{
		if (!m_Editor.HasProject() || m_Editor.IsPlaying())
			return;
		if (m_Editor.GetScenePath().empty())
			SaveSceneAs();
		else
			Enqueue("scene.save", Json::object());
	}

	void EditorUI::SaveSceneAs(std::function<void()> then)
	{
		if (!m_Editor.HasProject() || m_Editor.IsPlaying())
			return;
		FileDialogSpecification dialog;
		dialog.Mode = FileDialogMode::SaveFile;
		dialog.Title = "Save Scene As";
		dialog.InitialDirectory = m_Editor.GetProjectDirectory() / "Assets" / "Scenes";
		dialog.DefaultFileName = m_Editor.GetScenePath().empty() ? std::string("New Scene.scene") : ProjectBrowserModel::GetFileName(m_Editor.GetScenePath());
		dialog.Filters = { { "Scenes", { ".scene" } } };
		dialog.RootLock = m_Editor.GetProjectDirectory() / "Assets";
		m_FileDialog->Open(dialog, [this, then = std::move(then)](const std::filesystem::path& file) {
			CommandQueue::Completion saved;
			if (then)
			{
				saved = [then](const CommandResult& result) {
					if (result.IsOk())
						then();
				};
			}
			Enqueue("scene.save", Json{ { "path", ToProjectPath(m_Editor.GetProjectDirectory(), file) } }, {}, std::move(saved));
		});
	}

	void EditorUI::OpenProjectDialog()
	{
		FileDialogSpecification dialog;
		dialog.Mode = FileDialogMode::SelectFolder;
		dialog.Title = "Open Project";
		dialog.InitialDirectory = m_Editor.HasProject() ? m_Editor.GetProjectDirectory().parent_path() : std::filesystem::path();
		m_FileDialog->Open(dialog, [this](const std::filesystem::path& folder) { OpenProject(FileSystem::ToUTF8(folder)); });
	}

	void EditorUI::NewProjectDialog()
	{
		FileDialogSpecification dialog;
		dialog.Mode = FileDialogMode::SaveFile;
		dialog.Title = "New Project (the folder to create)";
		dialog.DefaultFileName = "My Game";
		dialog.ConfirmOverwrite = false;
		dialog.InitialDirectory = m_Editor.HasProject() ? m_Editor.GetProjectDirectory().parent_path() : std::filesystem::path();
		m_FileDialog->Open(dialog, [this](const std::filesystem::path& folder) {
			std::string path = FileSystem::ToUTF8(folder);
			PromptUnsavedChanges([this, path = std::move(path)](std::string_view policy) {
				EnqueueProjectCommand("project.create", Json{ { "path", path }, { "template", "3DStarter" }, { "unsavedChanges", std::string(policy) } }, path, false);
			});
		});
	}

	void EditorUI::OpenProject(std::string path, bool fromRecentList)
	{
		PromptUnsavedChanges([this, path = std::move(path), fromRecentList](std::string_view policy) {
			EnqueueProjectCommand("project.open", Json{ { "path", path }, { "unsavedChanges", std::string(policy) } }, path, fromRecentList);
		});
	}

	void EditorUI::EnqueueProjectCommand(std::string command, Json params, std::string path, bool fromRecentList)
	{
		// Queued like every edit: switching projects mid-frame would pull the scene from under the
		// panels still drawing.
		const bool creating = command == "project.create";
		auto completion = [this, path, fromRecentList, creating](const CommandResult& result) {
			if (result.IsOk())
			{
				m_Preferences.AddRecentProject(path);
				SavePreferences();
				return;
			}
			NotificationSpecification notification;
			notification.Severity = NotificationSeverity::Error;
			notification.Title = creating ? "Cannot create the project" : "Cannot open the project";
			notification.Message = fmt::format("{}\n{}", path, CommandQueue::DescribeFailure(result.GetError()));
			if (fromRecentList)
			{
				auto remove = [this, path] {
					m_Preferences.RemoveRecentProject(path);
					SavePreferences();
				};
				notification.Actions.push_back({ "Remove from Recent Projects", std::move(remove) });
			}
			m_Editor.GetNotifications().Post(std::move(notification));
		};
		CommandOptions options;
		options.Source = CommandSource::UI;
		m_Queue.Enqueue(std::move(command), std::move(params), std::move(options), std::move(completion), CommandQueue::FailureReport::Completion);
	}

	void EditorUI::TogglePlay()
	{
		if (m_Editor.IsPlaying())
			Enqueue("play.stop", Json::object());
		else
			Enqueue("play.start", Json::object());
	}

	void EditorUI::TogglePause()
	{
		if (m_Editor.IsPlaying())
			Enqueue("play.pause", Json{ { "paused", !m_Editor.IsPaused() } });
	}

	void EditorUI::Step()
	{
		if (m_Editor.IsPlaying())
			Enqueue("play.step", Json{ { "frames", 1 } });
	}

	void EditorUI::DuplicateSelection()
	{
		const SelectionState& selection = m_Editor.GetSelection().Get();
		if (selection.Kind != SelectionKind::Entities || selection.Entities.empty())
			return;
		const std::vector<UUID> roots = HierarchyModel::GetSelectionRoots(m_Editor.GetActiveScene(), selection.Entities);
		auto selectCopies = [this](const CommandResult& result) {
			if (!result.IsOk())
				return;
			std::vector<UUID> copies;
			for (const Json& entity : result.GetValue().value("entities", Json::array()))
			{
				const std::optional<std::string> text = JsonUtils::GetString(entity, "id");
				if (const std::optional<UUID> id = text ? ParseId(*text) : std::nullopt)
					copies.push_back(*id);
			}
			if (!copies.empty())
				SelectEntities(copies);
		};
		Enqueue("entity.duplicate", Json{ { "entities", IdArray(roots) } }, {}, selectCopies);
	}

	void EditorUI::DeleteSelection()
	{
		const SelectionState& selection = m_Editor.GetSelection().Get();
		if (selection.Kind != SelectionKind::Entities || selection.Entities.empty())
			return;
		Enqueue("entity.destroy", Json{ { "entities", IdArray(HierarchyModel::GetSelectionRoots(m_Editor.GetActiveScene(), selection.Entities)) } });
	}

	void EditorUI::CopySelection()
	{
		const SelectionState& selection = m_Editor.GetSelection().Get();
		if (selection.Kind != SelectionKind::Entities || selection.Entities.empty())
			return;
		const CommandResult result = Execute("entity.copy", Json{ { "entities", IdArray(HierarchyModel::GetSelectionRoots(m_Editor.GetActiveScene(), selection.Entities)) } });
		if (result.IsOk())
		{
			m_Clipboard = result.GetValue().value("yaml", std::string());
			ImGui::SetClipboardText(m_Clipboard.c_str());
		}
	}

	void EditorUI::PasteClipboard()
	{
		const char* text = ImGui::GetClipboardText();
		const std::string yaml = text && *text ? std::string(text) : m_Clipboard;
		if (yaml.empty())
			return;
		Json params = Json{ { "yaml", yaml } };
		const SelectionState& selection = m_Editor.GetSelection().Get();
		if (selection.Kind == SelectionKind::Entities && !selection.Entities.empty())
		{
			// Unity pastes next to the selection: under the selected entity's parent.
			if (const Entity selected = m_Editor.GetActiveScene().GetEntityByUUID(UUID(selection.Active)))
			{
				const UUID parent = selected.GetComponent<RelationshipComponent>().Parent;
				if (parent != 0)
					params["parent"] = IdText(parent);
			}
		}
		Enqueue("entity.paste", std::move(params));
	}

	void EditorUI::FrameSelection()
	{
		const SelectionState& selection = m_Editor.GetSelection().Get();
		if (selection.Kind == SelectionKind::Entities && !selection.Entities.empty())
			Run("view.frame", Json{ { "animate", true } });
	}

	void EditorUI::CreateEntity(std::string_view preset, UUID parent)
	{
		Json params = Json{ { "preset", std::string(preset) }, { "select", true } };
		if (parent != 0)
			params["parent"] = IdText(parent);
		else if (m_Viewports)
			params["position"] = Vector(m_Viewports->GetCamera().GetPivot());
		Enqueue("entity.create", std::move(params));
	}

	void EditorUI::MoveSelectionToView()
	{
		const SelectionState& selection = m_Editor.GetSelection().Get();
		if (!m_Viewports || selection.Kind != SelectionKind::Entities)
			return;
		// One command per root, one undo entry for all of them.
		const std::string mergeKey = BeginMergeSession();
		for (UUID id : HierarchyModel::GetSelectionRoots(m_Editor.GetActiveScene(), selection.Entities))
			Enqueue("entity.setTransform", Json{ { "entity", IdText(id) }, { "position", Vector(m_Viewports->GetCamera().GetPivot()) }, { "space", "world" } }, mergeKey);
		EndMergeSession(mergeKey);
	}

	void EditorUI::AlignSelectionWithView()
	{
		const SelectionState& selection = m_Editor.GetSelection().Get();
		if (!m_Viewports || selection.Kind != SelectionKind::Entities)
			return;
		const glm::quat rotation = m_Viewports->GetCamera().GetOrientation();
		const Json quaternion = Json::array({ JsonUtils::Number(rotation.x), JsonUtils::Number(rotation.y), JsonUtils::Number(rotation.z), JsonUtils::Number(rotation.w) });
		const std::string mergeKey = BeginMergeSession();
		for (UUID id : HierarchyModel::GetSelectionRoots(m_Editor.GetActiveScene(), selection.Entities))
			Enqueue("entity.setTransform", Json{ { "entity", IdText(id) }, { "position", Vector(m_Viewports->GetCamera().GetPosition()) }, { "rotation", quaternion }, { "space", "world" } }, mergeKey);
		EndMergeSession(mergeKey);
	}

	void EditorUI::ToggleActiveState()
	{
		const SelectionState& selection = m_Editor.GetSelection().Get();
		if (selection.Kind != SelectionKind::Entities || selection.Entities.empty())
			return;
		const Entity active = m_Editor.GetActiveScene().GetEntityByUUID(UUID(selection.Active));
		Enqueue("entity.setActive", Json{ { "entities", IdArray(selection.Entities) }, { "active", active ? !active.IsActive() : true } });
	}

	// --- Shortcuts ------------------------------------------------------------------------------------

	void EditorUI::RegisterShortcuts()
	{
		const uint32_t global = static_cast<uint32_t>(ShortcutScope::Global);
		const uint32_t sceneAndHierarchy = ShortcutScope::SceneView | ShortcutScope::Hierarchy;
		auto add = [this](std::string id, std::string name, uint32_t scopes, std::vector<ImGuiKeyChord> chords, std::function<void()> invoke, bool repeat = false, bool overFocused = false) {
			m_Shortcuts.Register({ std::move(id), std::move(name), scopes, std::move(chords), repeat, overFocused, std::move(invoke) });
		};
		add("File/NewScene", "New Scene", global, { ImGuiMod_Ctrl | ImGuiKey_N }, [this] { NewScene(); });
		add("File/OpenScene", "Open Scene", global, { ImGuiMod_Ctrl | ImGuiKey_O }, [this] { OpenSceneDialog(); });
		add("File/Save", "Save Scene", global, { ImGuiMod_Ctrl | ImGuiKey_S }, [this] { SaveScene(); });
		add("File/SaveAs", "Save Scene As", global, { ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S }, [this] { SaveSceneAs(); });
		add("File/BuildSettings", "Build Settings", global, { ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_B }, [this] { ShowWindow("Build"); });
		add("File/BuildAndRun", "Build And Run", global, { ImGuiMod_Ctrl | ImGuiKey_B }, [this] {
			// Like the menu item: not in play mode.
			if (m_Build && !m_Editor.IsPlaying())
				m_Build->Build(true);
		});
		// Undo and redo in play mode may enable entities (their scripts run): queued.
		add("Edit/Undo", "Undo", global, { ImGuiMod_Ctrl | ImGuiKey_Z }, [this] { Enqueue("editor.undo", Json::object()); }, true);
		add("Edit/Redo", "Redo", global, { ImGuiMod_Ctrl | ImGuiKey_Y, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z }, [this] { Enqueue("editor.redo", Json::object()); }, true);
		add("Edit/Play", "Play", global, { ImGuiMod_Ctrl | ImGuiKey_P }, [this] { TogglePlay(); }, false, true);
		add("Edit/Pause", "Pause", global, { ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P }, [this] { TogglePause(); }, false, true);
		add("Edit/Step", "Step", global, { ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_P }, [this] { Step(); }, false, true);
		add("Edit/Preferences", "Preferences", global, { ImGuiMod_Ctrl | ImGuiKey_Comma }, [this] { ShowWindow("Preferences"); });
		add("Edit/DeselectAll", "Deselect All", global, { ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_D }, [this] { SelectEntities({}); });
		add("Window/Scene", "Scene", global, { ImGuiMod_Ctrl | ImGuiKey_1 }, [this] { ShowWindow("Scene"); });
		add("Window/Game", "Game", global, { ImGuiMod_Ctrl | ImGuiKey_2 }, [this] { ShowWindow("Game"); });
		add("Window/Inspector", "Inspector", global, { ImGuiMod_Ctrl | ImGuiKey_3 }, [this] { ShowWindow("Inspector"); });
		add("Window/Hierarchy", "Hierarchy", global, { ImGuiMod_Ctrl | ImGuiKey_4 }, [this] { ShowWindow("Hierarchy"); });
		add("Window/Project", "Project", global, { ImGuiMod_Ctrl | ImGuiKey_5 }, [this] { ShowWindow("Project"); });
		add("Window/Console", "Console", global, { ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_C }, [this] { ShowWindow("Console"); });
		add("Window/Profiler", "Profiler", global, { ImGuiMod_Ctrl | ImGuiKey_7 }, [this] { ShowWindow("Profiler"); });
		add("Assets/Refresh", "Refresh Assets", global, { ImGuiMod_Ctrl | ImGuiKey_R }, [this] { Enqueue("project.refresh", Json::object()); });
		add("Entity/CreateEmpty", "Create Empty", global, { ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_N }, [this] { CreateEntity("Empty", 0); });
		add("Entity/CreateEmptyChild", "Create Empty Child", global, { ImGuiMod_Alt | ImGuiMod_Shift | ImGuiKey_N }, [this] {
			const SelectionState& selection = m_Editor.GetSelection().Get();
			CreateEntity("Empty", selection.Kind == SelectionKind::Entities ? UUID(selection.Active) : UUID(0));
		});
		add("Component/Add", "Add Component", global, { ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_A }, [this] {
			ShowWindow("Inspector");
			RequestAddComponentPopup();
		});
		add("Entity/MoveToView", "Move To View", global, { ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_F }, [this] { MoveSelectionToView(); });
		add("Entity/AlignWithView", "Align With View", global, { ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_F }, [this] { AlignSelectionWithView(); });
		add("Entity/ToggleActive", "Toggle Active State", global, { ImGuiMod_Alt | ImGuiMod_Shift | ImGuiKey_A }, [this] { ToggleActiveState(); });
		add("Tools/Hand", "Hand Tool", sceneAndHierarchy, { ImGuiKey_Q }, [this] { m_State.Tool = GizmoTool::Hand; });
		add("Tools/Move", "Move Tool", sceneAndHierarchy, { ImGuiKey_W }, [this] { m_State.Tool = GizmoTool::Move; });
		add("Tools/Rotate", "Rotate Tool", sceneAndHierarchy, { ImGuiKey_E }, [this] { m_State.Tool = GizmoTool::Rotate; });
		add("Tools/Scale", "Scale Tool", sceneAndHierarchy, { ImGuiKey_R }, [this] { m_State.Tool = GizmoTool::Scale; });
		add("Tools/Transform", "Transform Tool", sceneAndHierarchy, { ImGuiKey_Y }, [this] { m_State.Tool = GizmoTool::Transform; });
		add("Tools/PivotMode", "Toggle Pivot / Center", sceneAndHierarchy, { ImGuiKey_Z }, [this] { m_State.Pivot = m_State.Pivot == PivotMode::Pivot ? PivotMode::Center : PivotMode::Pivot; });
		add("Tools/HandleSpace", "Toggle Local / Global", sceneAndHierarchy, { ImGuiKey_X }, [this] { m_State.Space = m_State.Space == HandleSpace::Local ? HandleSpace::Global : HandleSpace::Local; });
		add("View/Frame", "Frame Selected", sceneAndHierarchy, { ImGuiKey_F }, [this] { FrameSelection(); });
		add("Edit/Duplicate", "Duplicate", sceneAndHierarchy, { ImGuiMod_Ctrl | ImGuiKey_D }, [this] { DuplicateSelection(); });
		add("Edit/Delete", "Delete", sceneAndHierarchy, { ImGuiKey_Delete }, [this] { DeleteSelection(); });
		add("Edit/Copy", "Copy", sceneAndHierarchy, { ImGuiMod_Ctrl | ImGuiKey_C }, [this] { CopySelection(); });
		add("Edit/Cut", "Cut", sceneAndHierarchy, { ImGuiMod_Ctrl | ImGuiKey_X }, [this] {
			CopySelection();
			DeleteSelection();
		});
		add("Edit/Paste", "Paste", sceneAndHierarchy, { ImGuiMod_Ctrl | ImGuiKey_V }, [this] { PasteClipboard(); });
		add("Edit/SelectAll", "Select All", sceneAndHierarchy, { ImGuiMod_Ctrl | ImGuiKey_A }, [this] {
			std::vector<UUID> all;
			for (const Entity& entity : m_Editor.GetActiveScene().GetEntitiesInHierarchyOrder())
				all.push_back(entity.GetUUID());
			SelectEntities(all);
		});
		// The focused Hierarchy or Project panel renames (ConsumeRenameRequest).
		add("Edit/Rename", "Rename", global, { ImGuiKey_F2 }, [this] { RequestRename(); });
		// The Lua debugger (they also work over the Game view, like Play and Pause).
		add("Debug/Continue", "Continue", global, { ImGuiKey_F5 }, [this] { m_Debugger->Continue(); }, false, true);
		add("Debug/Pause", "Pause Scripts", global, { ImGuiKey_F6 }, [this] { m_Debugger->Pause(); }, false, true);
		add("Debug/StepOver", "Step Over", global, { ImGuiKey_F10 }, [this] { m_Debugger->Step(LuaStepKind::Over); }, true, true);
		add("Debug/StepInto", "Step Into", global, { ImGuiKey_F11 }, [this] { m_Debugger->Step(LuaStepKind::In); }, true, true);
		add("Debug/StepOut", "Step Out", global, { ImGuiMod_Shift | ImGuiKey_F11 }, [this] { m_Debugger->Step(LuaStepKind::Out); }, true, true);
		add("Debug/ToggleBreakpoint", "Toggle Breakpoint", global, { ImGuiKey_F9 }, [this] { m_Debugger->ToggleBreakpointAtSelection(); });
		add("Window/Debugger", "Debugger", global, { ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_G }, [this] { ShowWindow("Debugger"); });
	}

	// --- Frame ----------------------------------------------------------------------------------------

	void EditorUI::OnProjectChanged()
	{
		// The previous project keeps its own layout and view state.
		if (!m_LoadedProject.empty())
			SaveAll();
		m_LoadedProject = m_Editor.HasProject() ? m_Editor.GetProjectDirectory() : std::filesystem::path();
		if (m_Thumbnails)
			m_Thumbnails->Clear();
		if (m_LoadedProject.empty())
			return;
		// A project opened for the first time has no saved camera: it starts with the preferred fly speed.
		const bool firstOpen = !FileSystem::Exists(EditorState::GetFile(m_LoadedProject));
		LoadProjectState();
		if (firstOpen && m_Viewports)
			m_Viewports->GetCamera().SetFlySpeed(m_Preferences.FlySpeed);
		m_Layout->LoadIni(LayoutManager::GetIniFile(m_LoadedProject));
	}

	void EditorUI::LoadProjectState()
	{
		m_State = EditorState::Load(EditorState::GetFile(m_LoadedProject));
		for (const Scope<EditorPanel>& panel : m_Panels)
		{
			const auto open = m_State.OpenWindows.find(panel->GetID());
			panel->SetOpen(open != m_State.OpenWindows.end() ? open->second : panel->IsOpenByDefault());
		}
		if (m_Viewports)
		{
			EditorCamera& camera = m_Viewports->GetCamera();
			camera.SetPivot(m_State.CameraPivot);
			camera.SetDistance(m_State.CameraDistance);
			camera.SetRotation(m_State.CameraPitch, m_State.CameraYaw);
			camera.SetFieldOfView(m_State.CameraFieldOfView);
			camera.SetOrthographic(m_State.CameraOrthographic);
			camera.SetOrthographicSize(m_State.CameraOrthographicSize);
			camera.SetFlySpeed(m_State.CameraFlySpeed);
			// The service owns the Scene view options and the Game resolution from here on (the panels
			// and view.setOptions / view.setGameResolution change them there); SaveProjectState reads
			// them back.
			m_Viewports->SetSceneViewOptions(m_State.SceneOptions);
			m_Viewports->SetGameResolution(m_State.GameResolution);
		}
	}

	void EditorUI::SaveProjectState()
	{
		if (m_LoadedProject.empty() || !FileSystem::IsDirectory(m_LoadedProject))
			return;
		for (const Scope<EditorPanel>& panel : m_Panels)
			m_State.OpenWindows[panel->GetID()] = panel->IsOpen();
		if (m_Viewports)
		{
			const EditorCamera& camera = m_Viewports->GetCamera();
			m_State.CameraPivot = camera.GetPivot();
			m_State.CameraDistance = camera.GetDistance();
			m_State.CameraPitch = camera.GetPitch();
			m_State.CameraYaw = camera.GetYaw();
			m_State.CameraFieldOfView = camera.GetFieldOfView();
			m_State.CameraOrthographic = camera.IsOrthographic();
			m_State.CameraOrthographicSize = camera.GetOrthographicSize();
			m_State.CameraFlySpeed = camera.GetFlySpeed();
			m_State.SceneOptions = m_Viewports->GetSceneViewOptions();
			m_State.GameResolution = m_Viewports->GetGameResolution();
		}
		const std::filesystem::path file = EditorState::GetFile(m_LoadedProject);
		const std::string text = m_State.ToYaml();
		// Only changed state is written (it is saved every few seconds).
		if (Result<std::string> existing = FileSystem::ReadText(file); existing.IsOk() && *existing == text)
			return;
		if (Result<void> saved = m_State.Save(file); saved.IsError())
			MP_WARN("The editor state was not saved: {}", saved.GetError());
	}

	// --- Cursor capture -------------------------------------------------------------------------------

	bool EditorUI::IsCursorCapturedBy(CursorClient client) const
	{
		return (m_CursorClients & (1u << static_cast<uint32_t>(client))) != 0;
	}

	void EditorUI::SetCursorCapture(CursorClient client, bool captured)
	{
		const uint32_t bit = 1u << static_cast<uint32_t>(client);
		const uint32_t clients = captured ? (m_CursorClients | bit) : (m_CursorClients & ~bit);
		if (clients == m_CursorClients)
			return;
		const bool wasCaptured = m_CursorClients != 0;
		m_CursorClients = clients;
		// Only the game's lock blinds ImGui to the mouse: the Scene camera reads its deltas from ImGui.
		if (ImGui::GetCurrentContext())
		{
			ImGuiIO& io = ImGui::GetIO();
			if (IsCursorCapturedBy(CursorClient::Game))
				io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
			else
				io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
		}
		if ((clients != 0) != wasCaptured)
			m_Host.SetCursorCaptured(clients != 0);
	}

	void EditorUI::ClaimCapturedMouse()
	{
		if (m_CursorClients == 0)
			return;
		// While a capture holds the mouse, its buttons and wheel belong to it: no window scrolls, no item
		// is clicked and the end-of-frame click no longer unfocuses every window (NoMouse alone does not
		// stop that). Readers that ask without an owner (IsMouseDown, io.MouseWheel) still see them.
		const ImGuiID owner = ImHashStr("Melaphyre/CursorCapture");
		for (ImGuiKey key : { ImGuiKey_MouseLeft, ImGuiKey_MouseRight, ImGuiKey_MouseMiddle, ImGuiKey_MouseX1, ImGuiKey_MouseX2, ImGuiKey_MouseWheelX, ImGuiKey_MouseWheelY })
			ImGui::SetKeyOwner(key, owner);
	}

	void EditorUI::SetClickThroughPopup(ImGuiID popup)
	{
		if (std::find(m_ClickThroughMarked.begin(), m_ClickThroughMarked.end(), popup) == m_ClickThroughMarked.end())
			m_ClickThroughMarked.push_back(popup);
	}

	void EditorUI::PassClickThroughPopup()
	{
		m_ClickThroughPopups.swap(m_ClickThroughMarked);
		m_ClickThroughMarked.clear();
		ImGuiContext& g = *ImGui::GetCurrentContext();
		// Not while a capture owns the mouse buttons (ClaimCapturedMouse); a press nobody owns, as ImGui's own
		// click-to-focus asks.
		if (g.OpenPopupStack.empty() || m_CursorClients != 0 || !ImGui::IsMouseClicked(ImGuiMouseButton_Left, ImGuiInputFlags_None, ImGuiKeyOwner_NoOwner))
			return;
		// A marked popup at the bottom of the stack with only popups it opened above it (the colour picker's
		// options): the press closes them all. A marked popup inside another popup (a menu) leaves that one's
		// dismiss-only press alone.
		const ImGuiID bottom = g.OpenPopupStack[0].PopupId;
		if (std::find(m_ClickThroughPopups.begin(), m_ClickThroughPopups.end(), bottom) == m_ClickThroughPopups.end())
			return;
		for (int level = 1; level < g.OpenPopupStack.Size; level++)
		{
			ImGuiWindow* opener = g.OpenPopupStack[0].Window;
			ImGuiWindow* window = g.OpenPopupStack[level].Window;
			if (!opener || !window || !ImGui::IsWindowWithinBeginStackOf(window, opener))
				return;
		}
		// A press in a popup (the picker itself, a menu) or on no window keeps ImGui's own handling.
		ImGuiWindow* hovered = g.HoveredWindow;
		if (!hovered || (hovered->RootWindow->Flags & ImGuiWindowFlags_Popup) != 0)
			return;
		// What ImGui does at the end of the frame (StartMouseMovingWindow), done before anything draws:
		// focusing the window under the mouse closes the popups over it, so its items are hoverable again and
		// take the press in this frame.
		ImGui::FocusWindow(hovered, ImGuiFocusRequestFlags_UnlessBelowModal);
	}

	void EditorUI::SaveAll()
	{
		SaveProjectState();
		SaveLayout(true);
	}

	void EditorUI::SaveLayout(bool force)
	{
		// Not into a project folder that is gone (writing would create its Library again).
		if (!m_LoadedProject.empty() && FileSystem::IsDirectory(m_LoadedProject) && ImGui::GetCurrentContext())
			m_Layout->SaveIni(LayoutManager::GetIniFile(m_LoadedProject), force);
	}

	void EditorUI::RequestQuit()
	{
		m_QuitPending = true;
		// The prompt is about the edit scene: play mode ends first, like Unity. Ending it runs scripts
		// (OnDisable, OnDestroy) that may stop in the debugger, so it is queued (this may run inside the
		// window's close callback); a game stopped in the debugger ends once its scripts have unwound.
		if (m_Editor.IsPlaying())
		{
			m_QuitAfterPlay = true;
			Enqueue("play.stop", Json::object(), {}, [this](const CommandResult& result) {
				if (result.IsOk())
					return;
				// The failure was notified; nothing is closed with a session running.
				m_QuitAfterPlay = false;
				m_QuitPending = false;
			});
			return;
		}
		PromptQuit();
	}

	void EditorUI::PromptQuit()
	{
		PromptUnsavedChanges([this](std::string_view policy) {
			// "error": nothing to save (a clean scene, or an untitled one the prompt saved through Save
			// As first); "discard": the person chose not to save.
			if (policy != "save")
			{
				m_Host.RequestClose();
				return;
			}
			auto saved = [this](const CommandResult& result) {
				if (result.IsOk())
					m_Host.RequestClose();
			};
			Enqueue("scene.save", Json::object(), {}, std::move(saved));
		});
	}

	void EditorUI::OnPlayStateChanged()
	{
		const bool playing = m_Editor.IsPlaying();
		m_Host.RefreshStyle();
		if (playing)
		{
			if (m_Preferences.ClearConsoleOnPlay && m_Console)
				m_Console->Clear();
			if (m_Preferences.FocusGameViewOnPlay && m_GameView)
				m_GameView->Focus();
		}
		else if (m_GameView)
		{
			m_GameView->ReleaseInput();
		}
	}

	void EditorUI::TrackSceneGeneration()
	{
		const void* active = &m_Editor.GetActiveScene();
		if (active != m_LastActiveScene)
		{
			m_LastActiveScene = active;
			m_SceneGeneration++;
		}
	}

	void EditorUI::OnUpdate(float deltaTime)
	{
		m_DeltaTime = std::isfinite(deltaTime) && deltaTime > 0.0f ? std::min(deltaTime, 0.25f) : 1.0f / 60.0f;
		m_Time += m_DeltaTime;
		const std::filesystem::path project = m_Editor.HasProject() ? m_Editor.GetProjectDirectory() : std::filesystem::path();
		if (project != m_LoadedProject)
			OnProjectChanged();
		if (m_Editor.IsPlaying() != m_WasPlaying)
		{
			m_WasPlaying = m_Editor.IsPlaying();
			OnPlayStateChanged();
		}
		TrackSceneGeneration();
		// A quit that waited for play mode to end goes on.
		if (m_QuitAfterPlay && !m_Editor.IsPlaying())
		{
			m_QuitAfterPlay = false;
			PromptQuit();
		}
		m_Editor.GetNotifications().Update(m_DeltaTime);
		if (m_Console && m_Console->Poll() && m_State.ConsoleErrorPause && m_Editor.IsPlaying() && !m_Editor.IsPaused())
			Run("play.pause", Json{ { "paused", true } });
		if (m_Thumbnails)
			m_Thumbnails->Update();

		m_StateSaveTimer += m_DeltaTime;
		if (m_StateSaveTimer >= StateSaveInterval)
		{
			m_StateSaveTimer = 0.0f;
			SaveProjectState();
		}
		SaveLayout(false);
	}

	void EditorUI::OnEvent(Event& event)
	{
		if (event.GetEventType() == EventType::WindowDrop && m_Editor.HasProject())
		{
			// Files dropped on the window are imported into the Project browser's folder.
			const auto& drop = static_cast<const WindowDropEvent&>(event);
			for (const std::filesystem::path& path : drop.GetPaths())
				Enqueue("asset.import", Json{ { "source", FileSystem::ToUTF8(path) }, { "folder", m_State.BrowserFolder.empty() ? std::string("Assets") : m_State.BrowserFolder } });
			event.Handled = true;
			return;
		}
		if (m_GameView && m_GameView->RouteEvent(event))
			event.Handled = true;
	}

	void EditorUI::Draw()
	{
		ImGuizmo::BeginFrame();
		ImGuizmo::SetImGuiContext(ImGui::GetCurrentContext());
		ClaimCapturedMouse();
		PassClickThroughPopup();
		TrackSceneGeneration();
		// Drop plans ask the disk once per drag (AssetDropContext::Lookups) until the scene changes.
		const uint64_t lookupsVersion = m_Editor.GetUndo().GetVersion() * 1099511628211ull ^ m_Editor.GetStateVersion();
		if (!ImGui::GetDragDropPayload() || lookupsVersion != m_DropLookupsVersion)
		{
			*m_DropLookups = AssetDropLookups();
			m_DropLookupsVersion = lookupsVersion;
		}
		if (!m_Editor.HasProject())
		{
			m_Launcher->Draw();
		}
		else
		{
			DrawMainMenu();
			DrawToolbar();
			DrawStatusBar();
			ImGui::DockSpaceOverViewport(LayoutManager::GetDockSpaceId(), ImGui::GetMainViewport(), ImGuiDockNodeFlags_None);
			if (const std::optional<std::string> preset = m_Layout->ApplyPending(ImGui::GetMainViewport()->WorkSize))
			{
				for (const std::string& id : LayoutManager::GetPresetPanels(*preset))
				{
					if (EditorPanel* panel = FindPanel(id))
						panel->SetOpen(true);
				}
				// The Scene and Project tabs in front, like Unity.
				if (EditorPanel* scene = FindPanel("Scene"))
					scene->Focus();
				if (EditorPanel* project = FindPanel("Project"))
					project->Focus();
			}
			// Not under a modal (its keys are its own) or while Preferences captures a shortcut's keys.
			const bool shortcutsSuspended = std::exchange(m_ShortcutsSuspended, false);
			if (!shortcutsSuspended && !IsModalOpen())
				m_Shortcuts.ProcessGlobal();
			// Utility windows opening for the first time cascade past the windows already floating.
			m_CascadeSlot = 0;
			for (const Scope<EditorPanel>& panel : m_Panels)
			{
				if (panel->IsVisible() && panel->IsFloating())
					m_CascadeSlot++;
			}
			for (const Scope<EditorPanel>& panel : m_Panels)
				panel->Draw();
			DrawPrompts();
			DrawAbout();
		}
		m_FileDialog->Draw(m_Editor.HasProject() ? m_Editor.GetProjectDirectory() : std::filesystem::path());
		DrawNotifications();

		// A rename request lasts this frame and the next: a panel focused later must not act on it.
		if (m_RenameRequestFrame >= 0 && ImGui::GetFrameCount() - m_RenameRequestFrame >= 1)
			m_RenameRequestFrame = -1;
		// A quit whose prompt or Save As was cancelled, or whose save failed, is over.
		if (m_QuitPending && !m_QuitAfterPlay && !m_UnsavedPrompt && !m_UnsavedPromptOpen && !m_FileDialog->IsOpen() && m_Queue.IsEmpty())
			m_QuitPending = false;
	}

	void EditorUI::FlushCommands()
	{
		// UI edits run now that every panel has drawn (Docs/Design/Editor.md §5.3), between frames. While
		// the game is stopped in the debugger a queued command may be the one it stopped in: the commands
		// queued since (Continue, Step) still run.
		m_Queue.Flush(m_Commands, &m_Editor.GetNotifications(), LuaDebugger::Get().IsStopped());
		for (const std::string& key : m_MergeKeysToClose)
			m_Editor.GetUndo().CloseMergeSession(key);
		m_MergeKeysToClose.clear();
	}

	void EditorUI::DrawCreateEntityMenu(UUID parent)
	{
		auto item = [&](const char* label, const char* preset) {
			if (ImGui::MenuItem(label))
				CreateEntity(preset, parent);
		};
		item("Create Empty", "Empty");
		if (ImGui::BeginMenu("3D Object"))
		{
			for (const char* preset : { "Cube", "Sphere", "Capsule", "Cylinder", "Plane", "Quad", "Cone", "Torus" })
				item(preset, preset);
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("Light"))
		{
			item("Directional Light", "DirectionalLight");
			item("Point Light", "PointLight");
			item("Spot Light", "SpotLight");
			item("Sky Light", "SkyLight");
			item("Fog", "Fog");
			ImGui::EndMenu();
		}
		item("Camera", "Camera");
		if (ImGui::BeginMenu("Audio"))
		{
			item("Audio Source", "AudioSource");
			item("Audio Listener", "AudioListener");
			ImGui::EndMenu();
		}
		DrawCreateUIMenus(parent);
		if (ImGui::BeginMenu("Effects"))
		{
			item("Particle System", "ParticleSystem");
			item("Post-processing", "PostProcess");
			ImGui::EndMenu();
		}
	}

	Json EditorUI::MakeCreateUIParams(std::string_view kind, UUID parent) const
	{
		// Under the target when it can hold UI; ui.create finds (or makes) a canvas otherwise.
		Json params = Json{ { "kind", std::string(kind) }, { "select", true } };
		const Scene& scene = m_Editor.GetActiveScene();
		const Entity target = parent != 0 ? scene.GetEntityByUUID(parent) : Entity();
		if (target && (target.HasComponent<CanvasComponent>() || target.HasComponent<RectTransformComponent>()))
			params["parent"] = IdText(parent);
		return params;
	}

	void EditorUI::DrawCreateUIMenus(UUID parent)
	{
		if (ImGui::BeginMenu("2D Object"))
		{
			if (ImGui::MenuItem("Sprite"))
				CreateEntity("Sprite", parent);
			ImGui::EndMenu();
		}
		if (!ImGui::BeginMenu("UI"))
			return;
		auto element = [&](const char* label, const char* kind) {
			if (ImGui::MenuItem(label))
				Enqueue("ui.create", MakeCreateUIParams(kind, parent));
		};
		element("Canvas", "Canvas");
		element("Panel", "Panel");
		element("Image", "Image");
		element("Text", "Text");
		element("Button", "Button");
		element("Toggle", "Toggle");
		element("Slider", "Slider");
		element("Scroll View", "ScrollView");
		ImGui::Separator();
		if (ImGui::MenuItem("Text (Screen, no canvas)"))
			CreateEntity("TextScreen", parent);
		if (ImGui::MenuItem("Text (World)"))
			CreateEntity("TextWorld", parent);
		ImGui::EndMenu();
	}

	void EditorUI::DrawMainMenu()
	{
		m_MenuFrame = ImGui::GetFrameCount();
		if (!ImGui::BeginMainMenuBar())
			return;
		const bool playing = m_Editor.IsPlaying();
		auto label = [this](std::string_view id) { return m_Shortcuts.GetLabel(id); };
		const char* playOnly = "Not available in play mode";

		if (ImGui::BeginMenu("File"))
		{
			if (ImGui::MenuItem("New Scene", label("File/NewScene").c_str(), false, !playing))
				NewScene();
			if (ImGui::MenuItem("Open Scene...", label("File/OpenScene").c_str(), false, !playing))
				OpenSceneDialog();
			if (ImGui::MenuItem("Save", label("File/Save").c_str(), false, !playing))
				SaveScene();
			if (playing)
				ImGui::SetItemTooltip("%s", playOnly);
			if (ImGui::MenuItem("Save As...", label("File/SaveAs").c_str(), false, !playing))
				SaveSceneAs();
			ImGui::Separator();
			if (ImGui::MenuItem("New Project...", nullptr, false, !playing))
				NewProjectDialog();
			if (ImGui::MenuItem("Open Project...", nullptr, false, !playing))
				OpenProjectDialog();
			if (ImGui::BeginMenu("Recent Projects", !playing && !m_Preferences.RecentProjects.empty()))
			{
				// Opened after the loop: success reorders the list being iterated.
				std::optional<std::string> chosen;
				for (const std::string& path : m_Preferences.RecentProjects)
				{
					if (ImGui::MenuItem(path.c_str()))
						chosen = path;
				}
				ImGui::EndMenu();
				if (chosen)
					OpenProject(std::move(*chosen), true);
			}
			ImGui::Separator();
			if (ImGui::MenuItem("Build Settings...", label("File/BuildSettings").c_str()))
				ShowWindow("Build");
			if (ImGui::MenuItem("Build And Run", label("File/BuildAndRun").c_str(), false, !playing) && m_Build)
				m_Build->Build(true);
			ImGui::Separator();
			if (ImGui::MenuItem("Exit", "Alt+F4"))
				RequestQuit();
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("Edit"))
		{
			const UndoSystem& undo = m_Editor.GetUndo();
			if (ImGui::MenuItem("Undo", label("Edit/Undo").c_str(), false, undo.CanUndo()))
				Enqueue("editor.undo", Json::object());
			if (ImGui::MenuItem("Redo", label("Edit/Redo").c_str(), false, undo.CanRedo()))
				Enqueue("editor.redo", Json::object());
			if (ImGui::MenuItem("Undo History"))
				ShowWindow("UndoHistory");
			ImGui::Separator();
			const bool hasEntities = m_Editor.GetSelection().Get().Kind == SelectionKind::Entities && !m_Editor.GetSelection().Get().Entities.empty();
			if (ImGui::MenuItem("Cut", label("Edit/Cut").c_str(), false, hasEntities))
				m_Shortcuts.Find("Edit/Cut")->Invoke();
			if (ImGui::MenuItem("Copy", label("Edit/Copy").c_str(), false, hasEntities))
				CopySelection();
			if (ImGui::MenuItem("Paste", label("Edit/Paste").c_str()))
				PasteClipboard();
			if (ImGui::MenuItem("Duplicate", label("Edit/Duplicate").c_str(), false, hasEntities))
				DuplicateSelection();
			if (ImGui::MenuItem("Rename", label("Edit/Rename").c_str(), false, hasEntities))
				RequestRename();
			if (ImGui::MenuItem("Delete", label("Edit/Delete").c_str(), false, hasEntities))
				DeleteSelection();
			ImGui::Separator();
			if (ImGui::MenuItem("Select All", label("Edit/SelectAll").c_str()))
				m_Shortcuts.Find("Edit/SelectAll")->Invoke();
			if (ImGui::MenuItem("Deselect All", label("Edit/DeselectAll").c_str()))
				SelectEntities({});
			if (ImGui::MenuItem("Frame Selected", label("View/Frame").c_str(), false, hasEntities))
				FrameSelection();
			ImGui::Separator();
			if (ImGui::MenuItem(playing ? "Stop" : "Play", label("Edit/Play").c_str()))
				TogglePlay();
			if (ImGui::MenuItem("Pause", label("Edit/Pause").c_str(), m_Editor.IsPaused(), playing))
				TogglePause();
			if (ImGui::MenuItem("Step", label("Edit/Step").c_str(), false, playing))
				Step();
			ImGui::Separator();
			if (ImGui::MenuItem("Project Settings..."))
				ShowWindow("ProjectSettings");
			if (ImGui::MenuItem("Preferences...", label("Edit/Preferences").c_str()))
				ShowWindow("Preferences");
			ImGui::EndMenu();
		}
		const bool assetsOpen = ImGui::BeginMenu("Assets");
		RecordMenuItem("Assets", true);
		if (assetsOpen)
		{
			const bool createOpen = ImGui::BeginMenu("Create", !playing && m_Browser);
			if (playing)
				ImGui::SetItemTooltip("%s", playOnly);
			RecordMenuItem("Assets/Create", !playing && m_Browser, false, playing ? playOnly : "");
			if (createOpen)
			{
				// The Project browser's own items: in the shown folder, renamed inline once it appears.
				for (const AssetCreateKind& kind : ProjectBrowserModel::GetCreateKinds())
				{
					const bool chosen = ImGui::MenuItem(ProjectBrowserPanel::GetCreateItemLabel(kind).c_str());
					RecordMenuItem(fmt::format("Assets/Create/{}", kind.Label), true);
					if (chosen)
					{
						m_Browser->CreateAsset(kind.Id);
						m_Browser->Focus();
					}
				}
				ImGui::EndMenu();
			}
			if (ImGui::MenuItem("Import New Asset..."))
			{
				FileDialogSpecification dialog;
				dialog.Mode = FileDialogMode::OpenFile;
				dialog.Title = "Import Asset";
				m_FileDialog->Open(dialog, [this](const std::filesystem::path& file) { Enqueue("asset.import", Json{ { "source", FileSystem::ToUTF8(file) }, { "folder", m_State.BrowserFolder.empty() ? std::string("Assets") : m_State.BrowserFolder } }); });
			}
			if (ImGui::MenuItem("Show Project in Explorer"))
				static_cast<void>(Platform::RevealInFileBrowser(m_Editor.GetProjectDirectory()));
			if (ImGui::MenuItem("Refresh", label("Assets/Refresh").c_str()))
				Enqueue("project.refresh", Json::object());
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("Entity"))
		{
			const SelectionState& selection = m_Editor.GetSelection().Get();
			const UUID active = selection.Kind == SelectionKind::Entities ? UUID(selection.Active) : UUID(0);
			if (ImGui::MenuItem("Create Empty", label("Entity/CreateEmpty").c_str()))
				CreateEntity("Empty", 0);
			if (ImGui::MenuItem("Create Empty Child", label("Entity/CreateEmptyChild").c_str(), false, active != 0))
				CreateEntity("Empty", active);
			ImGui::Separator();
			DrawCreateEntityMenu(0);
			ImGui::Separator();
			if (ImGui::MenuItem("Move To View", label("Entity/MoveToView").c_str(), false, active != 0))
				MoveSelectionToView();
			if (ImGui::MenuItem("Align With View", label("Entity/AlignWithView").c_str(), false, active != 0))
				AlignSelectionWithView();
			if (ImGui::MenuItem("Toggle Active State", label("Entity/ToggleActive").c_str(), false, active != 0))
				ToggleActiveState();
			ImGui::EndMenu();
		}
		const bool componentOpen = ImGui::BeginMenu("Component");
		RecordMenuItem("Component", true);
		if (componentOpen)
		{
			const SelectionState& selection = m_Editor.GetSelection().Get();
			std::vector<Entity> targets;
			if (selection.Kind == SelectionKind::Entities)
			{
				for (UUID id : selection.Entities)
				{
					if (Entity entity = m_Editor.GetActiveScene().GetEntityByUUID(id))
						targets.push_back(entity);
				}
			}
			const bool hasEntities = !targets.empty();
			m_ComponentMenuPresence->Begin({ InspectorModel::GetTargetKey(selection.Entities), m_Editor.GetStateVersion(), m_Editor.GetUndo().GetVersion() }, m_Time);
			if (ImGui::MenuItem("Add...", label("Component/Add").c_str(), false, hasEntities))
				m_Shortcuts.Find("Component/Add")->Invoke();
			ImGui::Separator();
			// One submenu per category (grouped: registration interleaves categories, and a menu begun twice
			// would not be recorded right).
			std::optional<std::string_view> category;
			bool open = false;
			for (const ComponentInfo* info : InspectorModel::GetComponentsToAdd())
			{
				if (category != InspectorModel::GetCategoryLabel(*info))
				{
					if (open)
						ImGui::EndMenu();
					category = InspectorModel::GetCategoryLabel(*info);
					open = ImGui::BeginMenu(std::string(*category).c_str(), hasEntities);
					RecordMenuItem(fmt::format("Component/{}", *category), hasEntities);
				}
				if (!open)
					continue;
				// A component every selected entity has is shown added (checked, disabled, the tooltip says why);
				// otherwise it is added to the entities without one. A click never silently does nothing. Whether all
				// have it comes from the cache (refreshed by the targets, the scene, undo, or after half a second);
				// only the hovered item counts them.
				const bool everywhere = m_ComponentMenuPresence->HasEverywhere(*info, targets);
				const std::string& text = info->DisplayName.empty() ? info->Name : info->DisplayName;
				const bool chosen = ImGui::MenuItem(text.c_str(), nullptr, everywhere, !everywhere);
				std::string tooltip;
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
				{
					tooltip = InspectorModel::GetPresenceTooltip(InspectorModel::GetComponentPresence(*info, targets), "selected");
					if (!tooltip.empty())
						ImGui::SetTooltip("%s", tooltip.c_str());
				}
				RecordMenuItem(fmt::format("Component/{}/{}", *category, text), !everywhere, everywhere, std::move(tooltip));
				// The entities without it now; ifMissing skips one that gets it before this command runs (an earlier
				// command of the same flush, or one run while the game is stopped in the Lua debugger), so the others
				// still get theirs.
				if (chosen && !everywhere)
				{
					// The cached answer may be older than the scene (a script added it): then there is nothing to add,
					// and the menu shows the component added from the next frame on.
					const std::vector<UUID> missing = InspectorModel::GetEntitiesWithout(*info, targets);
					if (missing.empty())
						m_ComponentMenuPresence->Invalidate();
					else
						Enqueue("component.add", Json{ { "entities", IdArray(missing) }, { "component", info->Name }, { "ifMissing", true } });
				}
			}
			if (open)
				ImGui::EndMenu();
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("Window"))
		{
			if (ImGui::BeginMenu("General"))
			{
				for (const char* id : { "Scene", "Game", "Inspector", "Hierarchy", "Project", "Console", "UndoHistory", "Debugger" })
				{
					EditorPanel* panel = FindPanel(id);
					if (panel && ImGui::MenuItem(panel->GetTitle().c_str(), label(fmt::format("Window/{}", id)).c_str(), panel->IsOpen()))
					{
						if (panel->IsOpen())
							panel->SetOpen(false);
						else
							panel->Focus();
					}
				}
				ImGui::EndMenu();
			}
			if (ImGui::BeginMenu("Rendering"))
			{
				if (ImGui::MenuItem("Lighting"))
					ShowWindow("Lighting");
				ImGui::EndMenu();
			}
			if (ImGui::BeginMenu("Analysis"))
			{
				if (ImGui::MenuItem("Profiler", label("Window/Profiler").c_str()))
					ShowWindow("Profiler");
				ImGui::EndMenu();
			}
			if (ImGui::MenuItem("Poly Haven HDRIs"))
				ShowWindow("PolyHaven");
			if (ImGui::MenuItem("Build"))
				ShowWindow("Build");
			ImGui::Separator();
			if (ImGui::BeginMenu("Layouts"))
			{
				for (const std::string& preset : LayoutManager::GetPresetNames())
				{
					if (ImGui::MenuItem(preset.c_str()))
						static_cast<void>(m_Layout->RequestPreset(preset));
				}
				ImGui::Separator();
				if (ImGui::MenuItem("Reset to Default"))
					static_cast<void>(m_Layout->RequestPreset("Default"));
				ImGui::EndMenu();
			}
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("Help"))
		{
			if (ImGui::MenuItem("About Melaphyre"))
				m_ShowAbout = true;
			if (ImGui::MenuItem("Keyboard Shortcuts"))
				ShowWindow("Shortcuts");
			ImGui::EndMenu();
		}

		// The project and scene on the right of the menu bar.
		const std::string title = fmt::format("{}  -  {}{}", m_Editor.GetProject() ? m_Editor.GetProject()->GetSettings().Name : std::string(), m_Editor.GetActiveScene().GetName(), m_Editor.IsSceneDirty() && !playing ? "*" : "");
		const float width = ImGui::CalcTextSize(title.c_str()).x;
		ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + 16.0f, ImGui::GetWindowWidth() - width - ImGui::GetStyle().WindowPadding.x * 2.0f));
		ImGui::TextDisabled("%s", title.c_str());
		ImGui::EndMainMenuBar();
	}

	void EditorUI::DrawToolbar()
	{
		const float scale = ImGui::GetStyle().FontScaleDpi;
		const float height = Theme::ToolbarHeight * scale;
		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings;
		ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::AppBg);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f * scale, (height - ImGui::GetFrameHeight() * 1.05f) * 0.5f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
		const bool open = ImGui::BeginViewportSideBar("##MainToolbar", ImGui::GetMainViewport(), ImGuiDir_Up, height, flags);
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor();
		if (open)
		{
			ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f * scale, 0.0f));
			// Tools (segmented).
			struct Tool
			{
				GizmoTool Value;
				const char* Icon;
				const char* Tooltip;
			};
			static constexpr Tool Tools[] = { { GizmoTool::Hand, Icons::Hand, "Hand tool (Q): pan the Scene view" }, { GizmoTool::Move, Icons::Move, "Move (W)" }, { GizmoTool::Rotate, Icons::Rotate, "Rotate (E)" }, { GizmoTool::Scale, Icons::Scale, "Scale (R)" }, { GizmoTool::Transform, Icons::Transform, "Transform (Y): move, rotate and scale" } };
			for (const Tool& tool : Tools)
			{
				if (ToolbarIcon(tool.Tooltip, tool.Icon, m_State.Tool == tool.Value, tool.Tooltip))
					m_State.Tool = tool.Value;
				ImGui::SameLine();
			}
			ImGui::SameLine(0.0f, 10.0f * scale);
			if (ToolbarIcon("pivot", m_State.Pivot == PivotMode::Pivot ? Icons::Pivot : Icons::Center, false, m_State.Pivot == PivotMode::Pivot ? "Pivot: the handle sits at the active entity (Z)" : "Center: the handle sits at the selection's centre (Z)"))
				m_State.Pivot = m_State.Pivot == PivotMode::Pivot ? PivotMode::Center : PivotMode::Pivot;
			ImGui::SameLine();
			if (ToolbarIcon("space", m_State.Space == HandleSpace::Local ? Icons::Local : Icons::Global, false, m_State.Space == HandleSpace::Local ? "Local: handles follow the entity's rotation (X)" : "Global: handles follow the world axes (X)"))
				m_State.Space = m_State.Space == HandleSpace::Local ? HandleSpace::Global : HandleSpace::Local;
			ImGui::SameLine();
			if (ToolbarIcon("snap", Icons::Snap, m_State.Snap, "Snapping (hold Ctrl to invert)"))
				m_State.Snap = !m_State.Snap;
			ImGui::SameLine(0.0f, 0.0f);
			if (ToolbarIcon("snapsettings", Icons::Caret, false, "Snap increments"))
				ImGui::OpenPopup("SnapSettings");
			if (ImGui::BeginPopup("SnapSettings"))
			{
				ImGui::SeparatorText("Snap Increments");
				// Clamped also for typed values (Ctrl+click): an increment of 0 or less breaks snapping.
				ImGui::DragFloat3("Move", &m_State.SnapMove.x, 0.01f, 0.001f, 1000.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
				ImGui::DragFloat("Rotate", &m_State.SnapRotate, 0.5f, 0.1f, 180.0f, "%.1f deg", ImGuiSliderFlags_AlwaysClamp);
				ImGui::DragFloat("Scale", &m_State.SnapScale, 0.01f, 0.001f, 10.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
				ImGui::EndPopup();
			}

			// Play controls, centred.
			const float buttonWidth = ImGui::GetFrameHeight() * 1.05f * 1.15f;
			const float playWidth = buttonWidth * 3.0f + 4.0f * scale;
			ImGui::SameLine((ImGui::GetWindowWidth() - playWidth) * 0.5f);
			const bool playing = m_Editor.IsPlaying();
			const bool paused = m_Editor.IsPaused();
			auto record = [this](const char* id) { m_ToolbarButtons[id] = { ImGui::GetItemRectMin(), ImGui::GetItemRectMax() }; };
			if (ToolbarIcon("play", playing ? Icons::Stop : Icons::Play, playing, playing ? "Stop (Ctrl+P)" : "Play (Ctrl+P)"))
				TogglePlay();
			record("play");
			ImGui::SameLine();
			if (ToolbarIcon("pause", Icons::Pause, paused, "Pause (Ctrl+Shift+P)", playing))
				TogglePause();
			record("pause");
			ImGui::SameLine();
			if (ToolbarIcon("step", Icons::Step, false, "Step one frame (Ctrl+Alt+P)", playing && paused))
				Step();
			record("step");

			// Layout on the right.
			const float layoutWidth = 120.0f * scale;
			ImGui::SameLine(ImGui::GetWindowWidth() - layoutWidth - 8.0f * scale);
			ImGui::SetNextItemWidth(layoutWidth);
			if (ImGui::BeginCombo("##layout", fmt::format("{}  Layout", Icons::Layout).c_str(), ImGuiComboFlags_HeightLarge))
			{
				for (const std::string& preset : LayoutManager::GetPresetNames())
				{
					if (ImGui::Selectable(preset.c_str()))
						static_cast<void>(m_Layout->RequestPreset(preset));
				}
				ImGui::EndCombo();
			}
			ImGui::PopStyleVar();
		}
		ImGui::End();
	}

	void EditorUI::DrawStatusBar()
	{
		const float scale = ImGui::GetStyle().FontScaleDpi;
		const float height = Theme::StatusBarHeight * scale;
		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings;
		ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::AppBg);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f * scale, (height - ImGui::GetTextLineHeight()) * 0.5f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
		const bool open = ImGui::BeginViewportSideBar("##StatusBar", ImGui::GetMainViewport(), ImGuiDir_Down, height, flags);
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor();
		if (open)
		{
			// The last log entry (click opens the Console).
			if (m_Console && !m_Console->GetModel().GetEntries().empty())
			{
				const ConsoleEntry& last = m_Console->GetModel().GetEntries().back();
				const ImVec4 color = last.Level >= LogLevel::Error ? Theme::Error : (last.Level == LogLevel::Warning ? Theme::Warning : Theme::TextLabel);
				const char* icon = last.Level >= LogLevel::Error ? Icons::Error : (last.Level == LogLevel::Warning ? Icons::Warning : Icons::Info);
				const std::string firstLine = last.Message.substr(0, last.Message.find('\n'));
				ImGui::TextColored(color, "%s", icon);
				ImGui::SameLine();
				ImGui::PushStyleColor(ImGuiCol_Text, color);
				Widgets::ClippedText(firstLine, ImGui::GetWindowWidth() * 0.55f);
				ImGui::PopStyleColor();
				if (ImGui::IsItemClicked())
					ShowWindow("Console");
			}

			DrawImportProgress();

			// Play state, remote control and FPS on the right.
			std::string state = m_Editor.IsPlaying() ? (m_Editor.IsPaused() ? "Paused" : "Playing") : "Edit mode";
			if (m_Editor.IsPlaying())
				state += fmt::format("  |  frame {}  |  {:.0f} FPS", m_Editor.GetPlayFrame(), ImGui::GetIO().Framerate);
			const bool recentRemote = HasRecentRemoteActivity();
			const std::string remote = m_RemotePaused ? fmt::format("{} paused", Icons::Remote) : fmt::format("{} {}", Icons::Remote, m_Remote.Connections);
			const float right = ImGui::CalcTextSize(state.c_str()).x + ImGui::CalcTextSize(remote.c_str()).x + 40.0f * scale;
			ImGui::SameLine(ImGui::GetWindowWidth() - right);
			ImGui::TextDisabled("%s", state.c_str());
			ImGui::SameLine(0.0f, 20.0f * scale);
			const ImVec4 remoteColor = m_RemotePaused ? Theme::Warning : (recentRemote ? Theme::Accent : Theme::TextDisabled);
			ImGui::TextColored(remoteColor, "%s", remote.c_str());
			if (ImGui::IsItemHovered())
			{
				ImGui::BeginTooltip();
				ImGui::TextUnformatted(m_RemotePaused ? "Remote control is paused (click to resume)" : "Remote control (click to pause)");
				ImGui::TextDisabled("%u connected client(s)", m_Remote.Connections);
				// Preferences > Remote Control > Show Remote Activity: the pulse and this list.
				if (m_Preferences.ShowRemoteActivity)
				{
					for (const std::string& command : m_Remote.RecentCommands)
						ImGui::BulletText("%s", command.c_str());
				}
				ImGui::EndTooltip();
			}
			if (ImGui::IsItemClicked())
				m_RemotePaused = !m_RemotePaused;
		}
		ImGui::End();
	}

	void EditorUI::DrawImportProgress()
	{
		const Ref<AssetManagerBase>& assets = AssetManager::GetActiveRef();
		if (!assets || !assets->HasPendingImports())
		{
			m_ImportsRunning = false;
			return;
		}
		const AssetImportStatus status = assets->GetImportStatus();
		if (!m_ImportsRunning)
		{
			m_ImportsRunning = true;
			m_ImportProgressStart = status.Completed + status.Failed;
		}
		const uint64_t done = status.Completed + status.Failed - m_ImportProgressStart;
		const uint64_t left = std::max<uint64_t>(status.Files.size(), 1);
		const float scale = ImGui::GetStyle().FontScaleDpi;
		ImGui::SameLine(0.0f, 24.0f * scale);
		ImGui::TextDisabled("Importing %zu file(s)", status.Files.size());
		ImGui::SameLine();
		ImGui::ProgressBar(static_cast<float>(done) / static_cast<float>(done + left), ImVec2(120.0f * scale, ImGui::GetTextLineHeight()), "");
		if (ImGui::IsItemHovered())
		{
			ImGui::BeginTooltip();
			ImGui::Text("%llu imported, %u queued, %u running on %u thread(s)", static_cast<unsigned long long>(done), status.Queued + status.Requested, status.Running, status.Threads);
			constexpr size_t MaxListed = 12;
			for (size_t i = 0; i < status.Files.size() && i < MaxListed; i++)
				ImGui::BulletText("%s", status.Files[i].c_str());
			if (status.Files.size() > MaxListed)
				ImGui::TextDisabled("and %zu more", status.Files.size() - MaxListed);
			ImGui::EndTooltip();
		}
	}

	void EditorUI::DrawNotifications()
	{
		NotificationCenter& notifications = m_Editor.GetNotifications();
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		const float scale = ImGui::GetStyle().FontScaleDpi;
		const float width = 340.0f * scale;
		float y = viewport->WorkPos.y + viewport->WorkSize.y - 12.0f * scale;
		std::vector<uint64_t> dismissed;
		// A clicked action runs after the loop: it may post or dismiss notifications, which changes the
		// list being drawn.
		std::function<void()> clickedAction;
		m_NotificationButtons.clear();
		const std::deque<Notification>& active = notifications.GetActive();
		for (auto it = active.rbegin(); it != active.rend(); ++it)
		{
			const Notification& notification = *it;
			const float opacity = NotificationCenter::GetOpacity(notification);
			ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - 12.0f * scale, y), ImGuiCond_Always, ImVec2(1.0f, 1.0f));
			ImGui::SetNextWindowSize(ImVec2(width, 0.0f));
			ImGui::SetNextWindowBgAlpha(0.96f * opacity);
			ImGui::PushStyleVar(ImGuiStyleVar_Alpha, std::max(opacity, 0.05f));
			ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f * scale);
			ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::PopupBg);
			const std::string name = fmt::format("##Notification{}", notification.ID);
			const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize;
			if (ImGui::Begin(name.c_str(), nullptr, flags))
			{
				const NotificationSpecification& specification = notification.Specification;
				const ImVec4 color = specification.Severity == NotificationSeverity::Error ? Theme::Error : (specification.Severity == NotificationSeverity::Warning ? Theme::Warning : (specification.Severity == NotificationSeverity::Success ? Theme::Success : Theme::Accent));
				const char* icon = specification.Severity == NotificationSeverity::Error ? Icons::Error : (specification.Severity == NotificationSeverity::Warning ? Icons::Warning : (specification.Severity == NotificationSeverity::Success ? Icons::Success : Icons::Info));
				// A coloured strip on the left.
				const ImVec2 min = ImGui::GetWindowPos();
				ImGui::GetWindowDrawList()->AddRectFilled(min, ImVec2(min.x + 4.0f * scale, min.y + ImGui::GetWindowHeight()), Theme::ToU32(color, opacity), 6.0f * scale, ImDrawFlags_RoundLeft);
				ImGui::TextColored(color, "%s", icon);
				ImGui::SameLine();
				ImGui::BeginGroup();
				if (!specification.Title.empty())
				{
					ImGui::PushFont(m_Fonts.SemiBold, 0.0f);
					ImGui::TextUnformatted(specification.Title.c_str());
					ImGui::PopFont();
				}
				ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width - 50.0f * scale);
				ImGui::TextUnformatted(specification.Message.c_str());
				ImGui::PopTextWrapPos();
				for (size_t index = 0; index < specification.Actions.size(); index++)
				{
					const NotificationAction& action = specification.Actions[index];
					ImGui::PushID(static_cast<int>(index));
					if (ImGui::SmallButton(action.Label.c_str()) && action.Invoke && !clickedAction)
					{
						clickedAction = action.Invoke;
						dismissed.push_back(notification.ID); // the toast has done its job
					}
					m_NotificationButtons[{ notification.ID, index }] = { ImGui::GetItemRectMin(), ImGui::GetItemRectMax() };
					ImGui::PopID();
					ImGui::SameLine();
				}
				ImGui::EndGroup();
				notifications.SetHovered(notification.ID, ImGui::IsWindowHovered());
				if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered())
					dismissed.push_back(notification.ID);
				y -= ImGui::GetWindowHeight() + 8.0f * scale;
			}
			ImGui::End();
			ImGui::PopStyleColor();
			ImGui::PopStyleVar(2);
		}
		for (uint64_t id : dismissed)
			notifications.Dismiss(id);
		if (clickedAction)
			clickedAction();
	}

	void EditorUI::DrawPrompts()
	{
		// Also when something closed the popup while the prompt still waits for an answer.
		if (m_UnsavedPromptOpen || (m_UnsavedPrompt && !ImGui::IsPopupOpen("Unsaved Changes")))
		{
			ImGui::OpenPopup("Unsaved Changes");
			m_UnsavedPromptOpen = false;
		}
		m_PromptButtons.clear();
		ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
		if (!ImGui::BeginPopupModal("Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
			return;
		const std::string scene = m_Editor.GetScenePath().empty() ? std::string("Untitled") : m_Editor.GetScenePath();
		ImGui::Text("%s  The scene '%s' has unsaved changes.", Icons::Warning, scene.c_str());
		ImGui::TextDisabled("Save them before continuing?");
		ImGui::Spacing();
		const float width = 110.0f * ImGui::GetStyle().FontScaleDpi;
		auto button = [this, width](const char* label, const char* key) {
			const bool pressed = ImGui::Button(label, ImVec2(width, 0.0f));
			m_PromptButtons[key] = { ImGui::GetItemRectMin(), ImGui::GetItemRectMax() };
			return pressed;
		};
		std::optional<std::string> decision;
		ImGui::PushStyleColor(ImGuiCol_Button, Theme::Accent);
		if (button("Save", "save"))
			decision = "save";
		ImGui::PopStyleColor();
		ImGui::SameLine();
		if (button("Don't Save", "discard"))
			decision = "discard";
		ImGui::SameLine();
		if (button("Cancel", "cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
		{
			m_UnsavedPrompt.reset();
			ImGui::CloseCurrentPopup();
		}
		if (decision && m_UnsavedPrompt)
		{
			std::function<void(std::string_view)> then = std::move(m_UnsavedPrompt->Then);
			m_UnsavedPrompt.reset();
			ImGui::CloseCurrentPopup();
			if (*decision == "save" && m_Editor.GetScenePath().empty())
			{
				// An untitled scene needs a file first. The action follows once it is saved, with nothing
				// left to save or discard ("error" refuses rather than discards if that changed meanwhile).
				std::function<void()> afterSave;
				if (then)
					afterSave = [then] { then("error"); };
				SaveSceneAs(std::move(afterSave));
			}
			else if (then)
			{
				then(*decision);
			}
		}
		ImGui::EndPopup();
	}

	void EditorUI::DrawAbout()
	{
		if (m_ShowAbout)
		{
			ImGui::OpenPopup("About Melaphyre");
			m_ShowAbout = false;
		}
		ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
		if (!ImGui::BeginPopupModal("About Melaphyre", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
			return;
		ImGui::PushFont(m_Fonts.Bold, ImGui::GetStyle().FontSizeBase * 1.5f);
		ImGui::TextUnformatted("Melaphyre");
		ImGui::PopFont();
		ImGui::TextDisabled("A Unity-style 3D game engine and editor for people and AI agents.");
		ImGui::TextDisabled("Every edit is a command: the same ones the CLI, JSON-RPC and MCP use.");
		ImGui::Spacing();
		if (ImGui::Button("Close", ImVec2(120.0f * ImGui::GetStyle().FontScaleDpi, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
			ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}

	// --- IEditorUiService -----------------------------------------------------------------------------

	Result<ViewportImage> EditorUI::CaptureWindow()
	{
		return m_Host.CaptureFrame();
	}

	Result<void> EditorUI::OpenWindow(std::string_view window, bool focus)
	{
		EditorPanel* panel = FindPanel(window);
		if (!panel)
			return Error("there is no editor window '{}'", window);
		if (focus)
			panel->Focus();
		else
			panel->SetOpen(true);
		return {};
	}

	Result<void> EditorUI::SetLayout(std::string_view name)
	{
		return m_Layout->RequestPreset(name);
	}

	std::vector<std::string> EditorUI::GetLayoutNames() const
	{
		return LayoutManager::GetPresetNames();
	}

}
