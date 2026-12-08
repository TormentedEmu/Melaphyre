#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Editor/EditorPreferences.h"
#include "Editor/EditorState.h"
#include "Panels/Models/ConsoleModel.h"
#include "Panels/Models/HierarchyModel.h"
#include "Panels/Models/InspectorModel.h"
#include "Panels/Models/ProjectBrowserModel.h"
#include "UI/DragDropPayloads.h"
#include "UI/FileDialog.h"
#include "UI/ShortcutRegistry.h"
#include "UI/Theme.h"
#include "Viewport/GizmoMath.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>

// The editor UI's pure models (Docs/Design/Editor.md §25.1): theme, shortcuts, drag-and-drop payloads,
// the Hierarchy, Project browser and Console models, gizmo maths, file dialog rules and the YAML files
// of preferences and view state. No window, no GPU.

using namespace Melaphyre;

namespace {

	bool Near(const glm::vec3& a, const glm::vec3& b, float epsilon = 1e-4f)
	{
		return glm::length(a - b) <= epsilon;
	}

	LogEntry MakeEntry(uint64_t sequence, LogLevel level, std::string message, std::string logger = "Core")
	{
		LogEntry entry;
		entry.Sequence = sequence;
		entry.Level = level;
		entry.Logger = std::move(logger);
		entry.Message = std::move(message);
		return entry;
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor UI: the theme assigns every ImGui colour and keeps text readable")
	{
		const std::array<ImVec4, ImGuiCol_COUNT> colors = Theme::BuildColors();
		for (int i = 0; i < ImGuiCol_COUNT; i++)
		{
			INFO("ImGuiCol " << i << " (" << ImGui::GetStyleColorName(i) << ")");
			CHECK(std::isfinite(colors[static_cast<size_t>(i)].x));
		}
		CHECK(Theme::ContrastRatio(Theme::Text, Theme::PanelBg) >= 7.0f);
		CHECK(Theme::ContrastRatio(Theme::TextDisabled, Theme::PanelBg) >= 3.0f);

		// The play-mode tint multiplies RGB only, and the base style comes back exactly.
		const ImGuiStyle tinted = Theme::BuildStyle(ImVec4(0.5f, 0.5f, 0.5f, 1.0f));
		const ImGuiStyle plain = Theme::BuildStyle();
		CHECK(tinted.Colors[ImGuiCol_WindowBg].x == doctest::Approx(plain.Colors[ImGuiCol_WindowBg].x * 0.5f));
		CHECK(tinted.Colors[ImGuiCol_WindowBg].w == plain.Colors[ImGuiCol_WindowBg].w);
		const ImGuiStyle scaled = Theme::BuildScaledStyle(2.0f, 14.0f);
		CHECK(scaled.WindowPadding.x == doctest::Approx(plain.WindowPadding.x * 2.0f));
		CHECK(scaled.FontScaleDpi == 2.0f);
		CHECK(Theme::BuildScaledStyle(std::numeric_limits<float>::quiet_NaN(), 14.0f).FontScaleDpi == 1.0f);
	}

	TEST_CASE("Editor UI: shortcut chords parse, format and detect conflicts")
	{
		CHECK(ShortcutRegistry::ParseChord("Ctrl+Shift+Z") == (ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z));
		CHECK(ShortcutRegistry::ParseChord("cmd + s") == (ImGuiMod_Ctrl | ImGuiKey_S));
		CHECK(ShortcutRegistry::ParseChord("F2") == ImGuiKey_F2);
		CHECK(ShortcutRegistry::ParseChord("Delete") == ImGuiKey_Delete);
		CHECK(ShortcutRegistry::ParseChord("Ctrl+,") == (ImGuiMod_Ctrl | ImGuiKey_Comma));
		CHECK_FALSE(ShortcutRegistry::ParseChord("Ctrl+").has_value());
		CHECK_FALSE(ShortcutRegistry::ParseChord("Ctrl").has_value());
		CHECK_FALSE(ShortcutRegistry::ParseChord("A+B").has_value());
		CHECK_FALSE(ShortcutRegistry::ParseChord("Hyper+Q").has_value());
		for (const char* text : { "Ctrl+Shift+Z", "Alt+F4", "W", "Ctrl+Alt+P", "Shift+Space", "Ctrl+1", "Backspace" })
			CHECK(ShortcutRegistry::FormatChord(*ShortcutRegistry::ParseChord(text)) == text);
		CHECK(ShortcutRegistry::FormatChord(ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_P, true) == "Cmd+Option+P");

		ShortcutRegistry registry;
		int undone = 0;
		registry.Register({ "Edit/Undo", "Undo", static_cast<uint32_t>(ShortcutScope::Global), { ImGuiMod_Ctrl | ImGuiKey_Z }, false, false, [&undone] { undone++; } });
		registry.Register({ "Tools/Move", "Move", ShortcutScope::SceneView | ShortcutScope::Hierarchy, { ImGuiKey_W }, false, false, {} });
		registry.Register({ "Console/Copy", "Copy", static_cast<uint32_t>(ShortcutScope::Console), { ImGuiKey_W }, false, false, {} });
		CHECK(registry.FindConflicts().empty()); // W in disjoint scopes
#ifdef MP_PLATFORM_MACOS
		constexpr bool macMenus = true;
#else
		constexpr bool macMenus = false;
#endif
		CHECK(registry.GetLabel("Edit/Undo") == ShortcutRegistry::FormatChord(ImGuiMod_Ctrl | ImGuiKey_Z, macMenus));
		REQUIRE(registry.SetChords("Console/Copy", { ImGuiMod_Ctrl | ImGuiKey_Z }));
		const std::vector<ShortcutConflict> conflicts = registry.FindConflicts();
		REQUIRE(conflicts.size() == 1);
		CHECK(conflicts[0].Chord == (ImGuiMod_Ctrl | ImGuiKey_Z));

		// Overrides persist as text and come back; unknown actions and bad chords are reported.
		const auto saved = registry.SaveOverrides();
		CHECK(saved.at("Console/Copy") == std::vector<std::string>{ "Ctrl+Z" });
		ShortcutRegistry restored;
		restored.Register({ "Console/Copy", "Copy", static_cast<uint32_t>(ShortcutScope::Console), { ImGuiKey_W }, false, false, {} });
		const std::vector<std::string> warnings = restored.LoadOverrides({ { "Console/Copy", { "Ctrl+Z", "Nope+" } }, { "Missing/Action", { "F1" } } });
		CHECK(warnings.size() == 2);
		CHECK(restored.GetChords("Console/Copy") == std::vector<ImGuiKeyChord>{ ImGuiMod_Ctrl | ImGuiKey_Z });
		restored.ResetToDefaults();
		CHECK(restored.GetChords("Console/Copy") == std::vector<ImGuiKeyChord>{ ImGuiKey_W });
		CHECK_FALSE(restored.SetChords("Missing/Action", {}));
	}

	TEST_CASE("Editor UI: drag-and-drop payloads round-trip and reject foreign or broken bytes")
	{
		const std::vector<UUID> entities = { UUID(11), UUID(22), UUID(33) };
		const std::vector<uint8_t> bytes = DragDropPayloads::EncodeEntities(7, entities);
		CHECK(DragDropPayloads::DecodeEntities(bytes.data(), bytes.size(), 7) == entities);
		CHECK_FALSE(DragDropPayloads::DecodeEntities(bytes.data(), bytes.size(), 8).has_value()); // another scene
		CHECK_FALSE(DragDropPayloads::DecodeEntities(bytes.data(), bytes.size() - 1, 7).has_value());
		CHECK_FALSE(DragDropPayloads::DecodeEntities(bytes.data(), 8, 7).has_value()); // no entity
		CHECK_FALSE(DragDropPayloads::DecodeEntities(nullptr, 16, 7).has_value());

		const std::vector<uint8_t> assets = DragDropPayloads::EncodeAssets(entities);
		CHECK(DragDropPayloads::DecodeAssets(assets.data(), assets.size()) == entities);
		const std::vector<UUID> zero = { UUID(0) };
		const std::vector<uint8_t> invalid = DragDropPayloads::EncodeAssets(zero);
		CHECK_FALSE(DragDropPayloads::DecodeAssets(invalid.data(), invalid.size()).has_value());

		const std::vector<std::string> folders = { "Assets/Models", "Assets/Textures/Wood" };
		const std::vector<uint8_t> folderBytes = DragDropPayloads::EncodeFolders(folders);
		CHECK(DragDropPayloads::DecodeFolders(folderBytes.data(), folderBytes.size()) == folders);
		const char empty[] = { 'A', '\0', '\0', 'B' };
		CHECK_FALSE(DragDropPayloads::DecodeFolders(empty, sizeof(empty)).has_value());
		CHECK(std::string(DragDropPayloads::Entities).size() <= 32);
	}

	TEST_CASE("Editor UI: the hierarchy model flattens expanded entities, filters and checks drops")
	{
		Scene scene("Test");
		Entity level = scene.CreateEntity("Level");
		Entity enemies = scene.CreateEntity("Enemies", level);
		Entity orc = scene.CreateEntity("Orc", enemies);
		Entity goblin = scene.CreateEntity("Goblin", enemies);
		Entity sun = scene.CreateEntity("Sun");
		sun.AddComponent<LightComponent>().Type = LightType::Directional;
		orc.AddComponent<CameraComponent>();
		enemies.GetComponent<EntityInfoComponent>().Active = false;

		HierarchyModel model;
		std::unordered_set<UUID> expanded;
		model.Rebuild(scene, expanded, {});
		REQUIRE(model.GetRows().size() == 2); // roots only while collapsed
		CHECK(model.GetRows()[0].Name == "Level");
		CHECK(model.GetRows()[0].HasChildren);
		CHECK(model.GetRows()[1].Icon == HierarchyIcon::Sun);

		expanded = { level.GetUUID(), enemies.GetUUID() };
		model.Rebuild(scene, expanded, {});
		REQUIRE(model.GetRows().size() == 5);
		CHECK(model.GetRows()[2].Name == "Orc");
		CHECK(model.GetRows()[2].Depth == 2);
		CHECK_FALSE(model.GetRows()[2].ActiveInHierarchy); // inactive parent
		CHECK(model.GetRows()[2].Icon == HierarchyIcon::Camera);
		CHECK(model.IndexOf(goblin.GetUUID()) == 3u);

		// Filtering: name words and t:Type, flat, in hierarchy order.
		model.Rebuild(scene, expanded, HierarchyFilter::Parse("o"));
		CHECK(model.IsFiltered());
		REQUIRE(model.GetRows().size() == 2);
		CHECK(model.GetRows()[0].Name == "Orc");
		CHECK(model.GetRows()[1].Name == "Goblin");
		model.Rebuild(scene, expanded, HierarchyFilter::Parse("t:light"));
		REQUIRE(model.GetRows().size() == 1);
		CHECK(model.GetRows()[0].ID == sun.GetUUID());
		model.Rebuild(scene, {}, HierarchyFilter::Parse("gob t:camera"));
		CHECK(model.GetRows().empty());
		CHECK(HierarchyModel::GetPath(scene, orc.GetUUID()) == "Level/Enemies/Orc");
		// A bare "t:" (still being typed) filters nothing; type names ignore case.
		CHECK(HierarchyFilter::Parse("t:").IsEmpty());
		CHECK(HierarchyFilter::Parse("T:Light").Types == std::vector<std::string>{ "light" });
		CHECK(HierarchyFilter::Parse("T:Light").Words.empty());

		// Selection roots and drop validation.
		const std::vector<UUID> selection = { orc.GetUUID(), level.GetUUID(), goblin.GetUUID() };
		CHECK(HierarchyModel::GetSelectionRoots(scene, selection) == std::vector<UUID>{ level.GetUUID() });
		const std::vector<UUID> moving = { level.GetUUID() };
		CHECK_FALSE(HierarchyModel::CanParent(scene, moving, orc.GetUUID()));
		CHECK_FALSE(HierarchyModel::CanParent(scene, moving, level.GetUUID()));
		CHECK(HierarchyModel::CanParent(scene, moving, sun.GetUUID()));
		CHECK(HierarchyModel::CanParent(scene, moving, 0));
		CHECK_FALSE(HierarchyModel::CanParent(scene, moving, UUID(12345)));
		const std::vector<UUID> withMissing = { sun.GetUUID(), UUID(12345) };
		CHECK_FALSE(HierarchyModel::CanParent(scene, withMissing, level.GetUUID()));

		std::unordered_set<UUID> collapsed;
		CHECK(HierarchyModel::ExpandAncestors(scene, orc.GetUUID(), collapsed));
		CHECK(collapsed == std::unordered_set<UUID>{ level.GetUUID(), enemies.GetUUID() });
		CHECK_FALSE(HierarchyModel::ExpandAncestors(scene, orc.GetUUID(), collapsed));
		CHECK(HierarchyModel::GetSubtree(scene, enemies.GetUUID()).size() == 3);
	}

	TEST_CASE("Editor UI: the hierarchy model builds 10,000 entities")
	{
		Scene scene("Big");
		std::unordered_set<UUID> expanded;
		for (int i = 0; i < 100; i++)
		{
			Entity parent = scene.CreateEntity("Group " + std::to_string(i));
			expanded.insert(parent.GetUUID());
			for (int j = 0; j < 99; j++)
				scene.CreateEntity("Item " + std::to_string(j), parent);
		}
		HierarchyModel model;
		model.Rebuild(scene, expanded, {});
		CHECK(model.GetRows().size() == 10000);
		CHECK(model.GetRows()[1].Depth == 1);
	}

	TEST_CASE("Editor UI: the hierarchy model places drops among the staying siblings, limits ranges and makes entity names")
	{
		Scene scene("Order");
		const UUID a = scene.CreateEntity("A").GetUUID();
		const UUID b = scene.CreateEntity("B").GetUUID();
		const UUID c = scene.CreateEntity("C").GetUUID();
		const UUID d = scene.CreateEntity("D").GetUUID();

		// entity.setParent's siblingIndex counts the siblings that are not moved.
		const std::vector<UUID> ab = { a, b };
		const std::vector<UUID> cd = { c, d };
		CHECK(HierarchyModel::GetDropSiblingIndex(scene, ab, d, true) == 2);  // after D among C, D
		CHECK(HierarchyModel::GetDropSiblingIndex(scene, ab, c, false) == 0); // before C
		CHECK(HierarchyModel::GetDropSiblingIndex(scene, cd, a, false) == 0);
		CHECK(HierarchyModel::GetDropSiblingIndex(scene, cd, b, true) == 2);
		CHECK(HierarchyModel::GetDropSiblingIndex(scene, ab, b, true) == 0); // next to a moved row: the block stays
		CHECK(HierarchyModel::GetDropSiblingIndex(scene, ab, UUID(12345), true) == 0);

		// A dragged block keeps the rows' order, not the clicks' (C, then Ctrl+click A, B's child).
		const UUID child = scene.CreateEntity("Child", scene.GetEntityByUUID(b)).GetUUID();
		const std::vector<UUID> clicked = { c, a, child, UUID(999) };
		CHECK(HierarchyModel::SortInHierarchyOrder(scene, clicked) == std::vector<UUID>{ a, child, c });
		scene.DestroyEntity(scene.GetEntityByUUID(child));

		// Shift+click ranges in row order, limited to the rows next to the anchor.
		HierarchyModel model;
		model.Rebuild(scene, {}, {});
		REQUIRE(model.GetRows().size() == 4);
		CHECK(model.GetRange(0, 2) == std::vector<UUID>{ a, b, c });
		CHECK(model.GetRange(3, 1) == std::vector<UUID>{ b, c, d });
		CHECK(model.GetRange(1, 1) == std::vector<UUID>{ b });
		CHECK(model.GetRange(0, 3, 2) == std::vector<UUID>{ a, b });
		CHECK(model.GetRange(3, 0, 2) == std::vector<UUID>{ c, d });
		CHECK(model.GetRange(9, 0) == std::vector<UUID>{ a, b, c, d });
		CHECK(HierarchyModel::MaxSelection == 10000);

		// Entity names from asset names: no '/', no control characters, whole UTF-8 characters.
		CHECK(HierarchyModel::MakeEntityName("Crate/Mesh0", "Mesh") == "Crate-Mesh0");
		CHECK(HierarchyModel::MakeEntityName("", "Mesh") == "Mesh");
		CHECK(HierarchyModel::MakeEntityName(" \t ", "Mesh") == "Mesh");
		CHECK(HierarchyModel::MakeEntityName(std::string(300, 'x'), "Mesh").size() == 256);
		CHECK(HierarchyModel::MakeEntityName(std::string(255, 'a') + "\xC3\xA9", "Mesh") == std::string(255, 'a'));
	}

	TEST_CASE("Editor UI: the hierarchy model's walks end on a corrupted hierarchy with a cycle")
	{
		// X and Y are each other's parent and child (only a corrupted file or a bug could do this).
		Scene scene("Cycle");
		Entity x = scene.CreateEntity("X");
		Entity y = scene.CreateEntity("Y");
		x.GetComponent<RelationshipComponent>().Parent = y.GetUUID();
		x.GetComponent<RelationshipComponent>().Children = { y.GetUUID() };
		y.GetComponent<RelationshipComponent>().Parent = x.GetUUID();
		y.GetComponent<RelationshipComponent>().Children = { x.GetUUID() };
		const std::vector<UUID> both = { x.GetUUID(), y.GetUUID() };

		HierarchyModel model;
		model.Rebuild(scene, std::unordered_set<UUID>(both.begin(), both.end()), {});
		CHECK(model.GetRows().size() <= scene.GetEntityCount());
		CHECK(HierarchyModel::GetSubtree(scene, x.GetUUID()).size() == 2);
		std::unordered_set<UUID> expanded;
		HierarchyModel::ExpandAncestors(scene, x.GetUUID(), expanded);
		CHECK(expanded.size() == 2);
		CHECK(HierarchyModel::GetSelectionRoots(scene, both).size() <= 2);
		CHECK_FALSE(HierarchyModel::GetPath(scene, x.GetUUID()).empty());
		CHECK_FALSE(HierarchyModel::CanParent(scene, std::vector<UUID>{ x.GetUUID() }, y.GetUUID()));
	}

	TEST_CASE("Editor UI: the inspector model tells which targets have a component and words the add menus' tooltips")
	{
		const ComponentInfo* light = ComponentRegistry::Find("Light");
		REQUIRE(light);
		Scene scene("Presence");
		Entity lamp = scene.CreateEntity("Lamp");
		lamp.AddComponent<LightComponent>();
		Entity torch = scene.CreateEntity("Torch");
		torch.AddComponent<LightComponent>();
		Entity crate = scene.CreateEntity("Crate");
		const Entity none;

		// No targets, or only invalid ones: nobody has it, and nothing would be added.
		CHECK_FALSE(InspectorModel::HasEverywhere(*light, std::vector<Entity>{}));
		CHECK_FALSE(InspectorModel::HasEverywhere(*light, std::vector<Entity>{ none }));
		ComponentPresence presence = InspectorModel::GetComponentPresence(*light, std::vector<Entity>{ none });
		CHECK(presence.Targets == 0);
		CHECK(presence.Present == 0);
		CHECK_FALSE(presence.IsEverywhere());
		CHECK(InspectorModel::GetEntitiesWithout(*light, std::vector<Entity>{ none }).empty());
		CHECK(InspectorModel::GetPresenceTooltip(presence, "selected").empty());

		// One target that has it (invalid entities are skipped): named.
		CHECK(InspectorModel::HasEverywhere(*light, std::vector<Entity>{ lamp, none }));
		presence = InspectorModel::GetComponentPresence(*light, std::vector<Entity>{ lamp, none });
		CHECK(presence.Targets == 1);
		CHECK(presence.OnlyName == "Lamp");
		CHECK(InspectorModel::GetPresenceTooltip(presence, "selected") == "Lamp already has this component.");

		// Several that all have it.
		const std::vector<Entity> lights = { lamp, torch };
		CHECK(InspectorModel::HasEverywhere(*light, lights));
		presence = InspectorModel::GetComponentPresence(*light, lights);
		CHECK(presence.OnlyName.empty());
		CHECK(InspectorModel::GetPresenceTooltip(presence, "selected") == "Every selected entity already has this component.");
		CHECK(InspectorModel::GetPresenceTooltip(presence, "inspected") == "Every inspected entity already has this component.");
		CHECK(InspectorModel::GetEntitiesWithout(*light, lights).empty());

		// Some have it: the others are the targets, and the count is worded by number.
		const std::vector<Entity> mixed = { lamp, crate, torch };
		CHECK_FALSE(InspectorModel::HasEverywhere(*light, mixed));
		presence = InspectorModel::GetComponentPresence(*light, mixed);
		CHECK(presence.Present == 2);
		CHECK(presence.Targets == 3);
		CHECK(InspectorModel::GetPresenceTooltip(presence, "inspected") == "2 of the 3 inspected entities already have it; it is added to the others.");
		CHECK(InspectorModel::GetEntitiesWithout(*light, mixed) == std::vector<UUID>{ crate.GetUUID() });
		presence = InspectorModel::GetComponentPresence(*light, std::vector<Entity>{ lamp, crate });
		CHECK(InspectorModel::GetPresenceTooltip(presence, "selected") == "1 of the 2 selected entities already has it; it is added to the others.");
		// Nobody has it: an ordinary item.
		presence = InspectorModel::GetComponentPresence(*light, std::vector<Entity>{ crate });
		CHECK(InspectorModel::GetPresenceTooltip(presence, "selected").empty());
		CHECK(InspectorModel::GetEntitiesWithout(*light, std::vector<Entity>{ crate }) == std::vector<UUID>{ crate.GetUUID() });
	}

	TEST_CASE("Editor UI: the add menus' presence cache keeps its answers until the targets, versions or time change")
	{
		const ComponentInfo* light = ComponentRegistry::Find("Light");
		REQUIRE(light);
		Scene scene("Cache");
		Entity lamp = scene.CreateEntity("Lamp");
		const std::vector<Entity> targets = { lamp };
		ComponentPresenceCache cache;
		const ComponentPresenceCache::Key key{ InspectorModel::GetTargetKey(std::vector<UUID>{ lamp.GetUUID() }), 1, 1 };
		cache.Begin(key, 0.0);
		CHECK_FALSE(cache.HasEverywhere(*light, targets));
		// A change nothing reports (a script in play mode) shows only after the refresh time.
		lamp.AddComponent<LightComponent>();
		cache.Begin(key, 0.1);
		CHECK_FALSE(cache.HasEverywhere(*light, targets));
		cache.Begin(key, ComponentPresenceCache::RefreshSeconds + 0.01);
		CHECK(cache.HasEverywhere(*light, targets));
		// A new key (an undo, other targets) asks again at once.
		lamp.RemoveComponent<LightComponent>();
		cache.Begin(key, ComponentPresenceCache::RefreshSeconds + 0.02);
		CHECK(cache.HasEverywhere(*light, targets));
		cache.Begin({ key.Targets, 1, 2 }, ComponentPresenceCache::RefreshSeconds + 0.03);
		CHECK_FALSE(cache.HasEverywhere(*light, targets));
	}

	TEST_CASE("Editor UI: the project browser model sorts naturally, parses queries and lists folders")
	{
		CHECK(ProjectBrowserModel::NaturalCompare("Item2", "Item10") < 0);
		CHECK(ProjectBrowserModel::NaturalCompare("item10", "Item2") > 0);
		CHECK(ProjectBrowserModel::NaturalCompare("a007", "a7") != 0);
		CHECK(ProjectBrowserModel::NaturalCompare("Wood", "wood") != 0);
		CHECK(ProjectBrowserModel::NaturalCompare("Same", "Same") == 0);

		std::vector<BrowserEntry> entries = { { "a/Item10.mat", "Item10.mat", false }, { "a/Zeta", "Zeta", true }, { "a/Item2.mat", "Item2.mat", false }, { "a/alpha", "alpha", true } };
		ProjectBrowserModel::Sort(entries);
		CHECK(entries[0].Name == "alpha");
		CHECK(entries[1].Name == "Zeta");
		CHECK(entries[2].Name == "Item2.mat");

		const BrowserQuery query = BrowserQuery::Parse("wood \"dark oak\" t:Material t:texture");
		CHECK(query.Terms == std::vector<std::string>{ "wood", "dark oak" });
		CHECK(query.Types == std::vector<AssetType>{ AssetType::Material, AssetType::Texture2D });
		CHECK(query.Matches("Dark Oak Wood.mat", AssetType::Material));
		CHECK_FALSE(query.Matches("Dark Oak Wood.mat", AssetType::Scene));
		CHECK_FALSE(query.Matches("Wood.mat", AssetType::Material));
		CHECK(BrowserQuery::Parse("t:nothing").InvalidType);
		CHECK_FALSE(BrowserQuery::Parse("t:nothing").Matches("x", AssetType::Material));
		CHECK(BrowserQuery::Parse("   ").IsEmpty());
		// An unclosed quote runs to the end; "T:" works like "t:"; a bare "t:" (still being typed) is ignored.
		CHECK(BrowserQuery::Parse("\"dark oak").Terms == std::vector<std::string>{ "dark oak" });
		CHECK(BrowserQuery::Parse("T:Material").Types == std::vector<AssetType>{ AssetType::Material });
		CHECK(BrowserQuery::Parse("t:").IsEmpty());
		CHECK(BrowserQuery::Parse("wood t:").Terms == std::vector<std::string>{ "wood" });

		CHECK(ProjectBrowserModel::Breadcrumbs("Assets/Models/Props") == std::vector<std::string>{ "Assets", "Assets/Models", "Assets/Models/Props" });
		CHECK(ProjectBrowserModel::GetParentFolder("Assets/Models/Props") == "Assets/Models");
		CHECK(ProjectBrowserModel::GetFileName("Assets/Models/Crate.glb") == "Crate.glb");

		// Folder paths from the view state file: Assets and plain folders under it only.
		CHECK(ProjectBrowserModel::IsAssetFolderPath("Assets"));
		CHECK(ProjectBrowserModel::IsAssetFolderPath("Assets/Models/Props"));
		for (const char* invalid : { "", "Assets/", "AssetsX", "/Assets", "C:/Assets", "Assets/../Secrets", "Assets/./Models", "Assets//Models", "Assets\\Models", "Assets/C:" })
		{
			INFO(invalid);
			CHECK_FALSE(ProjectBrowserModel::IsAssetFolderPath(invalid));
		}
		// File stems from entity and asset names.
		CHECK(ProjectBrowserModel::MakeFileStem("Enemy: Orc/Boss?", "Prefab") == "Enemy_ Orc_Boss_");
		CHECK(ProjectBrowserModel::MakeFileStem(".hidden", "Prefab") == "_hidden");
		CHECK(ProjectBrowserModel::MakeFileStem("Name...", "Prefab") == "Name");
		CHECK(ProjectBrowserModel::MakeFileStem("  ", "Prefab") == "Prefab");
		CHECK(ProjectBrowserModel::MakeFileStem("CON", "Prefab") == "Prefab");
		CHECK(ProjectBrowserModel::MakeFileStem(std::string(150, 'x'), "Prefab").size() == 100);

		Tests::EditorFixture fixture;
		fixture.WriteAsset("Assets/Materials/Wood.mat", "FileVersion: 1\n");
		fixture.WriteAsset("Assets/Materials/Item10.mat", "FileVersion: 1\n");
		fixture.WriteAsset("Assets/Materials/Item2.mat", "FileVersion: 1\n");
		fixture.Call("asset.create", Json{ { "type", "Folder" }, { "path", "Assets/Zeta" } });
		const std::vector<BrowserEntry> listed = ProjectBrowserModel::ListFolder(fixture.GetProjectDirectory(), "Assets/Materials", &AssetManager::GetActive());
		REQUIRE(listed.size() == 3);
		CHECK(listed[0].Name == "Item2.mat");
		CHECK(listed[0].Type == AssetType::Material);
		CHECK(listed[0].Handle != 0);
		// The template may bring more folders: only the ones made here are checked, in natural order.
		std::vector<std::string> subfolders = ProjectBrowserModel::ListSubfolders(fixture.GetProjectDirectory(), "Assets");
		auto madeElsewhere = [](const std::string& folder) { return folder != "Assets/Materials" && folder != "Assets/Zeta"; };
		std::erase_if(subfolders, madeElsewhere);
		CHECK(subfolders == std::vector<std::string>{ "Assets/Materials", "Assets/Zeta" });
		const std::vector<BrowserEntry> found = ProjectBrowserModel::Search(AssetManager::GetActive(), "Assets", BrowserQuery::Parse("item t:Material"));
		CHECK(found.size() == 2);
		CHECK(ProjectBrowserModel::MakeUniquePath(fixture.GetProjectDirectory(), "Assets/Materials", "Wood", ".mat") == "Assets/Materials/Wood 1.mat");
		// Paths chosen earlier in the same batch count as taken, ignoring case.
		const std::vector<std::string> taken = { "Assets/Materials/Wood 1.mat" };
		CHECK(ProjectBrowserModel::MakeUniquePath(fixture.GetProjectDirectory(), "Assets/Materials", "Wood", ".mat", taken) == "Assets/Materials/Wood 2.mat");
		const std::vector<std::string> takenOtherCase = { "assets/materials/orc.prefab" };
		CHECK(ProjectBrowserModel::MakeUniquePath(fixture.GetProjectDirectory(), "Assets/Materials", "Orc", ".prefab", takenOtherCase) == "Assets/Materials/Orc 1.prefab");
		CHECK(ProjectBrowserModel::ListFolder(fixture.GetProjectDirectory(), "Assets/Missing", nullptr).empty());

		// Searches list main assets only: a model's meshes and materials are not files.
		const std::filesystem::path box = std::filesystem::path(MP_TESTS_ASSETS_DIR) / "glTF" / "Box" / "glTF-Binary" / "Box.glb";
		fixture.Call("asset.import", Json{ { "source", box.generic_string() }, { "folder", "Assets/Models" } });
		const std::vector<BrowserEntry> boxes = ProjectBrowserModel::Search(AssetManager::GetActive(), "Assets", BrowserQuery::Parse("box"));
		REQUIRE(boxes.size() == 1);
		CHECK(boxes[0].Path == "Assets/Models/Box.glb");
		CHECK(boxes[0].Type == AssetType::Model);
		CHECK(ProjectBrowserModel::Search(AssetManager::GetActive(), "Assets", BrowserQuery::Parse("t:StaticMesh")).empty());
	}

	TEST_CASE("Editor UI: the console model counts, collapses, searches and finds script locations")
	{
		ConsoleModel model;
		model.Add(MakeEntry(1, LogLevel::Info, "Loaded"));
		model.Add(MakeEntry(2, LogLevel::Warning, "Slow frame"));
		model.Add(MakeEntry(3, LogLevel::Error, "Assets/Scripts/Player.lua:12: attempt to index nil"));
		model.Add(MakeEntry(4, LogLevel::Error, "Assets/Scripts/Player.lua:12: attempt to index nil"));
		model.Add(MakeEntry(5, LogLevel::Info, "[rpc] entity.create", "App"));
		CHECK(model.GetInfoCount() == 2);
		CHECK(model.GetWarningCount() == 1);
		CHECK(model.GetErrorCount() == 2);

		ConsoleFilter filter;
		CHECK(model.GetRows(filter).size() == 5);
		filter.Collapse = true;
		const std::vector<ConsoleRow> collapsed = model.GetRows(filter);
		REQUIRE(collapsed.size() == 4);
		CHECK(collapsed[2].Count == 2);
		filter.Collapse = false;
		filter.Info = false;
		CHECK(model.GetRows(filter).size() == 3);
		filter.Info = true;
		filter.Search = "index -nil";
		CHECK(model.GetRows(filter).empty());
		filter.Search = "\"slow frame\"";
		CHECK(model.GetRows(filter).size() == 1);
		filter.Search.clear();
		filter.Sources = 1u << static_cast<uint32_t>(ConsoleSource::Remote);
		CHECK(model.GetRows(filter).size() == 1);

		const ConsoleEntry& error = model.GetEntries()[2];
		REQUIRE(error.Location);
		CHECK(error.Location->File == "Assets/Scripts/Player.lua");
		CHECK(error.Location->Line == 12);
		CHECK(error.Source == ConsoleSource::Script);
		CHECK(ConsoleModel::FindSourceLocation("error in Assets/Scripts/Enemy.lua:7 here") == SourceLocation{ "Assets/Scripts/Enemy.lua", 7 });
		CHECK_FALSE(ConsoleModel::FindSourceLocation("no location .lua: here").has_value());
		CHECK(model.GetEntries()[4].Source == ConsoleSource::Remote);

		// The ring keeps the counts consistent when it drops old entries.
		for (uint64_t i = 0; i < ConsoleModel::Capacity; i++)
			model.Add(MakeEntry(10 + i, LogLevel::Warning, "spam"));
		CHECK(model.GetEntries().size() == ConsoleModel::Capacity);
		CHECK(model.GetInfoCount() + model.GetWarningCount() + model.GetErrorCount() == ConsoleModel::Capacity);
		CHECK(model.GetWarningCount() == ConsoleModel::Capacity);
		model.Clear();
		CHECK(model.GetEntries().empty());
		CHECK(model.GetErrorCount() == 0);
	}

	TEST_CASE("Editor UI: the console model polls only new log entries and counts the errors each poll copied")
	{
		LogBuffer buffer(ConsoleModel::Capacity + 100);
		auto log = [&buffer](spdlog::level::level_enum level, const std::string& message) { buffer.log(spdlog::details::log_msg("Core", level, message)); };
		ConsoleModel model;
		CHECK(model.Poll(buffer).Added == 0);
		log(spdlog::level::info, "one");
		log(spdlog::level::err, "two");
		log(spdlog::level::warn, "three");
		ConsolePollResult polled = model.Poll(buffer);
		CHECK(polled.Added == 3);
		CHECK(polled.Errors == 1);
		CHECK(model.Poll(buffer).Added == 0); // nothing new
		log(spdlog::level::critical, "four");
		polled = model.Poll(buffer);
		CHECK(polled.Added == 1);
		CHECK(polled.Errors == 1);
		REQUIRE(model.GetEntries().size() == 4);
		CHECK(model.GetEntries().back().Message == "four");
		CHECK(model.GetLastSequence() == buffer.GetLatestSequence());

		// Cleared entries never come back from the buffer; new ones do.
		model.Clear();
		CHECK(model.Poll(buffer).Added == 0);
		CHECK(model.GetEntries().empty());
		log(spdlog::level::info, "five");
		CHECK(model.Poll(buffer).Added == 1);
		REQUIRE(model.GetEntries().size() == 1);
		CHECK(model.GetEntries().front().Message == "five");

		// At capacity the level counts also drop with evicted entries: a poll's errors are its own (the
		// error pause compared counts and paused for evictions or missed new errors).
		model.Clear();
		for (size_t i = 0; i < ConsoleModel::Capacity; i++)
			log(spdlog::level::err, "error " + std::to_string(i));
		CHECK(model.Poll(buffer).Errors == ConsoleModel::Capacity);
		REQUIRE(model.GetEntries().size() == ConsoleModel::Capacity);
		for (int i = 0; i < 3; i++)
			log(spdlog::level::info, "info");
		polled = model.Poll(buffer);
		CHECK(polled.Added == 3);
		CHECK(polled.Errors == 0); // three errors left, none arrived
		CHECK(model.GetErrorCount() == ConsoleModel::Capacity - 3);
		const uint32_t errorsBefore = model.GetErrorCount();
		log(spdlog::level::err, "a new error");
		polled = model.Poll(buffer);
		CHECK(polled.Errors == 1);
		CHECK(model.GetErrorCount() == errorsBefore); // one error in, one evicted
	}

	TEST_CASE("Editor UI: console rows follow new entries, sources follow loggers and search and locations hold at the edges")
	{
		ConsoleModel model;
		model.Add(MakeEntry(1, LogLevel::Info, "first"));
		ConsoleFilter filter;
		CHECK(model.GetRows(filter).size() == 1);
		// The cached rows are rebuilt when an entry arrives, also with the same filter.
		model.Add(MakeEntry(2, LogLevel::Info, "second"));
		CHECK(model.GetRows(filter).size() == 2);
		filter.Search = "second";
		CHECK(model.GetRows(filter).size() == 1);
		model.Add(MakeEntry(3, LogLevel::Info, "second again"));
		CHECK(model.GetRows(filter).size() == 2);

		CHECK(ConsoleModel::ClassifySource("App", "Opened the project") == ConsoleSource::Editor);
		CHECK(ConsoleModel::ClassifySource("Core", "Opened the project") == ConsoleSource::Engine);
		CHECK(ConsoleModel::ClassifySource("App", "[rpc] entity.create") == ConsoleSource::Remote);

		// An unclosed quote runs to the end; a lone "-" (an exclusion being typed) matches everything.
		CHECK(ConsoleModel::MatchesSearch("Hello World", "\"hello wor"));
		CHECK_FALSE(ConsoleModel::MatchesSearch("Hello there", "\"hello wor"));
		CHECK(ConsoleModel::MatchesSearch("anything", "\""));
		CHECK(ConsoleModel::MatchesSearch("anything", "-"));
		CHECK(ConsoleModel::MatchesSearch("error here", "error -"));
		CHECK_FALSE(ConsoleModel::MatchesSearch("error here", "error -here"));
		CHECK(ConsoleModel::MatchesSearch("a - b", "\"-\""));
		CHECK_FALSE(ConsoleModel::MatchesSearch("ab", "\"-\""));

		// C# plugin locations; digit runs longer than 9 are not line numbers, a later location still counts.
		CHECK(ConsoleModel::FindSourceLocation("at Game.Player.Update() in Plugins/Game/Player.cs:42") == SourceLocation{ "Plugins/Game/Player.cs", 42 });
		CHECK(ConsoleModel::FindSourceLocation("Assets/Scripts/Big.lua:123456789: error") == SourceLocation{ "Assets/Scripts/Big.lua", 123456789 });
		CHECK_FALSE(ConsoleModel::FindSourceLocation("Assets/Scripts/Big.lua:1234567890: error").has_value());
		CHECK(ConsoleModel::FindSourceLocation("x.lua:99999999999 then Assets/Scripts/A.lua:7") == SourceLocation{ "Assets/Scripts/A.lua", 7 });
	}

	TEST_CASE("Editor UI: gizmo maths moves, rotates and scales one or many targets without drift")
	{
		const glm::mat4 start = GizmoMath::MakeFrame(glm::vec3(1.0f, 0.0f, 0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), false);
		GizmoTarget a;
		a.Entity = 1;
		a.StartWorld = glm::translate(glm::mat4(1.0f), glm::vec3(1.0f, 0.0f, 0.0f));
		GizmoTarget b;
		b.Entity = 2;
		// A child of a parent at x = 10 with non-uniform scale (2, 1, 1).
		b.ParentWorld = glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f)) * glm::scale(glm::mat4(1.0f), glm::vec3(2.0f, 1.0f, 1.0f));
		b.StartWorld = b.ParentWorld * glm::translate(glm::mat4(1.0f), glm::vec3(1.0f, 0.0f, 0.0f));
		b.StartLocalScale = glm::vec3(1.0f);
		const std::vector<GizmoTarget> targets = { a, b };

		// Translate by (0, 2, 0).
		glm::mat4 moved = start;
		moved[3] += glm::vec4(0.0f, 2.0f, 0.0f, 0.0f);
		std::optional<std::vector<GizmoLocalTransform>> result = GizmoMath::Apply(targets, start, moved, GizmoChange::Rigid, false);
		REQUIRE(result);
		CHECK(Near((*result)[0].Translation, glm::vec3(1.0f, 2.0f, 0.0f)));
		CHECK(Near((*result)[1].Translation, glm::vec3(1.0f, 2.0f, 0.0f))); // local: the parent does not scale Y
		CHECK(Near((*result)[1].Scale, glm::vec3(1.0f)));

		// Rotate 90 degrees about Y around the gizmo at x = 1: b (world x = 12) swings to z = -11.
		const glm::mat4 rotated = GizmoMath::MakeFrame(glm::vec3(1.0f, 0.0f, 0.0f), glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f)), true);
		result = GizmoMath::Apply(targets, start, rotated, GizmoChange::Rigid, false);
		REQUIRE(result);
		CHECK(Near((*result)[0].Translation, glm::vec3(1.0f, 0.0f, 0.0f)));
		const glm::vec3 worldB = glm::vec3(b.ParentWorld * glm::vec4((*result)[1].Translation, 1.0f));
		CHECK(Near(worldB, glm::vec3(1.0f, 0.0f, -11.0f), 1e-3f));

		// Scale by 2 in Pivot mode: positions stay, scales double; in Center mode positions spread.
		const glm::mat4 scaled = start * glm::scale(glm::mat4(1.0f), glm::vec3(2.0f));
		result = GizmoMath::Apply(targets, start, scaled, GizmoChange::Scale, false);
		REQUIRE(result);
		CHECK(Near((*result)[0].Scale, glm::vec3(2.0f)));
		CHECK(Near((*result)[0].Translation, glm::vec3(1.0f, 0.0f, 0.0f)));
		result = GizmoMath::Apply(targets, start, scaled, GizmoChange::Scale, true);
		REQUIRE(result);
		const glm::vec3 spread = glm::vec3(b.ParentWorld * glm::vec4((*result)[1].Translation, 1.0f));
		CHECK(Near(spread, glm::vec3(23.0f, 0.0f, 0.0f), 1e-3f)); // 1 + (12 - 1) * 2

		// Move and rotate handles keep the start scale exactly, whatever axis lengths the frame drifted to.
		const glm::mat4 drifted = rotated * glm::scale(glm::mat4(1.0f), glm::vec3(0.9999997f));
		result = GizmoMath::Apply(targets, start, drifted, GizmoChange::Rigid, true);
		REQUIRE(result);
		CHECK((*result)[0].Scale == glm::vec3(1.0f));
		CHECK((*result)[1].Scale == glm::vec3(1.0f));

		// Returning to the start gives the start exactly (a cancelled drag).
		result = GizmoMath::Apply(targets, start, start, GizmoChange::Rigid, true);
		REQUIRE(result);
		CHECK((*result)[0].Translation == glm::vec3(1.0f, 0.0f, 0.0f));
		CHECK((*result)[1].Scale == glm::vec3(1.0f));

		// Degenerate matrices submit nothing.
		CHECK_FALSE(GizmoMath::Apply(targets, start, glm::mat4(0.0f), GizmoChange::Rigid, false).has_value());
		glm::mat4 broken = start;
		broken[3].x = std::numeric_limits<float>::quiet_NaN();
		CHECK_FALSE(GizmoMath::Apply(targets, start, broken, GizmoChange::Rigid, false).has_value());
	}

	TEST_CASE("Editor UI: gizmo maths keeps mirrored scales and their orientation when moving, rotating and scaling")
	{
		auto nearMatrix = [](const glm::mat4& a, const glm::mat4& b) {
			for (int column = 0; column < 4; column++)
			{
				for (int row = 0; row < 4; row++)
				{
					if (std::abs(a[column][row] - b[column][row]) > 1e-4f)
						return false;
				}
			}
			return true;
		};
		auto compose = [](const GizmoLocalTransform& transform) { return Math::ComposeTransform(transform.Translation, transform.Rotation, transform.Scale); };
		auto sameRotation = [](const glm::quat& a, const glm::quat& b) { return std::abs(glm::dot(a, b)) > 0.9999f; };
		const glm::quat rotation = glm::angleAxis(glm::radians(35.0f), glm::normalize(glm::vec3(1.0f, 2.0f, 0.5f)));
		const glm::vec3 position(1.0f, 2.0f, 3.0f);
		for (const glm::vec3& mirror : { glm::vec3(1.0f, -1.0f, 1.0f), glm::vec3(-1.0f, -1.0f, 1.0f), glm::vec3(1.0f, 1.0f, -1.0f) })
		{
			INFO("local scale " << mirror.x << ", " << mirror.y << ", " << mirror.z);
			GizmoTarget target;
			target.Entity = 1;
			target.StartWorld = Math::ComposeTransform(position, rotation, mirror);
			target.StartLocalScale = mirror;
			const std::vector<GizmoTarget> targets = { target };
			const glm::mat4 start = GizmoMath::MakeFrame(position, rotation, true);

			// Translate: the whole matrix moves and nothing turns (the first frame used to flip 180 degrees).
			glm::mat4 moved = start;
			moved[3] += glm::vec4(0.0f, 1.0f, 0.0f, 0.0f);
			std::optional<std::vector<GizmoLocalTransform>> result = GizmoMath::Apply(targets, start, moved, GizmoChange::Rigid, false);
			REQUIRE(result);
			CHECK(Near((*result)[0].Scale, mirror));
			CHECK(sameRotation((*result)[0].Rotation, rotation));
			CHECK(nearMatrix(compose((*result)[0]), glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 1.0f, 0.0f)) * target.StartWorld));

			// Rotate 90 degrees about Y around the gizmo, which sits on the target.
			const glm::quat turn = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
			result = GizmoMath::Apply(targets, start, GizmoMath::MakeFrame(position, turn * rotation, true), GizmoChange::Rigid, false);
			REQUIRE(result);
			CHECK(Near((*result)[0].Scale, mirror));
			CHECK(sameRotation((*result)[0].Rotation, turn * rotation));
			const glm::mat4 turned = glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(turn) * glm::translate(glm::mat4(1.0f), -position) * target.StartWorld;
			CHECK(nearMatrix(compose((*result)[0]), turned));

			// Scale by 2 along the local axes: the signs and the rotation stay.
			result = GizmoMath::Apply(targets, start, start * glm::scale(glm::mat4(1.0f), glm::vec3(2.0f)), GizmoChange::Scale, false);
			REQUIRE(result);
			CHECK(Near((*result)[0].Scale, mirror * 2.0f));
			CHECK(sameRotation((*result)[0].Rotation, rotation));
			CHECK(Near((*result)[0].Translation, position));
		}
	}

	TEST_CASE("Editor UI: gizmo maths gives back the start under a rotated parent and scales along a turned frame's axes")
	{
		auto sameRotation = [](const glm::quat& a, const glm::quat& b) { return std::abs(glm::dot(a, b)) > 0.9999f; };
		// A target under a moved, rotated, uniformly scaled parent, framed in Local space.
		const glm::mat4 parent = glm::translate(glm::mat4(1.0f), glm::vec3(5.0f, 0.0f, -2.0f)) * glm::mat4_cast(glm::angleAxis(glm::radians(30.0f), glm::vec3(0.0f, 1.0f, 0.0f))) * glm::scale(glm::mat4(1.0f), glm::vec3(2.0f));
		const glm::vec3 localPosition(1.0f, 2.0f, 3.0f);
		const glm::quat localRotation = glm::angleAxis(glm::radians(40.0f), glm::normalize(glm::vec3(1.0f, 1.0f, 0.0f)));
		const glm::vec3 localScale(1.0f, 2.0f, 0.5f);
		GizmoTarget target;
		target.Entity = 7;
		target.ParentWorld = parent;
		target.StartWorld = parent * Math::ComposeTransform(localPosition, localRotation, localScale);
		target.StartLocalScale = localScale;
		glm::vec3 worldPosition(0.0f);
		glm::quat worldRotation(1.0f, 0.0f, 0.0f, 0.0f);
		glm::vec3 worldScale(1.0f);
		REQUIRE(Math::DecomposeTransform(target.StartWorld, worldPosition, worldRotation, worldScale));
		const glm::mat4 frame = GizmoMath::MakeFrame(worldPosition, worldRotation, true);

		// An unmoved frame gives back the start's local TRS.
		const std::vector<GizmoTarget> targets = { target };
		std::optional<std::vector<GizmoLocalTransform>> result = GizmoMath::Apply(targets, frame, frame, GizmoChange::Rigid, false);
		REQUIRE(result);
		REQUIRE(result->size() == 1);
		CHECK((*result)[0].Entity == UUID(7));
		CHECK(Near((*result)[0].Translation, localPosition));
		CHECK(sameRotation((*result)[0].Rotation, localRotation));
		CHECK((*result)[0].Scale == localScale);

		// A negative start scale keeps its sign (and the rotation) through a move under the parent.
		GizmoTarget mirrored = target;
		mirrored.StartLocalScale = glm::vec3(-1.0f, 2.0f, 0.5f);
		mirrored.StartWorld = parent * Math::ComposeTransform(localPosition, localRotation, mirrored.StartLocalScale);
		const std::vector<GizmoTarget> mirroredTargets = { mirrored };
		glm::mat4 moved = frame;
		moved[3] += glm::vec4(0.0f, 0.0f, 4.0f, 0.0f);
		result = GizmoMath::Apply(mirroredTargets, frame, moved, GizmoChange::Rigid, false);
		REQUIRE(result);
		CHECK((*result)[0].Scale.x < 0.0f);
		CHECK(Near((*result)[0].Scale, mirrored.StartLocalScale));
		CHECK(sameRotation((*result)[0].Rotation, localRotation));
		const glm::vec3 movedWorld = glm::vec3(parent * glm::vec4((*result)[0].Translation, 1.0f));
		CHECK(Near(movedWorld, glm::vec3(mirrored.StartWorld[3]) + glm::vec3(0.0f, 0.0f, 4.0f), 1e-3f));

		// Center mode with a frame turned 90 degrees about Y: stretching the frame's X (world -Z) by 2
		// spreads offsets along it and leaves offsets along the frame's Z (world X) alone.
		const glm::mat4 turned = GizmoMath::MakeFrame(glm::vec3(0.0f), glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f)), true);
		GizmoTarget a;
		a.Entity = 1;
		a.StartWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -3.0f));
		GizmoTarget b;
		b.Entity = 2;
		b.StartWorld = glm::translate(glm::mat4(1.0f), glm::vec3(1.0f, 0.0f, 0.0f));
		const std::vector<GizmoTarget> spread = { a, b };
		result = GizmoMath::Apply(spread, turned, turned * glm::scale(glm::mat4(1.0f), glm::vec3(2.0f, 1.0f, 1.0f)), GizmoChange::Scale, true);
		REQUIRE(result);
		CHECK(Near((*result)[0].Translation, glm::vec3(0.0f, 0.0f, -6.0f)));
		CHECK(Near((*result)[1].Translation, glm::vec3(1.0f, 0.0f, 0.0f)));
		CHECK(Near((*result)[0].Scale, glm::vec3(2.0f, 1.0f, 1.0f))); // each target's own axes
		CHECK(sameRotation((*result)[0].Rotation, glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
	}

	TEST_CASE("Editor UI: file dialog rules validate names, append extensions and lock roots")
	{
		CHECK(FileDialogModel::ValidateFileName("Level 1.scene").empty());
		CHECK_FALSE(FileDialogModel::ValidateFileName("").empty());
		CHECK_FALSE(FileDialogModel::ValidateFileName("a?b").empty());
		CHECK_FALSE(FileDialogModel::ValidateFileName("a/b").empty());
		CHECK_FALSE(FileDialogModel::ValidateFileName("CON").empty());
		CHECK_FALSE(FileDialogModel::ValidateFileName("com1.txt").empty());
		CHECK_FALSE(FileDialogModel::ValidateFileName("name.").empty());
		CHECK_FALSE(FileDialogModel::ValidateFileName("..").empty());
		CHECK(FileDialogModel::ValidateFileName("console.log").empty());
		CHECK(FileDialogModel::ValidateFileName("Ünïcødé").empty());

		const FileFilter scenes{ "Scenes", { ".scene" } };
		CHECK(FileDialogModel::WithExtension("Main", &scenes) == "Main.scene");
		CHECK(FileDialogModel::WithExtension("Main.SCENE", &scenes) == "Main.SCENE");
		CHECK(FileDialogModel::WithExtension("Main", nullptr) == "Main");
		CHECK(FileDialogModel::MatchesFilter("a.scene", &scenes));
		CHECK_FALSE(FileDialogModel::MatchesFilter("a.mat", &scenes));

		Tests::TemporaryDirectory directory("MelaphyreFileDialog");
		REQUIRE(FileSystem::CreateDirectories(directory / "Assets" / "Scenes").IsOk());
		REQUIRE(FileSystem::WriteTextAtomic(directory / "Assets" / "Scenes" / "b.scene", "x").IsOk());
		REQUIRE(FileSystem::WriteTextAtomic(directory / "Assets" / "a.txt", "x").IsOk());
		REQUIRE(FileSystem::WriteTextAtomic(directory / "Assets" / ".hidden", "x").IsOk());
		Result<std::vector<FileDialogEntry>> listing = FileDialogModel::List(directory / "Assets", &scenes, false);
		REQUIRE(listing.IsOk());
		REQUIRE(listing->size() == 1); // the folder; a.txt is filtered, .hidden hidden
		CHECK(listing->front().IsFolder);
		listing = FileDialogModel::List(directory / "Assets", nullptr, true);
		REQUIRE(listing.IsOk());
		CHECK(listing->size() == 3);
		CHECK(FileDialogModel::List(directory / "Missing", nullptr, false).IsError());

		CHECK(FileDialogModel::IsInside(directory / "Assets" / "Scenes", directory / "Assets"));
		CHECK(FileDialogModel::IsInside(directory / "Assets", directory / "Assets"));
		CHECK_FALSE(FileDialogModel::IsInside(directory.GetPath(), directory / "Assets"));
		CHECK_FALSE(FileDialogModel::IsInside(directory / "Assets" / ".." / "Other", directory / "Assets"));
	}

	TEST_CASE("Editor UI: preferences and view state round-trip through YAML and survive bad files")
	{
		EditorPreferences preferences;
		preferences.UiScale = 1.5f;
		preferences.PlayModeTint = glm::vec3(0.6f, 0.7f, 0.8f);
		preferences.Shortcuts["Edit/Undo"] = { "Ctrl+U" };
		for (int i = 0; i < 15; i++)
			preferences.AddRecentProject("D:/Projects/P" + std::to_string(i));
		CHECK(preferences.RecentProjects.size() == EditorPreferences::MaxRecentProjects);
		CHECK(preferences.RecentProjects.front() == "D:/Projects/P14");
		preferences.AddRecentProject("D:/Projects/P10");
		CHECK(preferences.RecentProjects.front() == "D:/Projects/P10");
		Result<EditorPreferences> loaded = EditorPreferences::FromYaml(preferences.ToYaml());
		REQUIRE(loaded.IsOk());
		CHECK(loaded->ToYaml() == preferences.ToYaml());

		std::vector<std::string> warnings;
		loaded = EditorPreferences::FromYaml("FileVersion: 1\nGeneral:\n  UiScale: 99\n  FocusGameViewOnPlay: maybe\n  ClearConsoleOnPlay: true\n", &warnings);
		REQUIRE(loaded.IsOk());
		CHECK(loaded->UiScale == 2.0f);          // clamped
		CHECK(loaded->FocusGameViewOnPlay);      // not a bool: the default (true) stays
		CHECK(loaded->ClearConsoleOnPlay);       // read: the default is false
		CHECK(warnings.size() == 1);
		CHECK(EditorPreferences::FromYaml("FileVersion: 99\n").IsError());
		CHECK(EditorPreferences::FromYaml("[unclosed").IsError());
		CHECK(EditorPreferences::FromYaml("").IsOk());

		// The Lua debug adapter's port: 0 picks a free one; beyond 65535 the default stays, with a warning.
		warnings.clear();
		loaded = EditorPreferences::FromYaml("FileVersion: 1\nLuaDebugger:\n  AdapterEnabled: true\n  AdapterPort: 0\n", &warnings);
		REQUIRE(loaded.IsOk());
		CHECK(loaded->LuaDebugAdapterEnabled);
		CHECK(loaded->LuaDebugAdapterPort == 0);
		CHECK(warnings.empty());
		loaded = EditorPreferences::FromYaml("FileVersion: 1\nLuaDebugger:\n  AdapterPort: 70000\n", &warnings);
		REQUIRE(loaded.IsOk());
		CHECK(loaded->LuaDebugAdapterPort == EditorPreferences().LuaDebugAdapterPort);
		CHECK(warnings.size() == 1);

		EditorState state;
		state.Tool = GizmoTool::Rotate;
		state.Space = HandleSpace::Local;
		state.OpenWindows["Lighting"] = true;
		state.CameraPivot = glm::vec3(1.0f, 2.0f, 3.0f);
		state.SceneOptions.Shading = SceneShading::Unlit;
		state.GameResolution = { GameAspect::Fixed, 800, 600 };
		state.BrowserFolder = "Assets/Models";
		Result<EditorState> restored = EditorState::FromYaml(state.ToYaml());
		REQUIRE(restored.IsOk());
		CHECK(restored->ToYaml() == state.ToYaml());
		restored = EditorState::FromYaml("Tools:\n  Tool: 42\nGameView:\n  Aspect: 7\n  Width: 2\n");
		REQUIRE(restored.IsOk());
		CHECK(restored->Tool == GizmoTool::Move); // out of range: default
		CHECK(restored->GameResolution.Aspect == GameAspect::Free); // a fixed size below 16 is refused

		Tests::TemporaryDirectory directory("MelaphyrePreferences");
		const std::filesystem::path file = directory / "Preferences.yaml";
		REQUIRE(preferences.Save(file).IsOk());
		CHECK(EditorPreferences::Load(file).UiScale == 1.5f);
		REQUIRE(FileSystem::WriteTextAtomic(file, "General: [broken").IsOk());
		CHECK(EditorPreferences::Load(file).UiScale == 1.0f); // defaults, logged
	}
}
