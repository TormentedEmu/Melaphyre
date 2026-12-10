#include <doctest/doctest.h>

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/ColorSpace.h"
#include "Melaphyre/Asset/Mesh/MeshData.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Renderer/DemoScene.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Renderer/SceneRendererTestUtils.h"
#include "TestUtils.h"

#include <glm/gtc/matrix_transform.hpp>
#include <stb_image.h>

#include <limits>
#include <set>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// Scene renderer GPU tests (Docs/Design/SceneRenderer.md §20.2): statistics and region checks that hold
// on any conformant GPU, never golden images. Every case fails on any validation message (GpuTestScope).

namespace {

	// An emissive material: its colour does not depend on lighting.
	AssetHandle CreateEmissiveMaterial(const glm::vec3& color, float intensity = 1.0f, float alpha = 1.0f, MaterialAlphaMode mode = MaterialAlphaMode::Opaque)
	{
		MaterialProperties properties;
		properties.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, alpha);
		properties.Emissive = color;
		properties.EmissiveIntensity = intensity;
		properties.AlphaMode = mode;
		properties.DoubleSided = true;
		return CreateMaterial(properties);
	}

	// Two quads facing +Z side by side, one submesh each: the left one (x from -1 to -0.05) is slot 0, the
	// right one (x from 0.05 to 1) slot 1; y from -0.5 to 0.5.
	MeshData MakeTwoSlotPanel()
	{
		MeshData mesh;
		for (const float x : { -1.0f, 0.05f })
		{
			const uint32_t base = mesh.GetVertexCount();
			for (const glm::vec3& corner : { glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(0.95f, -0.5f, 0.0f), glm::vec3(0.95f, 0.5f, 0.0f), glm::vec3(0.0f, 0.5f, 0.0f) })
			{
				mesh.Positions.push_back(glm::vec3(x, 0.0f, 0.0f) + corner);
				mesh.Normals.push_back(glm::vec3(0.0f, 0.0f, 1.0f));
			}
			Submesh submesh;
			submesh.IndexOffset = mesh.GetIndexCount();
			submesh.IndexCount = 6;
			submesh.BaseVertex = base;
			submesh.VertexCount = 4;
			submesh.Name = x < 0.0f ? "Left" : "Right";
			mesh.Submeshes.push_back(submesh);
			mesh.Indices.insert(mesh.Indices.end(), { 0u, 1u, 2u, 0u, 2u, 3u });
		}
		mesh.FillMissingAttributes();
		mesh.ComputeBounds();
		return mesh;
	}

	glm::uvec2 Pixel(const SceneRenderer& renderer, const glm::vec3& point)
	{
		const glm::vec2 pixel = ProjectToPixel(renderer.GetLastCamera(), point, renderer.GetWidth(), renderer.GetHeight());
		return glm::uvec2(static_cast<uint32_t>(std::clamp(pixel.x, 0.0f, static_cast<float>(renderer.GetWidth() - 1))), static_cast<uint32_t>(std::clamp(pixel.y, 0.0f, static_cast<float>(renderer.GetHeight() - 1))));
	}

	// The scene for shadow tests: a light grey ground and a cube floating above the origin, seen from above.
	struct ShadowScene
	{
		Scene World{ "Shadows" };
		Entity Cube;

		explicit ShadowScene(float cubeHeight = 2.5f)
		{
			AddCamera(World, glm::vec3(0.0f, 7.0f, 6.0f), glm::vec3(0.0f));
			AddMesh(World, "Ground", BuiltinAssets::Plane, CreateMaterial(glm::vec4(0.8f, 0.8f, 0.8f, 1.0f), 0.0f, 0.9f), glm::vec3(0.0f));
			Cube = AddMesh(World, "Cube", BuiltinAssets::Cube, CreateMaterial(glm::vec4(0.8f, 0.2f, 0.2f, 1.0f)), glm::vec3(0.0f, cubeHeight, 0.0f));
			AddNeutralPostProcess(World);
		}
	};

	// Pixels of the ground around the cube's shadow ([-1, 1] x [-1, 1] on y = 0) whose brightness is between
	// the shadow and the lit ground: the penumbra.
	uint32_t CountPenumbraPixels(const SceneRenderer& renderer, const Image& image, float shadowLuma, float litLuma)
	{
		uint32_t count = 0;
		const float low = shadowLuma + (litLuma - shadowLuma) * 0.15f;
		const float high = shadowLuma + (litLuma - shadowLuma) * 0.85f;
		const glm::uvec2 nearLeft = Pixel(renderer, glm::vec3(-1.0f, 0.0f, 1.0f));
		const glm::uvec2 farRight = Pixel(renderer, glm::vec3(1.0f, 0.0f, -1.0f));
		for (uint32_t y = farRight.y; y <= nearLeft.y; y++)
		{
			for (uint32_t x = nearLeft.x; x <= farRight.x; x++)
			{
				const float luma = image.MeanLuma(x, y, x + 1, y + 1);
				count += luma > low && luma < high ? 1u : 0u;
			}
		}
		return count;
	}

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU scene renderer: every pass, variant and overlay renders validation-clean")
	{
		GpuTestScope gpu;
		Ref<Scene> scene = CreateRendererDemoScene();

		// Variants the demo lacks: alpha-masked, double-sided opaque, mirrored, screen and world text.
		MaterialProperties masked;
		masked.AlphaMode = MaterialAlphaMode::Mask;
		masked.BaseColorMap = CreateTexture(2, 1, { 255, 255, 255, 0, 255, 255, 255, 255 });
		AddMesh(*scene, "Masked", BuiltinAssets::Quad, CreateMaterial(masked), glm::vec3(0.0f, 1.0f, 3.0f));
		MaterialProperties doubleSided;
		doubleSided.DoubleSided = true;
		AddMesh(*scene, "Double Sided", BuiltinAssets::Quad, CreateMaterial(doubleSided), glm::vec3(-2.0f, 1.0f, 3.0f));
		AddMesh(*scene, "Mirrored", BuiltinAssets::Cube, 0, glm::vec3(2.0f, 0.5f, 3.0f), glm::vec3(-1.0f, 1.0f, 1.0f));
		Entity collider = scene->CreateEntity("Collider");
		collider.AddComponent<BoxColliderComponent>();
		Entity audio = scene->CreateEntity("Audio");
		audio.AddComponent<AudioSourceComponent>();
		Entity post = scene->FindEntityByName("Post Processing");
		REQUIRE(post);
		post.GetComponent<PostProcessComponent>().AutoExposure = true;

		std::vector<UUID> selection = { scene->FindEntityByName("Cube").GetUUID(), scene->FindEntityByName("Sphere 2x1").GetUUID() };
		SceneRendererOptions options;
		options.Grid = true;
		options.Icons = true;
		options.Colliders = true;
		options.CameraFrustums = true;
		options.LightGizmos = true;
		options.Wireframe = true;
		options.Selection = selection;
		options.ResetExposure = true;
		DebugDraw::Line(glm::vec3(-3.0f, 0.1f, 0.0f), glm::vec3(3.0f, 0.1f, 0.0f), glm::vec4(1.0f, 0.0f, 0.0f, 1.0f), 0.0f, false);

		SceneRendererSpecification specification;
		specification.Width = 160;
		specification.Height = 90;
		specification.EditorView = true;
		for (const AmbientOcclusionQuality quality : { AmbientOcclusionQuality::High, AmbientOcclusionQuality::Low })
		{
			specification.Settings.AmbientOcclusion = quality;
			specification.Settings.Diffuse = quality == AmbientOcclusionQuality::High ? DiffuseModel::Burley : DiffuseModel::Lambert;
			SceneRenderer renderer(specification);
			REQUIRE(renderer.IsReady());
			renderer.GetDebugDrawList().AddSphere(glm::vec3(0.0f, 1.0f, 0.0f), 1.0f, glm::vec4(0.0f, 1.0f, 0.0f, 1.0f));
			const std::optional<Image> image = RenderImage(renderer, *scene, options, "Coverage");
			REQUIRE(image);
			CHECK(image->CountBrighterThan(0.05f) > image->Width * image->Height / 4);
			CHECK(renderer.GetStats().ShadowedLights == 3);
			CHECK(renderer.GetStats().TextGlyphs > 0);
			CHECK(renderer.GetStats().DebugLines > 0);

			// Every tonemapper, the debug views and an orthographic camera.
			Entity postEntity = scene->FindEntityByName("Post Processing");
			for (const TonemapperType tonemapper : { TonemapperType::None, TonemapperType::ACES, TonemapperType::AgX, TonemapperType::PBRNeutral, TonemapperType::Reinhard })
			{
				postEntity.GetComponent<PostProcessComponent>().Tonemapper = tonemapper;
				CHECK(renderer.Render(*scene, options));
			}
			for (const RenderDebugView view : { RenderDebugView::BaseColor, RenderDebugView::Normal, RenderDebugView::AmbientOcclusion, RenderDebugView::Cascades, RenderDebugView::Roughness, RenderDebugView::Metallic })
			{
				options.DebugView = view;
				CHECK(renderer.Render(*scene, options));
			}
			options.DebugView = RenderDebugView::None;
			const glm::mat4 view = glm::lookAtRH(glm::vec3(0.0f, 8.0f, 8.0f), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
			CHECK(renderer.Render(*scene, RenderCamera::MakeOrthographic(view, 5.0f, 1.0f, 0.1f, 50.0f), options));
		}
		DebugDraw::Clear();
	}

	TEST_CASE("GPU scene renderer: a sphere is brighter on the side facing the light")
	{
		GpuTestScope gpu;
		Scene scene("Lit Sphere");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f));
		AddDirectionalLight(scene, glm::vec3(-1.0f, 0.0f, 0.0f), 1.0f, false); // travels towards -X: lit from +X
		AddMesh(scene, "Sphere", BuiltinAssets::Sphere, CreateMaterial(glm::vec4(0.7f, 0.7f, 0.7f, 1.0f)), glm::vec3(0.0f));
		AddNeutralPostProcess(scene);

		SceneRenderer renderer({ .Width = 128, .Height = 128 });
		const std::optional<Image> image = RenderImage(renderer, scene, {}, "LitSphere");
		REQUIRE(image);
		const glm::uvec2 right = Pixel(renderer, glm::vec3(0.3f, 0.0f, 0.4f));
		const glm::uvec2 left = Pixel(renderer, glm::vec3(-0.3f, 0.0f, 0.4f));
		CHECK(image->MeanLumaAround(right.x, right.y, 2) > 0.4f);
		CHECK(image->MeanLumaAround(left.x, left.y, 2) < 0.02f);
		CHECK(image->MeanLumaAround(4, 4, 2) < 0.01f); // the solid black background
	}

	TEST_CASE("GPU scene renderer: a cube's shadow darkens the ground and softens with ShadowSoftness")
	{
		GpuTestScope gpu;
		std::vector<uint32_t> penumbra;
		for (const float softness : { 0.0f, 12.0f })
		{
			ShadowScene shadows;
			AddDirectionalLight(shadows.World, glm::vec3(0.0f, -1.0f, 0.0f), 1.0f, true, softness);
			SceneRenderer renderer({ .Width = 256, .Height = 256 });
			const std::optional<Image> image = RenderImage(renderer, shadows.World, {}, softness == 0.0f ? "ShadowHard" : "ShadowSoft");
			REQUIRE(image);
			const glm::uvec2 under = Pixel(renderer, glm::vec3(0.0f, 0.0f, 0.0f));
			const glm::uvec2 away = Pixel(renderer, glm::vec3(2.5f, 0.0f, 1.0f));
			const float shadowLuma = image->MeanLumaAround(under.x, under.y, 2);
			const float litLuma = image->MeanLumaAround(away.x, away.y, 2);
			CHECK(shadowLuma < 0.05f);
			CHECK(litLuma > 0.5f);
			penumbra.push_back(CountPenumbraPixels(renderer, *image, shadowLuma, litLuma));

			// Regression: with no caster left, the shared shadow maps (still holding the cube) are not sampled.
			shadows.Cube.GetComponent<MeshRendererComponent>().CastShadows = false;
			const std::optional<Image> unshadowed = RenderImage(renderer, shadows.World);
			REQUIRE(unshadowed);
			CHECK(unshadowed->MeanLumaAround(under.x, under.y, 2) > 0.5f);
		}
		// The ground's own shading is uniform: intermediate values are the penumbra.
		CHECK(penumbra[1] > penumbra[0] * 3 + 20);
	}

	TEST_CASE("GPU scene renderer: spot and point lights cast shadows")
	{
		GpuTestScope gpu;
		for (const LightType type : { LightType::Spot, LightType::Point })
		{
			ShadowScene shadows(1.5f);
			if (type == LightType::Spot)
				AddSpotLight(shadows.World, glm::vec3(0.0f, 4.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 30.0f, 10.0f, 60.0f);
			else
				AddPointLight(shadows.World, glm::vec3(0.0f, 4.0f, 0.0f), 30.0f, 10.0f);
			SceneRenderer renderer({ .Width = 256, .Height = 256 });
			const std::optional<Image> image = RenderImage(renderer, shadows.World, {}, type == LightType::Spot ? "SpotShadow" : "PointShadow");
			REQUIRE(image);
			CHECK(renderer.GetStats().ShadowedLights == 1);
			const glm::uvec2 under = Pixel(renderer, glm::vec3(0.0f, 0.0f, 0.0f));
			const glm::uvec2 beside = Pixel(renderer, glm::vec3(1.6f, 0.0f, 0.0f));
			CHECK(image->MeanLumaAround(under.x, under.y, 2) < 0.1f);
			CHECK(image->MeanLumaAround(beside.x, beside.y, 2) > 0.3f);
		}
	}

	TEST_CASE("GPU scene renderer: ambient occlusion darkens the crease between a box and the ground")
	{
		GpuTestScope gpu;
		std::vector<std::optional<Image>> images;
		std::vector<glm::uvec2> crease;
		std::vector<glm::uvec2> open;
		for (const bool ambientOcclusion : { false, true })
		{
			Scene scene("Crease");
			AddCamera(scene, glm::vec3(0.0f, 2.5f, 7.0f), glm::vec3(0.0f, 0.5f, 2.0f));
			AddMesh(scene, "Ground", BuiltinAssets::Plane, CreateMaterial(glm::vec4(0.8f, 0.8f, 0.8f, 1.0f), 0.0f, 1.0f), glm::vec3(0.0f));
			AddMesh(scene, "Box", BuiltinAssets::Cube, CreateMaterial(glm::vec4(0.8f, 0.8f, 0.8f, 1.0f), 0.0f, 1.0f), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(4.0f, 2.0f, 4.0f));
			Entity sky = scene.CreateEntity("Sky");
			sky.AddComponent<SkyLightComponent>().Environment = BuiltinAssets::StudioSmall;
			PostProcessComponent& post = AddNeutralPostProcess(scene);
			post.SSAOEnabled = ambientOcclusion;
			post.SSAORadius = 0.8f;
			SceneRenderer renderer({ .Width = 256, .Height = 192, .Settings = { .AmbientOcclusion = AmbientOcclusionQuality::High } });
			images.push_back(RenderImage(renderer, scene, {}, ambientOcclusion ? "AOOn" : "AOOff"));
			REQUIRE(images.back());
			crease.push_back(Pixel(renderer, glm::vec3(0.0f, 0.03f, 2.08f)));
			open.push_back(Pixel(renderer, glm::vec3(0.0f, 0.0f, 4.5f)));
		}
		const float creaseOff = images[0]->MeanLumaAround(crease[0].x, crease[0].y, 1);
		const float creaseOn = images[1]->MeanLumaAround(crease[1].x, crease[1].y, 1);
		const float openOff = images[0]->MeanLumaAround(open[0].x, open[0].y, 2);
		const float openOn = images[1]->MeanLumaAround(open[1].x, open[1].y, 2);
		CHECK(creaseOn < creaseOff * 0.9f);
		CHECK(std::abs(openOn - openOff) < 0.04f);
	}

	TEST_CASE("GPU scene renderer: tonemappers stay in range, keep extreme values finite and differ")
	{
		GpuTestScope gpu;
		std::set<std::array<uint8_t, 3>> results;
		for (const TonemapperType tonemapper : { TonemapperType::None, TonemapperType::ACES, TonemapperType::AgX, TonemapperType::PBRNeutral, TonemapperType::Reinhard })
		{
			Scene scene("Tonemapping");
			AddCamera(scene, glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f));
			AddMesh(scene, "Mid", BuiltinAssets::Quad, CreateEmissiveMaterial(glm::vec3(1.0f, 0.6f, 0.3f), 1.5f), glm::vec3(-0.6f, 0.0f, 0.0f));
			AddMesh(scene, "Extreme", BuiltinAssets::Quad, CreateEmissiveMaterial(glm::vec3(1.0f), 60000.0f), glm::vec3(0.6f, 0.0f, 0.0f));
			AddNeutralPostProcess(scene).Tonemapper = tonemapper;
			SceneRenderer renderer({ .Width = 96, .Height = 64 });
			const std::optional<Image> image = RenderImage(renderer, scene);
			REQUIRE(image);
			const glm::uvec2 mid = Pixel(renderer, glm::vec3(-0.6f, 0.0f, 0.0f));
			const glm::uvec2 extreme = Pixel(renderer, glm::vec3(0.6f, 0.0f, 0.0f));
			const glm::vec4 midColor = image->GetPixel(mid.x, mid.y);
			results.insert({ static_cast<uint8_t>(midColor.r * 255.0f + 0.5f), static_cast<uint8_t>(midColor.g * 255.0f + 0.5f), static_cast<uint8_t>(midColor.b * 255.0f + 0.5f) });
			CHECK(midColor.r > 0.3f);
			// Extreme highlights go to (nearly) white, never to black or NaN.
			CHECK(image->MeanLumaAround(extreme.x, extreme.y, 1) > 0.85f);
		}
		CHECK(results.size() == 5);
	}

	TEST_CASE("GPU scene renderer: bloom spreads a highlight symmetrically")
	{
		GpuTestScope gpu;
		std::vector<std::optional<Image>> images;
		for (const bool bloom : { false, true })
		{
			Scene scene("Bloom");
			AddCamera(scene, glm::vec3(0.0f, 0.0f, 6.0f), glm::vec3(0.0f));
			AddMesh(scene, "Highlight", BuiltinAssets::Sphere, CreateEmissiveMaterial(glm::vec3(1.0f), 200.0f), glm::vec3(0.0f), glm::vec3(0.2f));
			PostProcessComponent& post = AddNeutralPostProcess(scene);
			post.Tonemapper = TonemapperType::ACES;
			post.BloomEnabled = bloom;
			post.BloomIntensity = 0.1f;
			SceneRenderer renderer({ .Width = 128, .Height = 128 });
			images.push_back(RenderImage(renderer, scene, {}, bloom ? "BloomOn" : "BloomOff"));
			REQUIRE(images.back());
		}
		const float off = images[0]->MeanLumaAround(64 + 18, 64, 1);
		const float right = images[1]->MeanLumaAround(64 + 18, 64, 1);
		const float left = images[1]->MeanLumaAround(64 - 18, 64, 1);
		const float up = images[1]->MeanLumaAround(64, 64 - 18, 1);
		CHECK(off < 0.01f);
		CHECK(right > off + 0.05f);
		CHECK(std::abs(right - left) < 0.04f);
		CHECK(std::abs(right - up) < 0.04f);
	}

	TEST_CASE("GPU scene renderer: image-based lighting follows the sky light's environment")
	{
		GpuTestScope gpu;
		std::vector<glm::vec3> colors;
		for (const AssetHandle environment : { AssetHandle(0), AssetHandle(BuiltinAssets::DefaultSky), AssetHandle(BuiltinAssets::VeniceSunset) })
		{
			Scene scene("Image-Based Lighting");
			AddCamera(scene, glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f));
			AddMesh(scene, "Sphere", BuiltinAssets::Sphere, CreateMaterial(glm::vec4(0.9f, 0.9f, 0.9f, 1.0f), 0.0f, 0.4f), glm::vec3(0.0f));
			if (static_cast<uint64_t>(environment) != 0)
				scene.CreateEntity("Sky").AddComponent<SkyLightComponent>().Environment = environment;
			AddNeutralPostProcess(scene);
			SceneRenderer renderer({ .Width = 96, .Height = 96 });
			const std::optional<Image> image = RenderImage(renderer, scene);
			REQUIRE(image);
			colors.push_back(image->MeanColor(38, 38, 58, 58));
		}
		CHECK(glm::length(colors[0]) < 0.02f); // no lights, no sky: black
		CHECK(glm::length(colors[1]) > 0.1f);
		CHECK(glm::length(colors[2]) > 0.1f);
		CHECK(glm::length(colors[1] - colors[2]) > 0.03f);
	}

	TEST_CASE("GPU scene renderer: the skybox shows the environment, rotated and blurred")
	{
		GpuTestScope gpu;
		Scene scene("Skybox");
		Entity camera = AddCamera(scene, glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
		camera.GetComponent<CameraComponent>().ClearMode = CameraClearMode::Skybox;
		SkyLightComponent& sky = scene.CreateEntity("Sky").AddComponent<SkyLightComponent>();
		sky.Environment = BuiltinAssets::VeniceSunset;
		AddNeutralPostProcess(scene);
		SceneRenderer renderer({ .Width = 64, .Height = 64 });
		const std::optional<Image> base = RenderImage(renderer, scene);
		sky.Rotation = 120.0f;
		const std::optional<Image> rotated = RenderImage(renderer, scene);
		sky.Rotation = 0.0f;
		sky.SkyboxBlur = 1.0f;
		const std::optional<Image> blurred = RenderImage(renderer, scene);
		REQUIRE(base);
		REQUIRE(rotated);
		REQUIRE(blurred);
		CHECK(base->MeanLuma(0, 0, 64, 64) > 0.05f);
		CHECK(glm::length(base->MeanColor(0, 0, 64, 64) - rotated->MeanColor(0, 0, 64, 64)) > 0.01f);
		// Blurring evens out the image: less contrast between neighbouring pixels.
		float sharpDetail = 0.0f;
		float blurredDetail = 0.0f;
		for (uint32_t x = 0; x + 1 < 64; x++)
		{
			sharpDetail += std::abs(base->MeanLuma(x, 32, x + 1, 33) - base->MeanLuma(x + 1, 32, x + 2, 33));
			blurredDetail += std::abs(blurred->MeanLuma(x, 32, x + 1, 33) - blurred->MeanLuma(x + 1, 32, x + 2, 33));
		}
		CHECK(blurredDetail < sharpDetail);
	}

	TEST_CASE("GPU scene renderer: fog covers what is far and low, and the sky")
	{
		GpuTestScope gpu;
		Scene scene("Fog");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
		// Black cards at 10 and 30 m, side by side; what is bright on them is fog.
		MaterialProperties black;
		black.ShadingModel = MaterialShadingModel::Unlit;
		black.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		const AssetHandle material = CreateMaterial(black);
		AddMesh(scene, "Near", BuiltinAssets::Quad, material, glm::vec3(-3.0f, 0.0f, -10.0f), glm::vec3(5.0f));
		AddMesh(scene, "Far", BuiltinAssets::Quad, material, glm::vec3(9.0f, 0.0f, -30.0f), glm::vec3(15.0f));
		AddNeutralPostProcess(scene);
		Entity entity = scene.CreateEntity("Fog");
		FogComponent& fog = entity.AddComponent<FogComponent>();
		fog.Color = glm::vec3(1.0f);
		fog.Density = 0.05f;
		fog.HeightFalloff = 0.0f;

		SceneRenderer renderer({ .Width = 128, .Height = 128 });
		// The fog on each card: the display value of white at the opacity over black.
		const auto render = [&](const char* name) {
			const std::optional<Image> image = RenderImage(renderer, scene, {}, name);
			REQUIRE(image);
			const glm::uvec2 nearCard = Pixel(renderer, glm::vec3(-3.0f, 0.0f, -10.0f));
			const glm::uvec2 farCard = Pixel(renderer, glm::vec3(9.0f, 0.0f, -30.0f));
			return glm::vec2(ColorSpace::SrgbToLinear(image->GetPixel(nearCard.x, nearCard.y).g), ColorSpace::SrgbToLinear(image->GetPixel(farCard.x, farCard.y).g));
		};
		const auto expected = [&](float distance) { return 1.0f - std::exp(-fog.Density * std::max(distance - fog.StartDistance, 0.0f)); };
		const float nearDistance = glm::length(glm::vec3(-3.0f, 0.0f, -10.0f));
		const float farDistance = glm::length(glm::vec3(9.0f, 0.0f, -30.0f));
		glm::vec2 shown = render("FogUniform");
		CHECK(shown.x == doctest::Approx(expected(nearDistance)).epsilon(0.03));
		CHECK(shown.y == doctest::Approx(expected(farDistance)).epsilon(0.03));
		CHECK(shown.y > shown.x + 0.2f);

		// It starts further away, is never denser than asked for, and takes a colour.
		fog.StartDistance = 20.0f;
		fog.MaxOpacity = 0.25f;
		shown = render("FogStart");
		CHECK(shown.x < 0.01f);
		CHECK(shown.y == doctest::Approx(0.25f).epsilon(0.03));
		fog.StartDistance = 0.0f;
		fog.MaxOpacity = 1.0f;
		fog.Color = glm::vec3(1.0f, 0.0f, 0.0f);
		CHECK(render("FogRed").y < 0.01f);
		fog.Color = glm::vec3(1.0f);

		// Above Height it thins out: from 5 m above, the cards' level is half as dense per 1/falloff, and the same
		// cards 5 m lower stand in all of it.
		fog.HeightFalloff = 0.5f;
		fog.Height = -5.0f;
		const glm::vec2 thin = render("FogAbove");
		CHECK(thin.y == doctest::Approx(1.0f - std::exp(-fog.Density * std::exp(-2.5f) * farDistance)).epsilon(0.05));
		fog.Height = 5.0f;
		CHECK(render("FogBelow").y == doctest::Approx(expected(farDistance)).epsilon(0.03));

		// An inactive one does nothing; neither do values that make no sense.
		entity.SetActive(false);
		CHECK(render("FogOff").y < 0.01f);
		entity.SetActive(true);
		fog.Density = std::numeric_limits<float>::quiet_NaN();
		CHECK(render("FogNaN").y < 0.01f);

		// An orthographic camera measures from its own plane.
		fog.Density = 0.05f;
		fog.HeightFalloff = 0.0f;
		const glm::mat4 view = glm::lookAtRH(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		REQUIRE(renderer.Render(scene, RenderCamera::MakeOrthographic(view, 10.0f, 1.0f, 0.1f, 50.0f), {}));
	}

	TEST_CASE("GPU scene renderer: fog covers the horizon of the sky, sprites, text and particles")
	{
		GpuTestScope gpu;
		Scene scene("Foggy Sky");
		AddCamera(scene, glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.0f, 2.0f, -1.0f)).GetComponent<CameraComponent>().ClearMode = CameraClearMode::Skybox;
		scene.CreateEntity("Sky").AddComponent<SkyLightComponent>().Environment = BuiltinAssets::DefaultSky;
		AddNeutralPostProcess(scene);
		Entity sprite = scene.CreateEntity("Sprite");
		sprite.GetTransform().Translation = glm::vec3(-1.0f, 2.0f, -6.0f);
		SpriteRendererComponent& renderedSprite = sprite.AddComponent<SpriteRendererComponent>();
		renderedSprite.Sprite = BuiltinAssets::Square;
		renderedSprite.Color = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		Entity text = scene.CreateEntity("Text");
		text.GetTransform().Translation = glm::vec3(1.0f, 2.0f, -6.0f);
		TextRendererComponent& renderedText = text.AddComponent<TextRendererComponent>();
		renderedText.Text = "Fog";
		renderedText.Space = TextSpace::World;
		scene.CreateEntity("Particles").AddComponent<ParticleSystemComponent>();

		SceneRenderer renderer({ .Width = 128, .Height = 128 });
		const std::optional<Image> clear = RenderImage(renderer, scene, {}, "FogSkyOff");
		REQUIRE(clear);
		FogComponent& fog = scene.CreateEntity("Fog").AddComponent<FogComponent>();
		fog.Color = glm::vec3(1.0f, 0.0f, 0.0f);
		fog.Density = 0.2f;
		fog.HeightFalloff = 1.0f;
		const std::optional<Image> foggy = RenderImage(renderer, scene, {}, "FogSkyOn");
		REQUIRE(foggy);
		// Red at the horizon, less of it above; the near sprite is partly covered.
		const glm::vec4 horizon = foggy->GetPixel(120, 70);
		const glm::vec4 top = foggy->GetPixel(120, 4);
		CHECK(horizon.r > 0.95f);
		CHECK(horizon.g < 0.05f);
		CHECK(top.g > horizon.g + 0.1f);
		const glm::uvec2 card = Pixel(renderer, glm::vec3(-1.0f, 2.0f, -6.0f));
		CHECK(clear->GetPixel(card.x, card.y).r < 0.02f);
		CHECK(foggy->GetPixel(card.x, card.y).r > 0.3f);

		// Not over the sky.
		fog.SkyOpacity = 0.0f;
		const std::optional<Image> open = RenderImage(renderer, scene, {}, "FogSkyOpen");
		REQUIRE(open);
		CHECK(glm::distance(open->GetPixel(120, 70), clear->GetPixel(120, 70)) < 0.02f);
	}

	TEST_CASE("GPU scene renderer: alpha masks cut out and alpha blending composites")
	{
		GpuTestScope gpu;
		Scene scene("Alpha");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 2.0f), glm::vec3(0.0f));
		MaterialProperties masked;
		masked.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		masked.Emissive = glm::vec3(1.0f);
		masked.AlphaMode = MaterialAlphaMode::Mask;
		masked.BaseColorMap = CreateTexture(2, 1, { 255, 255, 255, 0, 255, 255, 255, 255 }); // left transparent
		AddMesh(scene, "Masked", BuiltinAssets::Quad, CreateMaterial(masked), glm::vec3(-0.6f, 0.0f, 0.0f));
		AddMesh(scene, "Blue", BuiltinAssets::Quad, CreateEmissiveMaterial(glm::vec3(0.0f, 0.0f, 1.0f)), glm::vec3(0.6f, 0.0f, -0.5f));
		AddMesh(scene, "Red Glass", BuiltinAssets::Quad, CreateEmissiveMaterial(glm::vec3(1.0f, 0.0f, 0.0f), 1.0f, 0.5f, MaterialAlphaMode::Blend), glm::vec3(0.6f, 0.0f, 0.0f), glm::vec3(0.5f));
		AddNeutralPostProcess(scene);

		SceneRenderer renderer({ .Width = 160, .Height = 96 });
		const std::optional<Image> image = RenderImage(renderer, scene, {}, "Alpha");
		REQUIRE(image);
		const glm::uvec2 cut = Pixel(renderer, glm::vec3(-0.85f, 0.0f, 0.0f));
		const glm::uvec2 kept = Pixel(renderer, glm::vec3(-0.35f, 0.0f, 0.0f));
		CHECK(image->MeanLumaAround(cut.x, cut.y, 1) < 0.02f);
		CHECK(image->MeanLumaAround(kept.x, kept.y, 1) > 0.9f);
		// Straight alpha 0.5: half red over blue in linear light (0.735 when encoded).
		const glm::uvec2 blended = Pixel(renderer, glm::vec3(0.6f, 0.0f, 0.0f));
		const glm::vec4 color = image->GetPixel(blended.x, blended.y);
		CHECK(color.r == doctest::Approx(0.735f).epsilon(0.05));
		CHECK(color.b == doctest::Approx(0.735f).epsilon(0.05));
		CHECK(color.g < 0.02f);
	}

	TEST_CASE("GPU scene renderer: screen-space text appears at its anchor, world-space text in the scene")
	{
		GpuTestScope gpu;
		Scene scene("Text");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f));
		AddNeutralPostProcess(scene);
		Entity label = scene.CreateEntity("Label");
		TextRendererComponent& text = label.AddComponent<TextRendererComponent>();
		text.Text = "MMMM";
		text.FontSize = 24.0f;
		text.Anchor = TextAnchor::TopLeft;
		text.Offset = glm::vec2(4.0f, 4.0f);

		SceneRenderer renderer({ .Width = 200, .Height = 120 });
		std::optional<Image> image = RenderImage(renderer, scene, {}, "TextTopLeft");
		REQUIRE(image);
		CHECK(image->MeanLuma(0, 0, 100, 40) > 0.1f);
		CHECK(image->MeanLuma(100, 80, 200, 120) < 0.005f);

		text.Anchor = TextAnchor::BottomRight;
		text.Offset = glm::vec2(-4.0f, -4.0f);
		image = RenderImage(renderer, scene, {}, "TextBottomRight");
		REQUIRE(image);
		CHECK(image->MeanLuma(0, 0, 100, 40) < 0.005f);
		CHECK(image->MeanLuma(100, 80, 200, 120) > 0.1f);
		// Offsets are screen pixels, +x right and +y down, whatever the anchor (Docs/ScriptingAPI.md,
		// "Screen text"): positive ones push bottom-right text off the screen.
		text.Offset = glm::vec2(100.0f, 60.0f);
		image = RenderImage(renderer, scene, {}, "TextBottomRightOutside");
		REQUIRE(image);
		CHECK(image->CountBrighterThan(0.2f) == 0);

		// The Scene view hides screen-space text; world-space text stays.
		SceneRendererOptions options;
		options.ScreenText = false;
		image = RenderImage(renderer, scene, options);
		REQUIRE(image);
		CHECK(image->CountBrighterThan(0.2f) == 0);
		text.Space = TextSpace::World;
		text.Anchor = TextAnchor::Center;
		text.FontSize = 50.0f;
		image = RenderImage(renderer, scene, options, "TextWorld");
		REQUIRE(image);
		CHECK(image->MeanLuma(60, 40, 140, 80) > 0.1f);
	}

	TEST_CASE("GPU scene renderer: debug lines are drawn where they project")
	{
		GpuTestScope gpu;
		Scene scene("Lines");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f));
		AddNeutralPostProcess(scene);
		SceneRenderer renderer({ .Width = 128, .Height = 96 });
		renderer.GetDebugDrawList().AddLine(glm::vec3(-5.0f, 0.0f, 0.0f), glm::vec3(5.0f, 0.0f, 0.0f), glm::vec4(1.0f, 0.0f, 0.0f, 1.0f), 3.0f);
		std::optional<Image> image = RenderImage(renderer, scene, {}, "Lines");
		REQUIRE(image);
		const glm::vec3 middle = image->MeanColor(10, 47, 118, 49);
		CHECK(middle.r > 0.5f);
		CHECK(middle.g < 0.1f);
		CHECK(image->MeanLuma(0, 0, 128, 30) < 0.005f);
		// The list is cleared after each frame.
		image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(image->CountBrighterThan(0.1f) == 0);
	}

	TEST_CASE("GPU scene renderer: picking returns the entity under a pixel without stalling")
	{
		GpuTestScope gpu;
		Scene scene("Picking");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 6.0f), glm::vec3(0.0f));
		// Icons are drawn over geometry (and pickable there): keep the sun's icon off the objects.
		AddDirectionalLight(scene, glm::vec3(0.0f, 0.0f, -1.0f), 1.0f, false).GetTransform().Translation = glm::vec3(4.0f, 2.5f, 0.0f);
		const Entity left = AddMesh(scene, "Left", BuiltinAssets::Cube, 0, glm::vec3(-2.0f, 0.0f, 0.0f));
		const Entity center = AddMesh(scene, "Center", BuiltinAssets::Sphere, 0, glm::vec3(0.0f));
		const Entity right = AddMesh(scene, "Right", BuiltinAssets::Cube, 0, glm::vec3(2.0f, 0.0f, 0.0f));
		const Entity lamp = AddPointLight(scene, glm::vec3(0.0f, 1.6f, 0.0f), 1.0f, 5.0f, false);

		SceneRenderer renderer({ .Width = 200, .Height = 120, .EditorView = true });
		SceneRendererOptions options;
		options.Icons = true;
		scene.UpdateWorldTransforms();
		REQUIRE(renderer.Render(scene, options));

		std::vector<std::pair<std::optional<UUID>, std::optional<UUID>>> results; // expected, received
		const auto request = [&](const glm::vec3& point, std::optional<UUID> expected) {
			const glm::uvec2 pixel = Pixel(renderer, point);
			results.emplace_back(expected, std::nullopt);
			const size_t index = results.size() - 1;
			renderer.RequestPick(pixel.x, pixel.y, [&results, index](std::optional<UUID> entity) { results[index].second = entity; });
		};
		request(glm::vec3(-2.0f, 0.0f, 0.5f), left.GetUUID());
		request(glm::vec3(0.0f, 0.0f, 0.5f), center.GetUUID());
		request(glm::vec3(2.0f, 0.0f, 0.5f), right.GetUUID());
		request(glm::vec3(0.0f, -1.8f, 0.0f), std::nullopt);
		request(glm::vec3(0.0f, 1.6f, 0.0f), lamp.GetUUID()); // the light's icon
		renderer.RequestPick(5000, 5000, [&results](std::optional<UUID> entity) { results.emplace_back(std::nullopt, entity); });
		CHECK(renderer.GetPendingPickCount() == 6);

		// The next frame copies the IDs; results arrive once the GPU is done.
		REQUIRE(renderer.Render(scene, options));
		gpu.GetDevice().WaitIdle();
		renderer.PollPicks();
		CHECK(renderer.GetPendingPickCount() == 0);
		REQUIRE(results.size() == 6);
		for (const auto& [expected, received] : results)
		{
			INFO("expected " << (expected ? static_cast<uint64_t>(*expected) : 0) << ", received " << (received ? static_cast<uint64_t>(*received) : 0));
			CHECK(expected == received);
		}

		// The blocking variant reads the last frame.
		const glm::uvec2 centerPixel = Pixel(renderer, glm::vec3(0.0f, 0.0f, 0.5f));
		CHECK(renderer.PickEntity(centerPixel.x, centerPixel.y) == std::optional<UUID>(center.GetUUID()));
		CHECK_FALSE(renderer.PickEntity(1, 1));
		CHECK_FALSE(renderer.PickEntity(10000, 1));
	}

	TEST_CASE("GPU scene renderer: a frame that does not serve picks leaves them to the next one that does")
	{
		// The editor renders a view for a command (view.pick, view.getStats) without what the view's own frames
		// draw; picks waiting for the view's next frame must not be answered from it.
		GpuTestScope gpu;
		Scene scene("Deferred Picks");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 6.0f), glm::vec3(0.0f));
		const Entity cube = AddMesh(scene, "Cube", BuiltinAssets::Cube, 0, glm::vec3(0.0f));
		scene.UpdateWorldTransforms();
		SceneRenderer renderer({ .Width = 160, .Height = 96, .EditorView = true });
		REQUIRE(renderer.Render(scene));
		const glm::uvec2 pixel = Pixel(renderer, glm::vec3(0.0f, 0.0f, 0.5f));
		std::optional<std::optional<UUID>> answer;
		std::optional<std::optional<UUID>> outside;
		renderer.RequestPick(pixel.x, pixel.y, [&answer](std::optional<UUID> entity) { answer = entity; });
		renderer.RequestPick(5000, 5000, [&outside](std::optional<UUID> entity) { outside = entity; });
		SceneRendererOptions quiet;
		quiet.ServePicks = false;
		REQUIRE(renderer.Render(scene, quiet));
		gpu.GetDevice().WaitIdle();
		renderer.PollPicks();
		CHECK(renderer.GetPendingPickCount() == 2);
		CHECK_FALSE(answer.has_value());
		CHECK_FALSE(outside.has_value()); // even the one outside the view waits

		REQUIRE(renderer.Render(scene));
		gpu.GetDevice().WaitIdle();
		renderer.PollPicks();
		CHECK(renderer.GetPendingPickCount() == 0);
		REQUIRE(answer.has_value());
		CHECK(*answer == std::optional<UUID>(cube.GetUUID()));
		REQUIRE(outside.has_value());
		CHECK_FALSE(outside->has_value());
	}

	TEST_CASE("GPU scene renderer: picks name the submesh under a pixel, and a material override draws in its slot for one frame")
	{
		GpuTestScope gpu;
		Scene scene("Slots");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f));
		AddNeutralPostProcess(scene);
		const AssetHandle mesh = AssetManager::AddMemoryAsset(CreateRef<StaticMesh>(MakeTwoSlotPanel(), "Panel"));
		const AssetHandle red = CreateEmissiveMaterial(glm::vec3(1.0f, 0.0f, 0.0f));
		const AssetHandle green = CreateEmissiveMaterial(glm::vec3(0.0f, 1.0f, 0.0f));
		const AssetHandle blue = CreateEmissiveMaterial(glm::vec3(0.0f, 0.0f, 1.0f));
		Entity panel = AddMesh(scene, "Panel", mesh, red, glm::vec3(0.0f));
		panel.GetComponent<MeshRendererComponent>().Materials = { red, green };
		scene.UpdateWorldTransforms();

		SceneRenderer renderer({ .Width = 160, .Height = 96, .EditorView = true });
		std::optional<Image> image = RenderImage(renderer, scene);
		REQUIRE(image);
		const glm::uvec2 left = Pixel(renderer, glm::vec3(-0.5f, 0.0f, 0.0f));
		const glm::uvec2 right = Pixel(renderer, glm::vec3(0.5f, 0.0f, 0.0f));
		auto colorAt = [&image](const glm::uvec2& pixel) { return glm::vec3(image->GetPixel(pixel.x, pixel.y)); };
		CHECK(colorAt(left).r > 0.8f);
		CHECK(colorAt(right).g > 0.8f);

		// The blocking pick and the asynchronous one both name the submesh: its material slot.
		const std::optional<PickResult> leftPick = renderer.PickAt(left.x, left.y);
		REQUIRE(leftPick);
		CHECK(leftPick->Entity == panel.GetUUID());
		CHECK(leftPick->Submesh == std::optional<uint32_t>(0));
		const std::optional<PickResult> rightPick = renderer.PickAt(right.x, right.y);
		REQUIRE(rightPick);
		CHECK(rightPick->Entity == panel.GetUUID());
		CHECK(rightPick->Submesh == std::optional<uint32_t>(1));
		CHECK_FALSE(renderer.PickAt(1, 1).has_value());
		std::optional<PickResult> delivered;
		bool called = false;
		auto onPicked = [&delivered, &called](std::optional<PickResult> result) {
			delivered = result;
			called = true;
		};
		renderer.RequestPickResult(right.x, right.y, onPicked);
		REQUIRE(RenderImage(renderer, scene));
		gpu.GetDevice().WaitIdle();
		renderer.PollPicks();
		REQUIRE(called);
		REQUIRE(delivered);
		CHECK(delivered->Submesh == std::optional<uint32_t>(1));

		// An override of slot 1 draws there only; every slot draws everywhere; the renderer keeps its materials and
		// the next frame without the override draws them again.
		std::vector<MaterialOverride> overrides = { { panel.GetUUID(), blue, 1 } };
		SceneRendererOptions options;
		options.MaterialOverrides = overrides;
		image = RenderImage(renderer, scene, options);
		REQUIRE(image);
		CHECK(colorAt(left).r > 0.8f);
		CHECK(colorAt(right).b > 0.8f);
		CHECK(colorAt(right).g < 0.2f);
		overrides = { { panel.GetUUID(), blue, MaterialOverride::AllSlots } };
		options.MaterialOverrides = overrides;
		image = RenderImage(renderer, scene, options);
		REQUIRE(image);
		CHECK(colorAt(left).b > 0.8f);
		CHECK(colorAt(right).b > 0.8f);
		CHECK(panel.GetComponent<MeshRendererComponent>().Materials == std::vector<AssetHandle>{ red, green });
		image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(colorAt(left).r > 0.8f);
		CHECK(colorAt(right).g > 0.8f);
		AssetManager::RemoveMemoryAsset(mesh);
	}

	TEST_CASE("GPU scene renderer: an overridden renderer stays pickable where it is drawn, also with a blended or cut-out override")
	{
		// The editor previews a dragged material and picks the object under the cursor from the same frame: a
		// blended override leaves the depth prepass and a cut-out one leaves holes, and neither may drop the pick.
		GpuTestScope gpu;
		Scene scene("Override Picks");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 4.0f), glm::vec3(0.0f));
		AddNeutralPostProcess(scene);
		Entity back = AddMesh(scene, "Back", BuiltinAssets::Plane, CreateEmissiveMaterial(glm::vec3(0.2f)), glm::vec3(0.0f, 0.0f, -2.0f), glm::vec3(10.0f));
		back.GetTransform().SetRotationEuler(glm::vec3(90.0f, 0.0f, 0.0f));
		const Entity front = AddMesh(scene, "Front", BuiltinAssets::Cube, CreateEmissiveMaterial(glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(0.0f));
		const Entity occluder = AddMesh(scene, "Occluder", BuiltinAssets::Cube, CreateEmissiveMaterial(glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(0.45f, 0.0f, 1.0f), glm::vec3(0.4f));
		scene.UpdateWorldTransforms();
		const AssetHandle glass = CreateEmissiveMaterial(glm::vec3(0.0f, 0.0f, 1.0f), 1.0f, 0.3f, MaterialAlphaMode::Blend);
		MaterialProperties cut;
		cut.BaseColor = glm::vec4(0.0f, 0.0f, 1.0f, 0.0f); // alpha 0 under a 0.5 cutoff: every pixel is cut
		cut.AlphaMode = MaterialAlphaMode::Mask;
		cut.AlphaCutoff = 0.5f;
		const AssetHandle holes = CreateMaterial(cut);

		SceneRenderer renderer({ .Width = 160, .Height = 96, .EditorView = true });
		REQUIRE(RenderImage(renderer, scene));
		const glm::uvec2 center = Pixel(renderer, glm::vec3(-0.25f, 0.0f, 0.5f));
		// On the occluder's face, inside the front cube's silhouette.
		const glm::uvec2 covered = Pixel(renderer, glm::vec3(0.3f, 0.0f, 1.2f));
		REQUIRE(renderer.PickEntity(center.x, center.y) == std::optional<UUID>(front.GetUUID()));
		REQUIRE(renderer.PickEntity(covered.x, covered.y) == std::optional<UUID>(occluder.GetUUID()));
		for (const AssetHandle material : { glass, holes })
		{
			const std::vector<MaterialOverride> overrides = { { front.GetUUID(), material, MaterialOverride::AllSlots } };
			SceneRendererOptions options;
			options.MaterialOverrides = overrides;
			REQUIRE(RenderImage(renderer, scene, options));
			const std::optional<PickResult> picked = renderer.PickAt(center.x, center.y);
			REQUIRE(picked.has_value());
			CHECK(picked->Entity == front.GetUUID());
			CHECK(picked->Submesh == std::optional<uint32_t>(0));
			// What is in front of it keeps its pixels.
			CHECK(renderer.PickEntity(covered.x, covered.y) == std::optional<UUID>(occluder.GetUUID()));
		}
	}

	TEST_CASE("GPU scene renderer: an overridden renderer is picked by the faces its override or its own material shows")
	{
		// The editor's pick under a material override (a drag preview) keeps the renderer's faces as well as the
		// override's: a one-sided override on a two-sided card seen from behind keeps the card the target. Faces
		// neither shows are not picked, and a mirrored object's faces toward the camera are.
		GpuTestScope gpu;
		Scene scene("Override Faces");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 4.0f), glm::vec3(0.0f));
		AddNeutralPostProcess(scene);
		MaterialProperties twoSided;
		twoSided.BaseColor = glm::vec4(0.8f, 0.8f, 0.8f, 1.0f);
		twoSided.DoubleSided = true;
		MaterialProperties oneSidedOwn = twoSided;
		oneSidedOwn.DoubleSided = false;
		// Quads face +Z, the camera: two turned away, one mirrored by a negative scale.
		Entity away = AddMesh(scene, "Away", BuiltinAssets::Quad, CreateMaterial(twoSided), glm::vec3(-2.2f, 0.0f, 0.0f), glm::vec3(1.5f));
		away.GetTransform().SetRotationEuler(glm::vec3(0.0f, 180.0f, 0.0f));
		Entity hidden = AddMesh(scene, "Hidden", BuiltinAssets::Quad, CreateMaterial(oneSidedOwn), glm::vec3(0.0f), glm::vec3(1.5f));
		hidden.GetTransform().SetRotationEuler(glm::vec3(0.0f, 180.0f, 0.0f));
		const Entity mirrored = AddMesh(scene, "Mirrored", BuiltinAssets::Quad, CreateMaterial(oneSidedOwn), glm::vec3(2.2f, 0.0f, 0.0f), glm::vec3(-1.5f, 1.5f, 1.5f));
		scene.UpdateWorldTransforms();
		// One-sided and blended: drawn only by the override pick among the passes that write pick IDs.
		MaterialProperties oneSided;
		oneSided.BaseColor = glm::vec4(0.0f, 0.0f, 1.0f, 0.3f);
		oneSided.AlphaMode = MaterialAlphaMode::Blend;
		const AssetHandle glass = CreateMaterial(oneSided);

		SceneRenderer renderer({ .Width = 160, .Height = 96, .EditorView = true });
		REQUIRE(RenderImage(renderer, scene));
		const glm::uvec2 left = Pixel(renderer, glm::vec3(-2.2f, 0.0f, 0.0f));
		const glm::uvec2 middle = Pixel(renderer, glm::vec3(0.0f));
		const glm::uvec2 right = Pixel(renderer, glm::vec3(2.2f, 0.0f, 0.0f));
		REQUIRE(renderer.PickEntity(left.x, left.y) == std::optional<UUID>(away.GetUUID()));
		REQUIRE_FALSE(renderer.PickEntity(middle.x, middle.y).has_value());
		REQUIRE(renderer.PickEntity(right.x, right.y) == std::optional<UUID>(mirrored.GetUUID()));
		const std::vector<MaterialOverride> overrides = {
			{ away.GetUUID(), glass, MaterialOverride::AllSlots },
			{ hidden.GetUUID(), glass, MaterialOverride::AllSlots },
			{ mirrored.GetUUID(), glass, MaterialOverride::AllSlots },
		};
		SceneRendererOptions options;
		options.MaterialOverrides = overrides;
		REQUIRE(RenderImage(renderer, scene, options));
		CHECK(renderer.PickEntity(left.x, left.y) == std::optional<UUID>(away.GetUUID()));
		CHECK_FALSE(renderer.PickEntity(middle.x, middle.y).has_value());
		CHECK(renderer.PickEntity(right.x, right.y) == std::optional<UUID>(mirrored.GetUUID()));
	}

	TEST_CASE("GPU scene renderer: a resize right after frames without a camera destroys no image the GPU still uses")
	{
		// Such frames only clear their targets, and NVRHI's clears keep no reference: the editor's Game view of a
		// scene without a camera, resized when its tab came to the front, destroyed images in use
		// (VUID-vkDestroyImage-image-01000).
		GpuTestScope gpu;
		Scene scene("No Camera");
		AddMesh(scene, "Cube", BuiltinAssets::Cube, 0, glm::vec3(0.0f));
		scene.UpdateWorldTransforms();
		SceneRenderer renderer({ .Width = 64, .Height = 48, .EditorView = true });
		for (uint32_t frame = 0; frame < 8; frame++)
		{
			renderer.SetViewportSize(64 + frame * 8, 48 + frame * 4);
			CHECK_FALSE(renderer.Render(scene));
		}
		gpu.GetDevice().WaitIdle();
	}

	TEST_CASE("GPU scene renderer: screenshots are PNG files of the output")
	{
		GpuTestScope gpu;
		TemporaryDirectory directory("MelaphyreScreenshot");
		Ref<Scene> scene = CreateRendererDemoScene();
		SceneRenderer renderer({ .Width = 97, .Height = 61 });
		const std::optional<Image> image = RenderImage(renderer, *scene);
		REQUIRE(image);
		const std::filesystem::path path = directory / "Shot.png";
		REQUIRE(renderer.SaveScreenshot(path));

		int width = 0;
		int height = 0;
		int channels = 0;
		const std::string pathText = path.string();
		stbi_uc* decoded = stbi_load(pathText.c_str(), &width, &height, &channels, 4);
		REQUIRE(decoded != nullptr);
		CHECK(width == 97);
		CHECK(height == 61);
		CHECK(std::memcmp(decoded, image->Pixels.data(), image->Pixels.size()) == 0);
		bool opaque = true;
		for (size_t i = 3; i < image->Pixels.size(); i += 4)
			opaque = opaque && decoded[i] == 255;
		CHECK(opaque);
		stbi_image_free(decoded);

		CHECK_FALSE(SceneRenderer::EncodePNG({}, 0, 0));
		CHECK_FALSE(renderer.SaveScreenshot(directory / "missing" / "folder" / "Shot.png"));
	}

	TEST_CASE("GPU scene renderer: resizing recreates the targets, zero sizes render nothing")
	{
		GpuTestScope gpu;
		Ref<Scene> scene = CreateRendererDemoScene();
		SceneRenderer renderer({ .Width = 64, .Height = 48, .EditorView = true });
		for (const glm::uvec2 size : { glm::uvec2(64, 48), glm::uvec2(200, 100), glm::uvec2(31, 17), glm::uvec2(1, 1), glm::uvec2(128, 128) })
		{
			renderer.SetViewportSize(size.x, size.y);
			const std::optional<Image> image = RenderImage(renderer, *scene);
			REQUIRE(image);
			CHECK(renderer.GetOutputTexture()->getDesc().width == size.x);
			CHECK(renderer.GetOutputTexture()->getDesc().height == size.y);
			CHECK(image->Pixels.size() == static_cast<size_t>(size.x) * size.y * 4);
		}
		renderer.SetViewportSize(0, 300);
		CHECK_FALSE(renderer.Render(*scene));
		renderer.SetViewportSize(32, 32);
		CHECK(renderer.Render(*scene));
	}

	TEST_CASE("GPU scene renderer: missing assets fall back instead of failing")
	{
		GpuTestScope gpu;
		Scene scene("Missing Assets");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f));
		AddDirectionalLight(scene, glm::vec3(0.0f, 0.0f, -1.0f));
		AddMesh(scene, "No Mesh", AssetHandle(0x123456789ull), 0, glm::vec3(0.0f));
		AddMesh(scene, "No Material", BuiltinAssets::Sphere, AssetHandle(0x987654321ull), glm::vec3(0.0f));
		MaterialProperties properties;
		properties.BaseColorMap = AssetHandle(0x55555555ull);
		properties.NormalMap = BuiltinAssets::Black; // a built-in texture used as data
		AddMesh(scene, "No Texture", BuiltinAssets::Cube, CreateMaterial(properties), glm::vec3(1.5f, 0.0f, 0.0f));
		scene.CreateEntity("Sky").AddComponent<SkyLightComponent>().Environment = AssetHandle(0x4444444ull);
		Entity label = scene.CreateEntity("Label");
		TextRendererComponent& text = label.AddComponent<TextRendererComponent>();
		text.Text = "Fallback";
		text.Font = AssetHandle(0x3333333ull);
		AddNeutralPostProcess(scene);

		SceneRenderer renderer({ .Width = 128, .Height = 96 });
		for (int frame = 0; frame < 2; frame++)
		{
			const std::optional<Image> image = RenderImage(renderer, scene);
			REQUIRE(image);
			CHECK(image->MeanLumaAround(64, 48, 3) > 0.2f); // the sphere with the default material
			CHECK(image->MeanLuma(0, 0, 60, 20) > 0.02f);  // the text in the built-in font
		}
		CHECK(renderer.GetStats().Scene.SkippedRenderers == 1);
	}

	TEST_CASE("GPU scene renderer: edited and replaced assets update the GPU copies")
	{
		GpuTestScope gpu;
		Scene scene("Reload");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f));
		const AssetHandle material = CreateEmissiveMaterial(glm::vec3(1.0f, 0.0f, 0.0f));
		AddMesh(scene, "Quad", BuiltinAssets::Quad, material, glm::vec3(0.0f), glm::vec3(2.0f));
		AddNeutralPostProcess(scene);
		SceneRenderer renderer({ .Width = 64, .Height = 64 });
		std::optional<Image> image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(image->GetPixel(32, 32).r > 0.9f);
		CHECK(image->GetPixel(32, 32).g < 0.05f);

		// In-place edit (the inspector and Lua bindings): MarkAssetModified bumps the version.
		Ref<Material> asset = AssetManager::GetAsset<Material>(material);
		REQUIRE(asset);
		asset->GetProperties().Emissive = glm::vec3(0.0f, 1.0f, 0.0f);
		AssetManager::GetActive().MarkAssetModified(material);
		image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(image->GetPixel(32, 32).r < 0.05f);
		CHECK(image->GetPixel(32, 32).g > 0.9f);

		// A removed asset falls back to the default material.
		AssetManager::RemoveMemoryAsset(material);
		image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(image->GetPixel(32, 32).g < 0.05f);
	}

	TEST_CASE("GPU scene renderer: auto exposure brightens a dark scene")
	{
		GpuTestScope gpu;
		std::vector<float> lumas;
		for (const bool autoExposure : { false, true })
		{
			Scene scene("Exposure");
			AddCamera(scene, glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f));
			AddMesh(scene, "Wall", BuiltinAssets::Quad, CreateEmissiveMaterial(glm::vec3(1.0f), 0.01f), glm::vec3(0.0f), glm::vec3(10.0f));
			PostProcessComponent& post = AddNeutralPostProcess(scene);
			post.Tonemapper = TonemapperType::Reinhard;
			post.AutoExposure = autoExposure;
			SceneRenderer renderer({ .Width = 64, .Height = 64 });
			SceneRendererOptions options;
			options.ResetExposure = true;
			const std::optional<Image> image = RenderImage(renderer, scene, options);
			REQUIRE(image);
			lumas.push_back(image->MeanLuma(0, 0, 64, 64));
		}
		// 0.01 exposed to the 0.18 key (x18), through Reinhard: 0.15 linear, 0.43 encoded.
		CHECK(lumas[0] < 0.15f);
		CHECK(lumas[1] > 0.3f);
	}

	TEST_CASE("GPU scene renderer: a scene without a camera clears the output")
	{
		GpuTestScope gpu;
		Scene scene("No Camera");
		AddMesh(scene, "Sphere", BuiltinAssets::Sphere, 0, glm::vec3(0.0f));
		SceneRenderer renderer({ .Width = 32, .Height = 32 });
		CHECK_FALSE(renderer.Render(scene));
		const std::optional<std::vector<uint8_t>> pixels = renderer.ReadPixels();
		REQUIRE(pixels);
		CHECK((*pixels)[0] == 0);
		CHECK((*pixels)[3] == 255);
	}

	TEST_CASE("GPU scene renderer: two renderers share the context in one frame")
	{
		GpuTestScope gpu;
		Ref<Scene> scene = CreateRendererDemoScene();
		SceneRenderer game({ .Width = 96, .Height = 54, .DebugName = "Game View" });
		SceneRenderer editor({ .Width = 120, .Height = 80, .EditorView = true, .DebugName = "Scene View" });
		SceneRendererOptions editorOptions;
		editorOptions.Grid = true;
		for (int frame = 0; frame < 3; frame++)
		{
			CHECK(game.Render(*scene));
			const glm::mat4 view = glm::lookAtRH(glm::vec3(4.0f, 3.0f, 6.0f), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
			CHECK(editor.Render(*scene, RenderCamera::Perspective(view, glm::radians(50.0f), 1.0f, 0.1f, 500.0f), editorOptions));
		}
		CHECK(Renderer::GetContext().GetResources().GetMaterialCount() > 0);
	}
}
