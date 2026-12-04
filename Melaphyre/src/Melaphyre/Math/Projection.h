#pragma once

#include <glm/glm.hpp>

// Projection matrices for the renderer (Docs/Architecture.md §4.3): right-handed view space looking
// down -Z, clip depth in [0, 1] with **reversed Z** (the near plane maps to depth 1, the far plane to
// 0), which keeps depth precision uniform. Clip-space Y points up; the Vulkan back end flips the
// viewport, so no Y flip is applied here.

namespace Melaphyre::Projection {

	// `verticalFov` in radians; near > 0, far > near. Invalid values (they can come from scene files)
	// are replaced by sane defaults instead of producing NaN.
	glm::mat4 PerspectiveReversedZ(float verticalFov, float aspectRatio, float nearClip, float farClip);
	// The far plane at infinity: depth approaches 0 with distance and never clips.
	glm::mat4 PerspectiveInfiniteReversedZ(float verticalFov, float aspectRatio, float nearClip);
	glm::mat4 OrthographicReversedZ(float left, float right, float bottom, float top, float nearClip, float farClip);

}
