#include <doctest/doctest.h>

#include "Melaphyre/Renderer/SkinnedMeshCache.h"

#include <cstdint>
#include <limits>
#include <vector>

using namespace Melaphyre;

// GPU skinning dispatches (Docs/Design/Animation.md §8.1): Vulkan guarantees only 65,535 thread groups
// per dimension, so meshes beyond 65,535 x 64 vertices are skinned in several dispatches.

namespace {

	using Chunks = std::vector<SkinnedMeshCache::DispatchChunk>;

	// Every chunk within the limit, the chunks back to back from vertex 0, and together covering exactly
	// the groups `vertexCount` needs.
	void CheckCoverage(const Chunks& chunks, uint32_t vertexCount, uint32_t maxGroups)
	{
		const uint64_t groups = (static_cast<uint64_t>(vertexCount) + SkinnedMeshCache::ThreadGroupSize - 1) / SkinnedMeshCache::ThreadGroupSize;
		uint64_t next = 0;
		uint64_t total = 0;
		for (const SkinnedMeshCache::DispatchChunk& chunk : chunks)
		{
			CHECK(chunk.Groups > 0);
			CHECK(chunk.Groups <= maxGroups);
			CHECK(chunk.BaseVertex == next);
			next += static_cast<uint64_t>(chunk.Groups) * SkinnedMeshCache::ThreadGroupSize;
			total += chunk.Groups;
		}
		CHECK(total == groups);
	}

}

TEST_SUITE("Renderer")
{
	TEST_CASE("Skinning dispatches stay within the guaranteed thread group count")
	{
		CHECK(SkinnedMeshCache::ComputeDispatchChunks(0).empty());

		const Chunks one = SkinnedMeshCache::ComputeDispatchChunks(1);
		REQUIRE(one.size() == 1);
		CHECK(one[0].BaseVertex == 0);
		CHECK(one[0].Groups == 1);

		// 4,194,240 vertices fit one dispatch; one more needs a second from vertex 4,194,240.
		constexpr uint32_t limit = SkinnedMeshCache::MaxGroupsPerDispatch * SkinnedMeshCache::ThreadGroupSize;
		const Chunks exact = SkinnedMeshCache::ComputeDispatchChunks(limit);
		REQUIRE(exact.size() == 1);
		CHECK(exact[0].Groups == SkinnedMeshCache::MaxGroupsPerDispatch);
		const Chunks over = SkinnedMeshCache::ComputeDispatchChunks(limit + 1);
		REQUIRE(over.size() == 2);
		CHECK(over[1].BaseVertex == limit);
		CHECK(over[1].Groups == 1);

		for (const uint32_t count : { 63u, 64u, 65u, 19'000'000u, std::numeric_limits<uint32_t>::max() })
		{
			CAPTURE(count);
			CheckCoverage(SkinnedMeshCache::ComputeDispatchChunks(count), count, SkinnedMeshCache::MaxGroupsPerDispatch);
		}
		const Chunks small = SkinnedMeshCache::ComputeDispatchChunks(1000, 4);
		CHECK(small.size() == 4); // 16 groups, 4 at a time
		CheckCoverage(small, 1000, 4);
	}
}
