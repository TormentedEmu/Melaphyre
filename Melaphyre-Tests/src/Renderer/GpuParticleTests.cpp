#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Particles/ParticleSceneSystem.h"
#include "Melaphyre/Particles/ParticleSimulation.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Renderer/SceneRendererTestUtils.h"

#include <glm/gtc/matrix_transform.hpp>
#include <stb_image_write.h>

#include <cstdint>
#include <filesystem>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// Particles in the SceneRenderer (Docs/Design/Particles.md §6): exact colours through a neutral
// post-process, alpha and additive blending, depth against meshes without depth writes, per-emitter
// sorting, stretched and horizontal billboards, and texture sheet frames.

namespace {

	constexpr uint32_t ViewSize = 200; // an orthographic camera of half height 5: 20 pixels per unit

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

	// A world-space emitter of white squares that only emits when told to.
	Entity AddEmitter(Scene& scene, const glm::vec4& color, ParticleBlendMode blend, float size)
	{
		Entity entity = scene.CreateEntity("Emitter");
		ParticleSystemComponent& particles = entity.AddComponent<ParticleSystemComponent>();
		particles.Texture = BuiltinAssets::White;
		particles.SimulationSpace = ParticleSimulationSpace::World;
		particles.Shape = ParticleShape::Point;
		particles.RateOverTime = 0.0f;
		particles.StartSpeed = glm::vec2(0.0f);
		particles.StartLifetime = glm::vec2(100.0f);
		particles.StartSize = glm::vec2(size);
		particles.StartColor = color;
		particles.BlendMode = blend;
		return entity;
	}

	void EmitAt(Entity emitter, const glm::vec3& position)
	{
		ParticleSimulation& simulation = ParticleSceneSystem::EnsureSimulation(emitter);
		REQUIRE(simulation.Emit(emitter.GetComponent<ParticleSystemComponent>(), glm::translate(glm::mat4(1.0f), position), 1) == 1);
	}

	glm::uvec3 Rgb(const Image& image, float x, float y)
	{
		const uint32_t px = static_cast<uint32_t>(100.0f + x * 20.0f);
		const uint32_t py = static_cast<uint32_t>(100.0f - y * 20.0f);
		const glm::vec4 pixel = image.GetPixel(px, py) * 255.0f + 0.5f;
		return glm::uvec3(pixel);
	}

	void AppendBytes(void* context, void* data, int size)
	{
		auto& bytes = *static_cast<std::vector<uint8_t>*>(context);
		const uint8_t* begin = static_cast<const uint8_t*>(data);
		bytes.insert(bytes.end(), begin, begin + size);
	}

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU particles: alpha particles blend in linear light, additive ones add up")
	{
		GpuTestScope gpu;
		Scene scene("Blending");
		AddOrthographicCamera(scene);
		Entity half = AddEmitter(scene, glm::vec4(1.0f, 0.0f, 0.0f, 0.5f), ParticleBlendMode::Alpha, 2.0f);
		EmitAt(half, glm::vec3(0.0f));
		SceneRenderer renderer({ .Width = ViewSize, .Height = ViewSize });
		std::optional<Image> image = RenderImage(renderer, scene, {}, "ParticlesAlpha");
		REQUIRE(image);
		// Half of linear red over black is 0.5 linear: 188 once encoded as sRGB.
		const glm::uvec3 centre = Rgb(*image, 0.0f, 0.0f);
		CHECK(centre.x >= 186);
		CHECK(centre.x <= 190);
		CHECK(centre.y == 0);
		CHECK(Rgb(*image, 1.5f, 0.0f) == glm::uvec3(0));
		CHECK(renderer.GetStats().Particles.Systems == 1);
		CHECK(renderer.GetStats().Particles.Particles == 1);
		CHECK(renderer.GetStats().Particles.Draws == 1);

		scene.DestroyEntity(half);
		Entity red = AddEmitter(scene, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f), ParticleBlendMode::Additive, 2.0f);
		Entity green = AddEmitter(scene, glm::vec4(0.0f, 1.0f, 0.0f, 1.0f), ParticleBlendMode::Additive, 2.0f);
		EmitAt(red, glm::vec3(-0.5f, 0.0f, 0.0f));
		EmitAt(green, glm::vec3(0.5f, 0.0f, 0.0f));
		image = RenderImage(renderer, scene, {}, "ParticlesAdditive");
		REQUIRE(image);
		CHECK(Rgb(*image, 0.0f, 0.0f) == glm::uvec3(255, 255, 0));
		CHECK(Rgb(*image, -1.2f, 0.0f) == glm::uvec3(255, 0, 0));
		CHECK(Rgb(*image, 1.2f, 0.0f) == glm::uvec3(0, 255, 0));
		CHECK(renderer.GetStats().Particles.Draws == 2);

		// Intensity is an HDR multiplier: a quarter-alpha additive white particle at 4 adds full white.
		ParticleSystemComponent& glow = red.GetComponent<ParticleSystemComponent>();
		glow.Intensity = 4.0f;
		scene.DestroyEntity(green);
		ParticleSceneSystem::EnsureSimulation(red).Clear();
		glow.StartColor = glm::vec4(1.0f, 1.0f, 1.0f, 0.25f);
		EmitAt(red, glm::vec3(0.0f));
		image = RenderImage(renderer, scene, {}, "ParticlesIntensity");
		REQUIRE(image);
		CHECK(Rgb(*image, 0.0f, 0.0f) == glm::uvec3(255, 255, 255));
	}

	TEST_CASE("GPU particles: opaque meshes hide them, they write no depth, blended ones sort back to front")
	{
		GpuTestScope gpu;
		Scene scene("Depth");
		AddOrthographicCamera(scene);
		// An opaque box in front of the particles' left half (closer to the camera at z = 10).
		const AssetHandle material = CreateMaterial(glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
		AddMesh(scene, "Box", BuiltinAssets::Cube, material, glm::vec3(-2.0f, 0.0f, 3.0f), glm::vec3(4.0f, 6.0f, 1.0f));
		Entity emitter = AddEmitter(scene, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f), ParticleBlendMode::Alpha, 3.0f);
		EmitAt(emitter, glm::vec3(0.0f));
		SceneRenderer renderer({ .Width = ViewSize, .Height = ViewSize });
		std::optional<Image> image = RenderImage(renderer, scene, {}, "ParticlesDepth");
		REQUIRE(image);
		CHECK(Rgb(*image, -1.0f, 0.0f).x < 20);
		CHECK(Rgb(*image, 1.0f, 0.0f) == glm::uvec3(255, 0, 0));
		scene.DestroyEntity(scene.FindEntityByName("Box"));

		// Emission order (YoungestInFront): the near red particle draws first, the far blue one after it.
		// Without depth writes blue still covers red.
		ParticleSceneSystem::EnsureSimulation(emitter).Clear();
		ParticleSystemComponent& particles = emitter.GetComponent<ParticleSystemComponent>();
		particles.SortMode = ParticleSortMode::YoungestInFront;
		EmitAt(emitter, glm::vec3(0.0f, 0.0f, 1.0f));
		particles.StartColor = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
		EmitAt(emitter, glm::vec3(0.0f, 0.0f, -1.0f));
		image = RenderImage(renderer, scene, {}, "ParticlesNoDepthWrite");
		REQUIRE(image);
		CHECK(Rgb(*image, 0.0f, 0.0f) == glm::uvec3(0, 0, 255));

		// Back to front: the far blue particle first, the near red one on top.
		particles.SortMode = ParticleSortMode::ByDistance;
		image = RenderImage(renderer, scene, {}, "ParticlesSorted");
		REQUIRE(image);
		CHECK(Rgb(*image, 0.0f, 0.0f) == glm::uvec3(255, 0, 0));
		// Oldest in front: the reverse of emission order puts the first (red) particle last.
		particles.SortMode = ParticleSortMode::OldestInFront;
		image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(Rgb(*image, 0.0f, 0.0f) == glm::uvec3(255, 0, 0));
	}

	TEST_CASE("GPU particles: stretched billboards follow the velocity, horizontal ones lie flat")
	{
		GpuTestScope gpu;
		Scene scene("Modes");
		AddOrthographicCamera(scene);
		Entity emitter = AddEmitter(scene, glm::vec4(1.0f), ParticleBlendMode::Alpha, 0.5f);
		ParticleSystemComponent& particles = emitter.GetComponent<ParticleSystemComponent>();
		particles.RenderMode = ParticleRenderMode::StretchedBillboard;
		particles.LengthScale = 1.0f;
		particles.SpeedScale = 1.0f;
		particles.VelocityOverLifetimeEnabled = true;
		particles.VelocityOverLifetimeLinear = glm::vec3(5.0f, 0.0f, 0.0f);
		particles.VelocityOverLifetimeSpace = ParticleSimulationSpace::World;
		EmitAt(emitter, glm::vec3(2.0f, 0.0f, 0.0f));
		// The simulation reports the linear velocity of its last step.
		ParticleSceneSystem::EnsureSimulation(emitter).Update(particles, glm::mat4(1.0f), glm::vec3(0.0f), 0.0f);
		SceneRenderer renderer({ .Width = ViewSize, .Height = ViewSize });
		std::optional<Image> image = RenderImage(renderer, scene, {}, "ParticlesStretched");
		REQUIRE(image);
		// Head at x = 2, tail 0.5 x 1 + 5 x 1 = 5.5 units behind it, 0.5 wide.
		CHECK(Rgb(*image, -2.5f, 0.0f) == glm::uvec3(255));
		CHECK(Rgb(*image, 1.8f, 0.0f) == glm::uvec3(255));
		CHECK(Rgb(*image, 2.4f, 0.0f) == glm::uvec3(0));
		CHECK(Rgb(*image, -3.8f, 0.0f) == glm::uvec3(0));
		CHECK(Rgb(*image, 0.0f, 0.5f) == glm::uvec3(0));

		// A horizontal billboard faces +Y: seen edge-on from the side, it covers nothing.
		particles.RenderMode = ParticleRenderMode::HorizontalBillboard;
		particles.StartSize = glm::vec2(3.0f);
		ParticleSceneSystem::EnsureSimulation(emitter).Clear();
		EmitAt(emitter, glm::vec3(0.0f));
		image = RenderImage(renderer, scene, {}, "ParticlesHorizontal");
		REQUIRE(image);
		CHECK(image->CountBrighterThan(0.1f) == 0);
		particles.RenderMode = ParticleRenderMode::VerticalBillboard;
		image = RenderImage(renderer, scene, {}, "ParticlesVertical");
		REQUIRE(image);
		CHECK(Rgb(*image, 1.0f, 1.0f) == glm::uvec3(255));
	}

	TEST_CASE("GPU particles: texture sheet frames are the texture's grid sprites")
	{
		GpuTestScope gpu;
		TestProject project;
		// A 2 x 1 sheet: a red cell, then a green one, point-sampled.
		const std::vector<uint8_t> pixels = { 255, 0, 0, 255, 0, 255, 0, 255 };
		std::vector<uint8_t> png;
		REQUIRE(stbi_write_png_to_func(AppendBytes, &png, 2, 1, 4, pixels.data(), 8) != 0);
		std::filesystem::create_directories(project.GetPath("Assets"));
		REQUIRE(FileSystem::WriteBinary(project.GetPath("Assets/Sheet.png"), png).IsOk());
		project.WriteText("Assets/Sheet.png.meta", "FileVersion: 1\nHandle: 9300\nType: Texture2D\nImporter:\n  Name: Texture\n  Version: 2\nSettings:\n  Filter: Point\n  GenerateMipmaps: false\n  SpriteMode: Grid\n  GridCellWidth: 1\n  GridCellHeight: 1\nSubAssets: []\n");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		AssetManager::SetActive(manager);
		REQUIRE(ParticleRenderer::FindSheetFrames(AssetHandle(9300)) == std::vector<glm::vec4>{ { 0.0f, 0.0f, 0.5f, 1.0f }, { 0.5f, 0.0f, 1.0f, 1.0f } });
		// Textures without sprites are one frame of their whole image.
		CHECK(ParticleRenderer::FindSheetFrames(BuiltinAssets::White) == std::vector<glm::vec4>{ { 0.0f, 0.0f, 1.0f, 1.0f } });
		{
			Scene scene("Sheet");
			AddOrthographicCamera(scene);
			Entity emitter = AddEmitter(scene, glm::vec4(1.0f), ParticleBlendMode::Alpha, 2.0f);
			ParticleSystemComponent& particles = emitter.GetComponent<ParticleSystemComponent>();
			particles.Texture = AssetHandle(9300);
			particles.TextureSheetEnabled = true;
			particles.TextureSheetStartFrame = 1;
			EmitAt(emitter, glm::vec3(0.0f));
			SceneRenderer renderer({ .Width = ViewSize, .Height = ViewSize });
			std::optional<Image> image = RenderImage(renderer, scene, {}, "ParticlesSheet");
			REQUIRE(image);
			CHECK(Rgb(*image, 0.0f, 0.0f) == glm::uvec3(0, 255, 0));
			REQUIRE(renderer.GetParticleRenderer());
			REQUIRE(renderer.GetParticleRenderer()->GetInstances().size() == 1);
			CHECK(renderer.GetParticleRenderer()->GetInstances()[0].UV0 == 32768u);
			CHECK(renderer.GetParticleRenderer()->GetInstances()[0].UV1 == 0xFFFFFFFFu);

			particles.TextureSheetStartFrame = 0;
			particles.TextureSheetFrameCount = 1;
			image = RenderImage(renderer, scene);
			REQUIRE(image);
			CHECK(Rgb(*image, 0.0f, 0.0f) == glm::uvec3(255, 0, 0));
			// Without the module the whole sheet is the image.
			particles.TextureSheetEnabled = false;
			image = RenderImage(renderer, scene);
			REQUIRE(image);
			CHECK(Rgb(*image, -0.5f, 0.0f) == glm::uvec3(255, 0, 0));
			CHECK(Rgb(*image, 0.5f, 0.0f) == glm::uvec3(0, 255, 0));
		}
		AssetManager::SetActive(nullptr);
	}

	TEST_CASE("GPU particles: local systems follow their entity, culled ones are not drawn")
	{
		GpuTestScope gpu;
		Scene scene("Local");
		AddOrthographicCamera(scene);
		Entity emitter = AddEmitter(scene, glm::vec4(1.0f), ParticleBlendMode::Alpha, 1.0f);
		emitter.GetComponent<ParticleSystemComponent>().SimulationSpace = ParticleSimulationSpace::Local;
		EmitAt(emitter, glm::vec3(0.0f));
		emitter.GetTransform().Translation = glm::vec3(2.0f, 0.0f, 0.0f);
		SceneRenderer renderer({ .Width = ViewSize, .Height = ViewSize });
		std::optional<Image> image = RenderImage(renderer, scene, {}, "ParticlesLocal");
		REQUIRE(image);
		CHECK(Rgb(*image, 2.0f, 0.0f) == glm::uvec3(255));
		CHECK(Rgb(*image, 0.0f, 0.0f) == glm::uvec3(0));

		emitter.GetTransform().Translation = glm::vec3(40.0f, 0.0f, 0.0f);
		image = RenderImage(renderer, scene);
		REQUIRE(image);
		CHECK(renderer.GetStats().Particles.CulledSystems == 1);
		CHECK(renderer.GetStats().Particles.Draws == 0);
	}
}
