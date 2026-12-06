#pragma once

#include "Melaphyre/Asset/Asset.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace Melaphyre {

	// glTF sampler interpolation (glTF 2.0 Appendix C).
	enum class AnimationInterpolation : uint8_t
	{
		Step = 0,
		Linear,
		CubicSpline
	};

	enum class AnimationProperty : uint8_t
	{
		Translation = 0,
		Rotation,
		Scale
	};

	// The keys of one property of one node. Values are vec4: translation and scale in xyz, rotations as
	// normalized quaternions (x, y, z, w). CubicSpline keys hold three values each: the in-tangent, the
	// value and the out-tangent.
	struct AnimationChannel
	{
		// Node names from the model's root (the glTF scene's root node first) to the target node.
		std::vector<std::string> TargetPath;
		AnimationProperty Property = AnimationProperty::Translation;
		AnimationInterpolation Interpolation = AnimationInterpolation::Linear;
		std::vector<float> Times; // seconds, finite, >= 0, strictly increasing, at least one
		std::vector<glm::vec4> Values;

		uint32_t GetKeyCount() const { return static_cast<uint32_t>(Times.size()); }
	};

	// A glTF animation (Docs/Design/Animation.md §2.1), a sub-asset of its model: transform channels of
	// nodes addressed by name path, so a clip drives any instance of a rig with the same node names. The
	// root-motion channels belong to the clip's root-motion node (§6).
	class AnimationClip : public Asset
	{
	public:
		MP_ASSET_TYPE(AnimationClip)

		static constexpr int32_t NoChannel = -1;
		// Shorter clips play as a still pose (their state lasts one second, without root motion): keys a
		// fraction of a millisecond apart would loop thousands of times per frame.
		static constexpr float MinDuration = 1.0e-3f;

		AnimationClip(std::vector<AnimationChannel> channels, std::string name)
			: m_Channels(std::move(channels)), m_Name(std::move(name))
		{
			for (const AnimationChannel& channel : m_Channels)
			{
				if (!channel.Times.empty())
					m_Duration = std::max(m_Duration, channel.Times.back());
			}
		}

		const std::vector<AnimationChannel>& GetChannels() const { return m_Channels; }
		const std::string& GetName() const { return m_Name; }
		// The latest key time of any channel (0 for a clip of single keys).
		float GetDuration() const { return m_Duration; }

		// The root-motion node's path (empty without root motion) and its translation and rotation
		// channels (NoChannel when the node has none).
		const std::vector<std::string>& GetRootMotionPath() const { return m_RootMotionPath; }
		int32_t GetRootTranslationChannel() const { return m_RootTranslationChannel; }
		int32_t GetRootRotationChannel() const { return m_RootRotationChannel; }
		void SetRootMotion(std::vector<std::string> path, int32_t translationChannel, int32_t rotationChannel)
		{
			m_RootMotionPath = std::move(path);
			m_RootTranslationChannel = translationChannel;
			m_RootRotationChannel = rotationChannel;
		}
	private:
		std::vector<AnimationChannel> m_Channels;
		std::string m_Name;
		float m_Duration = 0.0f;
		std::vector<std::string> m_RootMotionPath;
		int32_t m_RootTranslationChannel = NoChannel;
		int32_t m_RootRotationChannel = NoChannel;
	};

}
