#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "TestUtils.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Renderer/SceneRendererTestUtils.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// Instanced drawing and LOD on the GPU (Docs/Design/Instancing.md §8): the same image with and without
// instancing for every kind of material, picking of instanced objects, exact statistics, and the LOD level
// each view draws. Validation-clean.

namespace {

	constexpr std::string_view GlowShader = R"hlsl(#pragma property color GlowColor = (1, 0, 0, 1)

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	// Varies over the object (UVs) and between objects (their origins), so instance data must be right.
	output.Emission = GlowColor.rgb * (0.5 + 0.5 * frac(input.ObjectOrigin.x * 0.37 + input.UV0.x));
}
)hlsl";

	constexpr std::string_view HalfShader = R"hlsl(void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	output.Alpha = input.UV0.x < 0.5 ? 0.0 : 1.0;
}
)hlsl";

	// A field of repeated objects of every kind: opaque cubes and spheres in two materials, mirrored cubes,
	// alpha-masked double-sided quads, a row of blended panes, a ground that receives their shadows, a
	// cascaded sun, a spot light and a point light with shadows. Nothing overlaps at equal depths, so the
	// image does not depend on the order of equal-depth fragments.
	struct FieldScene
	{
		Scene World{ "Instancing Field" };
		std::vector<Entity> Cubes;

		explicit FieldScene(AssetHandle surfaceMaterial = 0, AssetHandle maskedSurfaceMaterial = 0)
		{
			AddCamera(World, glm::vec3(0.0f, 9.0f, 11.0f), glm::vec3(0.0f, 0.0f, -1.0f));
			AddDirectionalLight(World, glm::vec3(-0.4f, -1.0f, -0.3f), 2.0f, true, 1.0f);
			AddSpotLight(World, glm::vec3(-3.0f, 5.0f, 2.0f), glm::vec3(0.2f, -1.0f, -0.1f), 6.0f, 15.0f, 40.0f, true);
			AddPointLight(World, glm::vec3(3.5f, 2.5f, 1.0f), 4.0f, 8.0f, true);
			AddMesh(World, "Ground", BuiltinAssets::Plane, CreateMaterial(glm::vec4(0.7f, 0.7f, 0.7f, 1.0f), 0.0f, 0.9f), glm::vec3(0.0f), glm::vec3(16.0f));
			const AssetHandle red = CreateMaterial(glm::vec4(0.8f, 0.2f, 0.15f, 1.0f), 0.0f, 0.4f);
			const AssetHandle blue = CreateMaterial(glm::vec4(0.15f, 0.3f, 0.85f, 1.0f), 0.6f, 0.3f);
			for (int z = 0; z < 4; z++)
			{
				for (int x = 0; x < 6; x++)
				{
					const glm::vec3 position(-5.0f + 2.0f * static_cast<float>(x), 0.5f, -6.0f + 2.0f * static_cast<float>(z));
					const bool sphere = (x + z) % 3 == 0;
					AssetHandle material = (x % 2 == 0) ? red : blue;
					if (surfaceMaterial && z == 1)
						material = surfaceMaterial;
					Entity entity = AddMesh(World, "Object", sphere ? BuiltinAssets::Sphere : BuiltinAssets::Cube, material, position, glm::vec3(0.8f));
					entity.GetTransform().SetRotation(glm::angleAxis(glm::radians(17.0f * static_cast<float>(x + 3 * z)), glm::vec3(0.0f, 1.0f, 0.0f)));
					if (!sphere)
						Cubes.push_back(entity);
				}
			}
			// Mirrored transforms (their own winding).
			for (int i = 0; i < 3; i++)
				AddMesh(World, "Mirrored", BuiltinAssets::Cube, red, glm::vec3(-4.0f + 4.0f * static_cast<float>(i), 0.5f, 2.0f), glm::vec3(-0.7f, 0.7f, 0.7f));

			// Alpha-masked quads standing up: only their right halves are solid.
			MaterialProperties masked;
			masked.AlphaMode = MaterialAlphaMode::Mask;
			masked.DoubleSided = true;
			masked.BaseColor = glm::vec4(0.3f, 0.9f, 0.3f, 1.0f);
			masked.BaseColorMap = CreateTexture(2, 1, { 255, 255, 255, 0, 255, 255, 255, 255 });
			const AssetHandle leaves = maskedSurfaceMaterial ? maskedSurfaceMaterial : CreateMaterial(masked);
			for (int i = 0; i < 4; i++)
				AddMesh(World, "Leaf", BuiltinAssets::Quad, leaves, glm::vec3(-4.5f + 3.0f * static_cast<float>(i), 1.5f, 3.5f), glm::vec3(1.2f));

			// Blended panes in a row, single- and double-sided.
			MaterialProperties glass;
			glass.AlphaMode = MaterialAlphaMode::Blend;
			glass.BaseColor = glm::vec4(0.6f, 0.8f, 1.0f, 0.4f);
			const AssetHandle pane = CreateMaterial(glass);
			glass.DoubleSided = true;
			glass.BaseColor = glm::vec4(1.0f, 0.7f, 0.3f, 0.5f);
			const AssetHandle twoSided = CreateMaterial(glass);
			for (int i = 0; i < 5; i++)
				AddMesh(World, "Pane", BuiltinAssets::Quad, i == 2 ? twoSided : pane, glm::vec3(-4.0f + 2.0f * static_cast<float>(i), 1.0f, 5.0f + 0.3f * static_cast<float>(i)), glm::vec3(1.5f));
			AddNeutralPostProcess(World);
		}
	};

	// An emissive material: its colour does not depend on lighting.
	AssetHandle CreateEmissive(const glm::vec3& color)
	{
		MaterialProperties properties;
		properties.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		properties.Emissive = color;
		properties.EmissiveIntensity = 1.0f;
		return CreateMaterial(properties);
	}

	uint32_t CountDifferentPixels(const Image& a, const Image& b)
	{
		if (a.Width != b.Width || a.Height != b.Height || a.Pixels.size() != b.Pixels.size())
			return UINT32_MAX;
		uint32_t different = 0;
		for (size_t i = 0; i < a.Pixels.size(); i += 4)
			different += std::equal(a.Pixels.begin() + static_cast<ptrdiff_t>(i), a.Pixels.begin() + static_cast<ptrdiff_t>(i + 4), b.Pixels.begin() + static_cast<ptrdiff_t>(i)) ? 0u : 1u;
		return different;
	}

	// Renders the scene with and without instancing and checks that the images are the same.
	void CheckSameImages(Scene& scene, std::string_view name)
	{
		ScopedRenderSettings settings;
		SceneRenderer renderer({ .Width = 192, .Height = 128 });
		settings.SetInstancing(false);
		const std::optional<Image> separate = RenderImage(renderer, scene, {}, std::string(name) + "Separate");
		const SceneRendererStats separateStats = renderer.GetStats();
		settings.SetInstancing(true);
		const std::optional<Image> instanced = RenderImage(renderer, scene, {}, std::string(name) + "Instanced");
		const SceneRendererStats instancedStats = renderer.GetStats();
		REQUIRE(separate);
		REQUIRE(instanced);
		CHECK(instanced->CountBrighterThan(0.05f) > instanced->Width * instanced->Height / 4);
		const uint32_t different = CountDifferentPixels(*separate, *instanced);
		INFO(different << " of " << instanced->Width * instanced->Height << " pixels differ");
		CHECK(different == 0);

		// Without instancing every mesh instance is its own draw; with it far fewer draws cover the same.
		CHECK_FALSE(separateStats.Instancing);
		CHECK(instancedStats.Instancing);
		CHECK(separateStats.Batches == separateStats.Instances);
		CHECK(instancedStats.Instances == separateStats.Instances);
		CHECK(instancedStats.Triangles == separateStats.Triangles);
		CHECK(instancedStats.Batches * 2 < separateStats.Batches);
		CHECK(instancedStats.ShadowDrawCalls < separateStats.ShadowDrawCalls);
		CHECK(instancedStats.ShadowedLights == 3);
	}

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU instancing: instanced and separate draws give the same image for opaque, masked, mirrored, blended and shadowed objects")
	{
		GpuTestScope gpu;
		FieldScene field;
		CheckSameImages(field.World, "InstancingField");
	}

	TEST_CASE("GPU instancing: surface-shader materials draw the same instanced, with per-instance origins")
	{
		if (!Tests::HasShaderCompiler())
			return;
		GpuTestScope gpu;
		SurfaceShaderProject project;
		MaterialProperties glow;
		glow.Shader = project.AddShader("Assets/Shaders/Glow.hlsl", GlowShader);
		MaterialProperties half;
		half.Shader = project.AddShader("Assets/Shaders/Half.hlsl", HalfShader);
		half.AlphaMode = MaterialAlphaMode::Mask;
		half.DoubleSided = true;
		FieldScene field(CreateMaterial(glow), CreateMaterial(half));
		CheckSameImages(field.World, "InstancingSurface");
	}

	TEST_CASE("GPU instancing: the instance buffers grow past their first capacity and draw the same image")
	{
		GpuTestScope gpu;
		ScopedRenderSettings settings;
		Scene scene("Instancing Growth");
		AddCamera(scene, glm::vec3(0.0f, 28.0f, 26.0f), glm::vec3(0.0f));
		AddDirectionalLight(scene, glm::normalize(glm::vec3(-0.3f, -1.0f, -0.2f)), 2.0f, true);
		AddNeutralPostProcess(scene);
		const AssetHandle material = CreateMaterial(glm::vec4(0.8f, 0.6f, 0.4f, 1.0f));
		// 1,600 cubes: depth, forward and four cascades need several thousand instance records, past the
		// buffers' first 1,024; the first frame draws only 16.
		std::vector<Entity> cubes;
		for (int z = 0; z < 40; z++)
		{
			for (int x = 0; x < 40; x++)
				cubes.push_back(AddMesh(scene, "Cube", BuiltinAssets::Cube, material, glm::vec3(1.2f * static_cast<float>(x - 20), 0.0f, 1.2f * static_cast<float>(z - 20))));
		}
		for (size_t i = 16; i < cubes.size(); i++)
			cubes[i].GetComponent<EntityInfoComponent>().Active = false;

		SceneRenderer renderer({ .Width = 128, .Height = 96 });
		settings.SetInstancing(true);
		REQUIRE(RenderImage(renderer, scene, {}, "InstancingSmall"));
		CHECK(renderer.GetStats().Instances < 1024);
		for (Entity& cube : cubes)
			cube.GetComponent<EntityInfoComponent>().Active = true;
		const std::optional<Image> grown = RenderImage(renderer, scene, {}, "InstancingGrown");
		REQUIRE(grown);
		const SceneRendererStats grownStats = renderer.GetStats();
		CHECK(grownStats.Instances > 2048);
		// The same frame again with the grown buffers, and every cube drawn separately: the same pixels.
		const std::optional<Image> again = RenderImage(renderer, scene, {}, "InstancingGrownAgain");
		settings.SetInstancing(false);
		const std::optional<Image> separate = RenderImage(renderer, scene, {}, "InstancingGrownSeparate");
		REQUIRE(again);
		REQUIRE(separate);
		CHECK(grown->CountBrighterThan(0.05f) > grown->Width * grown->Height / 4);
		CHECK(CountDifferentPixels(*grown, *again) == 0);
		CHECK(CountDifferentPixels(*grown, *separate) == 0);
		CHECK(renderer.GetStats().Instances == grownStats.Instances);
		CHECK(renderer.GetStats().Batches == grownStats.Instances);
	}

	TEST_CASE("GPU instancing: a frame over the instance buffer limit is skipped, reported once, and the next that fits draws")
	{
		GpuTestScope gpu;
		ScopedRenderSettings settings;
		settings.SetInstancing(true);
		Scene scene("Instancing Limit");
		AddCamera(scene, glm::vec3(0.0f, 20.0f, 20.0f), glm::vec3(0.0f));
		AddDirectionalLight(scene, glm::normalize(glm::vec3(-0.3f, -1.0f, -0.2f)), 2.0f, false);
		AddNeutralPostProcess(scene);
		const AssetHandle material = CreateMaterial(glm::vec4(0.8f, 0.6f, 0.4f, 1.0f));
		std::vector<Entity> cubes;
		for (int i = 0; i < 400; i++)
			cubes.push_back(AddMesh(scene, "Cube", BuiltinAssets::Cube, material, glm::vec3(1.5f * static_cast<float>(i % 20 - 10), 0.0f, 1.5f * static_cast<float>(i / 20 - 10))));
		const auto activate = [&](size_t count) {
			for (size_t i = 0; i < cubes.size(); i++)
				cubes[i].GetComponent<EntityInfoComponent>().Active = i < count;
		};

		// Room for 200 instance records (64 bytes each): 16 cubes (depth and forward: 32 records) fit, 400 do not.
		SceneRenderer renderer({ .Width = 96, .Height = 64, .MaxInstanceBufferBytes = 200 * 64 });
		activate(16);
		const std::optional<Image> small = RenderImage(renderer, scene, {}, "InstancingLimitSmall");
		REQUIRE(small);
		Tests::LogCapture log;
		activate(cubes.size());
		CHECK_FALSE(RenderImage(renderer, scene, {}, "InstancingLimitOver"));
		CHECK_FALSE(RenderImage(renderer, scene, {}, "InstancingLimitOver2"));
		CHECK(log.Count(LogLevel::Error) == 1);
		CHECK(log.Contains("no instance buffers", LogLevel::Error));
		// Back under the limit: the same image as before the failed frames (the binding sets hold the
		// buffers the frame wrote).
		activate(16);
		const std::optional<Image> again = RenderImage(renderer, scene, {}, "InstancingLimitAgain");
		REQUIRE(again);
		CHECK(CountDifferentPixels(*small, *again) == 0);
		// Over it again: reported again.
		activate(cubes.size());
		CHECK_FALSE(RenderImage(renderer, scene, {}, "InstancingLimitOver3"));
		CHECK(log.Count(LogLevel::Error) == 2);
	}

	TEST_CASE("GPU instancing: picking an instanced object returns its entity")
	{
		GpuTestScope gpu;
		ScopedRenderSettings settings;
		settings.SetInstancing(true);
		Scene scene("Instanced Picking");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 9.0f), glm::vec3(0.0f));
		AddDirectionalLight(scene, glm::vec3(0.0f, 0.0f, -1.0f), 1.0f, false);
		const AssetHandle material = CreateMaterial(glm::vec4(0.8f, 0.8f, 0.8f, 1.0f));
		std::vector<Entity> cubes;
		for (int y = -1; y <= 1; y++)
		{
			for (int x = -1; x <= 1; x++)
				cubes.push_back(AddMesh(scene, "Cube", BuiltinAssets::Cube, material, glm::vec3(2.0f * static_cast<float>(x), 2.0f * static_cast<float>(y), 0.0f)));
		}

		SceneRenderer renderer({ .Width = 160, .Height = 120, .EditorView = true });
		scene.UpdateWorldTransforms();
		REQUIRE(renderer.Render(scene));
		// Nine cubes, one batch per pass that draws meshes (depth, forward).
		CHECK(renderer.GetStats().Instances == 18);
		CHECK(renderer.GetStats().Batches == 2);
		for (const Entity& cube : cubes)
		{
			const glm::vec2 pixel = ProjectToPixel(renderer.GetLastCamera(), cube.GetTransform().Translation + glm::vec3(0.0f, 0.0f, 0.5f), renderer.GetWidth(), renderer.GetHeight());
			const std::optional<UUID> picked = renderer.PickEntity(static_cast<uint32_t>(pixel.x), static_cast<uint32_t>(pixel.y));
			REQUIRE(picked);
			CHECK(*picked == cube.GetUUID());
		}
		// The selection outline batches the selected cubes too.
		const std::vector<UUID> selection = { cubes[0].GetUUID(), cubes[4].GetUUID(), cubes[8].GetUUID() };
		SceneRendererOptions options;
		options.Selection = selection;
		REQUIRE(renderer.Render(scene, options));
		// Depth, forward, and the outline's visible and occluded passes over one batch of three.
		CHECK(renderer.GetStats().Batches == 4);
		CHECK(renderer.GetStats().Instances == 18 + 6);
	}

	TEST_CASE("GPU instancing: statistics count draw calls, batches, instances and triangles exactly")
	{
		GpuTestScope gpu;
		ScopedRenderSettings settings;
		Scene scene("Instanced Statistics");
		AddCamera(scene, glm::vec3(0.0f, 6.0f, 12.0f), glm::vec3(0.0f));
		const AssetHandle grey = CreateMaterial(glm::vec4(0.8f, 0.8f, 0.8f, 1.0f));
		const AssetHandle green = CreateMaterial(glm::vec4(0.2f, 0.8f, 0.2f, 1.0f));
		MaterialProperties glass;
		glass.AlphaMode = MaterialAlphaMode::Blend;
		glass.BaseColor = glm::vec4(1.0f, 1.0f, 1.0f, 0.5f);
		const AssetHandle pane = CreateMaterial(glass);
		for (int i = 0; i < 10; i++)
			AddMesh(scene, "Cube", BuiltinAssets::Cube, i < 7 ? grey : green, glm::vec3(-4.5f + static_cast<float>(i), 0.5f, 0.0f), glm::vec3(0.6f));
		// Three panes one behind the other: neighbours back to front.
		for (int i = 0; i < 3; i++)
			AddMesh(scene, "Pane", BuiltinAssets::Quad, pane, glm::vec3(0.0f, 1.0f, 2.0f + static_cast<float>(i)));
		// A spot light above everything casts the only shadows: one shadow view.
		AddSpotLight(scene, glm::vec3(0.0f, 8.0f, 2.0f), glm::vec3(0.0f, -1.0f, 0.0f), 5.0f, 30.0f, 70.0f, true);
		AddNeutralPostProcess(scene);
		scene.UpdateWorldTransforms();

		SceneRenderer renderer({ .Width = 160, .Height = 96 });
		REQUIRE(renderer.Render(scene));
		const GpuMesh* cube = Renderer::GetContext().GetResources().GetMesh(BuiltinAssets::Cube);
		const GpuMesh* quad = Renderer::GetContext().GetResources().GetMesh(BuiltinAssets::Quad);
		REQUIRE(cube);
		REQUIRE(quad);
		const uint64_t cubeTriangles = cube->Submeshes[0].IndexCount / 3;
		const uint64_t quadTriangles = quad->Submeshes[0].IndexCount / 3;

		// Instanced: depth 1 batch (the materials do not matter), forward 2 (grey, green), transparent 1, and
		// in the spot light's view 1 for the cubes and 1 for the panes (alpha-tested shadows).
		SceneRendererStats stats = renderer.GetStats();
		CHECK(stats.Instancing);
		CHECK(stats.Scene.Visible == 13);
		CHECK(stats.DrawCalls == 4);
		CHECK(stats.ShadowDrawCalls == 2);
		CHECK(stats.Batches == 6);
		CHECK(stats.Instances == 10 + 10 + 3 + 13);
		CHECK(stats.Triangles == cubeTriangles * 30 + quadTriangles * 6);
		CHECK(stats.ShadowedLights == 1);

		// Separate: one draw per instance in every pass, the same instances and triangles.
		settings.SetInstancing(false);
		REQUIRE(renderer.Render(scene));
		stats = renderer.GetStats();
		CHECK_FALSE(stats.Instancing);
		CHECK(stats.DrawCalls == 23);
		CHECK(stats.ShadowDrawCalls == 13);
		CHECK(stats.Batches == 36);
		CHECK(stats.Instances == 36);
		CHECK(stats.Triangles == cubeTriangles * 30 + quadTriangles * 6);
	}

	TEST_CASE("GPU LOD: each view draws the level its camera sees, and the LOD shading tells the levels apart")
	{
		GpuTestScope gpu;
		ScopedRenderSettings settings;
		// A red cube (LOD 0) and a blue cube (LOD 1), both 2 m wide in the same place: a 2 m group.
		Scene scene("LOD Views");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 4.0f), glm::vec3(0.0f));
		Entity group = scene.CreateEntity("Crate");
		Entity near = AddMesh(scene, "Near", BuiltinAssets::Cube, CreateEmissive(glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(0.0f), glm::vec3(2.0f));
		Entity far = AddMesh(scene, "Far", BuiltinAssets::Cube, CreateEmissive(glm::vec3(0.0f, 0.0f, 1.0f)), glm::vec3(0.0f), glm::vec3(2.0f));
		REQUIRE(scene.SetParent(near, group).IsOk());
		REQUIRE(scene.SetParent(far, group).IsOk());
		LODGroupComponent& lod = group.AddComponent<LODGroupComponent>();
		lod.Levels = { { 0.3f, { near.GetUUID() } }, { 0.05f, { far.GetUUID() } } };
		lod.Size = 2.0f;
		AddNeutralPostProcess(scene);

		SceneRenderer renderer({ .Width = 96, .Height = 64 });
		const auto centre = [&](const glm::vec3& eye) {
			scene.FindEntityByName("Camera").GetTransform().Translation = eye;
			const std::optional<Image> image = RenderImage(renderer, scene);
			REQUIRE(image);
			return image->MeanColor(46, 30, 50, 34);
		};
		// 4 m away: 2 / (2 * 4 * tan 30°) = 0.43, LOD 0 (red).
		glm::vec3 color = centre(glm::vec3(0.0f, 0.0f, 4.0f));
		CHECK(color.r > 0.9f);
		CHECK(color.b < 0.1f);
		CHECK(renderer.GetStats().Scene.LODGroups == 1);
		CHECK(renderer.GetStats().Scene.LODHidden == 1);
		// 12 m: 0.14, LOD 1 (blue).
		color = centre(glm::vec3(0.0f, 0.0f, 12.0f));
		CHECK(color.b > 0.9f);
		CHECK(color.r < 0.1f);
		// 60 m: 0.03, culled: the background.
		color = centre(glm::vec3(0.0f, 0.0f, 60.0f));
		CHECK(glm::length(color) < 0.05f);
		CHECK(renderer.GetStats().Scene.LODHidden == 2);
		CHECK(renderer.GetStats().Instances == 0);
		// The bias keeps the detailed level longer.
		RenderSettings biased = Renderer::GetRenderSettings();
		biased.LODBias = 4.0f;
		settings.Set(biased);
		color = centre(glm::vec3(0.0f, 0.0f, 12.0f));
		CHECK(color.r > 0.9f);

		// The LOD Levels shading: level 0 green, level 1 yellow.
		SceneRendererOptions options;
		options.DebugView = RenderDebugView::LODLevel;
		scene.FindEntityByName("Camera").GetTransform().Translation = glm::vec3(0.0f, 0.0f, 4.0f);
		std::optional<Image> image = RenderImage(renderer, scene, options, "LODLevels");
		REQUIRE(image);
		color = image->MeanColor(46, 30, 50, 34);
		CHECK(color.g > color.r + 0.2f);
		lod.ForceLOD = 1;
		image = RenderImage(renderer, scene, options, "LODLevels1");
		REQUIRE(image);
		color = image->MeanColor(46, 30, 50, 34);
		CHECK(color.r > 0.5f);
		CHECK(color.g > 0.5f);
		CHECK(color.b < color.g * 0.5f);
	}

	TEST_CASE("GPU instancing: a game view publishes its statistics")
	{
		GpuTestScope gpu;
		Scene scene("Game Statistics");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 5.0f), glm::vec3(0.0f));
		AddMesh(scene, "Cube", BuiltinAssets::Cube, 0, glm::vec3(0.0f));
		scene.UpdateWorldTransforms();
		Renderer::SetGameStats({});
		SceneRenderer editor({ .Width = 64, .Height = 64 });
		REQUIRE(editor.Render(scene));
		CHECK(Renderer::GetGameStats().Instances == 0);
		SceneRenderer game({ .Width = 64, .Height = 64, .GameView = true });
		REQUIRE(game.Render(scene));
		CHECK(Renderer::GetGameStats().Instances == 2);
		CHECK(Renderer::GetGameStats().FrameIndex == game.GetStats().FrameIndex);
		Renderer::SetGameStats({});
	}
}
