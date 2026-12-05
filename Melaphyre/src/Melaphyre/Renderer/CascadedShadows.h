#pragma once

#include "Melaphyre/Math/Geometry.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>

namespace Melaphyre {

	struct RenderCamera;

	// Shadow projection maths (Docs/Design/SceneRenderer.md §12.4, §12.7, §12.8): pure functions,
	// unit-tested. Depth is reversed Z everywhere (closer to the light = larger depth).
	namespace ShadowMath {

		inline constexpr uint32_t CascadeCount = 4;

		struct BoundingSphere
		{
			glm::vec3 Center = glm::vec3(0.0f);
			float Radius = 0.0f;
		};

		struct Cascade
		{
			glm::mat4 ViewProjection = glm::mat4(1.0f);
			float TexelWorldSize = 0.0f; // world size of one shadow texel
			float DepthRange = 0.0f;     // world depth covered by the cascade
		};

		struct CascadeSet
		{
			std::array<Cascade, CascadeCount> Cascades;
			std::array<float, CascadeCount> Splits = {}; // view distance where cascade i ends
		};

		// The practical split scheme (Zhang 2006): the view distance where cascade `index` (1..count)
		// ends, blending logarithmic and uniform splits with `lambda` (0 = uniform, 1 = logarithmic).
		float ComputeSplit(uint32_t index, uint32_t count, float nearClip, float shadowDistance, float lambda);

		// A rotation-invariant bounding sphere of the camera slice [sliceNear, sliceFar] (view
		// distances); its radius is quantised so it is identical every frame.
		BoundingSphere FrustumSliceSphere(const RenderCamera& camera, float sliceNear, float sliceFar);

		// The light's view matrix for a direction (the direction the light travels); it depends on the
		// direction only, which keeps cascades stable while the camera moves.
		glm::mat4 MakeLightView(const glm::vec3& lightDirection);

		// A stable cascade around `sphere`: the light-space centre is snapped to whole texels and the
		// depth range extends towards the light to include every caster in `casters` (world space).
		Cascade FitCascade(const BoundingSphere& sphere, const glm::vec3& lightDirection, const AABB& casters, uint32_t resolution);

		CascadeSet ComputeCascades(const RenderCamera& camera, const glm::vec3& lightDirection, const AABB& casters, float shadowDistance, float lambda, uint32_t resolution);

		// --- Local lights ---
		// The near plane of a local light's shadow projection.
		float GetLocalShadowNearPlane(float range);
		// A spot light's shadow view-projection; outer cone half angle in degrees. `outFov` receives the
		// full field of view (radians).
		glm::mat4 MakeSpotShadowMatrix(const glm::vec3& position, const glm::vec3& direction, float outerConeDegrees, float range, float* outFov = nullptr);
		// The view-projection of one point-light cube face (Vulkan face order +X, -X, +Y, -Y, +Z, -Z). The
		// views are mirrored so the rendered faces match cube lookups; draw them with flipped winding.
		glm::mat4 MakePointShadowFaceMatrix(const glm::vec3& position, uint32_t face, float range);
		// The world direction of cube face texel (s, t) in [-1, 1] (t pointing down), as the shaders use it.
		glm::vec3 CubeFaceDirection(uint32_t face, float s, float t);

	}

}
