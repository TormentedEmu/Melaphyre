#include <doctest/doctest.h>

#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Renderer/InstanceBatching.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/RenderScene.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Renderer/SceneRendererTestUtils.h"

#include <glm/gtc/matrix_transform.hpp>

#include <chrono>
#include <cstdint>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// Opt-in benchmarks of scenes with many repeated meshes (Docs/Design/Instancing.md §7): run a Release build
// with Melaphyre-Tests --no-skip --test-case="Instancing benchmark*" (the GPU one also needs
// --test-suite=GPU). They print timings and assert only what they built, never a duration.

namespace {

	using Clock = std::chrono::steady_clock;

	double Milliseconds(Clock::duration duration)
	{
		return std::chrono::duration<double, std::milli>(duration).count();
	}

	// One cube mesh and one material for every renderer, without a GPU.
	class BenchmarkResources final : public IRenderResourceProvider
	{
	public:
		BenchmarkResources()
		{
			m_Mesh.Bounds = AABB(glm::vec3(-0.5f), glm::vec3(0.5f));
			m_Mesh.Generation = 1;
			GpuSubmesh& submesh = m_Mesh.Submeshes.emplace_back();
			submesh.IndexCount = 36;
			submesh.Bounds = m_Mesh.Bounds;
			m_Material.Generation = 2;
		}

		const GpuMesh* GetMesh(AssetHandle) override { return &m_Mesh; }
		const GpuMaterial* GetMaterial(AssetHandle) override { return &m_Material; }
	private:
		GpuMesh m_Mesh;
		GpuMaterial m_Material;
	};

	// `count` static cubes in a square grid two metres apart, a camera above them that sees them all.
	void BuildField(Scene& scene, uint32_t count)
	{
		const uint32_t side = static_cast<uint32_t>(std::ceil(std::sqrt(static_cast<double>(count))));
		const float half = static_cast<float>(side - 1);
		for (uint32_t i = 0; i < count; i++)
		{
			Entity entity = scene.CreateEntity("Cube");
			entity.GetTransform().Translation = glm::vec3(2.0f * static_cast<float>(i % side) - half, 0.5f, 2.0f * static_cast<float>(i / side) - half);
			entity.AddComponent<MeshRendererComponent>().Mesh = BuiltinAssets::Cube;
		}
	}

	RenderCamera FieldCamera(uint32_t count, float aspect)
	{
		const float extent = std::sqrt(static_cast<float>(count));
		const glm::vec3 eye(0.0f, 1.1f * extent, 1.3f * extent);
		return RenderCamera::Perspective(glm::lookAtRH(eye, glm::vec3(0.0f, 0.0f, -0.4f * extent), glm::vec3(0.0f, 1.0f, 0.0f)), glm::radians(60.0f), aspect, 0.1f, 4.0f * extent);
	}

}

TEST_SUITE("Renderer")
{
	TEST_CASE("Instancing benchmark: world transforms, extraction and batching of 50,000 cubes" * doctest::skip())
	{
		constexpr uint32_t Count = 50000;
		constexpr int Frames = 30;
		Scene scene("Benchmark");
		BuildField(scene, Count);
		BenchmarkResources resources;
		RenderScene renderScene;
		InstanceBatcher batcher;
		const RenderCamera camera = FieldCamera(Count, 16.0f / 9.0f);

		double transforms = 0.0;
		double extraction = 0.0;
		double batching = 0.0;
		for (int frame = 0; frame < Frames; frame++)
		{
			const Clock::time_point start = Clock::now();
			scene.UpdateWorldTransforms();
			const Clock::time_point updated = Clock::now();
			renderScene.Extract(scene, camera, resources, RenderSceneSettings());
			const Clock::time_point extracted = Clock::now();
			const std::span<const DrawItem> items = renderScene.GetDrawItems();
			batcher.Begin(items, true);
			batcher.BuildDepth(items, renderScene.GetOpaqueFrontToBack());
			batcher.BuildForward(items, renderScene.GetOpaqueFrontToBack());
			batcher.BuildTransparent(items, renderScene.GetTransparentBackToFront(), {});
			const Clock::time_point batched = Clock::now();
			transforms += Milliseconds(updated - start);
			extraction += Milliseconds(extracted - updated);
			batching += Milliseconds(batched - extracted);
		}
		MESSAGE(Count << " cubes per frame: world transforms " << transforms / Frames << " ms, extraction " << extraction / Frames << " ms, batching " << batching / Frames << " ms");
		CHECK(renderScene.GetStats().Renderables == Count);
		CHECK(batcher.GetForwardBatches().size() == 1);
	}
}

TEST_SUITE("GPU")
{
	TEST_CASE("Instancing benchmark: whole frames of 50,000 cubes with and without instancing" * doctest::skip())
	{
		GpuTestScope gpu;
		ScopedRenderSettings settings;
		constexpr uint32_t Count = 50000;
		constexpr int Frames = 20;
		Scene scene("Benchmark");
		BuildField(scene, Count);
		AddDirectionalLight(scene, glm::vec3(-0.4f, -1.0f, -0.3f), 2.0f, true);
		scene.UpdateWorldTransforms();
		SceneRenderer renderer({ .Width = 1280, .Height = 720 });
		const RenderCamera camera = FieldCamera(Count, 1280.0f / 720.0f);
		for (const bool instancing : { true, false })
		{
			settings.SetInstancing(instancing);
			REQUIRE(renderer.Render(scene, camera)); // pipelines and uploads
			gpu.GetDevice().WaitIdle();
			const Clock::time_point start = Clock::now();
			for (int frame = 0; frame < Frames; frame++)
				REQUIRE(renderer.Render(scene, camera));
			gpu.GetDevice().WaitIdle();
			MESSAGE(Count << " cubes, instancing " << (instancing ? "on" : "off") << " (whole SceneRenderer frame, CPU + GPU, validation on): " << Milliseconds(Clock::now() - start) / Frames << " ms, "
						  << renderer.GetStats().Batches << " batches, " << renderer.GetStats().ShadowDrawCalls << " shadow draws");
			CHECK(renderer.GetStats().Instances >= Count);
		}
	}
}
