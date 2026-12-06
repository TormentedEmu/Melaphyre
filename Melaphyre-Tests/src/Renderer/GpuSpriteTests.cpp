#include <doctest/doctest.h>

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/Sprite.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Renderer/SceneRendererTestUtils.h"

#include <chrono>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// World-space sprites (Docs/Design/UI.md §4.5, §4.6): exact colours through a neutral post-process,
// pivots and flips, sorting, depth against meshes, 9-slicing, culling and batch counts.

namespace {

	constexpr uint32_t ViewSize = 200; // an orthographic camera of half height 5: 20 pixels per unit

	// A camera on +Z looking down -Z (the 2D setup) and post-processing that keeps colours exact.
	void AddOrthographicCamera(Scene& scene)
	{
		Entity camera = scene.CreateEntity("Camera");
		camera.GetTransform().Translation = glm::vec3(0.0f, 0.0f, 10.0f);
		CameraComponent& component = camera.AddComponent<CameraComponent>();
		component.Projection = ProjectionType::Orthographic;
		component.OrthographicSize = 5.0f;
		component.ClearMode = CameraClearMode::SolidColor;
		component.BackgroundColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		AddNeutralPostProcess(scene);
	}

	// A sprite (memory asset) of a whole point-sampled texture.
	AssetHandle CreateSprite(AssetHandle texture, glm::vec2 textureSize, float pixelsPerUnit = 1.0f, glm::vec2 pivot = glm::vec2(0.5f), glm::vec4 border = glm::vec4(0.0f))
	{
		SpriteSpecification specification;
		specification.Texture = texture;
		specification.TextureSize = textureSize;
		specification.Rect = glm::vec4(0.0f, 0.0f, textureSize.x, textureSize.y);
		specification.Pivot = pivot;
		specification.Border = border;
		specification.PixelsPerUnit = pixelsPerUnit;
		return AssetManager::AddMemoryAsset(CreateRef<Sprite>(specification, "Test Sprite"));
	}

	// Red, green / blue, white: a 2 x 2 image whose quadrants tell orientation apart.
	AssetHandle CreateQuadrantSprite()
	{
		const AssetHandle texture = CreateTexture(2, 2, { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255 });
		return CreateSprite(texture, glm::vec2(2.0f));
	}

	Entity AddSprite(Scene& scene, AssetHandle sprite, const glm::vec3& position, const glm::vec4& color = glm::vec4(1.0f))
	{
		Entity entity = scene.CreateEntity("Sprite");
		entity.GetTransform().Translation = position;
		SpriteRendererComponent& renderer = entity.AddComponent<SpriteRendererComponent>();
		renderer.Sprite = sprite;
		renderer.Color = color;
		return entity;
	}

	glm::uvec3 Rgb(const Image& image, uint32_t x, uint32_t y)
	{
		const glm::vec4 pixel = image.GetPixel(x, y) * 255.0f + 0.5f;
		return glm::uvec3(pixel);
	}

	// The pixel (from the top-left) of a world point on the z = 0 plane.
	glm::uvec2 PixelOf(float x, float y)
	{
		return glm::uvec2(static_cast<uint32_t>(100.0f + x * 20.0f), static_cast<uint32_t>(100.0f - y * 20.0f));
	}

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU sprites: an unlit sprite keeps its colours, its orientation and its pivot")
	{
		GpuTestScope gpu;
		Scene scene("Sprites");
		AddOrthographicCamera(scene);
		AddSprite(scene, CreateQuadrantSprite(), glm::vec3(0.0f));
		SceneRenderer renderer({ .Width = ViewSize, .Height = ViewSize });
		std::optional<Image> image = RenderImage(renderer, scene, {}, "SpriteQuadrants");
		REQUIRE(image);
		// The 2 x 2 unit sprite covers [-1, 1]: the image's top row is at the top.
		CHECK(Rgb(*image, PixelOf(-0.5f, 0.5f).x, PixelOf(-0.5f, 0.5f).y) == glm::uvec3(255, 0, 0));
		CHECK(Rgb(*image, PixelOf(0.5f, 0.5f).x, PixelOf(0.5f, 0.5f).y) == glm::uvec3(0, 255, 0));
		CHECK(Rgb(*image, PixelOf(-0.5f, -0.5f).x, PixelOf(-0.5f, -0.5f).y) == glm::uvec3(0, 0, 255));
		CHECK(Rgb(*image, PixelOf(0.5f, -0.5f).x, PixelOf(0.5f, -0.5f).y) == glm::uvec3(255, 255, 255));
		CHECK(Rgb(*image, PixelOf(1.5f, 0.0f).x, PixelOf(1.5f, 0.0f).y) == glm::uvec3(0, 0, 0));
		CHECK(renderer.GetStats().Renderer2D.Sprites == 1);
		CHECK(renderer.GetStats().Renderer2D.SpriteBatches == 1);

		// FlipX mirrors about the pivot: red moves to the right.
		scene.FindEntityByName("Sprite").GetComponent<SpriteRendererComponent>().FlipX = true;
		image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(Rgb(*image, PixelOf(0.5f, 0.5f).x, PixelOf(0.5f, 0.5f).y) == glm::uvec3(255, 0, 0));
		CHECK(Rgb(*image, PixelOf(-0.5f, -0.5f).x, PixelOf(-0.5f, -0.5f).y) == glm::uvec3(255, 255, 255));

		// A pivot at the bottom-left corner puts the sprite above and right of the entity.
		scene.DestroyEntity(scene.FindEntityByName("Sprite"));
		const AssetHandle corner = CreateSprite(CreateTexture(1, 1, { 255, 255, 255, 255 }), glm::vec2(1.0f), 1.0f, glm::vec2(0.0f, 1.0f));
		AddSprite(scene, corner, glm::vec3(0.0f));
		image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(Rgb(*image, PixelOf(0.5f, 0.5f).x, PixelOf(0.5f, 0.5f).y) == glm::uvec3(255, 255, 255));
		CHECK(Rgb(*image, PixelOf(-0.5f, 0.5f).x, PixelOf(-0.5f, 0.5f).y) == glm::uvec3(0, 0, 0));
		CHECK(Rgb(*image, PixelOf(0.5f, -0.5f).x, PixelOf(0.5f, -0.5f).y) == glm::uvec3(0, 0, 0));
	}

	TEST_CASE("GPU sprites: tints blend with straight alpha in linear light")
	{
		GpuTestScope gpu;
		Scene scene("Tint");
		AddOrthographicCamera(scene);
		AddSprite(scene, BuiltinAssets::Square, glm::vec3(0.0f), glm::vec4(1.0f, 0.0f, 0.0f, 0.5f));
		SceneRenderer renderer({ .Width = ViewSize, .Height = ViewSize });
		std::optional<Image> image = RenderImage(renderer, scene);
		REQUIRE(image);
		// Half of linear red over black is 0.5 linear: 188 once encoded as sRGB.
		const glm::uvec3 pixel = Rgb(*image, 100, 100);
		CHECK(pixel.x >= 186);
		CHECK(pixel.x <= 190);
		CHECK(pixel.y == 0);
	}

	TEST_CASE("GPU sprites: layers, orders and depth decide what is in front")
	{
		GpuTestScope gpu;
		Scene scene("Sorting");
		AddOrthographicCamera(scene);
		const glm::uvec2 centre = PixelOf(0.0f, 0.0f);
		// Hierarchy order would draw blue last; its lower layer puts it below red.
		Entity red = AddSprite(scene, BuiltinAssets::Square, glm::vec3(0.0f), glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
		Entity blue = AddSprite(scene, BuiltinAssets::Square, glm::vec3(0.0f, 0.0f, 1.0f), glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
		red.GetComponent<SpriteRendererComponent>().SortingLayer = 2;
		blue.GetComponent<SpriteRendererComponent>().SortingLayer = 1;
		SceneRenderer renderer({ .Width = ViewSize, .Height = ViewSize });
		std::optional<Image> image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(Rgb(*image, centre.x, centre.y) == glm::uvec3(255, 0, 0));

		// Same layer: the higher order wins.
		red.GetComponent<SpriteRendererComponent>().SortingLayer = 1;
		red.GetComponent<SpriteRendererComponent>().OrderInLayer = -1;
		image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(Rgb(*image, centre.x, centre.y) == glm::uvec3(0, 0, 255));

		// Same layer and order: back to front, so the sprite nearer the camera (blue, z = 1) is on top
		// even when it comes first in the hierarchy.
		red.GetComponent<SpriteRendererComponent>().OrderInLayer = 0;
		REQUIRE(scene.SetSiblingIndex(blue, 0).IsOk());
		image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(Rgb(*image, centre.x, centre.y) == glm::uvec3(0, 0, 255));
	}

	TEST_CASE("GPU sprites: opaque meshes in front hide them, meshes behind do not")
	{
		GpuTestScope gpu;
		Scene scene("Depth");
		AddOrthographicCamera(scene);
		MaterialProperties emissive;
		emissive.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		emissive.Emissive = glm::vec3(0.0f, 1.0f, 0.0f);
		const AssetHandle green = CreateMaterial(emissive);
		AddMesh(scene, "Front", BuiltinAssets::Cube, green, glm::vec3(-2.0f, 0.0f, 2.0f));
		AddMesh(scene, "Back", BuiltinAssets::Cube, green, glm::vec3(2.0f, 0.0f, -2.0f));
		AddSprite(scene, BuiltinAssets::Square, glm::vec3(-2.0f, 0.0f, 0.0f), glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
		AddSprite(scene, BuiltinAssets::Square, glm::vec3(2.0f, 0.0f, 0.0f), glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
		SceneRenderer renderer({ .Width = ViewSize, .Height = ViewSize });
		std::optional<Image> image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(image->GetPixel(PixelOf(-2.0f, 0.0f).x, PixelOf(-2.0f, 0.0f).y).g > 0.9f);
		CHECK(image->GetPixel(PixelOf(-2.0f, 0.0f).x, PixelOf(-2.0f, 0.0f).y).r < 0.1f);
		CHECK(Rgb(*image, PixelOf(2.0f, 0.0f).x, PixelOf(2.0f, 0.0f).y) == glm::uvec3(255, 0, 0));
	}

	TEST_CASE("GPU sprites: sliced sprites keep their corners at any size")
	{
		GpuTestScope gpu;
		Scene scene("Sliced");
		AddOrthographicCamera(scene);
		// 3 x 3 pixels: a red border around a white centre, one pixel of border per side.
		std::vector<uint8_t> pixels;
		for (int i = 0; i < 9; i++)
		{
			const bool centre = i == 4;
			pixels.insert(pixels.end(), { 255, static_cast<uint8_t>(centre ? 255 : 0), static_cast<uint8_t>(centre ? 255 : 0), 255 });
		}
		const AssetHandle sprite = CreateSprite(CreateTexture(3, 3, pixels), glm::vec2(3.0f), 1.0f, glm::vec2(0.5f), glm::vec4(1.0f));
		Entity entity = AddSprite(scene, sprite, glm::vec3(0.0f));
		SpriteRendererComponent& renderer = entity.GetComponent<SpriteRendererComponent>();
		renderer.DrawMode = SpriteDrawMode::Sliced;
		renderer.Size = glm::vec2(6.0f, 4.0f);
		SceneRenderer sceneRenderer({ .Width = ViewSize, .Height = ViewSize });
		std::optional<Image> image = RenderImage(sceneRenderer, scene, {}, "SpriteSliced");
		REQUIRE(image);
		CHECK(sceneRenderer.GetStats().Renderer2D.SpriteQuads == 9);
		// The 1-unit border stays 1 unit (20 pixels) wide on a 6 x 4 sprite.
		CHECK(Rgb(*image, PixelOf(-2.5f, 0.0f).x, PixelOf(-2.5f, 0.0f).y) == glm::uvec3(255, 0, 0));
		CHECK(Rgb(*image, PixelOf(-1.5f, 0.0f).x, PixelOf(-1.5f, 0.0f).y) == glm::uvec3(255, 255, 255));
		CHECK(Rgb(*image, PixelOf(0.0f, 1.5f).x, PixelOf(0.0f, 1.5f).y) == glm::uvec3(255, 0, 0));
		CHECK(Rgb(*image, PixelOf(2.5f, -1.5f).x, PixelOf(2.5f, -1.5f).y) == glm::uvec3(255, 0, 0));
		CHECK(Rgb(*image, PixelOf(3.5f, 0.0f).x, PixelOf(3.5f, 0.0f).y) == glm::uvec3(0, 0, 0));
	}

	TEST_CASE("GPU sprites: sprites out of view are culled and missing textures draw white")
	{
		GpuTestScope gpu;
		Scene scene("Culling");
		AddOrthographicCamera(scene);
		AddSprite(scene, BuiltinAssets::Square, glm::vec3(50.0f, 0.0f, 0.0f));
		const AssetHandle orphan = CreateSprite(AssetHandle(987654321), glm::vec2(1.0f));
		AddSprite(scene, orphan, glm::vec3(0.0f));
		AddSprite(scene, BuiltinAssets::Square, glm::vec3(1.0f, 0.0f, 0.0f), glm::vec4(0.0f));
		SceneRenderer renderer({ .Width = ViewSize, .Height = ViewSize });
		std::optional<Image> image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(renderer.GetStats().Renderer2D.CulledSprites == 1);
		CHECK(renderer.GetStats().Renderer2D.Sprites == 1); // the transparent one is skipped too
		CHECK(Rgb(*image, 100, 100) == glm::uvec3(255, 255, 255));
	}

	TEST_CASE("GPU sprites: ten thousand sprites of four textures draw in four batches")
	{
		GpuTestScope gpu;
		Scene scene("Batching");
		AddOrthographicCamera(scene);
		std::vector<AssetHandle> sprites;
		for (uint8_t i = 0; i < 4; i++)
			sprites.push_back(CreateSprite(CreateTexture(1, 1, { static_cast<uint8_t>(60 * i), 128, 255, 255 }), glm::vec2(1.0f), 10.0f));
		// Interleaved in the hierarchy, all at z = 0 in one layer: ties sort by texture.
		constexpr uint32_t Count = 10000;
		std::vector<Entity> entities;
		for (uint32_t i = 0; i < Count; i++)
		{
			const float x = static_cast<float>(i % 100) * 0.09f - 4.5f;
			const float y = static_cast<float>(i / 100) * 0.09f - 4.5f;
			entities.push_back(AddSprite(scene, sprites[i % 4], glm::vec3(x, y, 0.0f)));
		}
		SceneRenderer renderer({ .Width = 400, .Height = 400 });
		const auto measure = [&]() {
			REQUIRE(RenderImage(renderer, scene));
			constexpr int Frames = 10;
			const auto start = std::chrono::steady_clock::now();
			for (int frame = 0; frame < Frames; frame++)
				REQUIRE(renderer.Render(scene));
			REQUIRE(renderer.ReadPixels());
			return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / Frames;
		};
		const double batched = measure();
		CHECK(renderer.GetStats().Renderer2D.Sprites == Count);
		CHECK(renderer.GetStats().Renderer2D.SpriteBatches == 4);

		// Orders that alternate with the textures force a batch per sprite: sorting beats batching.
		for (uint32_t i = 0; i < Count; i++)
			entities[i].GetComponent<SpriteRendererComponent>().OrderInLayer = static_cast<int32_t>(i);
		const double unbatched = measure();
		CHECK(renderer.GetStats().Renderer2D.SpriteBatches == Count);
		MESSAGE(fmt::format("{} sprites per frame (whole SceneRenderer frame, CPU + GPU, validation on): {:.2f} ms in 4 batches, {:.2f} ms in {} batches", Count, batched, unbatched, Count));
	}
}
