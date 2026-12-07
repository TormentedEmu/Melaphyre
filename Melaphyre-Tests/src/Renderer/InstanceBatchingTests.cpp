#include <doctest/doctest.h>

#include "Melaphyre/Renderer/InstanceBatching.h"
#include "Melaphyre/Renderer/RadixSort.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <random>
#include <vector>

using namespace Melaphyre;

// CPU tests of instanced-draw batching (Docs/Design/Instancing.md §4): keys, the order of batches and
// instances, transparent runs, shadow views and the outline. The GPU tests check the images.

namespace {

	GpuMesh MakeMesh(uint64_t generation, uint32_t submeshes = 1)
	{
		GpuMesh mesh;
		mesh.Generation = generation;
		for (uint32_t i = 0; i < submeshes; i++)
		{
			GpuSubmesh& submesh = mesh.Submeshes.emplace_back();
			submesh.IndexCount = 36;
			submesh.IndexOffset = 36 * i;
		}
		return mesh;
	}

	GpuMaterial MakeMaterial(uint64_t generation, MaterialAlphaMode mode = MaterialAlphaMode::Opaque, bool doubleSided = false)
	{
		GpuMaterial material;
		material.Generation = generation;
		material.AlphaMode = mode;
		material.DoubleSided = doubleSided;
		return material;
	}

	DrawItem MakeItem(const GpuMesh& mesh, const GpuMaterial& material, const glm::vec3& position, float viewDepth = 0.0f, uint32_t submesh = 0)
	{
		DrawItem item;
		item.Mesh = &mesh;
		item.Material = &material;
		item.Submesh = submesh;
		item.World = glm::translate(glm::mat4(1.0f), position);
		item.WorldBounds = AABB(position - glm::vec3(0.5f), position + glm::vec3(0.5f));
		item.ViewDepth = viewDepth;
		item.Visible = true;
		return item;
	}

	std::vector<uint32_t> AllIndices(size_t count)
	{
		std::vector<uint32_t> indices(count);
		for (uint32_t i = 0; i < count; i++)
			indices[i] = i;
		return indices;
	}

	// The items of a batch, in instance order.
	std::vector<uint32_t> InstancesOf(const InstanceBatcher& batcher, const DrawBatch& batch)
	{
		const std::span<const uint32_t> indices = batcher.GetInstanceIndices().subspan(batch.FirstInstance, batch.InstanceCount);
		return std::vector<uint32_t>(indices.begin(), indices.end());
	}

}

TEST_CASE("Instance batching: the radix sort orders keys and keeps equal keys in order")
{
	std::mt19937_64 random(7);
	std::vector<uint64_t> keys(5000);
	std::vector<uint32_t> values(keys.size());
	for (uint32_t i = 0; i < keys.size(); i++)
	{
		// Few distinct keys spread over every byte, so ties are common and every pass runs.
		keys[i] = (random() % 37) * 0x0101010101010101ull;
		values[i] = i;
	}
	std::vector<std::pair<uint64_t, uint32_t>> expected;
	for (uint32_t i = 0; i < keys.size(); i++)
		expected.emplace_back(keys[i], values[i]);
	std::stable_sort(expected.begin(), expected.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

	std::vector<uint64_t> keyScratch;
	std::vector<uint32_t> valueScratch;
	RadixSortByKey(keys, values, keyScratch, valueScratch);
	bool same = true;
	for (size_t i = 0; i < expected.size(); i++)
		same = same && keys[i] == expected[i].first && values[i] == expected[i].second;
	CHECK(same);

	// Empty and single-element inputs are left alone.
	std::vector<uint64_t> none;
	std::vector<uint32_t> noValues;
	RadixSortByKey(none, noValues, keyScratch, valueScratch);
	CHECK(none.empty());
}

TEST_CASE("Instance batching: sortable float bits keep the order of floats")
{
	const float values[] = { -1e30f, -2.5f, -0.0f, 0.0f, 1e-20f, 0.5f, 3.0f, 1e30f };
	for (size_t i = 1; i < std::size(values); i++)
	{
		INFO(values[i - 1] << " < " << values[i]);
		CHECK(SortableFloatBits(values[i - 1]) <= SortableFloatBits(values[i]));
	}
	CHECK(SortableFloatBits(-1.0f) < SortableFloatBits(1.0f));
}

TEST_CASE("Instance batching: what may share an instanced draw in each pass")
{
	const GpuMesh cube = MakeMesh(1, 2);
	const GpuMesh sphere = MakeMesh(2);
	const GpuMaterial red = MakeMaterial(10);
	const GpuMaterial blue = MakeMaterial(11);
	const GpuMaterial redTwoSided = MakeMaterial(12, MaterialAlphaMode::Opaque, true);
	const GpuMaterial leaves = MakeMaterial(13, MaterialAlphaMode::Mask);
	const GpuMaterial moreLeaves = MakeMaterial(14, MaterialAlphaMode::Mask);
	const GpuMaterial glass = MakeMaterial(15, MaterialAlphaMode::Blend);

	const DrawItem a = MakeItem(cube, red, glm::vec3(0.0f));
	const DrawItem b = MakeItem(cube, blue, glm::vec3(1.0f));
	for (const BatchPass pass : { BatchPass::Depth, BatchPass::Forward, BatchPass::Shadow, BatchPass::Outline })
	{
		CHECK(CanShareBatch(a, MakeItem(cube, red, glm::vec3(5.0f)), pass));
		CHECK_FALSE(CanShareBatch(a, MakeItem(sphere, red, glm::vec3(0.0f)), pass));
		CHECK_FALSE(CanShareBatch(a, MakeItem(cube, red, glm::vec3(0.0f), 0.0f, 1), pass)); // another submesh
	}

	// Opaque depth and shadow draws bind no material: only the cull mode and winding matter.
	CHECK_FALSE(CanShareBatch(a, b, BatchPass::Forward));
	CHECK(CanShareBatch(a, b, BatchPass::Depth));
	CHECK(CanShareBatch(a, b, BatchPass::Shadow));
	CHECK(CanShareBatch(a, b, BatchPass::Outline));
	CHECK(MakeBatchKey(a, BatchPass::Depth) == MakeBatchKey(b, BatchPass::Depth));
	CHECK(MakeBatchKey(a, BatchPass::Forward) != MakeBatchKey(b, BatchPass::Forward));
	const DrawItem twoSided = MakeItem(cube, redTwoSided, glm::vec3(0.0f));
	CHECK_FALSE(CanShareBatch(a, twoSided, BatchPass::Depth));
	CHECK_FALSE(CanShareBatch(a, twoSided, BatchPass::Shadow));
	CHECK(CanShareBatch(a, twoSided, BatchPass::Outline));

	// Mirrored transforms flip the winding: their own pipeline (the outline does not cull).
	DrawItem mirrored = MakeItem(cube, red, glm::vec3(0.0f));
	mirrored.FrontFaceMirrored = true;
	CHECK_FALSE(CanShareBatch(a, mirrored, BatchPass::Depth));
	CHECK_FALSE(CanShareBatch(a, mirrored, BatchPass::Forward));
	CHECK_FALSE(CanShareBatch(a, mirrored, BatchPass::Shadow));
	CHECK(CanShareBatch(a, mirrored, BatchPass::Outline));

	// Masked draws evaluate their material's surface: one material per draw.
	const DrawItem leaf = MakeItem(cube, leaves, glm::vec3(0.0f));
	CHECK(CanShareBatch(leaf, MakeItem(cube, leaves, glm::vec3(3.0f)), BatchPass::Depth));
	CHECK_FALSE(CanShareBatch(leaf, MakeItem(cube, moreLeaves, glm::vec3(3.0f)), BatchPass::Depth));
	CHECK_FALSE(CanShareBatch(leaf, a, BatchPass::Depth));
	// Blended materials cast alpha-tested shadows: masked in the shadow pass.
	const DrawItem pane = MakeItem(cube, glass, glm::vec3(0.0f));
	CHECK_FALSE(CanShareBatch(pane, a, BatchPass::Shadow));
	CHECK(CanShareBatch(pane, MakeItem(cube, glass, glm::vec3(2.0f)), BatchPass::Shadow));
	// Opaque draws come before masked ones (pipeline state in the top bits).
	CHECK(MakeBatchKey(a, BatchPass::Forward) < MakeBatchKey(leaf, BatchPass::Forward));
}

TEST_CASE("Instance batching: instance data carries the world matrix, pick ID, flags and LOD level")
{
	const GpuMesh cube = MakeMesh(1);
	const GpuMaterial red = MakeMaterial(10);
	std::vector<DrawItem> items = { MakeItem(cube, red, glm::vec3(1.0f, 2.0f, 3.0f)), MakeItem(cube, red, glm::vec3(0.0f)) };
	items[0].World = glm::scale(items[0].World, glm::vec3(2.0f, 3.0f, 4.0f));
	items[0].PickID = 7;
	items[0].ReceiveShadows = true;
	items[0].LODLevel = 3;
	items[1].Mirrored = true;
	items[1].ReceiveShadows = false;

	InstanceBatcher batcher;
	batcher.Begin(items, true);
	REQUIRE(batcher.GetInstances().size() == 2);
	const Interop::InstanceData& first = batcher.GetInstances()[0];
	CHECK(first.WorldRow0 == glm::vec4(2.0f, 0.0f, 0.0f, 1.0f));
	CHECK(first.WorldRow1 == glm::vec4(0.0f, 3.0f, 0.0f, 2.0f));
	CHECK(first.WorldRow2 == glm::vec4(0.0f, 0.0f, 4.0f, 3.0f));
	CHECK(first.PickID == 7);
	CHECK(first.Flags == (Interop::InstanceFlagReceiveShadows | (3u << Interop::InstanceLODShift)));
	CHECK(batcher.GetInstances()[1].Flags == Interop::InstanceFlagMirrored);
}

TEST_CASE("Instance batching: forward batches group by state, material and mesh and keep the given order inside")
{
	const GpuMesh cube = MakeMesh(1);
	const GpuMesh sphere = MakeMesh(2);
	const GpuMaterial red = MakeMaterial(10);
	const GpuMaterial leaves = MakeMaterial(11, MaterialAlphaMode::Mask);
	// Interleaved: cube, sphere, cube (leaves), cube, sphere.
	const std::vector<DrawItem> items = { MakeItem(cube, red, glm::vec3(0.0f)), MakeItem(sphere, red, glm::vec3(1.0f)), MakeItem(cube, leaves, glm::vec3(2.0f)), MakeItem(cube, red, glm::vec3(3.0f)), MakeItem(sphere, red, glm::vec3(4.0f)) };
	const std::vector<uint32_t> order = AllIndices(items.size());

	InstanceBatcher batcher;
	batcher.Begin(items, true);
	batcher.BuildForward(items, order);
	const std::span<const DrawBatch> batches = batcher.GetForwardBatches();
	REQUIRE(batches.size() == 3);
	CHECK(InstancesOf(batcher, batches[0]) == std::vector<uint32_t>{ 0, 3 }); // opaque cubes
	CHECK(InstancesOf(batcher, batches[1]) == std::vector<uint32_t>{ 1, 4 }); // opaque spheres
	CHECK(InstancesOf(batcher, batches[2]) == std::vector<uint32_t>{ 2 });    // masked last
	CHECK(batches[0].Item == 0);

	// Without instancing: one instance per draw, in the same order.
	batcher.Begin(items, false);
	batcher.BuildForward(items, order);
	const std::span<const DrawBatch> single = batcher.GetForwardBatches();
	REQUIRE(single.size() == 5);
	const uint32_t expected[] = { 0, 3, 1, 4, 2 };
	for (size_t i = 0; i < single.size(); i++)
	{
		CHECK(single[i].InstanceCount == 1);
		CHECK(single[i].Item == expected[i]);
	}
	CHECK_FALSE(batcher.IsInstancing());
}

TEST_CASE("Instance batching: depth batches go front to back by their nearest instance")
{
	const GpuMesh cube = MakeMesh(1);
	const GpuMesh sphere = MakeMesh(2);
	const GpuMaterial red = MakeMaterial(10);
	const GpuMaterial blue = MakeMaterial(11);
	// Front to back as RenderScene orders them: depths 1 (sphere), 2 (cube), 3 (cube), 4 (sphere).
	const std::vector<DrawItem> items = { MakeItem(cube, red, glm::vec3(0.0f), 3.0f), MakeItem(sphere, red, glm::vec3(0.0f), 1.0f), MakeItem(cube, blue, glm::vec3(0.0f), 2.0f), MakeItem(sphere, blue, glm::vec3(0.0f), 4.0f) };
	const std::vector<uint32_t> frontToBack = { 1, 2, 0, 3 };

	InstanceBatcher batcher;
	batcher.Begin(items, true);
	batcher.BuildDepth(items, frontToBack);
	const std::span<const DrawBatch> batches = batcher.GetDepthBatches();
	REQUIRE(batches.size() == 2); // the materials do not matter for opaque depth
	CHECK(InstancesOf(batcher, batches[0]) == std::vector<uint32_t>{ 1, 3 });
	CHECK(InstancesOf(batcher, batches[1]) == std::vector<uint32_t>{ 2, 0 });

	// Without instancing the draws are exactly front to back.
	batcher.Begin(items, false);
	batcher.BuildDepth(items, frontToBack);
	const std::span<const DrawBatch> single = batcher.GetDepthBatches();
	REQUIRE(single.size() == 4);
	for (size_t i = 0; i < single.size(); i++)
		CHECK(single[i].Item == frontToBack[i]);
}

TEST_CASE("Instance batching: transparent items share draws only as neighbours back to front")
{
	const GpuMesh pane = MakeMesh(1);
	const GpuMesh bottle = MakeMesh(2);
	const GpuMaterial glass = MakeMaterial(10, MaterialAlphaMode::Blend);
	const GpuMaterial twoSidedGlass = MakeMaterial(11, MaterialAlphaMode::Blend, true);
	// Back to front: pane 10, pane 9, bottle 8, pane 7, two-sided 6, two-sided 5, pane 4, pane 3.
	const std::vector<DrawItem> items = {
		MakeItem(pane, glass, glm::vec3(0.0f), 10.0f),
		MakeItem(pane, glass, glm::vec3(0.0f), 9.0f),
		MakeItem(bottle, glass, glm::vec3(0.0f), 8.0f),
		MakeItem(pane, glass, glm::vec3(0.0f), 7.0f),
		MakeItem(pane, twoSidedGlass, glm::vec3(0.0f), 6.0f),
		MakeItem(pane, twoSidedGlass, glm::vec3(0.0f), 5.0f),
		MakeItem(pane, glass, glm::vec3(0.0f), 4.0f),
		MakeItem(pane, glass, glm::vec3(0.0f), 3.0f),
	};
	const std::vector<uint32_t> backToFront = AllIndices(items.size());

	InstanceBatcher batcher;
	batcher.Begin(items, true);
	batcher.BuildTransparent(items, backToFront, {});
	std::vector<std::vector<uint32_t>> runs;
	for (const DrawBatch& batch : batcher.GetTransparentBatches())
		runs.push_back(InstancesOf(batcher, batch));
	const std::vector<std::vector<uint32_t>> expected = { { 0, 1 }, { 2 }, { 3 }, { 4 }, { 5 }, { 6, 7 } };
	CHECK(runs == expected);

	// A particle batch at depth 3.5 draws between items 6 (depth 4) and 7 (depth 3): the run splits there.
	const float particleDepths[] = { 12.0f, 3.5f };
	batcher.Begin(items, true);
	batcher.BuildTransparent(items, backToFront, particleDepths);
	runs.clear();
	for (const DrawBatch& batch : batcher.GetTransparentBatches())
		runs.push_back(InstancesOf(batcher, batch));
	const std::vector<std::vector<uint32_t>> split = { { 0, 1 }, { 2 }, { 3 }, { 4 }, { 5 }, { 6 }, { 7 } };
	CHECK(runs == split);

	// A particle batch exactly as deep as an item draws after it (TransparentPass draws particles first only
	// when they are strictly deeper): at depth 3 it follows item 7, so items 6 and 7 still share a draw.
	const float tiedDepths[] = { 3.0f };
	batcher.Begin(items, true);
	batcher.BuildTransparent(items, backToFront, tiedDepths);
	runs.clear();
	for (const DrawBatch& batch : batcher.GetTransparentBatches())
		runs.push_back(InstancesOf(batcher, batch));
	CHECK(runs == expected);
}

TEST_CASE("Instance batching: shadow views cull per view and keep their batches apart")
{
	const GpuMesh cube = MakeMesh(1);
	const GpuMaterial red = MakeMaterial(10);
	std::vector<DrawItem> items;
	for (int i = 0; i < 6; i++)
		items.push_back(MakeItem(cube, red, glm::vec3(static_cast<float>(i) * 10.0f, 0.0f, 0.0f)));
	const std::vector<uint32_t> casters = AllIndices(items.size());

	InstanceBatcher batcher;
	batcher.Begin(items, true);
	batcher.SortShadowCasters(items, casters);
	// An orthographic box around x in [-5, 25] (items 0-2), then one around x in [25, 55] (items 3-5).
	const glm::mat4 view = glm::lookAtRH(glm::vec3(0.0f, 50.0f, 0.0f), glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
	const uint32_t first = batcher.BuildShadowView(items, Frustum::FromMatrix(glm::orthoRH_ZO(-5.0f, 25.0f, -5.0f, 5.0f, 1.0f, 100.0f) * view), nullptr, 0.0f);
	const uint32_t second = batcher.BuildShadowView(items, Frustum::FromMatrix(glm::orthoRH_ZO(25.0f, 55.0f, -5.0f, 5.0f, 1.0f, 100.0f) * view), nullptr, 0.0f);
	// A sphere that only reaches item 1.
	const glm::vec3 center(10.0f, 0.0f, 0.0f);
	const uint32_t third = batcher.BuildShadowView(items, Frustum::FromMatrix(glm::orthoRH_ZO(-100.0f, 100.0f, -5.0f, 5.0f, 1.0f, 100.0f) * view), &center, 2.0f);
	CHECK(batcher.GetShadowViewCount() == 3);

	REQUIRE(batcher.GetShadowBatches(first).size() == 1);
	CHECK(InstancesOf(batcher, batcher.GetShadowBatches(first)[0]) == std::vector<uint32_t>{ 0, 1, 2 });
	REQUIRE(batcher.GetShadowBatches(second).size() == 1);
	CHECK(InstancesOf(batcher, batcher.GetShadowBatches(second)[0]) == std::vector<uint32_t>{ 3, 4, 5 });
	REQUIRE(batcher.GetShadowBatches(third).size() == 1);
	CHECK(InstancesOf(batcher, batcher.GetShadowBatches(third)[0]) == std::vector<uint32_t>{ 1 });
	CHECK(batcher.GetShadowBatches(99).empty());
}

TEST_CASE("Instance batching: selected items and their children's items batch apart")
{
	const GpuMesh cube = MakeMesh(1);
	const GpuMaterial red = MakeMaterial(10);
	const GpuMaterial blue = MakeMaterial(11);
	const std::vector<DrawItem> items = { MakeItem(cube, red, glm::vec3(0.0f)), MakeItem(cube, blue, glm::vec3(1.0f)), MakeItem(cube, red, glm::vec3(2.0f)) };
	const std::vector<uint32_t> selected = { 0, 1 };
	const std::vector<uint32_t> children = { 2 };

	InstanceBatcher batcher;
	batcher.Begin(items, true);
	batcher.BuildOutline(items, selected, children);
	REQUIRE(batcher.GetSelectedBatches().size() == 1); // the outline ignores materials
	CHECK(InstancesOf(batcher, batcher.GetSelectedBatches()[0]) == std::vector<uint32_t>{ 0, 1 });
	REQUIRE(batcher.GetChildBatches().size() == 1);
	CHECK(InstancesOf(batcher, batcher.GetChildBatches()[0]) == std::vector<uint32_t>{ 2 });
}

TEST_CASE("Instance batching: rebuilding a frame gives the same batches without growing its buffers")
{
	const GpuMesh cube = MakeMesh(1);
	const GpuMesh sphere = MakeMesh(2);
	const GpuMaterial red = MakeMaterial(10);
	std::vector<DrawItem> items;
	for (int i = 0; i < 200; i++)
		items.push_back(MakeItem(i % 3 == 0 ? sphere : cube, red, glm::vec3(static_cast<float>(i), 0.0f, 0.0f), static_cast<float>(200 - i)));
	const std::vector<uint32_t> order = AllIndices(items.size());

	InstanceBatcher batcher;
	const auto build = [&]() {
		batcher.Begin(items, true);
		batcher.BuildDepth(items, order);
		batcher.BuildForward(items, order);
		batcher.SortShadowCasters(items, order);
		batcher.BuildShadowView(items, Frustum::FromMatrix(glm::orthoRH_ZO(-1000.0f, 1000.0f, -1000.0f, 1000.0f, -1000.0f, 1000.0f)), nullptr, 0.0f);
	};
	build();
	const std::vector<uint32_t> indices(batcher.GetInstanceIndices().begin(), batcher.GetInstanceIndices().end());
	const Interop::InstanceData* instances = batcher.GetInstances().data();
	const uint32_t* indexData = batcher.GetInstanceIndices().data();
	CHECK(batcher.GetDepthBatches().size() == 2);
	CHECK(batcher.GetForwardBatches().size() == 2);
	REQUIRE(batcher.GetShadowViewCount() == 1);
	CHECK(batcher.GetShadowBatches(0).size() == 2);

	build();
	const bool sameIndices = std::equal(indices.begin(), indices.end(), batcher.GetInstanceIndices().begin(), batcher.GetInstanceIndices().end());
	CHECK(sameIndices);
	CHECK(batcher.GetInstances().data() == instances);
	CHECK(batcher.GetInstanceIndices().data() == indexData);
}
