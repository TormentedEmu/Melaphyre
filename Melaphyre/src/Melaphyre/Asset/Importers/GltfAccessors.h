#pragma once

#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <vector>

struct cgltf_accessor;

namespace Melaphyre {

	// Reads glTF accessors into plain arrays (Docs/Design/Assets.md §11.4). Works around two cgltf
	// 1.15 behaviours: sparse values are read tightly packed (cgltf uses the base view's stride), and
	// signed normalized values are clamped to -1 (cgltf returns -128/127). Every failure names the
	// accessor.
	class GltfAccessors
	{
	public:
		// Larger accessors are refused (malicious files): elements, and decoded values (1 GiB).
		static constexpr uint64_t MaxElements = 1ull << 28;
		static constexpr uint64_t MaxIndices = 1ull << 28;
		static constexpr uint64_t MaxValues = 1ull << 28;

		// Floats with normalization applied; `expectedComponents` per element (1..16).
		static Result<std::vector<float>> UnpackFloats(const cgltf_accessor& accessor, uint32_t expectedComponents);
		// Unsigned integer indices (scalar UNSIGNED_BYTE/SHORT/INT), sparse or not, never through float.
		static Result<std::vector<uint32_t>> UnpackIndices(const cgltf_accessor& accessor);
		// Offsets and strides must be multiples of the component size (unaligned reads are undefined
		// behaviour on some CPUs).
		static Result<void> CheckAlignment(const cgltf_accessor& accessor);
	};

}
