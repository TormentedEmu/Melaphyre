#pragma once

#include "Melaphyre/Animation/AnimationPose.h"
#include "Melaphyre/Asset/AnimationClip.h"

#include <glm/glm.hpp>

namespace Melaphyre {

	// Evaluates glTF animation channels (glTF 2.0 Appendix C; Docs/Design/Animation.md §3): STEP holds
	// the previous key, LINEAR lerps vectors and slerps rotations along the shorter arc, CUBICSPLINE
	// evaluates the Hermite spline with tangents scaled by the key interval (rotations renormalized).
	// Before the first key the first value holds, after the last key the last value.
	class AnimationSampler
	{
	public:
		// The channel's value at `time` seconds: a vector in xyz, or a rotation as (x, y, z, w).
		static glm::vec4 Sample(const AnimationChannel& channel, float time);
		static glm::vec3 SampleVector(const AnimationChannel& channel, float time);
		static glm::quat SampleRotation(const AnimationChannel& channel, float time);
		// Writes the channel's property at `time` into `pose`.
		static void Apply(const AnimationChannel& channel, float time, TransformPose& pose);

		// The clip-local time of a state time: wrapped into [0, duration) for looping playback, clamped to
		// [0, duration] otherwise. Clips shorter than AnimationClip::MinDuration always sample at 0.
		static float ClipTime(double time, float duration, bool loop);
	};

}
