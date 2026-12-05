#ifndef MP_SHADER_INTEROP_INTEROP_BASE_H
#define MP_SHADER_INTEROP_INTEROP_BASE_H
// Include guards, not #pragma once: dxc treats one header reached through two include paths as
// two files.

// Structures shared by C++ and HLSL (Docs/Design/SceneRenderer.md §7.4). One header per structure,
// included by both languages, so field order cannot diverge. Authoring rules that make DXC's default
// Vulkan layout identical to C++:
//   1. Members are float4x4, float4, uint4, or groups that fill 16 bytes exactly (float3 + float,
//      float3 + uint, float2 + float2, four scalars).
//   2. Arrays only of 16-byte types (no scalar arrays).
//   3. Every struct size is a multiple of 16 (push-constant structs: a multiple of 4).
//   4. No bool (4 bytes in HLSL, 1 in C++): uint flags.
//   5. Explicit padding members are named Padding0, Padding1, ...
// Renderer/ShaderInterop.cpp checks every size and offset with static_asserts.

#ifdef __cplusplus
	#include <glm/glm.hpp>

	#include <cstdint>

	#define MP_INTEROP_BEGIN namespace Melaphyre::Interop {
	#define MP_INTEROP_END }
	#define MP_INTEROP_CONSTANT(type, name, value) \
		namespace Melaphyre::Interop { \
			inline constexpr type name = value; \
		}

namespace Melaphyre::Interop {

	using float2 = glm::vec2;
	using float3 = glm::vec3;
	using float4 = glm::vec4;
	using float4x4 = glm::mat4;
	using uint = uint32_t;
	using uint2 = glm::uvec2;
	using uint4 = glm::uvec4;

}
#else
	#define MP_INTEROP_BEGIN
	#define MP_INTEROP_END
	#define MP_INTEROP_CONSTANT(type, name, value) static const type name = value;
#endif

#endif
