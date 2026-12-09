#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"
#include "Renderer/GpuTestEnvironment.h"

#include "Editor/EditorContext.h"
#include "Editor/EditorSelection.h"
#include "Editor/NotificationCenter.h"
#include "Panels/EditorPanel.h"
#include "Panels/HierarchyPanel.h"
#include "Panels/InspectorPanel.h"
#include "Panels/Models/ProjectBrowserModel.h"
#include "Panels/ProjectBrowserPanel.h"
#include "Panels/SceneViewPanel.h"
#include "UI/EditorUI.h"
#include "Viewport/EditorCamera.h"
#include "Viewport/EditorViewportService.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Timestep.h"
#include "Melaphyre/Physics/JointComponents.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <spdlog/fmt/fmt.h>
#include <stb_image.h>

#include <algorithm>
#include <array>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Asset drops on the Hierarchy and the Scene view (Docs/Design/Editor.md §13.1, §14.1, §15.6) in the headless
// UI harness: real drags from the Project browser (and from a model's contents in the Inspector) onto rows,
// the space between and below them, and objects in the Scene view. The Scene view needs picking, so its cases
// are in the GPU suite at the end.

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	using Rect = std::pair<ImVec2, ImVec2>;

	UUID ToUUID(const std::string& id)
	{
		return UUID(std::stoull(id));
	}

	template<typename T>
	T& PanelNamed(EditorUiHarness& harness, std::string_view id)
	{
		T* panel = dynamic_cast<T*>(harness.GetUI().FindPanel(id));
		REQUIRE(panel != nullptr);
		return *panel;
	}

	// A point inside a rectangle, by fractions of its size.
	ImVec2 PointIn(const Rect& rect, float x, float y)
	{
		return ImVec2(rect.first.x + (rect.second.x - rect.first.x) * x, rect.first.y + (rect.second.y - rect.first.y) * y);
	}

	// The project's assets the drops use: an audio clip, a controller, a material (unlit red, so the Scene
	// view shows it without lights), the synthetic skinned rig (clips Bend, Cubic, Late) and the two-slot panel.
	struct DropProject
	{
		AssetHandle Tone = 0;
		AssetHandle Controller = 0;
		AssetHandle Red = 0;
		AssetHandle Rig = 0;
		AssetHandle Panel = 0;

		explicit DropProject(Tests::EditorFixture& fixture)
		{
			fixture.Call("asset.import", Json{ { "source", (Tests::GetTestAssetsDirectory() / "Audio" / "tone.ogg").generic_string() }, { "folder", "Assets/Drops" } });
			fixture.Call("animation.createController", Json{ { "path", "Assets/Drops/Hero.controller" } });
			fixture.Call("material.create", Json{ { "path", "Assets/Drops/Red.mat" }, { "values", Json{ { "ShadingModel", "Unlit" }, { "BaseColor", "#FF0000" } } } });
			fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("skinned.gltf").generic_string() }, { "folder", "Assets/Models" } });
			fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("two_materials.gltf").generic_string() }, { "folder", "Assets/Models" } });
			Tone = Find("Assets/Drops/tone.ogg");
			Controller = Find("Assets/Drops/Hero.controller");
			Red = Find("Assets/Drops/Red.mat");
			Rig = Find("Assets/Models/skinned.gltf");
			Panel = Find("Assets/Models/two_materials.gltf");
		}

		static AssetHandle Find(std::string_view path)
		{
			const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindByExactPath(path);
			REQUIRE(record != nullptr);
			return record->Handle;
		}
	};

	// A drag that stays over its target until it is released or cancelled: press on the source, move there in
	// steps (ImGui starts the drag past its threshold), look at what the target shows, then let go.
	class HeldDrag
	{
	public:
		HeldDrag(EditorUiHarness& harness, ImVec2 from)
			: m_Harness(harness), m_Position(from)
		{
			harness.MoveMouse(from);
			ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
			harness.Frame();
		}

		~HeldDrag()
		{
			if (m_Held)
				Release();
		}

		HeldDrag(const HeldDrag&) = delete;
		HeldDrag& operator=(const HeldDrag&) = delete;

		void MoveTo(ImVec2 to, int steps = 8)
		{
			const ImVec2 from = m_Position;
			for (int i = 1; i <= steps; i++)
			{
				const float t = static_cast<float>(i) / static_cast<float>(steps);
				m_Harness.MoveMouse(ImVec2(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t));
			}
			m_Position = to;
		}

		// Drops where the mouse is (with the modifiers held while the button goes up).
		void Release(ImGuiKeyChord modifiers = 0)
		{
			m_Harness.SetModifiers(modifiers);
			m_Harness.Frame();
			ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
			m_Harness.Frame(2);
			m_Harness.SetModifiers(0);
			m_Harness.Frame();
			m_Held = false;
		}

		// Escape ends the drag; the button goes up afterwards.
		void Cancel()
		{
			m_Harness.PressKey(ImGuiKey_Escape);
			ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
			m_Harness.Frame(2);
			m_Held = false;
		}
	private:
		EditorUiHarness& m_Harness;
		ImVec2 m_Position;
		bool m_Held = true;
	};

	// The centre of an asset's tile in the Project browser, showing its folder first.
	ImVec2 BrowserTile(EditorUiHarness& harness, const std::string& path)
	{
		ProjectBrowserPanel& browser = PanelNamed<ProjectBrowserPanel>(harness, "Project");
		browser.Focus();
		browser.SetFolder(ProjectBrowserModel::GetParentFolder(path));
		harness.Frame(3);
		const std::optional<Rect> rect = browser.GetEntryRect(path);
		REQUIRE(rect.has_value());
		return Center(*rect);
	}

	// The centre of a model's sub-asset in the Inspector's Contents list, with the model selected.
	ImVec2 ModelContent(EditorUiHarness& harness, AssetHandle model, std::string_view name)
	{
		harness.GetUI().SelectAssets({ UUID(model) });
		harness.Frame(3);
		InspectorPanel& inspector = PanelNamed<InspectorPanel>(harness, "Inspector");
		const std::optional<Rect> rect = inspector.GetRowRect(std::string("Contents/") + std::string(name));
		REQUIRE(rect.has_value());
		return Center(*rect);
	}

	// One whole drag from a point to a point (see HeldDrag).
	void DropAt(EditorUiHarness& harness, ImVec2 from, ImVec2 to, ImGuiKeyChord modifiers = 0)
	{
		HeldDrag drag(harness, from);
		drag.MoveTo(to);
		drag.Release(modifiers);
	}

	size_t UndoPosition(Tests::EditorFixture& fixture)
	{
		return fixture.GetEditor().GetUndo().GetPosition();
	}

	std::string FeedbackActions(EditorUiHarness& harness)
	{
		const std::optional<EditorUI::DropFeedback> feedback = harness.GetUI().GetDropFeedback();
		return feedback ? feedback->Actions : std::string("(none)");
	}

	std::string FeedbackRefusals(EditorUiHarness& harness)
	{
		const std::optional<EditorUI::DropFeedback> feedback = harness.GetUI().GetDropFeedback();
		return feedback ? feedback->Refusals : std::string("(none)");
	}

	Entity EntityById(Tests::EditorFixture& fixture, const std::string& id)
	{
		return fixture.GetEditor().GetEditScene().GetEntityByUUID(ToUUID(id));
	}

	// The descendant of an instantiated model with the given name.
	std::string ChildNamed(Tests::EditorFixture& fixture, const std::string& root, std::string_view name)
	{
		const Json found = fixture.Call("entity.find", Json{ { "name", std::string(name) }, { "under", root } });
		REQUIRE(found["entities"].size() == 1);
		return found["entities"][0]["id"].get<std::string>();
	}

	// A viewport service for the fixture's editor (view.* commands) and the harness's EditorUI for one test.
	// Declared before the harness, which saves into it when destroyed.
	class ScopedDropViewport
	{
	public:
		explicit ScopedDropViewport(Tests::EditorFixture& fixture)
			: m_Editor(fixture.GetEditor()), m_Service(fixture.GetEditor())
		{
			m_Editor.SetViewportService(&m_Service);
		}

		~ScopedDropViewport() { m_Editor.SetViewportService(nullptr); }

		ScopedDropViewport(const ScopedDropViewport&) = delete;
		ScopedDropViewport& operator=(const ScopedDropViewport&) = delete;

		EditorViewportService& Get() { return m_Service; }
	private:
		EditorContext& m_Editor;
		EditorViewportService m_Service;
	};

	// The rows of a Hierarchy entity, with its ancestors expanded.
	Rect RowOf(EditorUiHarness& harness, UUID id)
	{
		HierarchyPanel& hierarchy = PanelNamed<HierarchyPanel>(harness, "Hierarchy");
		Entity entity = harness.GetUI().GetEditor().GetEditScene().GetEntityByUUID(id);
		REQUIRE(entity);
		for (Entity parent = entity.GetParent(); parent; parent = parent.GetParent())
			hierarchy.GetExpanded().insert(parent.GetUUID());
		harness.Frame(2);
		const std::optional<Rect> rect = hierarchy.GetRowRect(id);
		REQUIRE(rect.has_value());
		return *rect;
	}

	bool NoWarnings(Tests::EditorFixture& fixture)
	{
		return fixture.GetEditor().GetNotifications().GetActive().empty();
	}

	// The centre of a main menu item (EditorUI::GetMenuItem; its menu must be open).
	ImVec2 MenuCentre(EditorUiHarness& harness, std::string_view path)
	{
		const std::optional<EditorUI::MenuItemRecord> item = harness.GetUI().GetMenuItem(path);
		INFO(std::string(path));
		REQUIRE(item.has_value());
		return ImVec2((item->Min.x + item->Max.x) * 0.5f, (item->Min.y + item->Max.y) * 0.5f);
	}

	// Assets > Create > Material from the main menu: the new material appears in the Project browser's folder
	// in rename mode, selected. A click on its thumbnail ends the rename, another selects it again (the
	// Inspector shows it). Returns the thumbnail's centre.
	ImVec2 CreateMaterialFromMenu(EditorUiHarness& harness, const std::string& path)
	{
		ProjectBrowserPanel& browser = PanelNamed<ProjectBrowserPanel>(harness, "Project");
		browser.Focus();
		browser.SetFolder(ProjectBrowserModel::GetParentFolder(path));
		harness.Frame(3);
		harness.Click(MenuCentre(harness, "Assets"));
		harness.Click(MenuCentre(harness, "Assets/Create"));
		harness.Click(MenuCentre(harness, "Assets/Create/Material"));
		harness.Frame(4);
		const std::optional<Rect> rect = browser.GetEntryRect(path);
		REQUIRE(rect.has_value());
		const ImVec2 thumbnail = PointIn(*rect, 0.5f, 0.3f);
		harness.Click(thumbnail);
		harness.Click(thumbnail);
		harness.Frame(3);
		REQUIRE(harness.GetUI().GetEditor().GetSelection().Get().Kind == SelectionKind::Assets);
		return thumbnail;
	}

	// The swatch of the selected material's Base Color in the Inspector.
	ImVec2 BaseColorSwatch(EditorUiHarness& harness)
	{
		const std::optional<Rect> row = PanelNamed<InspectorPanel>(harness, "Inspector").GetRowRect("Material/BaseColor");
		REQUIRE(row.has_value());
		return ImVec2(row->second.x - 20.0f, Center(*row).y);
	}

	// Opens the Inspector's colour picker on the selected material's Base Color, drags in its saturation and
	// value square and leaves it open, as people do before they go on to the next thing.
	void ChangeColorInOpenPicker(EditorUiHarness& harness)
	{
		harness.Click(BaseColorSwatch(harness));
		const ImGuiContext& g = *ImGui::GetCurrentContext();
		REQUIRE(g.OpenPopupStack.Size == 1);
		const ImGuiWindow* picker = g.OpenPopupStack.back().Window;
		REQUIRE(picker != nullptr);
		const ImVec2 square(picker->Pos.x + 30.0f, picker->Pos.y + 30.0f);
		harness.Drag(square, ImVec2(square.x + 60.0f, square.y + 60.0f), 10);
		// Long enough for the held-back edit to be sent (InspectorPanel::FlushMaterialEdit).
		harness.Frame(10);
		REQUIRE(g.OpenPopupStack.Size == 1);
	}

	Json BaseColorOf(Tests::EditorFixture& fixture, const std::string& material)
	{
		return fixture.Call("material.get", Json{ { "material", material } })["values"]["BaseColor"];
	}

	// Whether the centre of a captured view is red (the unlit red material).
	bool CentreIsRed(const Result<ViewportImage>& image)
	{
		REQUIRE(image.IsOk());
		int width = 0;
		int height = 0;
		int channels = 0;
		stbi_uc* pixels = stbi_load_from_memory(image->Png.data(), static_cast<int>(image->Png.size()), &width, &height, &channels, 4);
		REQUIRE(pixels != nullptr);
		const size_t index = (static_cast<size_t>(height / 2) * static_cast<size_t>(width) + static_cast<size_t>(width / 2)) * 4;
		const std::array<stbi_uc, 3> colour = { pixels[index], pixels[index + 1], pixels[index + 2] };
		stbi_image_free(pixels);
		return colour[0] > 200 && colour[1] < 60 && colour[2] < 60;
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor UI harness: Hierarchy drops add an Audio Source or set its clip, add an Animator or set its controller, and assign materials to either renderer")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		const std::string cube = fixture.CreateEntity(Json{ { "name", "Cube" }, { "preset", "Cube" } });
		const std::string speaker = fixture.CreateEntity(Json{ { "name", "Speaker" }, { "preset", "Cube" }, { "components", Json{ { "AudioSource", Json::object() } } } });
		const std::string character = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" } })["id"].get<std::string>();
		const std::string bar = ChildNamed(fixture, character, "Bar");
		EditorUiHarness harness(fixture);
		harness.Frame(3);

		// An audio clip on an entity without an Audio Source: one is added playing it. The label says so while
		// hovering; the drop is one undo entry.
		size_t entries = UndoPosition(fixture);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/tone.ogg"));
			drag.MoveTo(Center(RowOf(harness, ToUUID(cube))));
			CHECK(FeedbackActions(harness) == "Add an Audio Source playing tone to Cube");
			CHECK(FeedbackRefusals(harness).empty());
			drag.Release();
		}
		CHECK(fixture.Component(cube, "AudioSource")["Clip"] == "Assets/Drops/tone.ogg");
		CHECK(UndoPosition(fixture) == entries + 1);

		// On an entity with one, its clip changes.
		harness.Frame(30);
		DropAt(harness, BrowserTile(harness, "Assets/Drops/tone.ogg"), Center(RowOf(harness, ToUUID(speaker))));
		CHECK(fixture.Component(speaker, "AudioSource")["Clip"] == "Assets/Drops/tone.ogg");

		// A controller adds an Animator that uses it, or becomes the controller of the Animator there (the
		// imported character's root has one already).
		harness.Frame(30);
		entries = UndoPosition(fixture);
		DropAt(harness, BrowserTile(harness, "Assets/Drops/Hero.controller"), Center(RowOf(harness, ToUUID(cube))));
		CHECK(fixture.Component(cube, "Animator")["Controller"] == "Assets/Drops/Hero.controller");
		CHECK(UndoPosition(fixture) == entries + 1);
		harness.Frame(30);
		DropAt(harness, BrowserTile(harness, "Assets/Drops/Hero.controller"), Center(RowOf(harness, ToUUID(character))));
		CHECK(fixture.Component(character, "Animator")["Controller"] == "Assets/Drops/Hero.controller");

		// A material reaches a skinned mesh renderer too (an imported character's mesh).
		harness.Frame(30);
		entries = UndoPosition(fixture);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			drag.MoveTo(Center(RowOf(harness, ToUUID(bar))));
			CHECK(FeedbackActions(harness) == "Assign Red to Bar");
			drag.Release();
		}
		CHECK(fixture.Component(bar, "SkinnedMeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Red.mat" }));
		CHECK(UndoPosition(fixture) == entries + 1);
		CHECK(NoWarnings(fixture));
		fixture.Call("editor.undo");
		CHECK(fixture.Component(bar, "SkinnedMeshRenderer")["Materials"] != Json::array({ "Assets/Drops/Red.mat" }));
	}

	TEST_CASE("Editor UI harness: Hierarchy drops on empty space make an entity named after an audio clip, and refuse what needs an entity without an undo entry")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		const std::string first = fixture.CreateEntity(Json{ { "name", "First" } });
		const std::string marker = fixture.CreateEntity(Json{ { "name", "Marker" } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		HierarchyPanel& hierarchy = PanelNamed<HierarchyPanel>(harness, "Hierarchy");
		Scene& scene = fixture.GetEditor().GetEditScene();

		// Below the rows: a new root named after the clip with an Audio Source playing it, selected.
		size_t entries = UndoPosition(fixture);
		REQUIRE(hierarchy.GetEmptyAreaRect().has_value());
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/tone.ogg"));
			drag.MoveTo(Center(*hierarchy.GetEmptyAreaRect()));
			CHECK(FeedbackActions(harness) == "Create tone with an Audio Source");
			drag.Release();
		}
		CHECK(UndoPosition(fixture) == entries + 1);
		Entity created = scene.GetEntityByUUID(UUID(fixture.GetEditor().GetSelection().Get().Active));
		REQUIRE(created);
		CHECK(created.GetName() == "tone");
		REQUIRE(created.HasComponent<AudioSourceComponent>());
		CHECK(created.GetComponent<AudioSourceComponent>().Clip == assets.Tone);
		CHECK_FALSE(created.GetParent());

		// Between two rows (the upper quarter of one): a new sibling in that place.
		harness.Frame(30);
		DropAt(harness, BrowserTile(harness, "Assets/Drops/tone.ogg"), PointIn(RowOf(harness, ToUUID(marker)), 0.5f, 0.1f));
		Entity between = scene.GetEntityByUUID(UUID(fixture.GetEditor().GetSelection().Get().Active));
		REQUIRE(between);
		CHECK(between.GetUUID() != created.GetUUID());
		CHECK(between.GetName() == "tone");
		CHECK(scene.GetSiblingIndex(between) + 1 == scene.GetSiblingIndex(EntityById(fixture, marker)));

		// What needs an entity is refused on empty space, between rows and on an entity that cannot take it: the
		// target shows why, and the release does nothing (no undo entry, no failure notice).
		fixture.GetEditor().GetNotifications().DismissAll();
		const std::string before = fixture.SerializeScene();
		entries = UndoPosition(fixture);
		harness.Frame(30);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Hero.controller"));
			drag.MoveTo(Center(*hierarchy.GetEmptyAreaRect()));
			CHECK(FeedbackActions(harness).empty());
			CHECK(FeedbackRefusals(harness) == "Drop an animator controller on an entity");
			drag.Release();
		}
		harness.Frame(30);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			drag.MoveTo(Center(RowOf(harness, ToUUID(marker))));
			CHECK(FeedbackRefusals(harness) == "Marker has no Mesh Renderer or Skinned Mesh Renderer");
			drag.MoveTo(PointIn(RowOf(harness, ToUUID(first)), 0.5f, 0.92f));
			CHECK(FeedbackRefusals(harness) == "Drop a material on an object with a renderer");
			drag.Release();
		}
		CHECK(UndoPosition(fixture) == entries);
		CHECK(fixture.SerializeScene() == before);
		CHECK(NoWarnings(fixture));

		// A drop the model accepts whose command fails anyway (a model file that cannot be loaded) is notified,
		// and leaves nothing behind.
		REQUIRE(FileSystem::WriteTextAtomic(fixture.GetProjectDirectory() / "Assets" / "Drops" / "Broken.gltf", "{\"asset\": {\"version\": \"2.0\"}, \"meshes\": [").IsOk());
		REQUIRE(fixture.GetEditor().GetAssetManager() != nullptr);
		fixture.GetEditor().GetAssetManager()->Scan();
		harness.Frame(30);
		DropAt(harness, BrowserTile(harness, "Assets/Drops/Broken.gltf"), Center(*hierarchy.GetEmptyAreaRect()));
		CHECK(UndoPosition(fixture) == entries);
		CHECK(fixture.SerializeScene() == before);
		const std::deque<Notification>& notices = fixture.GetEditor().GetNotifications().GetActive();
		REQUIRE(notices.size() == 1);
		CHECK(notices.front().Specification.Title == "prefab.instantiate failed");
	}

	TEST_CASE("Editor UI harness: an animation clip dropped on a Hierarchy row makes a controller named after the entity, or a new state of its controller")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		const std::string cube = fixture.CreateEntity(Json{ { "name", "Cube" }, { "preset", "Cube" } });
		const std::string character = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" } })["id"].get<std::string>();
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		const std::filesystem::path models = fixture.GetProjectDirectory() / "Assets" / "Models";

		// An entity without an Animator: Cube.controller next to the clip's model, with the clip as its default
		// state, and an Animator using it; one undo entry takes both away.
		size_t entries = UndoPosition(fixture);
		{
			HeldDrag drag(harness, ModelContent(harness, assets.Rig, "Bend"));
			drag.MoveTo(Center(RowOf(harness, ToUUID(cube))));
			CHECK(FeedbackActions(harness) == "Create Cube.controller with state Bend and add an Animator to Cube");
			drag.Release();
		}
		CHECK(UndoPosition(fixture) == entries + 1);
		CHECK(FileSystem::Exists(models / "Cube.controller"));
		CHECK(fixture.Component(cube, "Animator")["Controller"] == "Assets/Models/Cube.controller");
		Json controller = fixture.Call("animation.getController", Json{ { "controller", "Assets/Models/Cube.controller" } })["values"];
		REQUIRE(controller["States"].size() == 1);
		CHECK(controller["States"][0]["Name"] == "Bend");
		CHECK(controller["DefaultState"] == "Bend");
		fixture.Call("editor.undo");
		CHECK_FALSE(FileSystem::Exists(models / "Cube.controller"));
		CHECK_FALSE(EntityById(fixture, cube).HasComponent<AnimatorComponent>());

		// The imported character's Animator has no controller: it gets a new one.
		harness.Frame(30);
		DropAt(harness, ModelContent(harness, assets.Rig, "Bend"), Center(RowOf(harness, ToUUID(character))));
		CHECK(fixture.Component(character, "Animator")["Controller"] == "Assets/Models/Character.controller");

		// Its controller then takes more clips as new states (a name taken gets a number); it is never replaced.
		harness.Frame(30);
		entries = UndoPosition(fixture);
		{
			HeldDrag drag(harness, ModelContent(harness, assets.Rig, "Late"));
			drag.MoveTo(Center(RowOf(harness, ToUUID(character))));
			CHECK(FeedbackActions(harness) == "Add state Late to Character.controller");
			drag.Release();
		}
		CHECK(UndoPosition(fixture) == entries + 1);
		harness.Frame(30);
		DropAt(harness, ModelContent(harness, assets.Rig, "Late"), Center(RowOf(harness, ToUUID(character))));
		CHECK(fixture.Component(character, "Animator")["Controller"] == "Assets/Models/Character.controller");
		controller = fixture.Call("animation.getController", Json{ { "controller", "Assets/Models/Character.controller" } })["values"];
		REQUIRE(controller["States"].size() == 3);
		CHECK(controller["States"][0]["Name"] == "Bend");
		CHECK(controller["States"][1]["Name"] == "Late");
		CHECK(controller["States"][2]["Name"] == "Late 1");
		CHECK(controller["DefaultState"] == "Bend");
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("Editor UI harness: several assets dropped on a Hierarchy row at once are one undo entry")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		const std::string cube = fixture.CreateEntity(Json{ { "name", "Cube" }, { "preset", "Cube" } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		ProjectBrowserPanel& browser = PanelNamed<ProjectBrowserPanel>(harness, "Project");

		const ImVec2 tone = BrowserTile(harness, "Assets/Drops/tone.ogg");
		harness.Click(Center(*browser.GetEntryRect("Assets/Drops/Red.mat")));
		harness.Click(tone, ImGuiMod_Ctrl);
		harness.Frame(30);
		const size_t entries = UndoPosition(fixture);
		{
			HeldDrag drag(harness, tone);
			drag.MoveTo(Center(RowOf(harness, ToUUID(cube))));
			CHECK(FeedbackActions(harness) == "Assign Red to Cube\nAdd an Audio Source playing tone to Cube");
			drag.Release();
		}
		CHECK(fixture.Component(cube, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Red.mat" }));
		CHECK(fixture.Component(cube, "AudioSource")["Clip"] == "Assets/Drops/tone.ogg");
		CHECK(UndoPosition(fixture) == entries + 1);
		fixture.Call("editor.undo");
		CHECK_FALSE(EntityById(fixture, cube).HasComponent<AudioSourceComponent>());
	}
}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor UI harness: a plain click on one of several selected Project browser entries selects it alone on release, a drag carries them all")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		ProjectBrowserPanel& browser = PanelNamed<ProjectBrowserPanel>(harness, "Project");
		const ImVec2 tone = BrowserTile(harness, "Assets/Drops/tone.ogg");
		const ImVec2 red = Center(*browser.GetEntryRect("Assets/Drops/Red.mat"));
		const ImVec2 controller = Center(*browser.GetEntryRect("Assets/Drops/Hero.controller"));
		auto selected = [&fixture]() {
			std::vector<AssetHandle> handles = fixture.GetEditor().GetSelection().Get().Assets;
			std::sort(handles.begin(), handles.end(), [](AssetHandle a, AssetHandle b) { return static_cast<uint64_t>(a) < static_cast<uint64_t>(b); });
			return handles;
		};
		auto sorted = [](std::vector<AssetHandle> handles) {
			std::sort(handles.begin(), handles.end(), [](AssetHandle a, AssetHandle b) { return static_cast<uint64_t>(a) < static_cast<uint64_t>(b); });
			return handles;
		};

		harness.Click(red);
		harness.Frame(30);
		harness.Click(tone, ImGuiMod_Ctrl);
		harness.Frame(30);
		harness.Click(controller, ImGuiMod_Ctrl);
		harness.Frame(30);
		REQUIRE(selected() == sorted({ assets.Red, assets.Tone, assets.Controller }));

		// The press keeps the selection (a drag would carry it); the release without a drag selects the entry
		// alone, and the Inspector follows.
		harness.MoveMouse(tone);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame();
		CHECK(selected() == sorted({ assets.Red, assets.Tone, assets.Controller }));
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame(2);
		CHECK(selected() == std::vector<AssetHandle>{ assets.Tone });

		// Ctrl still toggles at once, also on a selected entry.
		harness.Frame(30);
		harness.Click(red, ImGuiMod_Ctrl);
		harness.Frame(30);
		REQUIRE(selected() == sorted({ assets.Tone, assets.Red }));
		harness.Click(red, ImGuiMod_Ctrl);
		CHECK(selected() == std::vector<AssetHandle>{ assets.Tone });

		// A release the entry never sees (another folder shown meanwhile) selects nothing alone.
		harness.Frame(30);
		harness.Click(controller, ImGuiMod_Ctrl);
		harness.Frame(30);
		REQUIRE(selected() == sorted({ assets.Tone, assets.Controller }));
		harness.MoveMouse(tone);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame();
		browser.SetFolder("Assets/Models");
		harness.Frame(2);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame(2);
		browser.SetFolder("Assets/Drops");
		harness.Frame(3);
		CHECK(selected() == sorted({ assets.Tone, assets.Controller }));
		// A release the entry never sees because the browser is hidden (the Console's tab in front): the pending
		// click is forgotten, so a later Ctrl+click on that entry toggles it instead of selecting it alone on its
		// release. (A folder change instead also drops the browser's own selection of the folder it left, so the
		// two are selected again first.)
		harness.Frame(30);
		harness.Click(tone);
		harness.Frame(30);
		harness.Click(controller, ImGuiMod_Ctrl);
		harness.Frame(30);
		REQUIRE(selected() == sorted({ assets.Tone, assets.Controller }));
		harness.MoveMouse(tone);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame();
		PanelNamed<EditorPanel>(harness, "Console").Focus();
		harness.Frame(2);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame(2);
		browser.Focus();
		harness.Frame(3);
		CHECK(selected() == sorted({ assets.Tone, assets.Controller }));
		harness.Frame(30);
		harness.Click(tone, ImGuiMod_Ctrl);
		CHECK(selected() == std::vector<AssetHandle>{ assets.Controller });
	}

	TEST_CASE("Editor UI harness: a press outside the Inspector's colour picker closes it and still reaches what it was aimed at")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.Call("material.create", Json{ { "path", "Assets/Paint.mat" } });
		const std::string cube = fixture.CreateEntity(Json{ { "name", "Cube" }, { "preset", "Cube" } });
		const std::string other = fixture.CreateEntity(Json{ { "name", "Other" }, { "preset", "Empty" } });
		const std::string ball = fixture.CreateEntity(Json{ { "name", "Ball" }, { "preset", "Sphere" } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		const ImVec2 tile = BrowserTile(harness, "Assets/Paint.mat");
		const ImVec2 cubeRow = Center(RowOf(harness, ToUUID(cube)));
		const ImVec2 otherRow = Center(RowOf(harness, ToUUID(other)));
		const ImVec2 ballRow = Center(RowOf(harness, ToUUID(ball)));
		const ImGuiContext& g = *ImGui::GetCurrentContext();
		auto selectMaterial = [&harness, tile]() {
			harness.Click(tile);
			harness.Frame(3);
			REQUIRE(harness.GetUI().GetEditor().GetSelection().Get().Kind == SelectionKind::Assets);
		};

		// The material dragged from the Project browser with the picker still open: the press starts the drag
		// (ImGui used to spend it on closing the picker, so nothing happened at all) and the drop assigns it.
		selectMaterial();
		ChangeColorInOpenPicker(harness);
		const Json colour = BaseColorOf(fixture, "Assets/Paint.mat");
		CHECK(colour != Json::array({ 1.0, 1.0, 1.0, 1.0 }));
		const size_t entries = UndoPosition(fixture);
		DropAt(harness, tile, cubeRow);
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(fixture.Component(cube, "MeshRenderer")["Materials"] == Json::array({ "Assets/Paint.mat" }));
		CHECK(UndoPosition(fixture) == entries + 1);
		CHECK(BaseColorOf(fixture, "Assets/Paint.mat") == colour);

		// A click on a Hierarchy row with the picker open closes it and selects that entity.
		selectMaterial();
		harness.Click(BaseColorSwatch(harness));
		REQUIRE(g.OpenPopupStack.Size == 1);
		harness.Click(otherRow);
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(fixture.GetEditor().GetSelection().Get().Entities == std::vector<UUID>{ ToUUID(other) });

		// The same with a popup the picker opened on top of it (its options, a right click on its square).
		selectMaterial();
		harness.Click(BaseColorSwatch(harness));
		REQUIRE(g.OpenPopupStack.Size == 1);
		const ImGuiWindow* opened = g.OpenPopupStack.back().Window;
		REQUIRE(opened != nullptr);
		harness.RightClick(ImVec2(opened->Pos.x + 30.0f, opened->Pos.y + 30.0f));
		REQUIRE(g.OpenPopupStack.Size == 2);
		DropAt(harness, tile, ballRow);
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(fixture.Component(ball, "MeshRenderer")["Materials"] == Json::array({ "Assets/Paint.mat" }));

		// A click on the picker's own swatch closes it, as it did before the press reached the swatch: it does not
		// open it again (somewhere else, as a new undo session). The next click opens it.
		selectMaterial();
		harness.Click(BaseColorSwatch(harness));
		REQUIRE(g.OpenPopupStack.Size == 1);
		const ImGuiWindow* picker = g.OpenPopupStack.back().Window;
		REQUIRE(picker != nullptr);
		const std::optional<Rect> row = PanelNamed<InspectorPanel>(harness, "Inspector").GetRowRect("Material/BaseColor");
		REQUIRE(row.has_value());
		// On the swatch, above the picker (it opens below the press).
		const ImVec2 swatch(row->second.x - 60.0f, Center(*row).y - 3.0f);
		REQUIRE_FALSE(picker->Rect().Contains(swatch));
		harness.Click(swatch);
		harness.Frame(3);
		CHECK(g.OpenPopupStack.Size == 0);
		harness.Click(swatch);
		CHECK(g.OpenPopupStack.Size == 1);
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(2);
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("Editor UI harness: a channel typed into the colour picker is kept when a press outside closes it")
	{
		// The press that closes the picker reaches its target before the picker draws again, so a number typed into a
		// channel must not wait for the field's deactivation to apply.
		Tests::EditorFixture fixture(true, "Empty");
		fixture.Call("material.create", Json{ { "path", "Assets/Paint.mat" } });
		const std::string cube = fixture.CreateEntity(Json{ { "name", "Cube" }, { "preset", "Cube" } });
		const std::string other = fixture.CreateEntity(Json{ { "name", "Other" }, { "preset", "Empty" } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		const ImVec2 tile = BrowserTile(harness, "Assets/Paint.mat");
		const ImVec2 cubeRow = Center(RowOf(harness, ToUUID(cube)));
		const ImVec2 otherRow = Center(RowOf(harness, ToUUID(other)));
		const ImGuiContext& g = *ImGui::GetCurrentContext();
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		InspectorPanel& inspector = PanelNamed<InspectorPanel>(harness, "Inspector");
		// Selects the material, opens the picker and types into its R channel (a click without moving the mouse
		// types into it), leaving the field typing.
		auto typeRed = [&](const std::string& text, bool oneAFrame = false) {
			harness.Click(tile);
			harness.Frame(3);
			REQUIRE(fixture.GetEditor().GetSelection().Get().Kind == SelectionKind::Assets);
			harness.Click(BaseColorSwatch(harness));
			REQUIRE(g.OpenPopupStack.Size == 1);
			const ImGuiWindow* picker = g.OpenPopupStack.back().Window;
			REQUIRE(picker != nullptr);
			const ImGuiStyle& style = ImGui::GetStyle();
			harness.Click(ImVec2(picker->Pos.x + style.WindowPadding.x + 12.0f, picker->Pos.y + picker->Size.y - style.WindowPadding.y - ImGui::GetFrameHeight() * 0.5f));
			REQUIRE(g.TempInputId != 0);
			if (oneAFrame)
			{
				for (const char character : text)
					harness.TypeText(std::string(1, character)); // a frame each
			}
			else
			{
				harness.TypeText(text);
				harness.Frame();
			}
			REQUIRE(g.OpenPopupStack.Size == 1);
			REQUIRE(g.TempInputId != 0);
		};
		auto red = [&fixture]() { return BaseColorOf(fixture, "Assets/Paint.mat")[0].get<double>(); };
		REQUIRE(red() == doctest::Approx(1.0));

		// A Hierarchy row: it is selected, the typed value stays, and the picker's edits are one undo entry.
		const size_t entries = UndoPosition(fixture);
		typeRed("0.25");
		harness.Click(otherRow);
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(red() == doctest::Approx(0.25));
		CHECK(UndoPosition(fixture) == entries + 1);
		CHECK(fixture.GetEditor().GetSelection().Get().Entities == std::vector<UUID>{ ToUUID(other) });

		// The Scene view.
		typeRed("0.5");
		harness.Click(Center(scene.GetViewRect()));
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(red() == doctest::Approx(0.5));

		// The material's Project browser tile, dragged onto the cube's row: the drag starts and the cube takes it.
		typeRed("0.75");
		DropAt(harness, tile, cubeRow);
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(red() == doctest::Approx(0.75));
		CHECK(fixture.Component(cube, "MeshRenderer")["Materials"] == Json::array({ "Assets/Paint.mat" }));

		// Elsewhere in the Inspector: a row's label (left of its value) the picker does not cover.
		typeRed("0.125");
		const ImRect picker = g.OpenPopupStack.back().Window->Rect();
		std::optional<ImVec2> label;
		for (const char* path : { "Material/ShadingModel", "Material/AlphaMode", "Material/DoubleSided", "Material/Tiling", "Material/Offset", "Material/UVRotation" })
		{
			const std::optional<Rect> rect = inspector.GetRowRect(path);
			const ImVec2 point = rect ? ImVec2(rect->first.x - 40.0f, Center(*rect).y) : ImVec2();
			if (rect && !picker.Contains(point))
			{
				label = point;
				break;
			}
		}
		REQUIRE(label.has_value());
		harness.Click(*label);
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(red() == doctest::Approx(0.125));

		// One character a frame: the last is held back (material edits go out at most every 0.1 s) when the press
		// closes the picker, and goes out as the picker's session ends.
		typeRed("0.7", true);
		REQUIRE(red() == doctest::Approx(0.0)); // "0" went out, "0.7" is held back
		harness.Click(otherRow);
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(red() == doctest::Approx(0.7));

		// Escape after typing brings back the exact colour from before (not the three decimals the channel shows),
		// and the picker, ending where it began, leaves no undo entry.
		fixture.Call("material.set", Json{ { "material", "Assets/Paint.mat" }, { "values", Json{ { "BaseColor", Json::array({ 0.7372549, 0.2, 0.2, 1.0 }) } } } });
		const double exact = red();
		REQUIRE(exact != doctest::Approx(0.737).epsilon(1e-9));
		const size_t position = UndoPosition(fixture);
		typeRed("0.5", true);
		harness.Frame(10);
		REQUIRE(red() == doctest::Approx(0.5));
		harness.PressKey(ImGuiKey_Escape); // ends the typing; the picker stays
		harness.Frame(10);
		REQUIRE(g.OpenPopupStack.Size == 1);
		CHECK(red() == exact);
		harness.PressKey(ImGuiKey_Escape); // closes the picker
		harness.Frame(3);
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(red() == exact);
		CHECK(UndoPosition(fixture) == position);

		// Tab takes the typed number to the next channel: Escape there leaves it (and only restores that channel).
		typeRed("0.25");
		harness.PressKey(ImGuiKey_Tab);
		REQUIRE(g.TempInputId != 0);
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(10);
		CHECK(red() == doctest::Approx(0.25));
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(3);
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(red() == doctest::Approx(0.25));
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("Editor UI harness: menus, combos and list pickers keep the press that closes them to themselves")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.Call("material.create", Json{ { "path", "Assets/Paint.mat" } });
		const std::string other = fixture.CreateEntity(Json{ { "name", "Other" }, { "preset", "Empty" } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		const ImVec2 tile = BrowserTile(harness, "Assets/Paint.mat");
		const ImVec2 otherRow = Center(RowOf(harness, ToUUID(other)));
		const ImGuiContext& g = *ImGui::GetCurrentContext();
		InspectorPanel& inspector = PanelNamed<InspectorPanel>(harness, "Inspector");
		auto selectMaterial = [&harness, &fixture, tile]() {
			harness.Click(tile);
			harness.Frame(3);
			REQUIRE(fixture.GetEditor().GetSelection().Get().Kind == SelectionKind::Assets);
		};
		auto row = [&inspector](std::string_view path) {
			const std::optional<Rect> rect = inspector.GetRowRect(path);
			INFO(std::string(path));
			REQUIRE(rect.has_value());
			return *rect;
		};
		// The press on a Hierarchy row only closes the popup: the selection stays the material.
		auto pressRow = [&]() {
			harness.Click(otherRow);
			harness.Frame(2);
			CHECK(g.OpenPopupStack.Size == 0);
			CHECK(fixture.GetEditor().GetSelection().Get().Kind == SelectionKind::Assets);
		};

		// An enum's combo (Shading Model).
		selectMaterial();
		harness.Click(PointIn(row("Material/ShadingModel"), 0.8f, 0.5f));
		REQUIRE(g.OpenPopupStack.Size == 1);
		pressRow();
		// An asset field's list picker (the ◎ next to Shader).
		selectMaterial();
		const Rect shader = row("Material/Shader");
		harness.Click(ImVec2(shader.second.x - 8.0f, Center(shader).y));
		REQUIRE(g.OpenPopupStack.Size == 1);
		pressRow();
		// A main menu.
		selectMaterial();
		harness.Click(MenuCentre(harness, "Assets"));
		REQUIRE(g.OpenPopupStack.Size >= 1);
		pressRow();
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("Editor UI harness: a tool popup lets a press through only at the bottom of the popup stack")
	{
		// The colour picker is never drawn inside another popup today: a synthetic tool popup stands in, marked the
		// way the picker marks itself, once alone and once inside an unmarked popup.
		Tests::EditorFixture fixture(true, "Empty");
		const std::string first = fixture.CreateEntity(Json{ { "name", "First" }, { "preset", "Empty" } });
		const std::string other = fixture.CreateEntity(Json{ { "name", "Other" }, { "preset", "Empty" } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		const ImVec2 otherRow = Center(RowOf(harness, ToUUID(other)));
		const ImGuiContext& g = *ImGui::GetCurrentContext();
		// Popups open at the mouse: the middle of the window, away from the Hierarchy.
		const ImVec2 away(ImGui::GetIO().DisplaySize.x * 0.5f, ImGui::GetIO().DisplaySize.y * 0.4f);
		bool nested = false;
		bool open = false;
		harness.SetExtraDraw([&harness, &nested, &open]() {
			ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 220.0f, ImGui::GetIO().DisplaySize.y - 160.0f));
			ImGui::SetNextWindowSize(ImVec2(200.0f, 140.0f));
			ImGui::Begin("Synthetic popups", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking);
			auto tool = [&harness, &open]() {
				const ImGuiID id = ImGui::GetID("Tool");
				if (open)
					ImGui::OpenPopup("Tool");
				if (ImGui::BeginPopup("Tool"))
				{
					harness.GetUI().SetClickThroughPopup(id);
					ImGui::TextUnformatted("tool");
					ImGui::EndPopup();
				}
			};
			if (nested)
			{
				if (open)
					ImGui::OpenPopup("Outer");
				if (ImGui::BeginPopup("Outer"))
				{
					ImGui::TextUnformatted("outer");
					tool();
					ImGui::EndPopup();
				}
			}
			else
			{
				tool();
			}
			open = false;
			ImGui::End();
		});
		auto openPopups = [&](bool inside) {
			fixture.Call("editor.select", Json{ { "entities", Json::array({ first }) } });
			harness.MoveMouse(away);
			nested = inside;
			open = true;
			harness.Frame(3);
			REQUIRE(g.OpenPopupStack.Size == (inside ? 2 : 1));
		};

		// Alone: the press closes it and selects the row.
		openPopups(false);
		harness.Click(otherRow);
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(fixture.GetEditor().GetSelection().Get().Entities == std::vector<UUID>{ ToUUID(other) });
		// Inside an unmarked popup: the press only closes them.
		openPopups(true);
		harness.Click(otherRow);
		harness.Frame(2);
		CHECK(g.OpenPopupStack.Size == 0);
		CHECK(fixture.GetEditor().GetSelection().Get().Entities == std::vector<UUID>{ ToUUID(first) });
		harness.SetExtraDraw({});
	}

	TEST_CASE("Editor UI harness: several assets dropped between two Hierarchy rows land in the label's order")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		const std::string first = fixture.CreateEntity(Json{ { "name", "First" }, { "preset", "Empty" } });
		const std::string last = fixture.CreateEntity(Json{ { "name", "Last" }, { "preset", "Empty" } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		ProjectBrowserPanel& browser = PanelNamed<ProjectBrowserPanel>(harness, "Project");
		const ImVec2 rig = BrowserTile(harness, "Assets/Models/skinned.gltf");
		harness.Click(rig);
		harness.Click(Center(*browser.GetEntryRect("Assets/Models/two_materials.gltf")), ImGuiMod_Ctrl);
		harness.Frame(30);
		REQUIRE(fixture.GetEditor().GetSelection().Get().Assets.size() == 2);
		{
			HeldDrag drag(harness, rig);
			drag.MoveTo(PointIn(RowOf(harness, ToUUID(last)), 0.5f, 0.1f));
			CHECK(FeedbackActions(harness) == "Instantiate skinned\nInstantiate two_materials");
			drag.Release();
		}
		Scene& scene = fixture.GetEditor().GetEditScene();
		std::vector<std::string> order;
		for (const UUID root : scene.GetRootEntities())
			order.push_back(scene.GetEntityByUUID(root).GetName());
		CHECK(order == std::vector<std::string>{ "First", "skinned", "two_materials", "Last" });
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("Editor UI harness: an asset dragged from the Project browser onto the selected entity's Inspector goes to that field and the entity stays selected")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		fixture.Call("material.create", Json{ { "path", "Assets/Drops/Blue.mat" } });
		const std::string cube = fixture.CreateEntity(Json{ { "name", "Cube" }, { "preset", "Cube" }, { "components", Json{ { "Animator", Json::object() } } } });
		REQUIRE(fixture.Component(cube, "MeshRenderer")["Materials"] == Json::array());
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		ProjectBrowserPanel& browser = PanelNamed<ProjectBrowserPanel>(harness, "Project");
		InspectorPanel& inspector = PanelNamed<InspectorPanel>(harness, "Inspector");
		const ImVec2 red = BrowserTile(harness, "Assets/Drops/Red.mat");
		const ImVec2 blue = Center(*browser.GetEntryRect("Assets/Drops/Blue.mat"));
		const ImVec2 controller = Center(*browser.GetEntryRect("Assets/Drops/Hero.controller"));
		fixture.Call("editor.select", Json{ { "entities", Json::array({ cube }) } });
		harness.Frame(3);
		auto cubeSelected = [&fixture, &cube]() {
			const SelectionState& selection = fixture.GetEditor().GetSelection().Get();
			return selection.Kind == SelectionKind::Entities && selection.Entities == std::vector<UUID>{ ToUUID(cube) };
		};
		// The list's own line ("N elements", the add and remove buttons) and the field of its last element.
		auto materialsLine = [&inspector]() {
			const std::optional<Rect> row = inspector.GetRowRect("MeshRenderer/Materials");
			REQUIRE(row.has_value());
			return ImVec2(row->first.x + 20.0f, row->first.y + 8.0f);
		};
		// The row's label, left of the value column.
		auto materialsLabel = [&inspector]() {
			const std::optional<Rect> row = inspector.GetRowRect("MeshRenderer/Materials");
			REQUIRE(row.has_value());
			return ImVec2(row->first.x - 40.0f, row->first.y + 8.0f);
		};
		auto lastMaterialField = [&inspector]() {
			const std::optional<Rect> row = inspector.GetRowRect("MeshRenderer/Materials");
			REQUIRE(row.has_value());
			return ImVec2(row->first.x + 80.0f, row->second.y - 8.0f);
		};
		REQUIRE(cubeSelected());

		// The press on a tile selects nothing yet (it may become a drag): the Inspector stays on the cube, whose
		// empty material list takes the material on its own line. Pressing used to select the asset at once, so
		// the Inspector showed the material instead and the cube's fields were gone before the drag reached them.
		const size_t entries = UndoPosition(fixture);
		{
			HeldDrag drag(harness, red);
			CHECK(cubeSelected());
			drag.MoveTo(materialsLine());
			CHECK(cubeSelected());
			drag.Release();
		}
		CHECK(fixture.Component(cube, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Red.mat" }));
		CHECK(cubeSelected());
		CHECK(UndoPosition(fixture) == entries + 1);

		// On an element's field it replaces that element; on the list's line, here its label, it is appended.
		DropAt(harness, blue, lastMaterialField());
		CHECK(fixture.Component(cube, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Blue.mat" }));
		DropAt(harness, red, materialsLabel());
		CHECK(fixture.Component(cube, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Blue.mat", "Assets/Drops/Red.mat" }));
		CHECK(cubeSelected());
		CHECK(UndoPosition(fixture) == entries + 3);

		// An asset of another type is refused by the list, without an undo entry.
		DropAt(harness, controller, materialsLine());
		CHECK(fixture.Component(cube, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Blue.mat", "Assets/Drops/Red.mat" }));
		CHECK(UndoPosition(fixture) == entries + 3);

		// The controller goes to the Animator's field.
		harness.Frame(30);
		const std::optional<Rect> controllerRow = inspector.GetRowRect("Animator/Controller");
		REQUIRE(controllerRow.has_value());
		DropAt(harness, controller, PointIn(*controllerRow, 0.3f, 0.5f));
		CHECK(fixture.Component(cube, "Animator")["Controller"] == "Assets/Drops/Hero.controller");
		CHECK(cubeSelected());
		CHECK(UndoPosition(fixture) == entries + 4);
		CHECK(NoWarnings(fixture));

		// A click without a drag selects the asset when the button goes up, and the Inspector follows.
		harness.Frame(30);
		harness.MoveMouse(red);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame(2);
		CHECK(cubeSelected());
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame(2);
		const SelectionState& selection = fixture.GetEditor().GetSelection().Get();
		CHECK(selection.Kind == SelectionKind::Assets);
		CHECK(selection.Assets == std::vector<AssetHandle>{ assets.Red });
	}

	TEST_CASE("Editor UI harness: an asset made from a Create menu is selected at once and stays selected under the name typed for it")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string cube = fixture.CreateEntity(Json{ { "name", "Cube" }, { "preset", "Cube" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ cube }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		ProjectBrowserPanel& browser = PanelNamed<ProjectBrowserPanel>(harness, "Project");
		InspectorPanel& inspector = PanelNamed<InspectorPanel>(harness, "Inspector");
		browser.Focus();
		browser.SetFolder("Assets");
		harness.Frame(3);
		const SelectionState& selection = fixture.GetEditor().GetSelection().Get();
		REQUIRE(selection.Kind == SelectionKind::Entities);

		// The Inspector shows the new material while its name is typed: its colour can be set right away. (It
		// used to stay on the cube until the material was clicked, once to end the rename and once more.)
		harness.Click(MenuCentre(harness, "Assets"));
		harness.Click(MenuCentre(harness, "Assets/Create"));
		harness.Click(MenuCentre(harness, "Assets/Create/Material"));
		harness.Frame(4);
		const AssetHandle created = DropProject::Find("Assets/New Material.mat");
		CHECK(selection.Kind == SelectionKind::Assets);
		CHECK(selection.Assets == std::vector<AssetHandle>{ created });
		CHECK(browser.GetSelectedPaths() == std::vector<std::string>{ "Assets/New Material.mat" });
		CHECK(inspector.GetRowRect("Material/BaseColor").has_value());
		REQUIRE(ImGui::GetIO().WantTextInput);

		// The name typed for it moves the file; the selection, the browser's included, follows.
		harness.TypeText("Paint");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(3);
		REQUIRE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "Paint.mat"));
		CHECK(selection.Kind == SelectionKind::Assets);
		CHECK(selection.Assets == std::vector<AssetHandle>{ created });
		CHECK(browser.GetSelectedPaths() == std::vector<std::string>{ "Assets/Paint.mat" });
		CHECK(inspector.GetRowRect("Material/BaseColor").has_value());

		// A folder has no Inspector: a new one is the browser's selection and the Inspector keeps the material.
		harness.Frame(30);
		harness.Click(MenuCentre(harness, "Assets"));
		harness.Click(MenuCentre(harness, "Assets/Create"));
		harness.Click(MenuCentre(harness, "Assets/Create/Folder"));
		harness.Frame(4);
		CHECK(browser.GetSelectedPaths() == std::vector<std::string>{ "Assets/New Folder" });
		CHECK(selection.Assets == std::vector<AssetHandle>{ created });
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(2);
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("Editor UI harness: an entity dragged from the Hierarchy onto an entity field of the selected one is assigned and the selection stays")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string door = fixture.CreateEntity(Json{ { "name", "Door" }, { "preset", "Empty" }, { "components", Json{ { "Rigidbody", Json::object() }, { "HingeJoint", Json::object() } } } });
		const std::string frame = fixture.CreateEntity(Json{ { "name", "Frame" }, { "preset", "Empty" }, { "components", Json{ { "Rigidbody", Json::object() } } } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = PanelNamed<InspectorPanel>(harness, "Inspector");
		HierarchyPanel& hierarchy = PanelNamed<HierarchyPanel>(harness, "Hierarchy");
		fixture.Call("editor.select", Json{ { "entities", Json::array({ door }) } });
		harness.Frame(3);
		auto selected = [&fixture]() { return fixture.GetEditor().GetSelection().Get().Entities; };
		auto connectedBody = [&fixture, &door]() { return EntityById(fixture, door).GetComponent<HingeJointComponent>().ConnectedBody; };
		const ImVec2 doorRow = Center(RowOf(harness, ToUUID(door)));
		const ImVec2 frameRow = Center(RowOf(harness, ToUUID(frame)));
		const std::optional<Rect> field = inspector.GetRowRect("HingeJoint/ConnectedBody");
		REQUIRE(field.has_value());
		REQUIRE(selected() == std::vector<UUID>{ ToUUID(door) });
		REQUIRE(connectedBody() == UUID(0));

		// The press on a row selects nothing yet: the Inspector stays on the door while the frame is dragged
		// onto its joint's field. (The press used to select the frame, whose Inspector has no such field.)
		const size_t entries = UndoPosition(fixture);
		{
			HeldDrag drag(harness, frameRow);
			CHECK(selected() == std::vector<UUID>{ ToUUID(door) });
			drag.MoveTo(PointIn(*field, 0.3f, 0.5f));
			drag.Release();
		}
		CHECK(connectedBody() == ToUUID(frame));
		CHECK(selected() == std::vector<UUID>{ ToUUID(door) });
		CHECK(UndoPosition(fixture) == entries + 1);

		// A drag let go where nothing takes it selects nothing either (the toolbar).
		harness.Frame(30);
		DropAt(harness, frameRow, ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f, 40.0f));
		CHECK(selected() == std::vector<UUID>{ ToUUID(door) });
		CHECK(UndoPosition(fixture) == entries + 1);

		// A click without a drag selects the row when the button goes up.
		harness.Frame(30);
		harness.MoveMouse(frameRow);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame(2);
		CHECK(selected() == std::vector<UUID>{ ToUUID(door) });
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame(2);
		CHECK(selected() == std::vector<UUID>{ ToUUID(frame) });

		// A release the row never sees (it went under a collapsed parent meanwhile) is forgotten: a later
		// Ctrl+click on that row toggles it instead of selecting it alone on its release.
		harness.Frame(30);
		harness.Click(doorRow, ImGuiMod_Ctrl);
		REQUIRE(selected() == std::vector<UUID>{ ToUUID(frame), ToUUID(door) });
		harness.Frame(30);
		harness.MoveMouse(doorRow);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame();
		hierarchy.GetExpanded().erase(ToUUID(frame));
		fixture.Call("entity.setParent", Json{ { "entities", Json::array({ door }) }, { "parent", frame } });
		harness.Frame(2);
		REQUIRE_FALSE(hierarchy.GetRowRect(ToUUID(door)).has_value());
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame(2);
		CHECK(selected() == std::vector<UUID>{ ToUUID(frame), ToUUID(door) });
		harness.Frame(30);
		harness.Click(Center(RowOf(harness, ToUUID(door))), ImGuiMod_Ctrl);
		CHECK(selected() == std::vector<UUID>{ ToUUID(frame) });
	}
}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU editor UI harness: a material dropped in the Scene view goes to the slot under the cursor or every slot with Alt, also on a skinned mesh")
	{
		Tests::GpuTestScope gpu;
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		const std::string cube = fixture.CreateEntity(Json{ { "name", "Cube" }, { "preset", "Cube" }, { "position", Json::array({ -3, 0, 0 }) } });
		const std::string board = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/two_materials.gltf" }, { "name", "Board" } })["id"].get<std::string>();
		const std::string panel = ChildNamed(fixture, board, "Panel");
		const std::string character = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" }, { "position", Json::array({ 3, -1, 0 }) } })["id"].get<std::string>();
		const std::string bar = ChildNamed(fixture, character, "Bar");
		const Json panelMaterials = fixture.Component(panel, "MeshRenderer")["Materials"];
		REQUIRE(panelMaterials.size() == 2);
		ScopedDropViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 0, 9 }) }, { "lookAt", Json::array({ 0, 0, 0 }) } });
		harness.Frame(3);
		auto screen = [&scene, &viewport](const glm::vec3& point) {
			const std::optional<glm::vec2> pixel = viewport.Get().GetCamera().WorldToScreen(point);
			REQUIRE(pixel.has_value());
			return ImVec2(scene.GetViewRect().first.x + pixel->x, scene.GetViewRect().first.y + pixel->y);
		};
		auto waitFor = [&harness, &gpu](const std::function<bool()>& condition) {
			for (int frame = 0; frame < 12 && !condition(); frame++)
			{
				gpu.GetDevice().WaitIdle();
				harness.Frame();
			}
			return condition();
		};

		// The cube: its only slot.
		size_t entries = UndoPosition(fixture);
		DropAt(harness, BrowserTile(harness, "Assets/Drops/Red.mat"), screen(glm::vec3(-3.0f, 0.0f, 0.5f)));
		CHECK(fixture.Component(cube, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Red.mat" }));
		CHECK(UndoPosition(fixture) == entries + 1);

		// The panel's right quad is slot 1: only it changes. The label names the slot and the modifier.
		harness.Frame(30);
		entries = UndoPosition(fixture);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			drag.MoveTo(screen(glm::vec3(0.5f, 0.0f, 0.0f)));
			CHECK(waitFor([&harness]() { return FeedbackActions(harness) == "Assign Red to slot 1 (Right), Alt: every slot"; }));
			drag.Release();
		}
		CHECK(fixture.Component(panel, "MeshRenderer")["Materials"] == Json::array({ panelMaterials[0], "Assets/Drops/Red.mat" }));
		CHECK(UndoPosition(fixture) == entries + 1);
		fixture.Call("editor.undo");
		CHECK(fixture.Component(panel, "MeshRenderer")["Materials"] == panelMaterials);

		// With Alt: every slot.
		harness.Frame(30);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			drag.MoveTo(screen(glm::vec3(0.5f, 0.0f, 0.0f)));
			harness.SetModifiers(ImGuiMod_Alt);
			CHECK(waitFor([&harness]() { return FeedbackActions(harness) == "Assign Red to every slot of Panel"; }));
			drag.Release(ImGuiMod_Alt);
		}
		CHECK(fixture.Component(panel, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Red.mat", "Assets/Drops/Red.mat" }));

		// The imported character's skinned mesh (material.assign took MeshRenderers only before this branch).
		harness.Frame(30);
		entries = UndoPosition(fixture);
		DropAt(harness, BrowserTile(harness, "Assets/Drops/Red.mat"), screen(glm::vec3(3.0f, -0.5f, 0.0f)));
		CHECK(fixture.Component(bar, "SkinnedMeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Red.mat" }));
		CHECK(UndoPosition(fixture) == entries + 1);
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("GPU editor UI harness: a material dragged over an object is previewed there until the cursor leaves, the drag ends or the view hides, and never changes the scene")
	{
		Tests::GpuTestScope gpu;
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		const std::string cube = fixture.CreateEntity(Json{ { "name", "Cube" }, { "preset", "Cube" } });
		fixture.CreateEntity(Json{ { "name", "Camera" }, { "preset", "Camera" }, { "position", Json::array({ 0, 0, 6 }) } });
		ScopedDropViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 0, 6 }) }, { "lookAt", Json::array({ 0, 0, 0 }) } });
		harness.Frame(3);
		const std::optional<glm::vec2> centerPixel = viewport.Get().GetCamera().WorldToScreen(glm::vec3(0.0f, 0.0f, 0.5f));
		REQUIRE(centerPixel.has_value());
		const ImVec2 onCube(scene.GetViewRect().first.x + centerPixel->x, scene.GetViewRect().first.y + centerPixel->y);
		const ImVec2 offCube(scene.GetViewRect().first.x + 20.0f, scene.GetViewRect().second.y - 20.0f);
		auto waitFor = [&harness, &gpu](const std::function<bool()>& condition) {
			for (int frame = 0; frame < 12 && !condition(); frame++)
			{
				gpu.GetDevice().WaitIdle();
				harness.Frame();
			}
			return condition();
		};
		// The Scene view's own image at the cube's centre: red only while the unlit red material is previewed.
		auto cubeIsRed = [&viewport, &centerPixel]() {
			SceneRenderer* renderer = viewport.Get().GetSceneViewRenderer();
			REQUIRE(renderer != nullptr);
			const std::optional<std::vector<uint8_t>> pixels = renderer->ReadPixels();
			REQUIRE(pixels.has_value());
			const size_t index = (static_cast<size_t>(centerPixel->y) * renderer->GetWidth() + static_cast<size_t>(centerPixel->x)) * 4;
			REQUIRE(index + 3 < pixels->size());
			return (*pixels)[index] > 200 && (*pixels)[index + 1] < 60 && (*pixels)[index + 2] < 60;
		};
		auto previewed = [&viewport, &cube, &assets]() {
			const std::optional<MaterialOverride>& preview = viewport.Get().GetMaterialPreview();
			return preview && preview->Entity == ToUUID(cube) && preview->Material == assets.Red && preview->Slot == MaterialOverride::AllSlots;
		};
		auto cleared = [&viewport]() { return !viewport.Get().GetMaterialPreview().has_value(); };

		fixture.Call("scene.save", Json{ { "path", "Assets/Scenes/Preview.scene" } });
		REQUIRE_FALSE(fixture.GetEditor().IsSceneDirty());
		const std::string before = fixture.SerializeScene();
		const size_t entries = UndoPosition(fixture);
		CHECK_FALSE(cubeIsRed());
		{
			// Over the cube: drawn with the dragged material. Off it: back to its own.
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			drag.MoveTo(onCube);
			CHECK(waitFor(previewed));
			CHECK(waitFor(cubeIsRed));
			// Only the Scene view's own image: the Game view and captures render the scene as it is.
			CHECK_FALSE(CentreIsRed(viewport.Get().Capture(ViewportCaptureRequest{ ViewportKind::Game, 64, 64, false })));
			CHECK_FALSE(CentreIsRed(viewport.Get().Capture(ViewportCaptureRequest{ ViewportKind::Scene, 64, 64, false })));
			CHECK(fixture.SerializeScene() == before);
			CHECK_FALSE(fixture.GetEditor().IsSceneDirty());
			CHECK(UndoPosition(fixture) == entries);
			// A save while the preview shows writes the scene's own material.
			fixture.Call("scene.save");
			const Result<std::string> saved = FileSystem::ReadText(fixture.GetProjectDirectory() / "Assets" / "Scenes" / "Preview.scene");
			REQUIRE(saved.IsOk());
			CHECK(saved->find(std::to_string(static_cast<uint64_t>(assets.Red))) == std::string::npos);
			CHECK(saved->find("Red.mat") == std::string::npos);
			drag.MoveTo(offCube);
			CHECK(waitFor(cleared));
			CHECK(waitFor([&cubeIsRed]() { return !cubeIsRed(); }));

			// Back over it, then Escape: the preview ends and the release does nothing.
			drag.MoveTo(onCube);
			CHECK(waitFor(previewed));
			drag.Cancel();
		}
		CHECK(waitFor(cleared));
		CHECK_FALSE(cubeIsRed());
		CHECK(UndoPosition(fixture) == entries);
		CHECK(fixture.SerializeScene() == before);
		CHECK_FALSE(fixture.GetEditor().IsSceneDirty());

		// A pick still in flight when its hover ends is dropped: a new hover over nothing does not inherit the
		// cube from it before its own pick answers.
		harness.Frame(30);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			drag.MoveTo(onCube);
			drag.Cancel();
		}
		gpu.GetDevice().WaitIdle();
		harness.Frame(2);
		harness.Frame(30);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			drag.MoveTo(offCube, 1);
			harness.Frame();
			CHECK(FeedbackActions(harness) != "Assign Red to Cube");
			CHECK(cleared());
			drag.Cancel();
		}

		// Released elsewhere (over the Hierarchy's empty area, which refuses a material): nothing left behind.
		harness.Frame(30);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			drag.MoveTo(onCube);
			CHECK(waitFor(previewed));
			const std::optional<Rect> empty = PanelNamed<HierarchyPanel>(harness, "Hierarchy").GetEmptyAreaRect();
			REQUIRE(empty.has_value());
			drag.MoveTo(Center(*empty));
			drag.Release();
		}
		CHECK(waitFor(cleared));
		CHECK(UndoPosition(fixture) == entries);

		// The view stops being drawn (another tab in front) mid-drag: the preview ends with it.
		harness.Frame(30);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			drag.MoveTo(onCube);
			CHECK(waitFor(previewed));
			harness.GetUI().FindPanel("Game")->Focus();
			harness.Frame(3);
			CHECK(cleared());
			drag.Cancel();
		}
		harness.GetUI().FindPanel("Scene")->Focus();
		harness.Frame(3);

		// Dropped: the real assignment takes over (one undo entry) and the preview is gone.
		harness.Frame(30);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			drag.MoveTo(onCube);
			CHECK(waitFor(previewed));
			drag.Release();
		}
		CHECK(cleared());
		CHECK(fixture.Component(cube, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Red.mat" }));
		CHECK(UndoPosition(fixture) == entries + 1);
		CHECK(waitFor(cubeIsRed));

		// Play mode never previews: the Scene view (brought back to the front: play focuses the Game view) shows
		// the game's scene as it is, while the drop is still offered.
		fixture.Call("editor.undo");
		fixture.Call("play.start");
		harness.Frame(3);
		harness.GetUI().FindPanel("Scene")->Focus();
		harness.Frame(3);
		REQUIRE(fixture.GetEditor().IsPlaying());
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			drag.MoveTo(onCube);
			CHECK(waitFor([&harness]() { return FeedbackActions(harness) == "Assign Red to Cube"; }));
			CHECK(cleared());
			CHECK_FALSE(cubeIsRed());
			drag.Cancel();
		}
		fixture.Call("play.stop");
	}

	TEST_CASE("GPU editor UI harness: a blended or cut-out material previewed on an object keeps it as the target while the cursor moves over it")
	{
		Tests::GpuTestScope gpu;
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		fixture.Call("material.create", Json{ { "path", "Assets/Drops/Glass.mat" }, { "values", Json{ { "AlphaMode", "Blend" }, { "BaseColor", Json::array({ 0.2, 0.4, 1.0, 0.3 }) } } } });
		fixture.Call("material.create", Json{ { "path", "Assets/Drops/Holes.mat" }, { "values", Json{ { "AlphaMode", "Mask" }, { "AlphaCutoff", 0.5 }, { "BaseColor", Json::array({ 0.2, 0.4, 1.0, 0.0 }) } } } });
		const std::string cube = fixture.CreateEntity(Json{ { "name", "Cube" }, { "preset", "Cube" } });
		ScopedDropViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 0, 4 }) }, { "lookAt", Json::array({ 0, 0, 0 }) } });
		harness.Frame(3);
		auto screen = [&scene, &viewport](const glm::vec3& point) {
			const std::optional<glm::vec2> pixel = viewport.Get().GetCamera().WorldToScreen(point);
			REQUIRE(pixel.has_value());
			return ImVec2(scene.GetViewRect().first.x + pixel->x, scene.GetViewRect().first.y + pixel->y);
		};
		auto settle = [&harness, &gpu]() {
			for (int frame = 0; frame < 6; frame++)
			{
				gpu.GetDevice().WaitIdle();
				harness.Frame();
			}
		};

		for (const char* material : { "Glass", "Holes" })
		{
			INFO(material);
			const AssetHandle handle = DropProject::Find(fmt::format("Assets/Drops/{}.mat", material));
			harness.Frame(30);
			HeldDrag drag(harness, BrowserTile(harness, fmt::format("Assets/Drops/{}.mat", material)));
			// Every point over the cube, one hop each so that its pick is taken from a frame drawn with the preview:
			// still the cube.
			for (const glm::vec3& point : { glm::vec3(0.0f, 0.0f, 0.5f), glm::vec3(0.2f, 0.1f, 0.5f), glm::vec3(-0.2f, -0.2f, 0.5f), glm::vec3(0.1f, 0.25f, 0.5f) })
			{
				drag.MoveTo(screen(point), 1);
				settle();
				const std::optional<MaterialOverride>& preview = viewport.Get().GetMaterialPreview();
				CHECK(preview.has_value());
				CHECK((preview && preview->Entity == ToUUID(cube) && preview->Material == handle));
				CHECK(FeedbackActions(harness) == fmt::format("Assign {} to Cube", material));
			}
			drag.Cancel();
		}
	}

	TEST_CASE("GPU editor UI harness: Scene view drops of controllers and animation clips reach the Animator above the picked mesh, audio clips make entities on empty space")
	{
		Tests::GpuTestScope gpu;
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		const std::string character = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" }, { "position", Json::array({ 0, -1, 0 }) } })["id"].get<std::string>();
		ScopedDropViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 0, 6 }) }, { "lookAt", Json::array({ 0, 0, 0 }) } });
		harness.Frame(3);
		auto screen = [&scene, &viewport](const glm::vec3& point) {
			const std::optional<glm::vec2> pixel = viewport.Get().GetCamera().WorldToScreen(point);
			REQUIRE(pixel.has_value());
			return ImVec2(scene.GetViewRect().first.x + pixel->x, scene.GetViewRect().first.y + pixel->y);
		};
		auto waitFor = [&harness, &gpu](const std::function<bool()>& condition) {
			for (int frame = 0; frame < 12 && !condition(); frame++)
			{
				gpu.GetDevice().WaitIdle();
				harness.Frame();
			}
			return condition();
		};
		const ImVec2 onBar = screen(glm::vec3(0.0f, -0.5f, 0.0f));
		const ImVec2 sky(scene.GetViewRect().first.x + 30.0f, scene.GetViewRect().first.y + 60.0f);

		// A clip on the character's mesh: a controller for the Animator of its root.
		size_t entries = UndoPosition(fixture);
		{
			HeldDrag drag(harness, ModelContent(harness, assets.Rig, "Bend"));
			drag.MoveTo(onBar);
			CHECK(waitFor([&harness]() { return FeedbackActions(harness) == "Create Character.controller with state Bend and assign it to Character"; }));
			drag.Release();
		}
		CHECK(fixture.Component(character, "Animator")["Controller"] == "Assets/Models/Character.controller");
		CHECK(UndoPosition(fixture) == entries + 1);

		// A controller there replaces the root's controller.
		harness.Frame(30);
		DropAt(harness, BrowserTile(harness, "Assets/Drops/Hero.controller"), onBar);
		CHECK(fixture.Component(character, "Animator")["Controller"] == "Assets/Drops/Hero.controller");

		// Over nothing a controller is refused (no undo entry, the view says why); an audio clip makes an entity.
		harness.Frame(30);
		const std::string before = fixture.SerializeScene();
		entries = UndoPosition(fixture);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Hero.controller"));
			drag.MoveTo(sky);
			CHECK(waitFor([&harness]() { return FeedbackRefusals(harness) == "Drop an animator controller on an entity"; }));
			drag.Release();
		}
		CHECK(UndoPosition(fixture) == entries);
		CHECK(fixture.SerializeScene() == before);
		harness.Frame(30);
		DropAt(harness, BrowserTile(harness, "Assets/Drops/tone.ogg"), sky);
		Entity created = fixture.GetEditor().GetEditScene().GetEntityByUUID(UUID(fixture.GetEditor().GetSelection().Get().Active));
		REQUIRE(created);
		CHECK(created.GetName() == "tone");
		REQUIRE(created.HasComponent<AudioSourceComponent>());
		CHECK(created.GetComponent<AudioSourceComponent>().Clip == assets.Tone);
		CHECK(UndoPosition(fixture) == entries + 1);
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("GPU editor UI harness: a Scene view drop lands where the hover's pick put the label and the preview")
	{
		// The panel's right quad has a blended material of its own, which the depth prepass and so a pick of the
		// scene's own materials see through. Held with Alt, the preview draws both quads with the dragged opaque
		// material, and the hover's pick finds the panel there: the release uses that pick.
		Tests::GpuTestScope gpu;
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		fixture.Call("material.create", Json{ { "path", "Assets/Drops/Glass.mat" }, { "values", Json{ { "AlphaMode", "Blend" }, { "BaseColor", Json::array({ 0.2, 0.4, 1.0, 0.3 }) } } } });
		const std::string board = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/two_materials.gltf" }, { "name", "Board" } })["id"].get<std::string>();
		const std::string panel = ChildNamed(fixture, board, "Panel");
		const Json own = fixture.Component(panel, "MeshRenderer")["Materials"];
		REQUIRE(own.size() == 2);
		fixture.Call("component.set", Json{ { "entities", Json::array({ panel }) }, { "component", "MeshRenderer" }, { "values", Json{ { "Materials", Json::array({ own[0], "Assets/Drops/Glass.mat" }) } } } });
		ScopedDropViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 0, 9 }) }, { "lookAt", Json::array({ 0, 0, 0 }) } });
		harness.Frame(3);
		auto pixelOf = [&viewport](const glm::vec3& point) {
			const std::optional<glm::vec2> pixel = viewport.Get().GetCamera().WorldToScreen(point);
			REQUIRE(pixel.has_value());
			return *pixel;
		};
		auto screen = [&scene, &pixelOf](const glm::vec3& point) {
			const glm::vec2 pixel = pixelOf(point);
			return ImVec2(scene.GetViewRect().first.x + pixel.x, scene.GetViewRect().first.y + pixel.y);
		};
		auto waitFor = [&harness, &gpu](const std::function<bool()>& condition) {
			for (int frame = 0; frame < 12 && !condition(); frame++)
			{
				gpu.GetDevice().WaitIdle();
				harness.Frame();
			}
			return condition();
		};
		const glm::vec3 right(0.5f, 0.0f, 0.0f);
		// The two picks differ: the scene's own materials show nothing at the right quad.
		Result<std::optional<ViewportPick>> ownPick = viewport.Get().Pick(ViewportKind::Scene, pixelOf(right));
		REQUIRE(ownPick.IsOk());
		REQUIRE_FALSE(ownPick->has_value());

		const size_t entries = UndoPosition(fixture);
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			harness.SetModifiers(ImGuiMod_Alt);
			drag.MoveTo(screen(glm::vec3(-0.5f, 0.0f, 0.0f)));
			REQUIRE(waitFor([&harness]() { return FeedbackActions(harness) == "Assign Red to every slot of Panel"; }));
			drag.MoveTo(screen(right));
			for (int frame = 0; frame < 6; frame++)
			{
				gpu.GetDevice().WaitIdle();
				harness.Frame();
			}
			CHECK(FeedbackActions(harness) == "Assign Red to every slot of Panel");
			drag.Release(ImGuiMod_Alt);
		}
		CHECK(fixture.Component(panel, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Red.mat", "Assets/Drops/Red.mat" }));
		CHECK(UndoPosition(fixture) == entries + 1);
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("GPU editor UI harness: while the game runs a drop on a body that fell away after the label named it assigns nothing")
	{
		// The hover's pick is of an earlier frame: a body that fell meanwhile is no longer under the cursor.
		Tests::GpuTestScope gpu;
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		const std::string faller = fixture.CreateEntity(Json::parse(R"({"name":"Faller","preset":"Cube","components":{"Rigidbody":{}}})"));
		ScopedDropViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 0, 9 }) }, { "lookAt", Json::array({ 0, 0, 0 }) } });
		// Play focuses the Game view; the Scene view comes back to the front.
		fixture.Call("play.start");
		harness.Frame(3);
		PanelNamed<EditorPanel>(harness, "Scene").Focus();
		harness.Frame(3);
		REQUIRE(fixture.GetEditor().IsPlaying());
		auto waitFor = [&harness, &gpu](const std::function<bool()>& condition) {
			for (int frame = 0; frame < 12 && !condition(); frame++)
			{
				gpu.GetDevice().WaitIdle();
				harness.Frame();
			}
			return condition();
		};
		const std::optional<glm::vec2> pixel = viewport.Get().GetCamera().WorldToScreen(glm::vec3(0.0f, 0.0f, 0.5f));
		REQUIRE(pixel.has_value());
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Red.mat"));
			drag.MoveTo(ImVec2(scene.GetViewRect().first.x + pixel->x, scene.GetViewRect().first.y + pixel->y));
			REQUIRE(waitFor([&harness]() { return FeedbackActions(harness) == "Assign Red to Faller"; }));
			// A second and a half of the game with the cursor still: the cube falls out of the view.
			for (int frame = 0; frame < 90; frame++)
			{
				fixture.GetEditor().Update(Timestep(1.0f / 60.0f));
				harness.Frame();
			}
			drag.Release();
		}
		const Entity runtime = fixture.GetEditor().GetActiveScene().GetEntityByUUID(ToUUID(faller));
		REQUIRE(runtime);
		REQUIRE(fixture.GetEditor().GetActiveScene().GetWorldTransform(runtime)[3].y < -5.0f);
		CHECK(runtime.GetComponent<MeshRendererComponent>().Materials.empty());
		CHECK(NoWarnings(fixture));
		fixture.Call("play.stop");
	}

	TEST_CASE("GPU editor UI harness: a release the hover has no pick for picks the view as it shows the preview")
	{
		// The panel's right quad has a blended material of its own. Held with Alt over the left quad, the preview
		// draws both quads with the dragged opaque material. An edit just before the release leaves the hover
		// without a pick of the current scene: the release picks again, in the view as shown (with the preview),
		// so the panel takes the material from its right quad, as the label said.
		Tests::GpuTestScope gpu;
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		fixture.Call("material.create", Json{ { "path", "Assets/Drops/Glass.mat" }, { "values", Json{ { "AlphaMode", "Blend" }, { "BaseColor", Json::array({ 0.2, 0.4, 1.0, 0.3 }) } } } });
		const std::string board = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/two_materials.gltf" }, { "name", "Board" } })["id"].get<std::string>();
		const std::string panel = ChildNamed(fixture, board, "Panel");
		const Json own = fixture.Component(panel, "MeshRenderer")["Materials"];
		REQUIRE(own.size() == 2);
		fixture.Call("component.set", Json{ { "entities", Json::array({ panel }) }, { "component", "MeshRenderer" }, { "values", Json{ { "Materials", Json::array({ own[0], "Assets/Drops/Glass.mat" }) } } } });
		const std::string bystander = fixture.CreateEntity(Json{ { "name", "Bystander" }, { "preset", "Empty" } });
		ScopedDropViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 0, 9 }) }, { "lookAt", Json::array({ 0, 0, 0 }) } });
		harness.Frame(3);
		auto screen = [&scene, &viewport](const glm::vec3& point) {
			const std::optional<glm::vec2> pixel = viewport.Get().GetCamera().WorldToScreen(point);
			REQUIRE(pixel.has_value());
			return ImVec2(scene.GetViewRect().first.x + pixel->x, scene.GetViewRect().first.y + pixel->y);
		};
		auto settle = [&harness, &gpu]() {
			for (int frame = 0; frame < 6; frame++)
			{
				gpu.GetDevice().WaitIdle();
				harness.Frame();
			}
		};

		const size_t entries = UndoPosition(fixture);
		harness.MoveMouse(BrowserTile(harness, "Assets/Drops/Red.mat"));
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame();
		harness.SetModifiers(ImGuiMod_Alt);
		for (const ImVec2 point : { screen(glm::vec3(-0.5f, 0.0f, 0.0f)), screen(glm::vec3(0.5f, 0.0f, 0.0f)) })
		{
			harness.MoveMouse(point);
			settle();
			CHECK(FeedbackActions(harness) == "Assign Red to every slot of Panel");
		}
		// The edit and the release in one frame: no pick of the new scene can have answered.
		fixture.Call("entity.rename", Json{ { "entity", bystander }, { "name", "Renamed" } });
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame();
		harness.SetModifiers(0);
		harness.Frame(2);
		CHECK(fixture.Component(panel, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Red.mat", "Assets/Drops/Red.mat" }));
		CHECK(UndoPosition(fixture) == entries + 2);
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("GPU editor UI harness: the drop label settles while an animation preview plays")
	{
		// A one-sided material held over a two-sided card seen from behind hides the card in the preview, which
		// shows the cube behind it instead. An animation preview playing elsewhere must not make the hover pick
		// again and again: the label and the preview would swap between the two for as long as it plays.
		Tests::GpuTestScope gpu;
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		fixture.Call("material.create", Json{ { "path", "Assets/Drops/TwoSided.mat" }, { "values", Json{ { "DoubleSided", true } } } });
		fixture.Call("material.create", Json{ { "path", "Assets/Drops/Blue.mat" }, { "values", Json{ { "ShadingModel", "Unlit" }, { "BaseColor", "#2040FF" } } } });
		const std::string card = fixture.CreateEntity(Json{ { "name", "Card" }, { "preset", "Quad" }, { "rotation", Json::array({ 0, 180, 0 }) }, { "scale", Json::array({ 2, 2, 2 }) } });
		fixture.Call("material.assign", Json{ { "entities", Json::array({ card }) }, { "material", "Assets/Drops/TwoSided.mat" } });
		fixture.CreateEntity(Json{ { "name", "Back" }, { "preset", "Cube" }, { "position", Json::array({ 0, 0, -3 }) }, { "scale", Json::array({ 4, 4, 1 }) } });
		const std::string character = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" }, { "position", Json::array({ -4, -1, 0 }) } })["id"].get<std::string>();
		fixture.Call("animation.createController", Json{ { "path", "Assets/Drops/Character.controller" }, { "fromModel", "Assets/Models/skinned.gltf" } });
		fixture.Call("component.set", Json{ { "entities", Json::array({ character }) }, { "component", "Animator" }, { "values", Json{ { "Controller", "Assets/Drops/Character.controller" } } } });
		REQUIRE(fixture.Call("animation.preview", Json{ { "entity", character }, { "playing", true } })["playing"] == true);
		ScopedDropViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 0, 9 }) }, { "lookAt", Json::array({ 0, 0, 0 }) } });
		harness.Frame(3);
		const std::optional<glm::vec2> pixel = viewport.Get().GetCamera().WorldToScreen(glm::vec3(0.0f));
		REQUIRE(pixel.has_value());
		{
			HeldDrag drag(harness, BrowserTile(harness, "Assets/Drops/Blue.mat"));
			drag.MoveTo(ImVec2(scene.GetViewRect().first.x + pixel->x, scene.GetViewRect().first.y + pixel->y));
			for (int frame = 0; frame < 6; frame++)
			{
				gpu.GetDevice().WaitIdle();
				harness.Frame();
			}
			const std::string settled = FeedbackActions(harness);
			CHECK(settled.starts_with("Assign Blue to "));
			for (int frame = 0; frame < 20; frame++)
			{
				gpu.GetDevice().WaitIdle();
				harness.Frame();
				INFO("frame " << frame);
				CHECK(FeedbackActions(harness) == settled);
			}
			drag.Cancel();
		}
		fixture.Call("animation.preview", Json{ { "stop", true } });
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("GPU editor UI harness: a release over an object its preview hides from this side still goes to it")
	{
		// A one-sided material held over a two-sided card seen from behind: the preview hides the card, the label
		// names it. A release the hover has no pick for (the cursor moved and the scene changed in its frame) picks
		// the view as shown, which keeps the previewed card's own faces: the card gets the material.
		Tests::GpuTestScope gpu;
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		fixture.Call("material.create", Json{ { "path", "Assets/Drops/TwoSided.mat" }, { "values", Json{ { "DoubleSided", true } } } });
		fixture.Call("material.create", Json{ { "path", "Assets/Drops/Blue.mat" }, { "values", Json{ { "ShadingModel", "Unlit" }, { "BaseColor", "#2040FF" } } } });
		const std::string card = fixture.CreateEntity(Json{ { "name", "Card" }, { "preset", "Quad" }, { "rotation", Json::array({ 0, 180, 0 }) }, { "scale", Json::array({ 2, 2, 2 }) } });
		fixture.Call("material.assign", Json{ { "entities", Json::array({ card }) }, { "material", "Assets/Drops/TwoSided.mat" } });
		const std::string back = fixture.CreateEntity(Json{ { "name", "Back" }, { "preset", "Cube" }, { "position", Json::array({ 0, 0, -3 }) }, { "scale", Json::array({ 4, 4, 1 }) } });
		const std::string bystander = fixture.CreateEntity(Json{ { "name", "Bystander" }, { "preset", "Empty" } });
		ScopedDropViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 0, 9 }) }, { "lookAt", Json::array({ 0, 0, 0 }) } });
		harness.Frame(3);
		const std::optional<glm::vec2> pixel = viewport.Get().GetCamera().WorldToScreen(glm::vec3(0.0f));
		REQUIRE(pixel.has_value());
		const ImVec2 over(scene.GetViewRect().first.x + pixel->x, scene.GetViewRect().first.y + pixel->y);
		harness.MoveMouse(BrowserTile(harness, "Assets/Drops/Blue.mat"));
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame();
		for (int step = 1; step <= 8; step++)
			harness.MoveMouse(ImVec2(over.x, over.y - 40.0f + 5.0f * static_cast<float>(step)));
		for (int frame = 0; frame < 6; frame++)
		{
			gpu.GetDevice().WaitIdle();
			harness.Frame();
		}
		CHECK(FeedbackActions(harness) == "Assign Blue to Card");
		// Two pixels on, an edit, and the release in one frame.
		ImGui::GetIO().AddMousePosEvent(over.x + 2.0f, over.y);
		fixture.Call("entity.rename", Json{ { "entity", bystander }, { "name", "Renamed" } });
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame(3);
		CHECK(fixture.Component(card, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Blue.mat" }));
		CHECK(fixture.Component(back, "MeshRenderer")["Materials"].empty());
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("GPU editor UI harness: a camera change after the label named an object makes the release pick again")
	{
		// The camera moves (a camera command, no glide) with the cursor still: another cube is under it now.
		Tests::GpuTestScope gpu;
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		const std::string left = fixture.CreateEntity(Json{ { "name", "Left" }, { "preset", "Cube" }, { "position", Json::array({ -2, 0, 0 }) } });
		const std::string right = fixture.CreateEntity(Json{ { "name", "Right" }, { "preset", "Cube" }, { "position", Json::array({ 2, 0, 0 }) } });
		ScopedDropViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ -2, 0, 9 }) }, { "lookAt", Json::array({ -2, 0, 0 }) } });
		harness.Frame(3);
		const std::optional<glm::vec2> pixel = viewport.Get().GetCamera().WorldToScreen(glm::vec3(-2.0f, 0.0f, 0.5f));
		REQUIRE(pixel.has_value());
		const ImVec2 over(scene.GetViewRect().first.x + pixel->x, scene.GetViewRect().first.y + pixel->y);
		harness.MoveMouse(BrowserTile(harness, "Assets/Drops/Red.mat"));
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame();
		for (int step = 1; step <= 8; step++)
			harness.MoveMouse(ImVec2(over.x, over.y - 40.0f + 5.0f * static_cast<float>(step)));
		for (int frame = 0; frame < 6; frame++)
		{
			gpu.GetDevice().WaitIdle();
			harness.Frame();
		}
		CHECK(FeedbackActions(harness) == "Assign Red to Left");
		// The camera and the release in one frame: no pick of the new view can have answered.
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 2, 0, 9 }) }, { "lookAt", Json::array({ 2, 0, 0 }) } });
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame(3);
		CHECK(fixture.Component(right, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Red.mat" }));
		CHECK(fixture.Component(left, "MeshRenderer")["Materials"].empty());
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("GPU editor UI harness: a view.pick during a drag does not answer the hover's pick without the preview")
	{
		// The panel's right quad is blended; held with Alt, the preview draws it opaque and the hover's pick finds the
		// panel there. A view.pick (a remote command) renders the Scene view's renderer without the preview while the
		// hover's pick of a new pixel waits in it: that render must leave the pick to the next frame of the view.
		Tests::GpuTestScope gpu;
		Tests::EditorFixture fixture(true, "Empty");
		const DropProject assets(fixture);
		fixture.Call("material.create", Json{ { "path", "Assets/Drops/Glass.mat" }, { "values", Json{ { "AlphaMode", "Blend" }, { "BaseColor", Json::array({ 0.2, 0.4, 1.0, 0.3 }) } } } });
		const std::string board = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/two_materials.gltf" }, { "name", "Board" } })["id"].get<std::string>();
		const std::string panel = ChildNamed(fixture, board, "Panel");
		const Json own = fixture.Component(panel, "MeshRenderer")["Materials"];
		REQUIRE(own.size() == 2);
		fixture.Call("component.set", Json{ { "entities", Json::array({ panel }) }, { "component", "MeshRenderer" }, { "values", Json{ { "Materials", Json::array({ own[0], "Assets/Drops/Glass.mat" }) } } } });
		ScopedDropViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 0, 9 }) }, { "lookAt", Json::array({ 0, 0, 0 }) } });
		harness.Frame(3);
		auto screen = [&scene, &viewport](const glm::vec3& point) {
			const std::optional<glm::vec2> pixel = viewport.Get().GetCamera().WorldToScreen(point);
			REQUIRE(pixel.has_value());
			return ImVec2(scene.GetViewRect().first.x + pixel->x, scene.GetViewRect().first.y + pixel->y);
		};
		auto settle = [&harness, &gpu]() {
			for (int frame = 0; frame < 6; frame++)
			{
				gpu.GetDevice().WaitIdle();
				harness.Frame();
			}
		};

		harness.MoveMouse(BrowserTile(harness, "Assets/Drops/Red.mat"));
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		harness.Frame();
		harness.SetModifiers(ImGuiMod_Alt);
		harness.MoveMouse(screen(glm::vec3(-0.5f, 0.0f, 0.0f)));
		settle();
		REQUIRE(FeedbackActions(harness) == "Assign Red to every slot of Panel");
		// One frame over the right quad (its pick waits in the renderer), then the remote command.
		harness.MoveMouse(screen(glm::vec3(0.5f, 0.0f, 0.0f)));
		const glm::uvec2 size = viewport.Get().GetViewSize(ViewportKind::Scene);
		fixture.Call("view.pick", Json{ { "x", size.x / 2 }, { "y", size.y / 2 } });
		settle();
		CHECK(FeedbackActions(harness) == "Assign Red to every slot of Panel");
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		harness.Frame();
		harness.SetModifiers(0);
		harness.Frame(2);
		CHECK(fixture.Component(panel, "MeshRenderer")["Materials"] == Json::array({ "Assets/Drops/Red.mat", "Assets/Drops/Red.mat" }));
		CHECK(NoWarnings(fixture));
	}

	TEST_CASE("GPU editor UI harness: a material dragged onto a cube in the Scene view while the Inspector's colour picker is still open is assigned")
	{
		// The steps of the report (Docs/Design/Editor.md §25.5): a cube from 3D Object, Assets > Create >
		// Material, its colour changed in the Inspector's picker, then the material dragged from the Project
		// browser onto the cube with the picker still open. Nothing happened at all: ImGui spent the press on
		// the tile on closing the picker (an open popup leaves other windows unhoverable), so no drag started.
		Tests::GpuTestScope gpu;
		Tests::EditorFixture fixture(true, "3DStarter");
		ScopedDropViewport viewport(fixture);
		EditorUiHarness harness(fixture, &viewport.Get());
		harness.Frame(3);
		SceneViewPanel& scene = PanelNamed<SceneViewPanel>(harness, "Scene");
		// What 3D Object > Cube sends: a cube at the Scene camera's pivot, selected.
		const glm::vec3 pivot = viewport.Get().GetCamera().GetPivot();
		harness.GetUI().Enqueue("entity.create", Json{ { "preset", "Cube" }, { "select", true }, { "position", Json::array({ pivot.x, pivot.y, pivot.z }) } });
		harness.Frame(3);
		const std::string cube = std::to_string(static_cast<uint64_t>(fixture.GetEditor().GetSelection().Get().Active));
		REQUIRE(fixture.Component(cube, "MeshRenderer")["Materials"].empty());

		const std::string material = "Assets/New Material.mat";
		const ImVec2 tile = CreateMaterialFromMenu(harness, material);
		ChangeColorInOpenPicker(harness);
		const Json colour = BaseColorOf(fixture, material);
		CHECK(colour != Json::array({ 1.0, 1.0, 1.0, 1.0 }));

		// The front face's centre (the lights' icons at the origin cover the cube's lower middle).
		const std::optional<glm::vec2> pixel = viewport.Get().GetCamera().WorldToScreen(pivot + glm::vec3(0.0f, 0.0f, 0.5f));
		REQUIRE(pixel.has_value());
		const size_t entries = UndoPosition(fixture);
		DropAt(harness, tile, ImVec2(scene.GetViewRect().first.x + pixel->x, scene.GetViewRect().first.y + pixel->y));
		CHECK(ImGui::GetCurrentContext()->OpenPopupStack.Size == 0);
		CHECK(fixture.Component(cube, "MeshRenderer")["Materials"] == Json::array({ material }));
		CHECK(UndoPosition(fixture) == entries + 1);
		CHECK(BaseColorOf(fixture, material) == colour);
		CHECK(NoWarnings(fixture));
	}
}
