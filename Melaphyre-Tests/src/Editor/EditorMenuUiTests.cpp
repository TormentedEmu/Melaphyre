#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Editor/NotificationCenter.h"
#include "Panels/InspectorPanel.h"
#include "Panels/Models/InspectorModel.h"
#include "Panels/ProjectBrowserPanel.h"
#include "UI/EditorUI.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <imgui_internal.h>
#include <spdlog/fmt/fmt.h>
#include <spdlog/fmt/ranges.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The Create menus (the Project browser's content and folder tree menus, the main menu's Assets > Create)
// and the ways to add components (the main menu's Component menu, the Inspector's Add Component) in the
// headless UI harness (Docs/Design/Editor.md §6, §13.2, §13.3).

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	using Rect = std::pair<ImVec2, ImVec2>;

	// What every Create menu lists, in order.
	const std::vector<std::string> s_CreateLabels = { "Folder", "Scene", "Material", "Unlit Material", "Surface Shader", "Lua Script", "Animator Controller" };

	template<typename T>
	T& PanelOf(EditorUiHarness& harness, std::string_view id)
	{
		T* panel = dynamic_cast<T*>(harness.GetUI().FindPanel(id));
		REQUIRE(panel);
		return *panel;
	}

	EditorUI::MenuItemRecord MenuItem(EditorUiHarness& harness, std::string_view path)
	{
		const std::optional<EditorUI::MenuItemRecord> item = harness.GetUI().GetMenuItem(path);
		INFO(std::string(path));
		REQUIRE(item);
		return *item;
	}

	ImVec2 MenuItemCentre(EditorUiHarness& harness, std::string_view path)
	{
		const EditorUI::MenuItemRecord item = MenuItem(harness, path);
		return ImVec2((item.Min.x + item.Max.x) * 0.5f, (item.Min.y + item.Max.y) * 0.5f);
	}

	Rect BrowserItem(ProjectBrowserPanel& browser, std::string_view key)
	{
		const std::optional<Rect> rect = browser.GetItemRect(key);
		INFO(std::string(key));
		REQUIRE(rect);
		return *rect;
	}

	Rect InspectorRow(EditorUiHarness& harness, std::string_view path)
	{
		const std::optional<Rect> rect = PanelOf<InspectorPanel>(harness, "Inspector").GetRowRect(path);
		INFO(std::string(path));
		REQUIRE(rect);
		return *rect;
	}

	int OpenPopupCount()
	{
		return ImGui::GetCurrentContext()->OpenPopupStack.Size;
	}

	// The tooltip of a main menu item once the mouse rests on it (worked out only for the hovered item).
	std::string HoveredTooltip(EditorUiHarness& harness, std::string_view path)
	{
		harness.MoveMouse(MenuItemCentre(harness, path));
		harness.Frame(30);
		return MenuItem(harness, path).Tooltip;
	}

	// A click on the main menu bar's empty part, right of the menus, closes the open menus.
	void CloseMenus(EditorUiHarness& harness)
	{
		const EditorUI::MenuItemRecord menu = MenuItem(harness, "Component");
		harness.Click(ImVec2(ImGui::GetIO().DisplaySize.x * 0.6f, (menu.Min.y + menu.Max.y) * 0.5f));
		harness.Frame(2);
	}

	size_t AppliedEntries(Tests::EditorFixture& fixture)
	{
		return fixture.GetEditor().GetUndo().GetPosition();
	}

	bool HasComponent(Tests::EditorFixture& fixture, const std::string& entity, const char* component)
	{
		return fixture.Call("entity.get", Json{ { "entity", entity } })["components"].contains(component);
	}

	// A new controller made by a Create menu: a valid, empty controller (animation.getController reads it)
	// that is being renamed, made by one undo entry.
	void CheckNewController(Tests::EditorFixture& fixture, const std::string& path, size_t entriesBefore)
	{
		INFO(path);
		CHECK(FileSystem::Exists(fixture.GetProjectDirectory() / path));
		const Json controller = fixture.Call("animation.getController", Json{ { "controller", path } });
		CHECK(controller["controller"]["type"] == "AnimatorController");
		CHECK(controller["values"]["States"].empty());
		CHECK(controller["values"]["Parameters"].empty());
		CHECK(ImGui::GetIO().WantTextInput);
		CHECK(AppliedEntries(fixture) == entriesBefore + 1);
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor UI harness: every Create menu lists the same items and makes an Animator Controller in rename mode as one undo entry")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.WriteAsset("Assets/Art/Wood.mat", "FileVersion: 1\n");
		const std::filesystem::path art = fixture.GetProjectDirectory() / "Assets" / "Art";
		EditorUiHarness harness(fixture);
		ProjectBrowserPanel& browser = PanelOf<ProjectBrowserPanel>(harness, "Project");
		harness.Frame(3);
		browser.Focus();
		browser.SetFolder("Assets/Art");
		harness.Frame(3);
		REQUIRE(browser.GetFolder() == "Assets/Art");

		// The content's menu (the empty area below the entries): Create > Animator Controller.
		size_t entries = AppliedEntries(fixture);
		REQUIRE(browser.GetBackgroundRect());
		harness.RightClick(Center(*browser.GetBackgroundRect()));
		harness.Click(Center(BrowserItem(browser, "menu:Create")));
		for (const std::string& label : s_CreateLabels)
			CHECK(browser.GetItemRect("menu:Create/" + label).has_value());
		harness.Click(Center(BrowserItem(browser, "menu:Create/Animator Controller")));
		harness.Frame(3);
		CHECK(OpenPopupCount() == 0);
		CheckNewController(fixture, "Assets/Art/New Animator Controller.controller", entries);
		// The rename keeps the extension.
		harness.TypeText("Hero");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(FileSystem::Exists(art / "Hero.controller"));
		CHECK_FALSE(FileSystem::Exists(art / "New Animator Controller.controller"));

		// The folder tree's menu.
		harness.Frame(30);
		entries = AppliedEntries(fixture);
		harness.RightClick(Center(BrowserItem(browser, "tree:Assets/Art")));
		harness.Click(Center(BrowserItem(browser, "menu:Create")));
		harness.Click(Center(BrowserItem(browser, "menu:Create/Animator Controller")));
		harness.Frame(3);
		CheckNewController(fixture, "Assets/Art/New Animator Controller.controller", entries);
		harness.PressKey(ImGuiKey_Escape); // keep the name
		harness.Frame(2);

		// The main menu's Assets > Create lists the same items (it used to list four) and creates in the
		// browser's folder too.
		harness.Frame(30);
		entries = AppliedEntries(fixture);
		harness.Click(MenuItemCentre(harness, "Assets"));
		harness.Click(MenuItemCentre(harness, "Assets/Create"));
		for (const std::string& label : s_CreateLabels)
			CHECK(harness.GetUI().GetMenuItem("Assets/Create/" + label).has_value());
		harness.Click(MenuItemCentre(harness, "Assets/Create/Animator Controller"));
		harness.Frame(3);
		CHECK(OpenPopupCount() == 0);
		CheckNewController(fixture, "Assets/Art/New Animator Controller 1.controller", entries);
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(2);

		// Undo removes the new controller again.
		fixture.Call("editor.undo");
		CHECK_FALSE(FileSystem::Exists(art / "New Animator Controller 1.controller"));
		CHECK(FileSystem::Exists(art / "New Animator Controller.controller"));
		harness.SweepMouse();

		// In play mode Assets > Create is disabled and says why.
		fixture.Call("play.start", Json{ { "paused", true } });
		harness.Frame(30);
		harness.Click(MenuItemCentre(harness, "Assets"));
		const EditorUI::MenuItemRecord create = MenuItem(harness, "Assets/Create");
		CHECK_FALSE(create.Enabled);
		CHECK(create.Tooltip == "Not available in play mode");
		CloseMenus(harness);
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor UI harness: the Component menu shows a component every selected entity has as checked and disabled, and adds it to the others")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("skinned.gltf").generic_string() }, { "folder", "Assets/Models" } });
		// An animated model gets an Animator when it is instantiated: the menu item used to do nothing for it.
		const std::string character = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" } })["id"].get<std::string>();
		const std::string box = fixture.CreateEntity(Json{ { "name", "Box" } });
		REQUIRE(HasComponent(fixture, character, "Animator"));
		fixture.Call("editor.select", Json{ { "entities", Json::array({ character }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);

		// Every selected entity has an Animator: the item is checked, disabled and says why; a click changes
		// nothing.
		const size_t entries = AppliedEntries(fixture);
		harness.Click(MenuItemCentre(harness, "Component"));
		harness.Click(MenuItemCentre(harness, "Component/Animation"));
		EditorUI::MenuItemRecord animator = MenuItem(harness, "Component/Animation/Animator");
		CHECK(animator.Checked);
		CHECK_FALSE(animator.Enabled);
		CHECK(HoveredTooltip(harness, "Component/Animation/Animator") == "Character already has this component.");
		harness.Click(MenuItemCentre(harness, "Component/Animation/Animator"));
		harness.Frame(2);
		CHECK(AppliedEntries(fixture) == entries);
		// A disabled item keeps the menus open (a click on an enabled one closes them).
		CHECK(OpenPopupCount() > 0);
		CloseMenus(harness);
		CHECK(OpenPopupCount() == 0);
		// The records hold only what the last frame drew: the menu bar, not the closed menus' items.
		CHECK(harness.GetUI().GetMenuItem("Component").has_value());
		CHECK_FALSE(harness.GetUI().GetMenuItem("Component/Animation/Animator").has_value());

		// Some of the selected entities have it: the item adds it to the others, as one undo entry.
		harness.Frame(30);
		fixture.Call("editor.select", Json{ { "entities", Json::array({ character, box }) } });
		harness.Frame(2);
		harness.Click(MenuItemCentre(harness, "Component"));
		harness.Click(MenuItemCentre(harness, "Component/Animation"));
		animator = MenuItem(harness, "Component/Animation/Animator");
		CHECK_FALSE(animator.Checked);
		CHECK(animator.Enabled);
		CHECK(HoveredTooltip(harness, "Component/Animation/Animator") == "1 of the 2 selected entities already has it; it is added to the others.");
		harness.Click(MenuItemCentre(harness, "Component/Animation/Animator"));
		harness.Frame(2);
		CHECK(HasComponent(fixture, box, "Animator"));
		CHECK(AppliedEntries(fixture) == entries + 1);
		fixture.Call("editor.undo");
		CHECK_FALSE(HasComponent(fixture, box, "Animator"));
		CHECK(HasComponent(fixture, character, "Animator"));

		// A category whose components are registered apart (Rendering, Lighting, Rendering again) is one submenu,
		// and its record is its own (items are named by their display names).
		harness.Frame(30);
		harness.Click(MenuItemCentre(harness, "Component"));
		harness.Click(MenuItemCentre(harness, "Component/Rendering"));
		CHECK(harness.GetUI().GetMenuItem("Component/Rendering/Camera").has_value());
		CHECK(harness.GetUI().GetMenuItem("Component/Rendering/Mesh Renderer").has_value());
		CHECK_FALSE(harness.GetUI().GetMenuItem("Component/Lighting/Light").has_value());
		CloseMenus(harness);

		// A component none of them has is an ordinary item.
		harness.Frame(30);
		harness.Click(MenuItemCentre(harness, "Component"));
		harness.Click(MenuItemCentre(harness, "Component/Audio"));
		const EditorUI::MenuItemRecord source = MenuItem(harness, "Component/Audio/Audio Source");
		CHECK_FALSE(source.Checked);
		CHECK(source.Enabled);
		CHECK(HoveredTooltip(harness, "Component/Audio/Audio Source").empty());
		harness.SweepMouse();
		CloseMenus(harness);

		// The tooltips of several targets: every one has it, or a count of those that have it.
		const std::string twin = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Twin" } })["id"].get<std::string>();
		const std::string crate = fixture.CreateEntity(Json{ { "name", "Crate" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ character, twin }) } });
		harness.Frame(30);
		harness.Click(MenuItemCentre(harness, "Component"));
		harness.Click(MenuItemCentre(harness, "Component/Animation"));
		CHECK_FALSE(MenuItem(harness, "Component/Animation/Animator").Enabled);
		CHECK(HoveredTooltip(harness, "Component/Animation/Animator") == "Every selected entity already has this component.");
		CloseMenus(harness);
		fixture.Call("editor.select", Json{ { "entities", Json::array({ character, twin, crate }) } });
		harness.Frame(30);
		harness.Click(MenuItemCentre(harness, "Component"));
		harness.Click(MenuItemCentre(harness, "Component/Animation"));
		CHECK(HoveredTooltip(harness, "Component/Animation/Animator") == "2 of the 3 selected entities already have it; it is added to the others.");
		CloseMenus(harness);
	}

	TEST_CASE("Editor UI harness: an add menu item clicked after every target got the component unnoticed queues nothing")
	{
		// A script (or anything that is not a command) adds the component while a menu shows the item enabled:
		// the menus remember their answers for half a second. The click used to queue component.add with no
		// entities, which failed with a warning.
		Tests::EditorFixture fixture(true, "Empty");
		const std::string box = fixture.CreateEntity(Json{ { "name", "Box" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ box }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		Entity entity = fixture.GetEditor().GetEditScene().GetEntityByUUID(UUID(std::stoull(box)));
		REQUIRE(entity);
		auto quiet = [&fixture, &harness](uint64_t executed, size_t notices) {
			const bool none = harness.GetUI().GetQueue().GetExecutedCount() == executed && fixture.GetEditor().GetNotifications().GetActive().size() == notices;
			return none;
		};

		// The main menu's Component menu.
		harness.Click(MenuItemCentre(harness, "Component"));
		harness.Click(MenuItemCentre(harness, "Component/Animation"));
		REQUIRE(MenuItem(harness, "Component/Animation/Animator").Enabled);
		entity.AddComponent<AnimatorComponent>();
		uint64_t executed = harness.GetUI().GetQueue().GetExecutedCount();
		size_t notices = fixture.GetEditor().GetNotifications().GetActive().size();
		harness.Click(MenuItemCentre(harness, "Component/Animation/Animator"));
		harness.Frame(2);
		CHECK(quiet(executed, notices));
		// The click closed the menu; opened again at once (well within the half second), it shows the
		// component added: the click refreshed what the menu remembered.
		REQUIRE(OpenPopupCount() == 0);
		harness.Click(MenuItemCentre(harness, "Component"));
		harness.Click(MenuItemCentre(harness, "Component/Animation"));
		CHECK(MenuItem(harness, "Component/Animation/Animator").Checked);
		CloseMenus(harness);

		// The Inspector's Add Component: the colliders in their list order; the first gets added unnoticed.
		harness.Frame(30);
		harness.Click(Center(InspectorRow(harness, "AddComponent")));
		harness.Frame(2);
		harness.TypeText("Collider");
		harness.Frame(2);
		std::vector<std::pair<float, std::string>> rows;
		for (const char* name : { "BoxCollider", "SphereCollider", "CapsuleCollider", "MeshCollider" })
			rows.emplace_back(InspectorRow(harness, std::string("AddComponent/") + name).first.y, name);
		std::sort(rows.begin(), rows.end());
		const ComponentInfo* first = ComponentRegistry::Find(rows[0].second);
		REQUIRE(first);
		first->Add(fixture.GetEditor().GetEditScene().GetRegistry(), entity.GetHandle());
		executed = harness.GetUI().GetQueue().GetExecutedCount();
		notices = fixture.GetEditor().GetNotifications().GetActive().size();
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(quiet(executed, notices));
		CHECK(OpenPopupCount() == 1);
		// The popup at once skips the added row: Enter adds the next collider.
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(HasComponent(fixture, box, rows[1].second.c_str()));
		CHECK_FALSE(HasComponent(fixture, box, rows[2].second.c_str()));
	}

	TEST_CASE("Editor UI harness: a component one target gets before the add menus' command runs does not stop the others getting it")
	{
		// The menus send the entities without the component at the click; a remote command can add it to one of
		// them before the queue runs. component.add used to fail for all of them then (ComponentAlreadyPresent).
		Tests::EditorFixture fixture(true, "Empty");
		const std::string box = fixture.CreateEntity(Json{ { "name", "Box" } });
		const std::string crate = fixture.CreateEntity(Json{ { "name", "Crate" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ box, crate }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		// Armed just before the click or key that queues the add: the next queued command is the menu's.
		std::string raced;
		harness.SetExtraDraw([&]() {
			if (!raced.empty() && harness.GetUI().GetQueue().GetPendingCount() > 0)
			{
				fixture.Call("component.add", Json{ { "entities", Json::array({ box }) }, { "component", raced } });
				raced.clear();
			}
		});

		// The main menu's Component menu.
		harness.Click(MenuItemCentre(harness, "Component"));
		harness.Click(MenuItemCentre(harness, "Component/Animation"));
		REQUIRE_FALSE(HasComponent(fixture, box, "Animator"));
		raced = "Animator";
		harness.Click(MenuItemCentre(harness, "Component/Animation/Animator"));
		harness.Frame(2);
		CHECK(raced.empty());
		CHECK(HasComponent(fixture, box, "Animator"));
		CHECK(HasComponent(fixture, crate, "Animator"));

		// The Inspector's Add Component.
		harness.Frame(30);
		harness.Click(Center(InspectorRow(harness, "AddComponent")));
		harness.Frame(2);
		harness.TypeText("rigid");
		harness.Frame(2);
		REQUIRE_FALSE(HasComponent(fixture, box, "Rigidbody"));
		raced = "Rigidbody";
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(raced.empty());
		CHECK(HasComponent(fixture, box, "Rigidbody"));
		CHECK(HasComponent(fixture, crate, "Rigidbody"));
		harness.SetExtraDraw({});
	}

	TEST_CASE("Editor UI harness: Add Component's tooltip counts the inspected entities while the Inspector is locked")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string heavy = fixture.CreateEntity(Json{ { "name", "Heavy" }, { "components", Json{ { "Rigidbody", Json::object() } } } });
		const std::string light = fixture.CreateEntity(Json{ { "name", "Light" } });
		const std::string other = fixture.CreateEntity(Json{ { "name", "Other" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ heavy, light }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		auto tooltipOfRigidbody = [&harness]() {
			harness.Frame(30);
			harness.Click(Center(InspectorRow(harness, "AddComponent")));
			harness.Frame(2);
			harness.TypeText("rigid");
			harness.Frame(2);
			harness.MoveMouse(Center(InspectorRow(harness, "AddComponent/Rigidbody")));
			harness.Frame(30);
			const std::optional<std::string> shown = PanelOf<InspectorPanel>(harness, "Inspector").GetShownAddComponentTooltip();
			harness.PressKey(ImGuiKey_Escape);
			harness.PressKey(ImGuiKey_Escape);
			return shown.value_or(std::string("(none)"));
		};
		CHECK(tooltipOfRigidbody().starts_with("1 of the 2 selected entities already has it"));

		// Locked on Heavy and Light while Other is selected: the popup works on the inspected entities.
		harness.Frame(30);
		harness.Click(Center(InspectorRow(harness, "Lock")));
		fixture.Call("editor.select", Json{ { "entities", Json::array({ other }) } });
		harness.Frame(2);
		CHECK(tooltipOfRigidbody().starts_with("1 of the 2 inspected entities already has it"));
	}

	TEST_CASE("Editor UI harness: Add Component lists a component the entity has as added and does not add it again")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("skinned.gltf").generic_string() }, { "folder", "Assets/Models" } });
		const std::string character = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" } })["id"].get<std::string>();
		fixture.Call("editor.select", Json{ { "entities", Json::array({ character }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);

		// Searching for a component the entity has finds it (it used to say "No matching component"), shown as
		// added: neither Enter nor a click adds it, and the popup stays open.
		const size_t entries = AppliedEntries(fixture);
		harness.Click(Center(InspectorRow(harness, "AddComponent")));
		harness.Frame(2);
		harness.TypeText("Animator");
		harness.Frame(2);
		const Rect row = InspectorRow(harness, "AddComponent/Animator");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(AppliedEntries(fixture) == entries);
		CHECK(OpenPopupCount() == 1);
		harness.Click(Center(row));
		harness.Frame(2);
		CHECK(AppliedEntries(fixture) == entries);
		CHECK(OpenPopupCount() == 1);
		// The search keeps the keyboard, so typing goes on searching.
		CHECK(ImGui::GetIO().WantTextInput);
		harness.SweepMouse();
		// So does a click on a heading of the list (without a search).
		harness.PressKey(ImGuiKey_A, ImGuiMod_Ctrl);
		harness.PressKey(ImGuiKey_Backspace);
		harness.Frame(2);
		// The list's first heading (the others may be scrolled out of the list). Each category has one: the
		// components of one category are together, not in registration order (which interleaves Rendering
		// and Lighting).
		auto rowTop = [&harness](const char* component) { return InspectorRow(harness, std::string("AddComponent/") + component).first.y; };
		const float renderingFirst = std::min({ rowTop("Camera"), rowTop("MeshRenderer"), rowTop("SpriteRenderer") });
		const float renderingLast = std::max({ rowTop("Camera"), rowTop("MeshRenderer"), rowTop("SpriteRenderer") });
		const float lightingFirst = std::min(rowTop("Light"), rowTop("SkyLight"));
		const float lightingLast = std::max(rowTop("Light"), rowTop("SkyLight"));
		const bool apart = renderingLast < lightingFirst || lightingLast < renderingFirst;
		CHECK(apart);
		std::optional<Rect> heading;
		for (const ComponentInfo* info : InspectorModel::GetComponentsToAdd())
		{
			const std::optional<Rect> rect = PanelOf<InspectorPanel>(harness, "Inspector").GetRowRect("AddComponent/Heading/" + std::string(InspectorModel::GetCategoryLabel(*info)));
			if (rect && (!heading || rect->first.y < heading->first.y))
				heading = rect;
		}
		REQUIRE(heading);
		harness.Click(Center(*heading));
		harness.Frame(2);
		CHECK(OpenPopupCount() == 1);
		CHECK(ImGui::GetIO().WantTextInput);
		CHECK(AppliedEntries(fixture) == entries);
		// The search field takes the first Escape, the popup closes on the second.
		harness.PressKey(ImGuiKey_Escape);
		harness.PressKey(ImGuiKey_Escape);
		CHECK(OpenPopupCount() == 0);

		// Other components are still added with Enter.
		harness.Frame(30);
		harness.Click(Center(InspectorRow(harness, "AddComponent")));
		harness.Frame(2);
		harness.TypeText("rigid");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(HasComponent(fixture, character, "Rigidbody"));
		CHECK(AppliedEntries(fixture) == entries + 1);
		CHECK(OpenPopupCount() == 0);

		// The keyboard skips added components: with the first of the colliders added, Enter adds the second,
		// Down then Enter the fourth. (An entity with a short Inspector: the harness display is 900 pixels high.)
		const std::string crate = fixture.CreateEntity(Json{ { "name", "Crate" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ crate }) } });
		harness.Frame(2);
		const std::vector<std::string> colliders = { "BoxCollider", "SphereCollider", "CapsuleCollider", "MeshCollider" };
		// The search finds exactly these (a new collider would sit among them and change the order).
		std::vector<std::string> matches;
		for (const ComponentInfo* info : InspectorModel::GetComponentsToAdd())
		{
			if (InspectorModel::FuzzyScore(info->DisplayName.empty() ? info->Name : info->DisplayName, "Collider") >= 0)
				matches.push_back(info->Name);
		}
		std::sort(matches.begin(), matches.end());
		std::vector<std::string> sortedColliders = colliders;
		std::sort(sortedColliders.begin(), sortedColliders.end());
		const bool onlyColliders = matches == sortedColliders;
		INFO(fmt::format("components matching \"Collider\": {}", fmt::join(matches, ", ")));
		REQUIRE(onlyColliders);
		auto searchColliders = [&harness]() {
			harness.Frame(30);
			harness.Click(Center(InspectorRow(harness, "AddComponent")));
			harness.Frame(2);
			harness.TypeText("Collider");
			harness.Frame(2);
		};
		// Their order in the list, top to bottom.
		searchColliders();
		std::vector<std::pair<float, std::string>> rows;
		for (const std::string& name : colliders)
			rows.emplace_back(InspectorRow(harness, "AddComponent/" + name).first.y, name);
		std::sort(rows.begin(), rows.end());
		harness.PressKey(ImGuiKey_Escape);
		harness.PressKey(ImGuiKey_Escape);
		REQUIRE(OpenPopupCount() == 0);
		fixture.Call("component.add", Json{ { "entities", Json::array({ crate }) }, { "component", rows[0].second } });
		searchColliders();
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(HasComponent(fixture, crate, rows[1].second.c_str()));
		CHECK_FALSE(HasComponent(fixture, crate, rows[2].second.c_str()));
		searchColliders();
		harness.PressKey(ImGuiKey_DownArrow);
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(HasComponent(fixture, crate, rows[3].second.c_str()));
		CHECK_FALSE(HasComponent(fixture, crate, rows[2].second.c_str()));
	}
}
