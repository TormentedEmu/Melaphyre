#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Editor/CommandQueue.h"
#include "Editor/EditorPreferences.h"
#include "Editor/EditorState.h"
#include "Editor/NotificationCenter.h"
#include "Panels/EditorPanel.h"
#include "UI/EditorUI.h"
#include "UI/FileDialog.h"
#include "UI/LayoutManager.h"
#include "UI/ShortcutRegistry.h"
#include "UI/Widgets.h"
#include "Viewport/EditorViewportService.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

// The editor shell (Docs/Design/Editor.md §4, §17-§19, §22): the UI command queue, external tools,
// shortcut names, file dialog rules, preferences and view state files, the dock layout, and, in the
// headless UI harness, quitting, prompts, the file dialog, shortcuts under modals, notifications,
// recent projects and per-project persistence.

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	using Rect = std::pair<ImVec2, ImVec2>;

	constexpr const char* LayoutPanels[] = { "Scene", "Game", "Hierarchy", "Inspector", "Project", "Console" };

	std::string LayoutWindowName(std::string_view panel)
	{
		return std::string(panel) + "###" + std::string(panel);
	}

	LayoutManager MakeLayout()
	{
		return LayoutManager([](std::string_view panel) { return LayoutWindowName(panel); });
	}

	// A bare ImGui context with docking and six panel windows, without the editor: LayoutManager alone.
	class DockingContext
	{
	public:
		DockingContext()
			: m_Previous(ImGui::GetCurrentContext()), m_Context(ImGui::CreateContext())
		{
			ImGui::SetCurrentContext(m_Context);
			ImGuiIO& io = ImGui::GetIO();
			io.DisplaySize = ImVec2(1600.0f, 900.0f);
			io.DeltaTime = 1.0f / 60.0f;
			io.IniFilename = nullptr;
			io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
			io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
			io.Fonts->AddFontDefault();
		}

		~DockingContext()
		{
			ImGui::DestroyContext(m_Context);
			ImGui::SetCurrentContext(m_Previous);
		}

		DockingContext(const DockingContext&) = delete;
		DockingContext& operator=(const DockingContext&) = delete;

		// One frame: the dock space, `build` (DockBuilder calls), a pending preset (returned when built),
		// then the windows.
		std::optional<std::string> Frame(LayoutManager& layout, ImVec2 workSize, const std::function<void()>& build = {})
		{
			ImGui::NewFrame();
			ImGui::DockSpaceOverViewport(LayoutManager::GetDockSpaceId(), ImGui::GetMainViewport(), ImGuiDockNodeFlags_None);
			if (build)
				build();
			std::optional<std::string> built = layout.ApplyPending(workSize);
			for (const char* panel : LayoutPanels)
			{
				ImGui::Begin(LayoutWindowName(panel).c_str());
				ImGui::End();
			}
			ImGui::Render();
			Tests::UpdateNullTextures();
			return built;
		}

		// The dock node each panel's window is docked in (0: floating).
		std::map<std::string, ImGuiID> GetDockIds() const
		{
			std::map<std::string, ImGuiID> ids;
			for (const char* panel : LayoutPanels)
			{
				const ImGuiWindow* window = ImGui::FindWindowByName(LayoutWindowName(panel).c_str());
				ids[panel] = window ? window->DockId : 0;
			}
			return ids;
		}
	private:
		ImGuiContext* m_Previous = nullptr;
		ImGuiContext* m_Context = nullptr;
	};

	// The dock node of an editor panel's window (every tab of a node shares its rectangle).
	const ImGuiDockNode* DockNodeOf(EditorUiHarness& harness, const char* panelId)
	{
		EditorPanel* panel = harness.GetUI().FindPanel(panelId);
		REQUIRE(panel);
		const ImGuiWindow* window = ImGui::FindWindowByName(panel->GetWindowName().c_str());
		REQUIRE(window);
		REQUIRE(window->DockNode);
		return window->DockNode;
	}

	bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b)
	{
		std::error_code error;
		return std::filesystem::equivalent(a, b, error);
	}

	size_t CountEntities(Tests::EditorFixture& fixture)
	{
		return fixture.GetEditor().GetEditScene().GetEntitiesInHierarchyOrder().size();
	}

}

TEST_SUITE("Editor")
{
	// --- The UI command queue -----------------------------------------------------------------------

	TEST_CASE("Editor: the UI command queue runs in order, follows completions and reports failures")
	{
		Tests::EditorFixture fixture;
		CommandQueue queue;
		std::vector<std::string> order;
		auto first = [&order](const CommandResult& result) { order.push_back(result.IsOk() ? "first" : "error"); };
		auto renamed = [&](const CommandResult& result) {
			order.push_back(result.IsOk() ? "renamed" : "error");
			// A completion may enqueue a follow-up; it runs in the same flush.
			queue.Enqueue("entity.create", Json{ { "name", "Follow" } });
		};
		queue.Enqueue("entity.create", Json{ { "name", "First" } }, {}, first);
		queue.Enqueue("entity.rename", Json{ { "entity", "First" }, { "name", "Renamed" } }, {}, renamed);
		queue.Enqueue("entity.rename", Json{ { "entity", "Nobody" }, { "name", "X" } });
		CHECK(queue.GetPendingCount() == 3);
		NotificationCenter notifications;
		CHECK(queue.Flush(fixture.GetRegistry(), &notifications) == 4);
		CHECK(order == std::vector<std::string>{ "first", "renamed" });
		CHECK(queue.IsEmpty());
		CHECK(queue.GetExecutedCount() == 4);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Renamed" } })["total"] == 1);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Follow" } })["total"] == 1);
		REQUIRE(notifications.GetActive().size() == 1); // the failed rename
		CHECK(notifications.GetActive()[0].Specification.Severity == NotificationSeverity::Warning);

		// A completion that keeps enqueueing is cut off instead of hanging the frame.
		std::function<void(const CommandResult&)> forever;
		forever = [&](const CommandResult&) { queue.Enqueue("editor.selection", Json::object(), {}, forever); };
		queue.Enqueue("editor.selection", Json::object(), {}, forever);
		CHECK(queue.Flush(fixture.GetRegistry(), nullptr) == CommandQueue::MaxCommandsPerFlush);
		CHECK(queue.IsEmpty());
	}

	TEST_CASE("Editor: the UI command queue caps a flush per command and survives re-entry and throwing completions")
	{
		Tests::EditorFixture fixture;
		CommandQueue queue;
		NotificationCenter notifications;

		// Two follow-ups per completion double every batch: the cap still counts single commands.
		std::function<void(const CommandResult&)> twice;
		twice = [&](const CommandResult&) {
			queue.Enqueue("editor.selection", Json::object(), {}, twice);
			queue.Enqueue("editor.selection", Json::object(), {}, twice);
		};
		queue.Enqueue("editor.selection", Json::object(), {}, twice);
		CHECK(queue.Flush(fixture.GetRegistry(), nullptr) == CommandQueue::MaxCommandsPerFlush);
		CHECK(queue.IsEmpty());

		// A Flush started from a completion does nothing; the running one picks the new command up.
		size_t nested = 99;
		auto reenter = [&](const CommandResult&) {
			nested = queue.Flush(fixture.GetRegistry(), nullptr);
			queue.Enqueue("editor.selection", Json::object());
		};
		queue.Enqueue("editor.selection", Json::object(), {}, reenter);
		CHECK(queue.Flush(fixture.GetRegistry(), nullptr) == 2);
		CHECK(nested == 0);

		// Clear() drops what waits.
		queue.Enqueue("editor.selection", Json::object());
		queue.Enqueue("editor.selection", Json::object());
		queue.Clear();
		CHECK(queue.IsEmpty());
		CHECK(queue.Flush(fixture.GetRegistry(), nullptr) == 0);

		// A failure's notification has the error's hint on its own line.
		const CommandError expected = fixture.Fail("editor.setLayout", Json{ { "name", "Default" } }, ErrorCode::ViewUnavailable);
		const std::string hint = expected.Data.value("hint", std::string());
		REQUIRE_FALSE(hint.empty());
		CHECK(CommandQueue::DescribeFailure(expected) == expected.Message + "\n" + hint);
		queue.Enqueue("editor.setLayout", Json{ { "name", "Default" } });
		CHECK(queue.Flush(fixture.GetRegistry(), &notifications) == 1);
		REQUIRE(notifications.GetActive().size() == 1);
		CHECK(notifications.GetActive()[0].Specification.Title == "editor.setLayout failed");
		CHECK(notifications.GetActive()[0].Specification.Message == expected.Message + "\n" + hint);

		// A completion that reports failures itself gets no notification from the queue.
		bool reported = false;
		auto report = [&reported](const CommandResult& result) { reported = !result.IsOk(); };
		queue.Enqueue("editor.setLayout", Json{ { "name", "Default" } }, {}, report, CommandQueue::FailureReport::Completion);
		CHECK(queue.Flush(fixture.GetRegistry(), &notifications) == 1);
		CHECK(reported);
		CHECK(notifications.GetActive().size() == 1);

		// A throwing completion leaves the queue usable.
		auto fail = [](const CommandResult&) { throw std::runtime_error("completion failed"); };
		queue.Enqueue("editor.selection", Json::object(), {}, fail);
		CHECK_THROWS_AS(queue.Flush(fixture.GetRegistry(), nullptr), std::runtime_error);
		queue.Enqueue("editor.selection", Json::object());
		CHECK(queue.Flush(fixture.GetRegistry(), nullptr) == 1);
	}

	// --- External tools -----------------------------------------------------------------------------

	TEST_CASE("Editor: script editor arguments keep paths whole and replace placeholders once")
	{
		const std::filesystem::path file = std::filesystem::path("My Projects") / "Game" / "a{line}.lua";
		const std::string text = FileSystem::ToUTF8(file);
		using Arguments = std::vector<std::string>;
		CHECK(EditorUI::BuildScriptEditorArguments("-g {file}:{line}", file, 12) == Arguments{ "-g", text + ":12" });
		CHECK(EditorUI::BuildScriptEditorArguments("{file} --line {line}", file, 0) == Arguments{ text, "--line", "1" });
		CHECK(EditorUI::BuildScriptEditorArguments("--goto \"{file}:{line}\"  --new-window", file, 3) == Arguments{ "--goto", text + ":3", "--new-window" });
		CHECK(EditorUI::BuildScriptEditorArguments("--title \"\" {file}", file, 3) == Arguments{ "--title", "", text });
		CHECK(EditorUI::BuildScriptEditorArguments("+{line} {file}{file}", file, 7) == Arguments{ "+7", text + text });
		// Without {file} the file comes last.
		CHECK(EditorUI::BuildScriptEditorArguments(" \t--wait ", file, 5) == Arguments{ "--wait", text });
		CHECK(EditorUI::BuildScriptEditorArguments("", file, 5) == Arguments{ text });
	}

	// --- Shortcuts ------------------------------------------------------------------------------------

	TEST_CASE("Editor: every bindable key round-trips through its saved name and broken saved chords keep the defaults")
	{
		int bindable = 0;
		for (int value = ImGuiKey_NamedKey_BEGIN; value < ImGuiKey_NamedKey_END; value++)
		{
			const ImGuiKey key = static_cast<ImGuiKey>(value);
			if (!ShortcutRegistry::IsBindableKey(key))
				continue;
			bindable++;
			for (const ImGuiKeyChord modifiers : { 0, ImGuiMod_Ctrl | ImGuiMod_Shift, ImGuiMod_Alt | ImGuiMod_Super })
			{
				const ImGuiKeyChord chord = modifiers | key;
				INFO(ShortcutRegistry::FormatChord(chord));
				CHECK(ShortcutRegistry::ParseChord(ShortcutRegistry::FormatChord(chord)) == chord);
			}
		}
		// Every keyboard key (Tab to the ISO key) has a name, except the eight modifier keys.
		CHECK(bindable == (ImGuiKey_Oem102 - ImGuiKey_Tab + 1) - 8);
		for (const ImGuiKey key : { ImGuiKey_None, ImGuiKey_LeftCtrl, ImGuiKey_RightSuper, ImGuiKey_GamepadStart, ImGuiKey_MouseLeft })
			CHECK_FALSE(ShortcutRegistry::IsBindableKey(key));

		// F keys: F1 to F24 only, no overflow on long digit runs.
		for (const char* text : { "F99999999999", "F0", "F25", "F1x", "F01", "F-1" })
		{
			INFO(text);
			CHECK_FALSE(ShortcutRegistry::ParseChord(text).has_value());
		}
		CHECK(ShortcutRegistry::ParseChord("f24") == ImGuiKey_F24);
		CHECK(ShortcutRegistry::ParseChord("Ctrl+Num7") == (ImGuiMod_Ctrl | ImGuiKey_Keypad7));

		ShortcutRegistry registry;
		registry.Register({ "Edit/Rename", "Rename", static_cast<uint32_t>(ShortcutScope::Global), { ImGuiKey_F2 }, false, false, {} });
		registry.Register({ "Edit/Undo", "Undo", static_cast<uint32_t>(ShortcutScope::Global), { ImGuiMod_Ctrl | ImGuiKey_Z }, false, false, {} });
		// Only broken chords: the defaults stay, with a warning each and one for the action. An empty
		// list removes every chord on purpose.
		const std::vector<std::string> warnings = registry.LoadOverrides({ { "Edit/Rename", { "?", "Ctrl+" } }, { "Edit/Undo", {} } });
		CHECK(warnings.size() == 3);
		CHECK(registry.GetChords("Edit/Rename") == std::vector<ImGuiKeyChord>{ ImGuiKey_F2 });
		CHECK(registry.GetChords("Edit/Undo").empty());
		// A broken chord beside a good one: the good one is used.
		CHECK(registry.LoadOverrides({ { "Edit/Rename", { "Nope", "F3" } } }).size() == 1);
		CHECK(registry.GetChords("Edit/Rename") == std::vector<ImGuiKeyChord>{ ImGuiKey_F3 });
	}

	// --- File dialog rules ------------------------------------------------------------------------------

	TEST_CASE("Editor: file dialog rules list folders first in natural order and refuse unsafe names")
	{
		Tests::TemporaryDirectory directory("MelaphyreFileDialogRules");
		for (const char* folder : { "Zeta", "alpha", "Assets", "AssetsOld" })
			REQUIRE(FileSystem::CreateDirectories(directory / folder).IsOk());
		for (const char* file : { "Item10.scene", "Item2.scene", "b.scene" })
			REQUIRE(FileSystem::WriteTextAtomic(directory / file, "x").IsOk());
		const Result<std::vector<FileDialogEntry>> listing = FileDialogModel::List(directory.GetPath(), nullptr, false);
		REQUIRE(listing.IsOk());
		std::vector<std::string> names;
		for (const FileDialogEntry& entry : *listing)
			names.push_back(entry.Name);
		CHECK(names == std::vector<std::string>{ "alpha", "Assets", "AssetsOld", "Zeta", "b.scene", "Item2.scene", "Item10.scene" });

		// The root lock compares whole path parts: a sibling sharing a prefix is outside.
		CHECK(FileDialogModel::IsInside(directory / "Assets", directory / "Assets"));
		CHECK_FALSE(FileDialogModel::IsInside(directory / "AssetsOld", directory / "Assets"));
		CHECK_FALSE(FileDialogModel::IsInside(directory / "AssetsOld" / "x.scene", directory / "Assets"));

		CHECK_FALSE(FileDialogModel::ValidateFileName("a\tb").empty());
		CHECK_FALSE(FileDialogModel::ValidateFileName(std::string("a\0b", 3)).empty());
		CHECK_FALSE(FileDialogModel::ValidateFileName("name ").empty());
		CHECK_FALSE(FileDialogModel::ValidateFileName("lpt9.txt").empty());
		CHECK_FALSE(FileDialogModel::ValidateFileName("con.tar.gz").empty());
		CHECK(FileDialogModel::ValidateFileName("lpt10.txt").empty());
		CHECK(FileDialogModel::ValidateFileName("conference.txt").empty());

		// A name with another type's extension still gets the filter's: a scene must end in .scene.
		const FileFilter scenes{ "Scenes", { ".scene" } };
		CHECK(FileDialogModel::WithExtension("Main.mat", &scenes) == "Main.mat.scene");
		CHECK(FileDialogModel::WithExtension("Main.Scene", &scenes) == "Main.Scene");

		// Places: the home folder and the file system roots, which are labelled like "C:" or "/".
		const Result<std::filesystem::path> home = Platform::GetHomeDirectory();
		REQUIRE(home.IsOk());
		CHECK(FileSystem::IsDirectory(*home));
		CHECK_FALSE(Platform::GetFileSystemRoots().empty());
		size_t roots = 0;
		for (const FileDialogPlace& place : FileDialogModel::GetPlaces(directory.GetPath()))
		{
			if (!place.FileSystemRoot)
				continue;
			roots++;
			const bool label = place.Label == "/" || (place.Label.size() == 2 && place.Label[1] == ':');
			INFO(place.Label);
			CHECK(label);
		}
		CHECK(roots == Platform::GetFileSystemRoots().size());
	}

	// --- Preferences and view state files ----------------------------------------------------------------

	TEST_CASE("Editor: preferences files keep defaults for bad values and ignore keys of older editors")
	{
		std::vector<std::string> warnings;
		std::string yaml = "FileVersion: 1\nGeneral:\n  RecentProjects: [P0, [nested], {a: b}, P1";
		for (int i = 2; i < 14; i++)
			yaml += ", P" + std::to_string(i);
		yaml += "]\n";
		Result<EditorPreferences> loaded = EditorPreferences::FromYaml(yaml, &warnings);
		REQUIRE(loaded.IsOk());
		REQUIRE(loaded->RecentProjects.size() == EditorPreferences::MaxRecentProjects);
		CHECK(loaded->RecentProjects[0] == "P0");
		CHECK(loaded->RecentProjects[1] == "P1"); // the nested sequence and map were skipped
		CHECK(loaded->RecentProjects.back() == "P9");

		// The play-mode tint: three channels, clamped; anything else keeps the default, with a warning.
		warnings.clear();
		loaded = EditorPreferences::FromYaml("Colors:\n  PlayModeTint: [2, -1, 0.5]\n", &warnings);
		REQUIRE(loaded.IsOk());
		CHECK(loaded->PlayModeTint == glm::vec3(1.0f, 0.0f, 0.5f));
		CHECK(warnings.empty());
		loaded = EditorPreferences::FromYaml("Colors:\n  PlayModeTint: [0.1, 0.2]\n", &warnings);
		REQUIRE(loaded.IsOk());
		CHECK(loaded->PlayModeTint == EditorPreferences().PlayModeTint);
		CHECK(warnings.size() == 1);

		// A NaN scale keeps the default and says so.
		warnings.clear();
		loaded = EditorPreferences::FromYaml("General:\n  UiScale: .nan\n", &warnings);
		REQUIRE(loaded.IsOk());
		CHECK(loaded->UiScale == 1.0f);
		REQUIRE(warnings.size() == 1);
		CHECK(warnings[0].find("UiScale") != std::string::npos);

		// Keys of older editors (and unknown ones) load without complaint and are not written back.
		warnings.clear();
		loaded = EditorPreferences::FromYaml("General:\n  LoadLastProject: false\n  Unknown: 3\nSceneView:\n  GridOpacity: 0.5\n  FlySpeed: 3\n", &warnings);
		REQUIRE(loaded.IsOk());
		CHECK(loaded->FlySpeed == 3.0f);
		CHECK(warnings.empty());
		CHECK(loaded->ToYaml().find("GridOpacity") == std::string::npos);
		CHECK(loaded->ToYaml().find("LoadLastProject") == std::string::npos);

		CHECK(EditorPreferences::FromYaml("- a\n- b\n").IsError()); // not a map

		// Files: a missing one gives the defaults, an empty path is refused, a saved one loads back.
		Tests::TemporaryDirectory directory("MelaphyrePreferencesFiles");
		CHECK(EditorPreferences::Load(directory / "Missing.yaml") == EditorPreferences());
		EditorPreferences preferences;
		CHECK(preferences.Save({}).IsError());
		preferences.ShowRemoteActivity = false;
		preferences.AddRecentProject("D:/A");
		preferences.AddRecentProject("D:/B");
		preferences.RemoveRecentProject("D:/A");
		CHECK(preferences.RecentProjects == std::vector<std::string>{ "D:/B" });
		REQUIRE(preferences.Save(directory / "Preferences.yaml").IsOk());
		CHECK(EditorPreferences::Load(directory / "Preferences.yaml") == preferences);
	}

	TEST_CASE("Editor: view state files clamp values and skip malformed entries")
	{
		CHECK(EditorState::FromYaml("[1, 2]").IsError());
		CHECK(EditorState::FromYaml("FileVersion: 2\n").IsError());

		std::vector<std::string> warnings;
		Result<EditorState> state = EditorState::FromYaml("SceneCamera:\n  Pitch: 120\n  FieldOfView: 500\nTools:\n  SnapMove: [0, 0, 0]\n", &warnings);
		REQUIRE(state.IsOk());
		CHECK(state->CameraPitch == doctest::Approx(89.9f));
		CHECK(state->CameraFieldOfView == doctest::Approx(179.0f));
		CHECK(state->SnapMove == glm::vec3(0.001f));
		CHECK(warnings.empty());
		state = EditorState::FromYaml("SceneCamera:\n  Pitch: -100\n  FieldOfView: 0\n");
		REQUIRE(state.IsOk());
		CHECK(state->CameraPitch == doctest::Approx(-89.9f));
		CHECK(state->CameraFieldOfView == doctest::Approx(1.0f));

		// Vectors need three numbers, open windows booleans; Game view sizes stop at 8192.
		state = EditorState::FromYaml("Tools:\n  SnapMove: [1, 2]\nSceneCamera:\n  Pivot: [a, b, c]\nOpenWindows:\n  Lighting: maybe\n  Console: true\nGameView:\n  Aspect: 7\n  Width: 100000\n  Height: 9000\n", &warnings);
		REQUIRE(state.IsOk());
		CHECK(warnings.size() == 2);
		CHECK(state->SnapMove == EditorState().SnapMove);
		CHECK(state->CameraPivot == EditorState().CameraPivot);
		CHECK(state->OpenWindows == std::map<std::string, bool>{ { "Console", true } });
		CHECK(state->GameResolution.Aspect == GameAspect::Fixed);
		CHECK(state->GameResolution.Width == 8192u);
		CHECK(state->GameResolution.Height == 8192u);

		// NaN keeps the default and warns.
		warnings.clear();
		state = EditorState::FromYaml("SceneCamera:\n  Distance: .nan\n", &warnings);
		REQUIRE(state.IsOk());
		CHECK(state->CameraDistance == EditorState().CameraDistance);
		CHECK(warnings.size() == 1);

		// Files: Library/EditorState.yaml (created with its folder), missing or broken ones give defaults.
		Tests::TemporaryDirectory directory("MelaphyreEditorStateFiles");
		const std::filesystem::path file = EditorState::GetFile(directory.GetPath());
		CHECK(file == directory / "Library" / "EditorState.yaml");
		EditorState saved;
		saved.BrowserFolder = "Assets/Models";
		saved.OpenWindows["Lighting"] = true;
		CHECK(saved.Save({}).IsError());
		REQUIRE(saved.Save(file).IsOk());
		CHECK(EditorState::Load(file).ToYaml() == saved.ToYaml());
		CHECK(EditorState::Load(directory / "Missing.yaml").ToYaml() == EditorState().ToYaml());
		REQUIRE(FileSystem::WriteTextAtomic(file, "Tools: [broken").IsOk());
		CHECK(EditorState::Load(file).ToYaml() == EditorState().ToYaml());
	}

	// --- The dock layout ----------------------------------------------------------------------------------

	TEST_CASE("Editor: layouts load from the ini, rebuild Default only without a usable dock tree and wait for a real work area")
	{
		const ImVec2 workSize(1600.0f, 860.0f);
		Tests::TemporaryDirectory directory("MelaphyreLayouts");

		// A missing file builds Default.
		{
			DockingContext context;
			LayoutManager layout = MakeLayout();
			layout.LoadIni(directory / "Missing.ini");
			const std::optional<std::string> built = context.Frame(layout, workSize);
			REQUIRE(built);
			CHECK(*built == "Default");
			CHECK_FALSE(context.Frame(layout, workSize).has_value());
		}

		// A file without our version marker builds Default and says why.
		{
			const std::filesystem::path file = directory / "Foreign.ini";
			REQUIRE(FileSystem::WriteTextAtomic(file, "[Window][Scene###Scene]\nPos=10,10\nSize=300,200\n").IsOk());
			DockingContext context;
			LayoutManager layout = MakeLayout();
			const Tests::LogCapture log;
			layout.LoadIni(file);
			CHECK(log.Contains("another version"));
			const std::optional<std::string> built = context.Frame(layout, workSize);
			REQUIRE(built);
			CHECK(*built == "Default");
		}

		// A saved preset comes back as the same dock tree, without a rebuild.
		const std::filesystem::path wideFile = directory / "Wide.ini";
		std::map<std::string, ImGuiID> wide;
		{
			DockingContext context;
			LayoutManager layout = MakeLayout();
			REQUIRE(layout.RequestPreset("Wide").IsOk());
			const std::optional<std::string> built = context.Frame(layout, workSize);
			REQUIRE(built);
			CHECK(*built == "Wide");
			context.Frame(layout, workSize);
			context.Frame(layout, workSize);
			wide = context.GetDockIds();
			CHECK(wide.at("Scene") != 0);
			layout.SaveIni(wideFile, true);
		}
		{
			DockingContext context;
			LayoutManager layout = MakeLayout();
			layout.LoadIni(wideFile);
			CHECK_FALSE(context.Frame(layout, workSize).has_value());
			context.Frame(layout, workSize);
			CHECK(context.GetDockIds() == wide);
		}

		// Every panel tabbed into the dock space itself (no split) is a layout too, not "nothing saved".
		const std::filesystem::path tabbedFile = directory / "Tabbed.ini";
		std::map<std::string, ImGuiID> tabbed;
		{
			DockingContext context;
			LayoutManager layout = MakeLayout();
			auto dockAllInOne = [workSize] {
				const ImGuiID dockspace = LayoutManager::GetDockSpaceId();
				ImGui::DockBuilderRemoveNode(dockspace);
				ImGui::DockBuilderAddNode(dockspace, static_cast<ImGuiDockNodeFlags>(ImGuiDockNodeFlags_DockSpace));
				ImGui::DockBuilderSetNodeSize(dockspace, workSize);
				for (const char* panel : LayoutPanels)
					ImGui::DockBuilderDockWindow(LayoutWindowName(panel).c_str(), dockspace);
				ImGui::DockBuilderFinish(dockspace);
			};
			context.Frame(layout, workSize, dockAllInOne);
			context.Frame(layout, workSize);
			context.Frame(layout, workSize);
			tabbed = context.GetDockIds();
			for (const auto& [panel, node] : tabbed)
			{
				INFO(panel);
				CHECK(node == LayoutManager::GetDockSpaceId());
			}
			const ImGuiDockNode* dockspace = ImGui::DockBuilderGetNode(LayoutManager::GetDockSpaceId());
			REQUIRE(dockspace);
			CHECK(dockspace->IsLeafNode());
			layout.SaveIni(tabbedFile, true);
		}
		{
			DockingContext context;
			LayoutManager layout = MakeLayout();
			layout.LoadIni(tabbedFile);
			CHECK_FALSE(context.Frame(layout, workSize).has_value());
			context.Frame(layout, workSize);
			CHECK(context.GetDockIds() == tabbed);
		}

		// A preset waits while the work area is under 64 px (the first frames of a window).
		{
			DockingContext context;
			LayoutManager layout = MakeLayout();
			REQUIRE(layout.RequestPreset("Tall").IsOk());
			CHECK(layout.RequestPreset("Nope").IsError());
			CHECK_FALSE(context.Frame(layout, ImVec2(40.0f, 860.0f)).has_value());
			CHECK_FALSE(context.Frame(layout, ImVec2(1600.0f, 63.0f)).has_value());
			const std::optional<std::string> built = context.Frame(layout, workSize);
			REQUIRE(built);
			CHECK(*built == "Tall");
		}
	}

	TEST_CASE("Editor: utility windows cascade from the centre of the work area and stay inside it")
	{
		const ImVec2 workPos(0.0f, 50.0f);
		const ImVec2 workSize(1600.0f, 800.0f);
		const ImVec2 size(400.0f, 300.0f);
		auto check = [](const FloatingWindowRect& rect, ImVec2 position, ImVec2 expectedSize) {
			CHECK(rect.Position.x == doctest::Approx(position.x));
			CHECK(rect.Position.y == doctest::Approx(position.y));
			CHECK(rect.Size.x == doctest::Approx(expectedSize.x));
			CHECK(rect.Size.y == doctest::Approx(expectedSize.y));
		};

		// Centred across, the top a tenth of the way down whatever the height, then one step down and to
		// the right per slot (so every title bar stays in view).
		check(LayoutManager::GetCascadeRect(workPos, workSize, size, 0, 40.0f), ImVec2(600.0f, 130.0f), size);
		check(LayoutManager::GetCascadeRect(workPos, workSize, ImVec2(400.0f, 600.0f), 0, 40.0f), ImVec2(600.0f, 130.0f), ImVec2(400.0f, 600.0f));
		check(LayoutManager::GetCascadeRect(workPos, workSize, size, 2, 40.0f), ImVec2(680.0f, 210.0f), size);
		// Far cascades stop at the far edges; larger windows shrink to the work area.
		check(LayoutManager::GetCascadeRect(workPos, workSize, size, 50, 40.0f), ImVec2(1200.0f, 550.0f), size);
		check(LayoutManager::GetCascadeRect(workPos, workSize, ImVec2(2000.0f, 1000.0f), 1, 40.0f), workPos, workSize);
		// The first frames (no work area yet) and nonsense input still give a pixel inside it.
		check(LayoutManager::GetCascadeRect(workPos, ImVec2(0.0f, 0.0f), size, -3, -1.0f), workPos, ImVec2(1.0f, 1.0f));
		check(LayoutManager::GetCascadeRect(workPos, workSize, ImVec2(0.0f, -5.0f), 0, 40.0f), ImVec2(799.5f, 130.0f), ImVec2(1.0f, 1.0f));
	}

	// --- The UI harness -------------------------------------------------------------------------------------

	TEST_CASE("Editor UI harness: quitting asks about unsaved changes and the host closes only after the answer")
	{
		Tests::EditorFixture fixture(true, "3DStarter");
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		EditorUI& ui = harness.GetUI();

		// A clean scene: the host closes at once.
		REQUIRE_FALSE(fixture.GetEditor().IsSceneDirty());
		ui.RequestQuit();
		CHECK(harness.m_CloseRequested);
		harness.m_CloseRequested = false;
		harness.Frame(2);
		CHECK_FALSE(ui.IsQuitPending());

		// Unsaved changes: nothing closes until the prompt is answered. Cancel (Escape) keeps the editor.
		fixture.CreateEntity(Json{ { "name", "Unsaved" } });
		REQUIRE(fixture.GetEditor().IsSceneDirty());
		ui.RequestQuit();
		harness.Frame(3);
		CHECK_FALSE(harness.m_CloseRequested);
		CHECK(ui.IsQuitPending());
		REQUIRE(ui.GetPromptButtonRect("cancel"));
		harness.PressKey(ImGuiKey_Escape);
		CHECK_FALSE(harness.m_CloseRequested);
		CHECK_FALSE(ui.IsQuitPending());
		CHECK(fixture.GetEditor().IsSceneDirty());

		// Don't Save closes without saving. A window focused meanwhile (a remote editor.openWindow) does
		// not close the prompt: focusing a window would close open modal popups.
		ui.RequestQuit();
		harness.Frame(3);
		fixture.Call("editor.openWindow", Json{ { "window", "Console" }, { "focus", true } });
		harness.Frame(3);
		CHECK(ImGui::IsPopupOpen("Unsaved Changes", ImGuiPopupFlags_AnyPopupId));
		const std::optional<Rect> discard = ui.GetPromptButtonRect("discard");
		REQUIRE(discard);
		harness.Click(Center(*discard));
		CHECK(harness.m_CloseRequested);
		CHECK(fixture.GetEditor().IsSceneDirty());

		// Save writes the scene first, then the host closes.
		harness.m_CloseRequested = false;
		harness.Frame(2);
		ui.RequestQuit();
		harness.Frame(3);
		const std::optional<Rect> save = ui.GetPromptButtonRect("save");
		REQUIRE(save);
		harness.Click(Center(*save));
		CHECK(harness.m_CloseRequested);
		CHECK_FALSE(fixture.GetEditor().IsSceneDirty());
	}

	TEST_CASE("Editor UI harness: Save in the prompt for an untitled scene asks for a file, then goes on")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.Call("scene.new", Json{ { "template", "Empty" }, { "unsavedChanges", "discard" } });
		fixture.CreateEntity(Json{ { "name", "Unsaved" } });
		REQUIRE(fixture.GetEditor().GetScenePath().empty());
		REQUIRE(fixture.GetEditor().IsSceneDirty());
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		EditorUI& ui = harness.GetUI();
		FileDialog& dialog = ui.GetFileDialog();

		// Save As first: the quit waits for the file. Cancelling it ends the quit, nothing is saved.
		ui.RequestQuit();
		harness.Frame(3);
		std::optional<Rect> save = ui.GetPromptButtonRect("save");
		REQUIRE(save);
		harness.Click(Center(*save));
		REQUIRE(dialog.IsOpen());
		CHECK_FALSE(harness.m_CloseRequested);
		CHECK(ui.IsQuitPending());
		harness.Frame(2);
		const std::optional<Rect> cancel = dialog.GetItemRect("cancel");
		REQUIRE(cancel);
		harness.Click(Center(*cancel));
		CHECK_FALSE(dialog.IsOpen());
		CHECK_FALSE(ui.IsQuitPending());
		CHECK_FALSE(harness.m_CloseRequested);
		CHECK(fixture.GetEditor().GetScenePath().empty());

		// Saving through it: the scene gets its file, then the quit goes on.
		ui.RequestQuit();
		harness.Frame(3);
		save = ui.GetPromptButtonRect("save");
		REQUIRE(save);
		harness.Click(Center(*save));
		REQUIRE(dialog.IsOpen());
		harness.Frame(2);
		const std::optional<Rect> accept = dialog.GetItemRect("accept");
		REQUIRE(accept);
		harness.Click(Center(*accept));
		CHECK_FALSE(dialog.IsOpen());
		CHECK(harness.m_CloseRequested);
		CHECK(fixture.GetEditor().GetScenePath().ends_with("New Scene.scene"));
		CHECK_FALSE(fixture.GetEditor().IsSceneDirty());
	}

	TEST_CASE("Editor UI harness: Enter in the file dialog's path field navigates without accepting")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(2);
		FileDialog& dialog = harness.GetUI().GetFileDialog();
		std::optional<std::filesystem::path> accepted;
		FileDialogSpecification specification;
		specification.Mode = FileDialogMode::SelectFolder;
		specification.Title = "Pick a folder";
		specification.InitialDirectory = fixture.GetProjectDirectory();
		dialog.Open(specification, [&accepted](const std::filesystem::path& path) { accepted = path; });
		harness.Frame(3);

		const std::optional<Rect> pathField = dialog.GetItemRect("path");
		REQUIRE(pathField);
		harness.Click(Center(*pathField));
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.PressKey(ImGuiKey_A, ImGuiMod_Ctrl); // the whole path, replaced by the typing
		const std::filesystem::path assets = fixture.GetProjectDirectory() / "Assets";
		harness.TypeText(FileSystem::ToUTF8(assets));
		harness.PressKey(ImGuiKey_Enter);
		CHECK(dialog.IsOpen());
		CHECK_FALSE(accepted.has_value());
		CHECK(SamePath(dialog.GetDirectory(), assets));

		// The Select button takes the folder now listed.
		const std::optional<Rect> select = dialog.GetItemRect("accept");
		REQUIRE(select);
		harness.Click(Center(*select));
		CHECK_FALSE(dialog.IsOpen());
		REQUIRE(accepted);
		CHECK(SamePath(*accepted, assets));
	}

	TEST_CASE("Editor UI harness: the file dialog keeps its selection by name across a refresh")
	{
		Tests::EditorFixture fixture(true, "Empty");
		Tests::TemporaryDirectory directory("MelaphyreDialogSelection");
		REQUIRE(FileSystem::CreateDirectories(directory / "B").IsOk());
		REQUIRE(FileSystem::CreateDirectories(directory / "C").IsOk());
		EditorUiHarness harness(fixture);
		harness.Frame(2);
		FileDialog& dialog = harness.GetUI().GetFileDialog();
		std::optional<std::filesystem::path> accepted;
		FileDialogSpecification specification;
		specification.Mode = FileDialogMode::SelectFolder;
		specification.InitialDirectory = directory.GetPath();
		dialog.Open(specification, [&accepted](const std::filesystem::path& path) { accepted = path; });
		harness.Frame(3);
		const std::optional<Rect> row = dialog.GetRowRect("C");
		REQUIRE(row);
		harness.Click(Center(*row));

		// A new folder sorts before the selected one; the selection stays on C.
		REQUIRE(FileSystem::CreateDirectories(directory / "A").IsOk());
		dialog.Refresh();
		harness.Frame();
		const std::optional<Rect> select = dialog.GetItemRect("accept");
		REQUIRE(select);
		harness.Click(Center(*select));
		REQUIRE(accepted);
		CHECK(accepted->filename() == "C");
	}

	TEST_CASE("Editor UI harness: global shortcuts wait while a modal is open or keys are being captured")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		const size_t before = CountEntities(fixture);
		// Ctrl+Shift+N (Create Empty) works...
		harness.PressKey(ImGuiKey_N, ImGuiMod_Ctrl | ImGuiMod_Shift);
		CHECK(CountEntities(fixture) == before + 1);

		// ...but not under the file dialog,
		FileDialogSpecification specification;
		specification.Mode = FileDialogMode::SelectFolder;
		specification.InitialDirectory = fixture.GetProjectDirectory();
		harness.GetUI().GetFileDialog().Open(specification, {});
		harness.Frame(2);
		harness.PressKey(ImGuiKey_N, ImGuiMod_Ctrl | ImGuiMod_Shift);
		CHECK(CountEntities(fixture) == before + 1);
		harness.PressKey(ImGuiKey_Escape);
		CHECK_FALSE(harness.GetUI().GetFileDialog().IsOpen());

		// ...nor while Preferences captures the keys of a new chord.
		harness.SetExtraDraw([&harness]() { harness.GetUI().SuspendGlobalShortcuts(); });
		harness.PressKey(ImGuiKey_N, ImGuiMod_Ctrl | ImGuiMod_Shift);
		CHECK(CountEntities(fixture) == before + 1);
		harness.SetExtraDraw({});
		harness.Frame();
		harness.PressKey(ImGuiKey_N, ImGuiMod_Ctrl | ImGuiMod_Shift);
		CHECK(CountEntities(fixture) == before + 2);
	}

	TEST_CASE("Editor UI harness: scene shortcuts do nothing in play mode, like their menu items")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(2);
		fixture.Call("play.start");
		harness.Frame(2);
		harness.PressKey(ImGuiKey_O, ImGuiMod_Ctrl);
		CHECK_FALSE(harness.GetUI().GetFileDialog().IsOpen());
		fixture.Call("play.stop");
		harness.Frame(2);
		harness.PressKey(ImGuiKey_O, ImGuiMod_Ctrl);
		CHECK(harness.GetUI().GetFileDialog().IsOpen());
	}

	TEST_CASE("Editor UI harness: the remote activity pulse runs on the UI clock and follows the preference")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(2);
		EditorUI& ui = harness.GetUI();
		CHECK_FALSE(ui.HasRecentRemoteActivity());

		RemoteActivity activity;
		activity.Connections = 1;
		activity.CommandCount = 3;
		activity.RecentCommands = { "entity.create" };
		ui.SetRemoteActivity(activity);
		CHECK(ui.HasRecentRemoteActivity());
		harness.Frame(30); // half a second
		CHECK(ui.HasRecentRemoteActivity());
		ui.SetRemoteActivity(activity); // the same count: no new pulse
		harness.Frame(31);
		CHECK_FALSE(ui.HasRecentRemoteActivity());

		activity.CommandCount = 4;
		ui.SetRemoteActivity(activity);
		CHECK(ui.HasRecentRemoteActivity());
		ui.GetPreferences().ShowRemoteActivity = false;
		CHECK_FALSE(ui.HasRecentRemoteActivity());
		harness.Frame(2); // the status bar draws without the list
	}

	TEST_CASE("Editor UI harness: the status bar shows background imports until they are applied")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(2);
		CHECK_FALSE(harness.GetUI().IsShowingImportProgress());

		AssetManagerBase& assets = AssetManager::GetActive();
		assets.SetImportThreads(1);
		const std::filesystem::path file = fixture.GetProjectDirectory() / "Assets" / "Wood.png";
		std::filesystem::copy_file(Tests::GetSyntheticImage("rgba8.png"), file);
		const AssetHandle wood = *assets.ResolveReference("Assets/Wood.png");
		CHECK(assets.RequestAsset(wood) == nullptr);
		// Shown until a frame applies the finished import (the worker may be done already).
		harness.Frame(1);
		CHECK(harness.GetUI().IsShowingImportProgress());
		harness.SweepMouse();

		REQUIRE(assets.WaitForImports(std::chrono::seconds(60)));
		harness.Frame(1);
		CHECK_FALSE(harness.GetUI().IsShowingImportProgress());
		CHECK(assets.IsAssetLoaded(wood));
		assets.SetImportThreads(0);
	}

	TEST_CASE("Editor UI harness: projects open at the end of the frame and a missing recent one can be removed")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::filesystem::path original = fixture.GetProjectDirectory();
		EditorUiHarness harness(fixture);
		harness.Frame(2);
		EditorUI& ui = harness.GetUI();
		const std::vector<std::string>& recent = ui.GetPreferences().RecentProjects;
		const auto& notifications = fixture.GetEditor().GetNotifications().GetActive();

		const std::string missing = FileSystem::ToUTF8(fixture.GetTemporaryDirectory() / "Gone");
		ui.GetPreferences().AddRecentProject(missing);
		ui.OpenProject(missing, true);
		harness.Frame();
		REQUIRE(notifications.size() == 1); // the project's own report, not the queue's as well
		const uint64_t failure = notifications.back().ID;
		CHECK(notifications.back().Specification.Title == "Cannot open the project");
		CHECK(notifications.back().Specification.Severity == NotificationSeverity::Error);
		REQUIRE(notifications.back().Specification.Actions.size() == 1);
		CHECK(SamePath(fixture.GetEditor().GetProjectDirectory(), original));

		// Its action button removes the entry, and the toast. (A new toast sizes itself in its first
		// frame and only then stands where it stays.)
		harness.Frame(2);
		const std::optional<Rect> remove = ui.GetNotificationActionRect(failure, 0);
		REQUIRE(remove);
		harness.Click(Center(*remove));
		CHECK(std::find(recent.begin(), recent.end(), missing) == recent.end());
		CHECK(notifications.empty());

		// A project that opens moves to the front of the list (the original one, after switching away).
		// Switching saved the previous project's layout and view state.
		const std::filesystem::path other = fixture.GetTemporaryDirectory() / "Other";
		REQUIRE_FALSE(FileSystem::Exists(LayoutManager::GetIniFile(original)));
		fixture.Call("project.create", Json{ { "path", FileSystem::ToUTF8(other) }, { "unsavedChanges", "discard" } });
		harness.Frame(2);
		CHECK(FileSystem::Exists(LayoutManager::GetIniFile(original)));
		CHECK(FileSystem::Exists(EditorState::GetFile(original)));
		const std::string originalPath = FileSystem::ToUTF8(original);
		ui.OpenProject(originalPath);
		CHECK_FALSE(SamePath(fixture.GetEditor().GetProjectDirectory(), original)); // queued, not run at once
		harness.Frame(2);
		CHECK(SamePath(fixture.GetEditor().GetProjectDirectory(), original));
		REQUIRE_FALSE(recent.empty());
		CHECK(recent.front() == originalPath);
	}

	TEST_CASE("Editor UI harness: a notification action may post and dismiss notifications")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(2);
		NotificationCenter& notifications = fixture.GetEditor().GetNotifications();
		// The action floods the list while the toasts are being drawn: it must run after them.
		auto flood = [&notifications] {
			for (int i = 0; i < 7; i++)
				notifications.Post({ NotificationSeverity::Info, "", "flood " + std::to_string(i), 0.0f, {}, false });
		};
		NotificationSpecification specification;
		specification.Severity = NotificationSeverity::Error;
		specification.Title = "Act";
		specification.Message = "Click the action";
		specification.Log = false;
		specification.Actions.push_back({ "Flood", flood });
		const uint64_t id = notifications.Post(std::move(specification));
		harness.Frame(2);
		const std::optional<Rect> action = harness.GetUI().GetNotificationActionRect(id, 0);
		REQUIRE(action);
		harness.Click(Center(*action));
		CHECK(notifications.GetActive().size() == NotificationCenter::MaxVisible);
		CHECK(notifications.GetActive().back().Specification.Message == "flood 6");
	}

	TEST_CASE("Editor UI harness: Move To View is one undo entry for the whole selection")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.CreateEntity(Json{ { "name", "A" } });
		fixture.CreateEntity(Json{ { "name", "B" } });
		EditorViewportService viewports(fixture.GetEditor());
		EditorUiHarness harness(fixture, &viewports);
		harness.Frame(3);
		viewports.GetCamera().SetPivot(glm::vec3(3.0f, 4.0f, 5.0f));
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "A", "B" }) } });
		harness.Frame();
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();
		harness.PressKey(ImGuiKey_F, ImGuiMod_Ctrl | ImGuiMod_Alt);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);
		for (const char* name : { "A", "B" })
		{
			INFO(name);
			CHECK(fixture.Component(name, "Transform")["Translation"] == Json::array({ 3, 4, 5 }));
		}
		fixture.Call("editor.undo");
		CHECK(fixture.Component("A", "Transform")["Translation"] == Json::array({ 0, 0, 0 }));
		CHECK(fixture.Component("B", "Transform")["Translation"] == Json::array({ 0, 0, 0 }));
	}

	TEST_CASE("Editor UI harness: scripts open for editing only, never other files, folders or missing files")
	{
		// The platform side refuses what is not an existing file (nothing is launched).
		Tests::TemporaryDirectory directory("MelaphyreOpenForEditing");
		CHECK(Platform::OpenForEditing(directory.GetPath()).IsError());
		CHECK(Platform::OpenForEditing(directory / "Missing.lua").IsError());

		// Without an editor command, only .lua and .cs files reach the system's editor.
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		harness.Frame(2);
		EditorUI& ui = harness.GetUI();
		ui.GetPreferences().ScriptEditorCommand.clear();
		const auto& notifications = fixture.GetEditor().GetNotifications().GetActive();
		const size_t before = notifications.size();
		ui.OpenScriptEditor(directory / "Tool.exe", 1);
		REQUIRE(notifications.size() == before + 1);
		CHECK(notifications.back().Specification.Title == "Cannot open the script");
		CHECK(notifications.back().Specification.Message.find("is not a script") != std::string::npos);
	}

	TEST_CASE("Editor UI harness: rename follows its rebindable shortcut and an unconsumed request expires")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.CreateEntity(Json{ { "name", "Alpha" } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		EditorUI& ui = harness.GetUI();
		CHECK(ui.GetShortcuts().GetChords("Edit/Rename") == std::vector<ImGuiKeyChord>{ ImGuiKey_F2 });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "Alpha" }) } });

		// Requested while no renaming panel has focus: focusing the Hierarchy later starts nothing.
		EditorPanel* scene = ui.FindPanel("Scene");
		EditorPanel* hierarchy = ui.FindPanel("Hierarchy");
		REQUIRE(scene);
		REQUIRE(hierarchy);
		scene->Focus();
		harness.Frame(2);
		ui.RequestRename();
		harness.Frame(3);
		hierarchy->Focus();
		harness.Frame(3);
		CHECK_FALSE(ImGui::GetIO().WantTextInput);

		// The rebound chord renames in the focused Hierarchy (the registry's chord, not a fixed key).
		REQUIRE(ui.GetShortcuts().SetChords("Edit/Rename", { ImGuiKey_F3 }));
		CHECK(ui.GetShortcuts().GetLabel("Edit/Rename") == "F3");
		harness.PressKey(ImGuiKey_F2);
		harness.Frame(2);
		CHECK_FALSE(ImGui::GetIO().WantTextInput); // the old chord does nothing now
		harness.PressKey(ImGuiKey_F3);
		harness.Frame(2);
		CHECK(ImGui::GetIO().WantTextInput);
	}

	TEST_CASE("Editor UI harness: the fly speed preference sets the camera now and in projects opened for the first time")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorViewportService viewports(fixture.GetEditor());
		EditorUiHarness harness(fixture, &viewports);
		harness.Frame(2);
		EditorUI& ui = harness.GetUI();

		const EditorPreferences before = ui.GetPreferences();
		ui.GetPreferences().FlySpeed = 2.5f;
		ui.ApplyPreferences(before);
		CHECK(viewports.GetCamera().GetFlySpeed() == doctest::Approx(2.5f));

		// A project without saved view state starts with the preference; each project then keeps its own.
		ui.GetPreferences().FlySpeed = 4.0f;
		viewports.GetCamera().SetFlySpeed(1.0f);
		const std::filesystem::path other = fixture.GetTemporaryDirectory() / "Other";
		fixture.Call("project.create", Json{ { "path", FileSystem::ToUTF8(other) }, { "unsavedChanges", "discard" } });
		harness.Frame(2);
		CHECK(viewports.GetCamera().GetFlySpeed() == doctest::Approx(4.0f));
	}

	TEST_CASE("Editor UI harness: utility windows open cascaded at a size that shows them and stay where they were moved")
	{
		Tests::EditorFixture fixture(true, "3DStarter");
		const char* utilities[] = { "Lighting", "ProjectSettings", "Build", "UndoHistory" };
		auto windowOf = [](EditorUiHarness& harness, const char* id) {
			EditorPanel* panel = harness.GetUI().FindPanel(id);
			REQUIRE(panel);
			ImGuiWindow* window = ImGui::FindWindowByName(panel->GetWindowName().c_str());
			REQUIRE(window);
			return window;
		};
		ImVec2 moved;
		{
			// A project without a saved layout, the windows opened by command (they all used to open at
			// the same spot, Project Settings too small to show anything and Undo History cut its title).
			EditorUiHarness harness(fixture);
			harness.Frame(3);
			for (const char* id : utilities)
				fixture.Call("editor.openWindow", Json{ { "window", id } });
			harness.Frame(3);
			const ImGuiViewport* viewport = ImGui::GetMainViewport();
			const ImGuiStyle& style = ImGui::GetStyle();
			std::vector<ImVec2> corners;
			for (const char* id : utilities)
			{
				INFO(id);
				const EditorPanel* panel = harness.GetUI().FindPanel(id);
				const ImGuiWindow* window = windowOf(harness, id);
				CHECK(panel->IsFloating());
				CHECK(window->Pos.x >= viewport->WorkPos.x);
				CHECK(window->Pos.y >= viewport->WorkPos.y);
				CHECK(window->Pos.x + window->Size.x <= viewport->WorkPos.x + viewport->WorkSize.x);
				CHECK(window->Pos.y + window->Size.y <= viewport->WorkPos.y + viewport->WorkSize.y);
				const ImVec2 minimum = panel->GetMinimumFloatingSize() * style.FontScaleDpi;
				CHECK(window->Size.x >= minimum.x);
				CHECK(window->Size.y >= minimum.y);
				const float title = ImGui::CalcTextSize(panel->GetWindowName().c_str(), nullptr, true).x + style.FramePadding.x * 2.0f + ImGui::GetFrameHeight();
				CHECK(window->Size.x >= title);
				// Each title bar on a row of its own, so none hides another.
				for (const ImVec2& corner : corners)
					CHECK(std::abs(corner.y - window->Pos.y) >= ImGui::GetFrameHeight());
				corners.push_back(window->Pos);
			}
			// Project Settings has room for its category list and a page beside it.
			CHECK(windowOf(harness, "ProjectSettings")->ContentRegionRect.GetWidth() >= 400.0f * style.FontScaleDpi);

			// The user moves Lighting by its title bar (its left end: the cascade keeps it uncovered).
			const ImVec2 start = windowOf(harness, "Lighting")->Pos;
			const ImVec2 grab(start.x + ImGui::GetFrameHeight() * 2.0f, start.y + ImGui::GetFrameHeight() * 0.5f);
			harness.Drag(grab, ImVec2(grab.x - 200.0f, grab.y + 30.0f));
			harness.Frame(2);
			moved = windowOf(harness, "Lighting")->Pos;
			CHECK(moved.x == doctest::Approx(start.x - 200.0f));
			CHECK(moved.y == doctest::Approx(start.y + 30.0f));
		}

		// The project's layout keeps where it was, instead of the first-use place.
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		REQUIRE(harness.GetUI().FindPanel("Lighting")->IsOpen());
		const ImGuiWindow* lighting = windowOf(harness, "Lighting");
		CHECK(lighting->Pos.x == doctest::Approx(moved.x));
		CHECK(lighting->Pos.y == doctest::Approx(moved.y));
	}

	TEST_CASE("Editor UI harness: open windows and the dock layout persist per project")
	{
		Tests::EditorFixture fixture(true, "3DStarter");
		const std::filesystem::path stateFile = EditorState::GetFile(fixture.GetProjectDirectory());
		const std::filesystem::path layoutFile = LayoutManager::GetIniFile(fixture.GetProjectDirectory());
		{
			EditorUiHarness harness(fixture);
			harness.Frame(3);
			fixture.Call("editor.openWindow", Json{ { "window", "Lighting" } });
			fixture.Call("editor.setLayout", Json{ { "name", "Wide" } });
			harness.Frame(4);
		}
		// Closing the UI saved both (SaveAll).
		REQUIRE(FileSystem::Exists(stateFile));
		REQUIRE(FileSystem::Exists(layoutFile));

		EditorUiHarness harness(fixture);
		harness.Frame(4);
		EditorPanel* lighting = harness.GetUI().FindPanel("Lighting");
		REQUIRE(lighting);
		CHECK(lighting->IsOpen());
		// Wide: Project and Console across the whole width, Hierarchy and Inspector tabbed together.
		const ImGuiDockNode* project = DockNodeOf(harness, "Project");
		const ImGuiDockNode* inspector = DockNodeOf(harness, "Inspector");
		CHECK(project->Pos.x + project->Size.x > inspector->Pos.x + 1.0f);
		CHECK(DockNodeOf(harness, "Hierarchy") == inspector);

		// Unchanged state is not written again; a change is.
		std::error_code error;
		const std::filesystem::file_time_type written = std::filesystem::last_write_time(stateFile, error);
		REQUIRE_FALSE(error);
		const std::filesystem::file_time_type old = written - std::chrono::hours(24);
		std::filesystem::last_write_time(stateFile, old, error);
		REQUIRE_FALSE(error);
		harness.GetUI().SaveAll();
		const bool kept = std::filesystem::last_write_time(stateFile, error) == old;
		CHECK(kept);
		fixture.Call("editor.openWindow", Json{ { "window", "Build" } });
		harness.Frame();
		harness.GetUI().SaveAll();
		const bool rewritten = std::filesystem::last_write_time(stateFile, error) != old;
		CHECK(rewritten);
	}

	TEST_CASE("Editor UI harness: the search field's clear button empties it, also while the field has focus")
	{
		Tests::EditorFixture fixture(true, "Empty");
		EditorUiHarness harness(fixture);
		std::string text;
		float height = 0.0f;
		harness.SetExtraDraw([&]() {
			ImGui::SetNextWindowPos(ImVec2(400.0f, 300.0f));
			ImGui::SetNextWindowSize(ImVec2(400.0f, 100.0f));
			ImGui::SetNextWindowFocus();
			ImGui::Begin("SearchTest", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking);
			ImGui::SetCursorScreenPos(ImVec2(410.0f, 310.0f));
			height = ImGui::GetFrameHeight();
			Widgets::SearchField("search", text, "Search", 200.0f);
			ImGui::End();
		});
		harness.Frame(3);
		REQUIRE(height > 0.0f);
		const float middle = 310.0f + height * 0.5f;
		harness.Click(ImVec2(470.0f, middle)); // into the text
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("crate");
		harness.Frame();
		CHECK(text == "crate");
		// The field still has focus; the button at its right end takes the click.
		harness.Click(ImVec2(410.0f + 200.0f - height * 0.5f, middle));
		CHECK(text.empty());
		harness.SetExtraDraw({});
	}

	TEST_CASE("Editor UI harness: Ellipsize cuts whole UTF-8 characters and handles tiny widths")
	{
		Tests::EditorFixture fixture(false);
		EditorUiHarness harness(fixture);
		harness.Frame();
		CHECK(Widgets::Ellipsize("Short", 1000.0f) == "Short");
		CHECK(Widgets::Ellipsize("", 0.0f).empty());
		CHECK(Widgets::Ellipsize("Hello", 1.0f) == "...");
		CHECK(Widgets::Ellipsize("Hello", std::numeric_limits<float>::quiet_NaN()) == "...");
		const std::string text = "Grüße aus Köln — 日本語のテキスト";
		for (float width = 10.0f; width < 400.0f; width += 7.0f)
		{
			const std::string cut = Widgets::Ellipsize(text, width);
			if (cut == text)
				continue;
			INFO(width);
			REQUIRE(cut.ends_with("..."));
			const size_t kept = cut.size() - 3;
			CHECK(text.compare(0, kept, cut, 0, kept) == 0);
			// The cut ends before a character, never inside one.
			const bool boundary = kept == text.size() || (static_cast<unsigned char>(text[kept]) & 0xC0) != 0x80;
			CHECK(boundary);
		}
	}
}
