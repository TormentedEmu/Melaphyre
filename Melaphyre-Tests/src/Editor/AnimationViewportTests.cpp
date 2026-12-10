#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Editor/EditorTestUtils.h"
#include "Renderer/GpuTestEnvironment.h"

#include "Editor/ViewportService.h"
#include "Viewport/EditorViewportService.h"
#include "Viewport/SkeletonGizmos.h"

#include "Melaphyre/Renderer/DebugDraw.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/gtc/epsilon.hpp>

#include <string>

// Skinned characters in the editor's views (Docs/Design/Animation.md §9, §11): bone gizmos, and the
// edit-mode preview in what the Scene and Game views render.

using namespace Melaphyre;

namespace {

	constexpr std::string_view ControllerPath = "Assets/Animation/Rig.controller";

	// The synthetic rig as "Character" with a controller whose Bend state does not loop.
	std::string AddCharacter(Tests::EditorFixture& fixture)
	{
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("skinned.gltf").generic_string() }, { "folder", "Assets/Models" } });
		const std::string character = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" } })["id"].get<std::string>();
		fixture.Call("animation.createController", Json::parse(R"({"path":"Assets/Animation/Rig","values":{
			"States":[{"Name":"Idle","Clip":"Assets/Models/skinned.gltf#Animation:Late"},{"Name":"Bend","Clip":"Assets/Models/skinned.gltf#Animation:Bend","Loop":false}]}})"));
		fixture.Call("component.set", Json{ { "entities", Json::array({ character }) }, { "component", "Animator" }, { "values", Json{ { "Controller", ControllerPath } } } });
		return character;
	}

	bool Near(const glm::vec3& a, const glm::vec3& b)
	{
		return glm::all(glm::epsilonEqual(a, b, 1e-4f));
	}

	class ScopedViewport
	{
	public:
		explicit ScopedViewport(Tests::EditorFixture& fixture)
			: m_Editor(fixture.GetEditor()), m_Service(fixture.GetEditor())
		{
			m_Editor.SetViewportService(&m_Service);
		}

		~ScopedViewport() { m_Editor.SetViewportService(nullptr); }

		ScopedViewport(const ScopedViewport&) = delete;
		ScopedViewport& operator=(const ScopedViewport&) = delete;

		EditorViewportService& Get() { return m_Service; }
	private:
		EditorContext& m_Editor;
		EditorViewportService m_Service;
	};

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: skeleton gizmos draw each bone to its parent over the mesh, posed by the preview")
	{
		Tests::EditorFixture fixture;
		const std::string character = AddCharacter(fixture);
		EditorContext& editor = fixture.GetEditor();
		Scene& scene = editor.GetEditScene();
		scene.UpdateWorldTransforms();

		// The Animator draws the skeletons below it, the skinned renderer its own; other entities nothing.
		DebugDrawList lines;
		CHECK(SkeletonGizmos::AddBones(scene, scene.GetEntityByUUID(UUID(std::stoull(character))), lines) == 1);
		REQUIRE(lines.GetLines().size() == 1);
		const DebugLine& bone = lines.GetLines()[0];
		CHECK(Near(bone.Start, glm::vec3(0.0f))); // Root
		CHECK(Near(bone.End, glm::vec3(0.0f, 1.0f, 0.0f))); // Tip
		CHECK_FALSE(bone.DepthTest);
		CHECK(bone.Color == SkeletonGizmos::BoneColor);
		CHECK(SkeletonGizmos::AddBones(scene, scene.FindEntityByName("Bar"), lines) == 1);
		CHECK(SkeletonGizmos::AddBones(scene, scene.FindEntityByName("Tip"), lines) == 0);

		// Renderers sharing a skeleton (a character split into several meshes) draw each bone once.
		fixture.CreateEntity(Json{ { "name", "Bar2" }, { "parent", character } });
		fixture.Call("component.add", Json{ { "entities", Json::array({ "Bar2" }) }, { "component", "SkinnedMeshRenderer" } });
		fixture.Call("component.set", Json{ { "entities", Json::array({ "Bar2" }) }, { "component", "SkinnedMeshRenderer" }, { "values", fixture.Component("Bar", "SkinnedMeshRenderer") } });
		scene.UpdateWorldTransforms();
		lines.Clear();
		CHECK(SkeletonGizmos::AddBones(scene, scene.GetEntityByUUID(UUID(std::stoull(character))), lines) == 1);
		CHECK(lines.GetLineCount() == 1);
		fixture.Call("editor.undo", Json{ { "steps", 3 } });

		// The preview's pose: Bend at its end moved Root to (0, 0, 2).
		fixture.Call("animation.preview", Json{ { "entity", character }, { "state", "Bend" }, { "time", 1.0 } });
		scene.UpdateWorldTransforms();
		editor.ApplyAnimationPreview(scene);
		lines.Clear();
		SkeletonGizmos::AddBones(scene, scene.FindEntityByName("Bar"), lines);
		REQUIRE(lines.GetLines().size() == 1);
		CHECK(Near(lines.GetLines()[0].Start, glm::vec3(0.0f, 0.0f, 2.0f)));
		CHECK(Near(lines.GetLines()[0].End, glm::vec3(0.0f, 1.0f, 2.0f)));
	}

	TEST_CASE("Editor: characters stand in the first frame of their default state while editing")
	{
		Tests::EditorFixture fixture;
		const std::string character = AddCharacter(fixture);
		EditorContext& editor = fixture.GetEditor();
		Scene& scene = editor.GetEditScene();
		// The default state's clip has Root at the origin; its transform says somewhere else.
		fixture.Call("component.set", Json::parse(R"({"entities":["Root"],"component":"Transform","values":{"Translation":[5,0,0]}})"));
		const std::string sword = fixture.CreateEntity(Json{ { "name", "Sword" }, { "parent", "Tip" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ sword }) } });
		const Entity root = scene.FindEntityByName("Root");
		const Entity tip = scene.FindEntityByName("Tip");
		const auto show = [&] {
			scene.UpdateWorldTransforms();
			editor.ApplyAnimationPreview(scene);
		};
		const auto shown = [&](const char* name) { return glm::vec3(editor.GetShownWorldTransform(scene.FindEntityByName(name))[3]); };
		show();
		CHECK(Near(shown("Root"), glm::vec3(0.0f)));
		CHECK(Near(shown("Sword"), glm::vec3(0.0f, 1.0f, 0.0f))); // what is attached to a bone goes along
		// Only what is shown: the scene itself stays as it was.
		CHECK(root.GetTransform().Translation == glm::vec3(5.0f, 0.0f, 0.0f));
		CHECK(Near(glm::vec3(scene.GetWorldTransform(tip)[3]), glm::vec3(5.0f, 1.0f, 0.0f)));

		// A selected bone stands where its transform says, so it can be edited.
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "Root" }) } });
		show();
		CHECK(Near(shown("Root"), glm::vec3(5.0f, 0.0f, 0.0f)));
		CHECK(Near(shown("Sword"), glm::vec3(5.0f, 1.0f, 0.0f)));
		fixture.Call("editor.select", Json{ { "entities", Json::array() } });

		// The preview takes over, and gives back.
		fixture.Call("animation.preview", Json{ { "entity", character }, { "state", "Bend" }, { "time", 1.0 } });
		show();
		CHECK(Near(shown("Root"), glm::vec3(0.0f, 0.0f, 2.0f)));
		fixture.Call("animation.preview", Json{ { "stop", true } });
		show();
		CHECK(Near(shown("Root"), glm::vec3(0.0f)));

		// An inactive character, and one without a controller, keep their stored pose.
		fixture.Call("entity.setActive", Json{ { "entities", Json::array({ character }) }, { "active", false } });
		show();
		CHECK(Near(shown("Root"), glm::vec3(5.0f, 0.0f, 0.0f)));
		fixture.Call("editor.undo");
		fixture.Call("component.set", Json{ { "entities", Json::array({ character }) }, { "component", "Animator" }, { "values", Json{ { "Controller", nullptr } } } });
		show();
		CHECK(Near(shown("Root"), glm::vec3(5.0f, 0.0f, 0.0f)));
	}
}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU editor viewport: the animation preview deforms skinned meshes in the Scene and Game views")
	{
		Tests::GpuTestScope scope;
		Tests::EditorFixture fixture(true, "3DStarter");
		ScopedViewport viewport(fixture);
		const std::string character = AddCharacter(fixture);

		// The rig faces the cameras: the bar stands from y = 0 to 2 at z = 0. Picks every 10 pixels up the
		// Scene view's centre column (above y = 1) and along its centre row to the left (at y = 1).
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 1, 6 }) }, { "lookAt", Json::array({ 0, 1, 0 }) } });
		const glm::uvec2 size = viewport.Get().GetViewSize(ViewportKind::Scene);
		const auto barHits = [&](std::string_view view, glm::ivec2 centre, glm::ivec2 step, int count) {
			int hits = 0;
			for (int i = 1; i <= count; i++)
			{
				const glm::ivec2 pixel = centre + step * i;
				const Json picked = fixture.Call("view.pick", Json{ { "view", view }, { "x", pixel.x }, { "y", pixel.y } });
				if (picked["entity"].is_object() && picked["entity"]["name"] == "Bar")
					hits++;
			}
			return hits;
		};
		const glm::ivec2 sceneCentre = glm::ivec2(size / 2u);
		fixture.Call("view.setGameResolution", Json{ { "width", 320 }, { "height", 180 } });
		const glm::ivec2 gameCentre(160, 90);
		CHECK(barHits("scene", sceneCentre, glm::ivec2(0, -10), 10) >= 8);
		CHECK(barHits("scene", sceneCentre, glm::ivec2(-10, 0), 10) <= 2);
		CHECK(barHits("game", gameCentre, glm::ivec2(-4, 0), 8) <= 1);

		// Bend at its end: the root moved to z = 2 and the upper half turned along -X (to x = -2 at y = 1).
		fixture.Call("animation.preview", Json{ { "entity", character }, { "state", "Bend" }, { "time", 1.0 } });
		CHECK(barHits("scene", sceneCentre, glm::ivec2(0, -10), 10) <= 2);
		CHECK(barHits("scene", sceneCentre, glm::ivec2(-10, 0), 10) >= 8);
		CHECK(barHits("game", gameCentre, glm::ivec2(-4, 0), 8) >= 6);
		const Json image = fixture.Call("view.screenshot", Json{ { "view", "scene" }, { "width", 256 }, { "height", 144 }, { "returnData", false } });
		CHECK(image["width"] == 256);

		// Stopping shows the stored pose again.
		fixture.Call("animation.preview", Json{ { "stop", true } });
		CHECK(barHits("scene", sceneCentre, glm::ivec2(0, -10), 10) >= 8);
	}
}
