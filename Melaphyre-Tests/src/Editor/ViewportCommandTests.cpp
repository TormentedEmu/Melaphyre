#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Renderer/SceneRendererTestUtils.h"

#include "Editor/ViewportService.h"
#include "Viewport/ColliderGizmos.h"
#include "Viewport/EditorViewportService.h"

#include "Melaphyre/Core/Base64.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Renderer/DebugDraw.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>
#include <stb_image.h>

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

// view.* and the GUI-only editor.* commands through the command registry with the scene-renderer
// viewport service (Docs/Design/Editor.md §15, §16): camera state, Scene view options, the Game view
// resolution, and on the GPU screenshots of both views, picking and framing.

using namespace Melaphyre;

namespace {

	// Installs a viewport service for the fixture's editor for one test.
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

	struct DecodedImage
	{
		int Width = 0;
		int Height = 0;
		std::vector<uint8_t> Pixels; // RGBA8

		glm::vec3 Pixel(int x, int y) const
		{
			const size_t offset = (static_cast<size_t>(y) * static_cast<size_t>(Width) + static_cast<size_t>(x)) * 4;
			return glm::vec3(Pixels[offset], Pixels[offset + 1], Pixels[offset + 2]) / 255.0f;
		}
	};

	DecodedImage Decode(const Json& image)
	{
		DecodedImage decoded;
		Result<std::vector<uint8_t>> bytes = Base64::Decode(image.value("data", std::string()));
		REQUIRE(bytes.IsOk());
		int channels = 0;
		stbi_uc* pixels = stbi_load_from_memory(bytes->data(), static_cast<int>(bytes->size()), &decoded.Width, &decoded.Height, &channels, 4);
		REQUIRE(pixels != nullptr);
		decoded.Pixels.assign(pixels, pixels + static_cast<size_t>(decoded.Width) * static_cast<size_t>(decoded.Height) * 4);
		stbi_image_free(pixels);
		return decoded;
	}

	bool IsRed(const glm::vec3& color)
	{
		return color.r > 0.3f && color.r > color.g * 2.0f && color.r > color.b * 2.0f;
	}

	// A 3D Starter scene (camera at (0, 1, 10) looking down -Z, light, sky) with a red cube at (0, 1, 0).
	std::string AddRedCube(Tests::EditorFixture& fixture)
	{
		fixture.Call("material.create", Json{ { "path", "Assets/Materials/Red.mat" }, { "values", Json{ { "BaseColor", "#FF0000" }, { "Roughness", 0.9 } } } });
		const std::string cube = fixture.CreateEntity(Json{ { "name", "RedCube" }, { "preset", "Cube" }, { "position", Json::array({ 0, 1, 0 }) }, { "scale", Json::array({ 2, 2, 2 }) } });
		fixture.Call("material.assign", Json{ { "entities", Json::array({ cube }) }, { "material", "Assets/Materials/Red.mat" } });
		return cube;
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: view and GUI-only commands report what is unavailable")
	{
		Tests::EditorFixture fixture;
		for (const char* command : { "view.getCamera", "view.setOptions", "view.setGameResolution" })
			fixture.Fail(command, Json::object(), ErrorCode::ViewUnavailable);
		fixture.Fail("view.frame", Json::object(), ErrorCode::ViewUnavailable);
		fixture.Fail("view.pick", Json{ { "x", 1 }, { "y", 1 } }, ErrorCode::ViewUnavailable);
		fixture.Fail("view.getStats", Json::object(), ErrorCode::ViewUnavailable);
		// Headless editors have no window.
		const CommandError screenshot = fixture.Fail("editor.screenshot", Json::object(), ErrorCode::ViewUnavailable);
		CHECK(screenshot.Message.find("windowed editor") != std::string::npos);
		fixture.Fail("editor.openWindow", Json{ { "window", "Console" } }, ErrorCode::ViewUnavailable);
		fixture.Fail("editor.openWindow", Json{ { "window", "Nope" } }, ErrorCode::InvalidParams);
		fixture.Fail("editor.setLayout", Json{ { "name", "Default" } }, ErrorCode::ViewUnavailable);
	}

	TEST_CASE("Editor: the viewport service keeps the scene camera, options and Game resolution without a GPU")
	{
		Tests::EditorFixture fixture(true, "3DStarter");
		ScopedViewport viewport(fixture);
		CHECK(fixture.Call("editor.info")["viewport"]["available"] == true);

		// Moving the camera: position wins and the pivot follows; lookAt sets the pivot.
		Json camera = fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 2, 8 }) }, { "lookAt", Json::array({ 0, 2, 0 }) } });
		CHECK(camera["position"] == Json::array({ 0, 2, 8 }));
		CHECK(camera["pivot"] == Json::array({ 0, 2, 0 }));
		CHECK(camera["distance"] == 8);
		CHECK(camera["rotation"] == Json::array({ 0, 0, 0 }));
		camera = fixture.Call("view.setCamera", Json{ { "rotation", Json::array({ -30, 90, 0 }) } }); // rotate in place
		CHECK(camera["position"] == Json::array({ 0, 2, 8 }));
		CHECK(std::abs(camera["rotation"][0].get<double>() + 30.0) < 1e-4);
		camera = fixture.Call("view.setCamera", Json{ { "distance", 4 } }); // dolly towards the pivot
		CHECK(camera["distance"] == 4);
		camera = fixture.Call("view.setCamera", Json{ { "pivot", Json::array({ 5, 0, 0 }) }, { "orthographic", true }, { "orthographicSize", 3 } });
		CHECK(camera["pivot"] == Json::array({ 5, 0, 0 }));
		CHECK(camera["orthographic"] == true);
		CHECK(camera["orthographicSize"] == 3);
		CHECK(fixture.Call("view.getCamera") == camera);
		fixture.Fail("view.setCamera", Json{ { "fieldOfView", 0.5 } }, ErrorCode::InvalidParams);

		// Framing the selection or given entities puts their bounds' centre at the pivot.
		const std::string cube = fixture.CreateEntity(Json{ { "name", "Box" }, { "preset", "Cube" }, { "position", Json::array({ 3, 4, 5 }) } });
		fixture.Fail("view.frame", Json::object(), ErrorCode::InvalidValue); // nothing selected
		camera = fixture.Call("view.frame", Json{ { "entities", Json::array({ cube }) } });
		CHECK(camera["pivot"] == Json::array({ 3, 4, 5 }));
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "Main Camera" }) } });
		camera = fixture.Call("view.frame");
		CHECK(camera["pivot"] == Json::array({ 0, 1, 10 }));
		fixture.Fail("view.frame", Json{ { "entities", Json::array({ "Missing" }) } }, ErrorCode::EntityNotFound);

		// Options: read with {}, change some, the rest stays.
		Json options = fixture.Call("view.setOptions")["options"];
		CHECK(options["shading"] == "lit");
		CHECK(options["grid"] == true);
		options = fixture.Call("view.setOptions", Json{ { "grid", false }, { "shading", "litWireframe" }, { "colliders", true } })["options"];
		CHECK(options["grid"] == false);
		CHECK(options["shading"] == "litWireframe");
		CHECK(options["colliders"] == true);
		CHECK(options["icons"] == true);
		CHECK(viewport.Get().GetSceneViewOptions().Shading == SceneShading::LitWireframe);
		fixture.Fail("view.setOptions", Json{ { "shading", "toon" } }, ErrorCode::InvalidParams);

		// Game resolution: aspects fit into the player resolution (1280 x 720) without a window; fixed
		// sizes are what Screen.width/height report.
		Json resolution = fixture.Call("view.setGameResolution");
		CHECK(resolution == Json{ { "aspect", "free" }, { "width", 1280 }, { "height", 720 } });
		resolution = fixture.Call("view.setGameResolution", Json{ { "aspect", "4:3" } });
		CHECK(resolution == Json{ { "aspect", "4:3" }, { "width", 960 }, { "height", 720 } });
		resolution = fixture.Call("view.setGameResolution", Json{ { "width", 640 }, { "height", 480 } });
		CHECK(resolution == Json{ { "aspect", "fixed" }, { "width", 640 }, { "height", 480 } });
		CHECK(fixture.GetEditor().GetGameViewSize() == glm::uvec2(640, 480));
		fixture.Fail("view.setGameResolution", Json{ { "width", 640 } }, ErrorCode::InvalidParams);
		fixture.Fail("view.setGameResolution", Json{ { "aspect", "16:9" }, { "width", 640 }, { "height", 480 } }, ErrorCode::InvalidParams);
		fixture.Call("view.setGameResolution", Json{ { "aspect", "free" } });
		CHECK(fixture.GetEditor().GetGameViewSize() == glm::uvec2(1280, 720));

		// Without Renderer::Init() nothing can be rendered.
		if (!Renderer::IsInitialized())
		{
			fixture.Fail("view.screenshot", Json::object(), ErrorCode::GpuUnavailable);
			fixture.Fail("view.pick", Json{ { "x", 10 }, { "y", 10 } }, ErrorCode::GpuUnavailable);
			fixture.Fail("view.getStats", Json::object(), ErrorCode::GpuUnavailable);
		}
	}

	TEST_CASE("Editor: Game view aspects fit the available area")
	{
		CHECK(FitGameResolution({ GameAspect::Free }, { 800, 600 }) == glm::uvec2(800, 600));
		CHECK(FitGameResolution({ GameAspect::Aspect16x9 }, { 800, 600 }) == glm::uvec2(800, 450));
		CHECK(FitGameResolution({ GameAspect::Aspect9x16 }, { 800, 600 }) == glm::uvec2(337, 600));
		CHECK(FitGameResolution({ GameAspect::Fixed, 1920, 1080 }, { 800, 600 }) == glm::uvec2(1920, 1080));
		CHECK(FitGameResolution({ GameAspect::Aspect4x3 }, { 0, 0 }) == glm::uvec2(1, 1));
		for (const std::string& name : GetGameAspectNames())
			CHECK(GameAspectName(*GameAspectFromName(name)) == name);
		for (const std::string& name : GetSceneShadingNames())
			CHECK(SceneShadingName(*SceneShadingFromName(name)) == name);
		CHECK_FALSE(GameAspectFromName("3:2").has_value());
	}
}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU editor viewport: screenshots of the Game and Scene views show the scene")
	{
		Tests::GpuTestScope scope;
		Tests::EditorFixture fixture(true, "3DStarter");
		ScopedViewport viewport(fixture);
		AddRedCube(fixture);

		// The Game view: the primary camera at (0, 1, 10) sees the cube in the middle.
		const Json game = fixture.Call("view.screenshot", Json{ { "width", 320 }, { "height", 180 } });
		CHECK(game["width"] == 320);
		const DecodedImage gameImage = Decode(game);
		REQUIRE(gameImage.Width == 320);
		REQUIRE(gameImage.Height == 180);
		CHECK(IsRed(gameImage.Pixel(160, 90)));
		CHECK_FALSE(IsRed(gameImage.Pixel(5, 5)));

		// The default size is the Game view size.
		fixture.Call("view.setGameResolution", Json{ { "width", 200 }, { "height", 100 } });
		CHECK(fixture.Call("view.screenshot", Json{ { "returnData", false } })["width"] == 200);

		// The Scene view from the editor camera, with and without overlays.
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 6, 4, 6 }) }, { "lookAt", Json::array({ 0, 1, 0 }) } });
		const Json scene = fixture.Call("view.screenshot", Json{ { "view", "scene" }, { "width", 320 }, { "height", 180 }, { "path", "Screenshots/scene.png" } });
		CHECK(FileSystem::Exists(fixture.GetProjectDirectory() / "Screenshots" / "scene.png"));
		const DecodedImage sceneImage = Decode(scene);
		CHECK(IsRed(sceneImage.Pixel(160, 90)));
		const DecodedImage plain = Decode(fixture.Call("view.screenshot", Json{ { "view", "scene" }, { "width", 320 }, { "height", 180 }, { "overlays", false } }));
		CHECK(sceneImage.Pixels != plain.Pixels); // the grid and icons are drawn only with overlays

		// No primary camera: the Game view cannot be captured, the Scene view still can.
		fixture.Call("entity.destroy", Json{ { "entities", Json::array({ "Main Camera" }) } });
		const CommandError noCamera = fixture.Fail("view.screenshot", Json{ { "width", 64 }, { "height", 64 } }, ErrorCode::GpuUnavailable);
		CHECK(noCamera.Message.find("primary camera") != std::string::npos);
		CHECK(fixture.Call("view.screenshot", Json{ { "view", "scene" }, { "width", 64 }, { "height", 64 }, { "returnData", false } })["width"] == 64);
	}

	TEST_CASE("GPU editor viewport: the Scene view outlines the selection's colliders, and never twice")
	{
		Tests::GpuTestScope scope;
		Tests::EditorFixture fixture(true, "Empty");
		ScopedViewport viewport(fixture);
		// A character controller to size against its model, and a crate somewhere else.
		const std::string player = fixture.CreateEntity(Json{ { "name", "Player" }, { "components", Json{ { "CharacterController", Json::object() } } } });
		const std::string crate = fixture.CreateEntity(Json{ { "name", "Crate" }, { "preset", "Cube" }, { "position", Json::array({ 5, 0, 0 }) } });
		Scene& scene = fixture.GetEditor().GetEditScene();
		const auto outlined = [&](std::initializer_list<std::string> ids) {
			std::vector<UUID> selection;
			for (const std::string& id : ids)
				selection.push_back(UUID(std::stoull(id)));
			DebugDrawList lines;
			return static_cast<uint32_t>(ColliderGizmos::AddSelection(scene, selection, lines));
		};
		const auto drawn = [&]() {
			const Result<SceneRendererStats> stats = viewport.Get().RenderStats(ViewportKind::Scene);
			REQUIRE(stats.IsOk());
			return stats->DebugLines;
		};
		REQUIRE(outlined({ player }) > 0);
		REQUIRE(outlined({ crate }) == 12);

		// Nothing selected: no outlines (the scene-wide outlines are off by default).
		REQUIRE_FALSE(viewport.Get().GetSceneViewOptions().Colliders);
		const uint32_t base = drawn();
		fixture.Call("editor.select", Json{ { "entities", Json::array({ player }) } });
		CHECK(drawn() == base + outlined({ player }));
		fixture.Call("editor.select", Json{ { "entities", Json::array({ player, crate }) } });
		CHECK(drawn() == base + outlined({ player, crate }));

		// With every collider outlined already, the selection adds none of its own: the same lines whatever is
		// selected. (The scene-wide lines come from the engine's collider line provider, which a windowed or
		// headless engine installs with its renderer; this process renders without it.)
		fixture.Call("view.setOptions", Json{ { "colliders", true } });
		const uint32_t everything = drawn();
		fixture.Call("editor.select", Json{ { "entities", Json::array({ crate }) } });
		CHECK(drawn() == everything);
		fixture.Call("editor.select", Json{ { "entities", Json::array() } });
		CHECK(drawn() == everything);
		fixture.Call("view.setOptions", Json{ { "colliders", false } });
		CHECK(drawn() == base);

		// The outlines follow the selection while the game plays.
		fixture.Call("editor.select", Json{ { "entities", Json::array({ crate }) } });
		fixture.Call("play.start", Json{ { "paused", true } });
		CHECK(drawn() == base + 12);
		fixture.Call("play.stop");
	}

	TEST_CASE("GPU editor viewport: view.getStats reports the instanced draws of repeated objects")
	{
		Tests::GpuTestScope scope;
		Tests::ScopedRenderSettings settings;
		Tests::EditorFixture fixture(true, "3DStarter");
		ScopedViewport viewport(fixture);
		for (int i = 0; i < 8; i++)
			fixture.CreateEntity(Json{ { "name", fmt::format("Crate {}", i) }, { "preset", "Cube" }, { "position", Json::array({ i - 4, 0.5, 0 }) } });

		const Json instanced = fixture.Call("view.getStats");
		CHECK(instanced["view"] == "game");
		CHECK(instanced["instancing"] == true);
		CHECK(instanced["visible"].get<int>() >= 8);
		// The crates share a mesh and a material: far fewer draws than instances.
		CHECK(instanced["batches"].get<int>() + 8 < instanced["instances"].get<int>());
		CHECK(instanced["drawCalls"].get<int>() > 0);
		CHECK(instanced["triangles"].get<int>() > 0);

		// Without instancing every instance is its own draw; the same instances and triangles.
		settings.SetInstancing(false);
		const Json separate = fixture.Call("view.getStats");
		CHECK(separate["instancing"] == false);
		CHECK(separate["batches"] == separate["instances"]);
		CHECK(separate["instances"] == instanced["instances"]);
		CHECK(separate["triangles"] == instanced["triangles"]);

		const Json scene = fixture.Call("view.getStats", Json{ { "view", "scene" } });
		CHECK(scene["view"] == "scene");
		CHECK(scene["visible"].get<int>() > 0);
		CHECK(scene["lodGroups"] == 0);

		// A LOD group about 10 m from the main camera shows its last level (thresholds 0.5 and 0.01).
		fixture.CreateEntity(Json{ { "name", "Tree" }, { "position", Json::array({ 0, 0.5, 0 }) } });
		fixture.CreateEntity(Json{ { "name", "Tree_LOD0" }, { "preset", "Sphere" }, { "parent", "Tree" } });
		fixture.CreateEntity(Json{ { "name", "Tree_LOD1" }, { "preset", "Cube" }, { "parent", "Tree" } });
		fixture.Call("lod.setup", Json{ { "entity", "Tree" } });
		const Json lod = fixture.Call("view.getStats");
		CHECK(lod["lodGroups"] == 1);
		CHECK(lod["lodHidden"] == 1);
		CHECK(lod["renderables"].get<int>() == separate["renderables"].get<int>() + 1);
		fixture.Fail("view.getStats", Json{ { "view", "side" } }, ErrorCode::InvalidParams);
	}

	TEST_CASE("GPU editor viewport: play.wait and play.step render nothing; captures render once")
	{
		// Waiting runs play frames back to back with fixed steps: the views render only when something
		// looks at them (the GUI's panels, a capture).
		Tests::GpuTestScope scope;
		Tests::EditorFixture fixture(true, "3DStarter");
		ScopedViewport viewport(fixture);
		AddRedCube(fixture);
		fixture.Call("play.start", Json{ { "paused", true } });
		const uint64_t before = viewport.Get().GetRenderCount();
		CHECK(fixture.Call("play.wait", Json{ { "frames", 120 } })["frames"] == 120);
		fixture.Call("play.step", Json{ { "frames", 30 } });
		CHECK(viewport.Get().GetRenderCount() == before);
		CHECK(fixture.Call("play.state")["frame"] == 150);
		fixture.Call("view.screenshot", Json{ { "width", 64 }, { "height", 64 }, { "returnData", false } });
		CHECK(viewport.Get().GetRenderCount() == before + 1);
		fixture.Call("play.stop");
	}

	TEST_CASE("GPU editor viewport: view.pick and view.getStats render the scene without the Scene view's material preview")
	{
		Tests::GpuTestScope scope;
		Tests::EditorFixture fixture(true, "3DStarter");
		ScopedViewport viewport(fixture);
		const std::string cube = AddRedCube(fixture);
		fixture.Call("material.create", Json{ { "path", "Assets/Materials/Glass.mat" }, { "values", Json{ { "AlphaMode", "Blend" }, { "BaseColor", Json::array({ 0.2, 0.4, 1.0, 0.3 }) } } } });
		const Json glass = fixture.Call("asset.info", Json{ { "asset", "Assets/Materials/Glass.mat" } });
		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 1, 8 }) }, { "lookAt", Json::array({ 0, 1, 0 }) } });
		const Json params = Json{ { "view", "scene" } };
		// A second red cube: the two share one instanced batch.
		const std::string twin = fixture.CreateEntity(Json{ { "name", "Twin" }, { "preset", "Cube" }, { "position", Json::array({ -3, 1, 0 }) } });
		fixture.Call("material.assign", Json{ { "entities", Json::array({ twin }) }, { "material", "Assets/Materials/Red.mat" } });
		fixture.Call("material.create", Json{ { "path", "Assets/Materials/Blue.mat" }, { "values", Json{ { "BaseColor", "#2040FF" } } } });
		const Json blue = fixture.Call("asset.info", Json{ { "asset", "Assets/Materials/Blue.mat" } });
		const Json before = fixture.Call("view.getStats", params);

		// A preview with another material splits that batch, so the statistics would change. The Scene view's own
		// frames draw it (which also puts its material on the GPU).
		const glm::uvec2 size = viewport.Get().GetViewSize(ViewportKind::Scene);
		viewport.Get().SetMaterialPreview(MaterialOverride{ UUID(std::stoull(cube)), UUID(std::stoull(blue["handle"].get<std::string>())), MaterialOverride::AllSlots });
		REQUIRE(viewport.Get().RenderSceneView(size, ViewportFrame{}) != nullptr);
		REQUIRE(viewport.Get().GetSceneViewRenderer() != nullptr);
		CHECK(viewport.Get().GetSceneViewRenderer()->GetStats().DrawCalls > before["drawCalls"].get<uint32_t>());
		const Json during = fixture.Call("view.getStats", params);
		CHECK(during["drawCalls"] == before["drawCalls"]);
		CHECK(during["batches"] == before["batches"]);
		CHECK(during["instances"] == before["instances"]);

		// A two-sided preview on a one-sided quad seen from behind shows the quad, which the scene as it is does not.
		fixture.Call("material.create", Json{ { "path", "Assets/Materials/TwoSided.mat" }, { "values", Json{ { "DoubleSided", true } } } });
		const Json twoSided = fixture.Call("asset.info", Json{ { "asset", "Assets/Materials/TwoSided.mat" } });
		const std::string quad = fixture.CreateEntity(Json{ { "name", "Away" }, { "preset", "Quad" }, { "position", Json::array({ 4, 1, 0 }) }, { "rotation", Json::array({ 0, 180, 0 }) }, { "scale", Json::array({ 2, 2, 2 }) } });
		const std::optional<glm::vec2> pixel = viewport.Get().GetCamera().WorldToScreen(glm::vec3(4.0f, 1.0f, 0.0f));
		REQUIRE(pixel.has_value());
		const Json at = Json{ { "x", pixel->x }, { "y", pixel->y } };
		viewport.Get().SetMaterialPreview(std::nullopt);
		REQUIRE(fixture.Call("view.pick", at)["entity"].is_null());
		viewport.Get().SetMaterialPreview(MaterialOverride{ UUID(std::stoull(quad)), UUID(std::stoull(twoSided["handle"].get<std::string>())), MaterialOverride::AllSlots });
		// The Scene view's own frames draw the preview: there the quad is picked.
		REQUIRE(viewport.Get().RenderSceneView(size, ViewportFrame{}) != nullptr);
		SceneRenderer* sceneView = viewport.Get().GetSceneViewRenderer();
		REQUIRE(sceneView != nullptr);
		CHECK(sceneView->PickEntity(static_cast<uint32_t>(pixel->x), static_cast<uint32_t>(pixel->y)) == std::optional<UUID>(UUID(std::stoull(quad))));
		// view.pick renders the scene as it is.
		CHECK(fixture.Call("view.pick", at)["entity"].is_null());
		viewport.Get().SetMaterialPreview(std::nullopt);
	}

	TEST_CASE("GPU editor viewport: view.pick finds the entity under a pixel and selection draws an outline")
	{
		Tests::GpuTestScope scope;
		Tests::EditorFixture fixture(true, "3DStarter");
		ScopedViewport viewport(fixture);
		const std::string cube = AddRedCube(fixture);

		fixture.Call("view.setGameResolution", Json{ { "width", 320 }, { "height", 180 } });
		Json picked = fixture.Call("view.pick", Json{ { "view", "game" }, { "x", 160 }, { "y", 90 } });
		REQUIRE(picked["entity"].is_object());
		CHECK(picked["entity"]["id"] == cube);
		CHECK(picked["slot"] == 0); // the cube's one material slot
		const Json nothing = fixture.Call("view.pick", Json{ { "view", "game" }, { "x", 2 }, { "y", 2 } });
		CHECK(nothing["entity"].is_null());
		CHECK(nothing["slot"].is_null());
		fixture.Fail("view.pick", Json{ { "view", "game" }, { "x", 400 }, { "y", 2 } }, ErrorCode::InvalidValue);

		fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 1, 8 }) }, { "lookAt", Json::array({ 0, 1, 0 }) } });
		const glm::uvec2 size = viewport.Get().GetViewSize(ViewportKind::Scene);
		picked = fixture.Call("view.pick", Json{ { "x", size.x / 2 }, { "y", size.y / 2 } });
		REQUIRE(picked["entity"].is_object());
		CHECK(picked["entity"]["name"] == "RedCube");

		// The selection outline changes the Scene view image around the cube.
		const Json params = Json{ { "view", "scene" }, { "width", 256 }, { "height", 256 } };
		const DecodedImage before = Decode(fixture.Call("view.screenshot", params));
		fixture.Call("editor.select", Json{ { "entities", Json::array({ cube }) } });
		const DecodedImage after = Decode(fixture.Call("view.screenshot", params));
		CHECK(before.Pixels != after.Pixels);
	}

	TEST_CASE("GPU editor viewport: every shading mode renders the Scene view validation-clean")
	{
		Tests::GpuTestScope scope;
		Tests::EditorFixture fixture(true, "3DStarter");
		ScopedViewport viewport(fixture);
		AddRedCube(fixture);
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "Main Camera", "Directional Light" }) } });
		for (const std::string& shading : GetSceneShadingNames())
		{
			INFO("shading " << shading);
			fixture.Call("view.setOptions", Json{ { "shading", shading }, { "colliders", true } });
			const Json image = fixture.Call("view.screenshot", Json{ { "view", "scene" }, { "width", 96 }, { "height", 64 }, { "returnData", false } });
			CHECK(image["height"] == 64);
		}
		// Play mode renders the play copy.
		fixture.Call("play.start", Json{ { "paused", true } });
		CHECK(fixture.Call("view.screenshot", Json{ { "width", 64 }, { "height", 64 }, { "returnData", false } })["width"] == 64);
		fixture.Call("play.stop");
	}
}
