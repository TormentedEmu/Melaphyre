#include "mppch.h"
#include "AnimationSampler.h"

#include <glm/gtc/constants.hpp>

namespace Melaphyre {

	namespace {

		glm::vec4 DefaultValue(const AnimationChannel& channel)
		{
			switch (channel.Property)
			{
				case AnimationProperty::Rotation: return glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
				case AnimationProperty::Scale: return glm::vec4(1.0f, 1.0f, 1.0f, 0.0f);
				default: return glm::vec4(0.0f);
			}
		}

		glm::quat ToQuat(const glm::vec4& value)
		{
			return glm::quat(value.w, value.x, value.y, value.z);
		}

		glm::vec4 FromQuat(const glm::quat& rotation)
		{
			return glm::vec4(rotation.x, rotation.y, rotation.z, rotation.w);
		}

	}

	glm::vec4 AnimationSampler::Sample(const AnimationChannel& channel, float time)
	{
		const size_t keys = channel.Times.size();
		const bool cubic = channel.Interpolation == AnimationInterpolation::CubicSpline;
		const size_t valuesPerKey = cubic ? 3 : 1;
		// The importer guarantees the layout; a malformed channel samples as its property's default.
		if (keys == 0 || channel.Values.size() < keys * valuesPerKey)
			return DefaultValue(channel);
		const auto value = [&](size_t key) { return channel.Values[key * valuesPerKey + (cubic ? 1 : 0)]; };
		const bool rotation = channel.Property == AnimationProperty::Rotation;

		// The interval [key, key + 1] containing `time`; outside the keys the end values hold. NaN
		// times sample the first key.
		if (std::isnan(time))
			return value(0);
		const auto next = std::upper_bound(channel.Times.begin(), channel.Times.end(), time);
		if (next == channel.Times.begin())
			return value(0);
		if (next == channel.Times.end())
			return value(keys - 1);
		const size_t key = static_cast<size_t>(next - channel.Times.begin()) - 1;
		const float start = channel.Times[key];
		const float interval = channel.Times[key + 1] - start;
		const float s = interval > 0.0f ? std::clamp((time - start) / interval, 0.0f, 1.0f) : 0.0f;

		switch (channel.Interpolation)
		{
			case AnimationInterpolation::Step:
				return value(key);
			case AnimationInterpolation::CubicSpline:
			{
				// Hermite basis (glTF 2.0 Appendix C): the out-tangent of key k and the in-tangent of k + 1,
				// scaled by the interval.
				const float s2 = s * s;
				const float s3 = s2 * s;
				const glm::vec4 p0 = value(key);
				const glm::vec4 m0 = channel.Values[key * 3 + 2] * interval;
				const glm::vec4 p1 = value(key + 1);
				const glm::vec4 m1 = channel.Values[(key + 1) * 3] * interval;
				glm::vec4 result = (2.0f * s3 - 3.0f * s2 + 1.0f) * p0 + (s3 - 2.0f * s2 + s) * m0 + (-2.0f * s3 + 3.0f * s2) * p1 + (s3 - s2) * m1;
				if (rotation)
				{
					const float length = glm::length(result);
					result = length > 1e-12f && std::isfinite(length) ? result / length : p0;
				}
				return result;
			}
			default:
				if (rotation)
					return FromQuat(AnimationMath::Slerp(ToQuat(value(key)), ToQuat(value(key + 1)), s));
				return glm::mix(value(key), value(key + 1), s);
		}
	}

	glm::vec3 AnimationSampler::SampleVector(const AnimationChannel& channel, float time)
	{
		return glm::vec3(Sample(channel, time));
	}

	glm::quat AnimationSampler::SampleRotation(const AnimationChannel& channel, float time)
	{
		return ToQuat(Sample(channel, time));
	}

	void AnimationSampler::Apply(const AnimationChannel& channel, float time, TransformPose& pose)
	{
		switch (channel.Property)
		{
			case AnimationProperty::Translation: pose.Translation = SampleVector(channel, time); break;
			case AnimationProperty::Rotation: pose.Rotation = SampleRotation(channel, time); break;
			case AnimationProperty::Scale: pose.Scale = SampleVector(channel, time); break;
		}
	}

	float AnimationSampler::ClipTime(double time, float duration, bool loop)
	{
		if (!(duration >= AnimationClip::MinDuration) || !std::isfinite(time))
			return 0.0f;
		if (!loop)
			return static_cast<float>(std::clamp(time, 0.0, static_cast<double>(duration)));
		double wrapped = std::fmod(time, static_cast<double>(duration));
		if (wrapped < 0.0)
			wrapped += duration;
		const float clipTime = static_cast<float>(wrapped);
		return clipTime < duration ? clipTime : 0.0f;
	}

	namespace AnimationMath {

		glm::quat Slerp(const glm::quat& a, const glm::quat& b, float t)
		{
			glm::quat target = b;
			float cosine = glm::dot(a, b);
			if (cosine < 0.0f)
			{
				target = -b;
				cosine = -cosine;
			}
			if (cosine > 0.9995f)
				return glm::normalize(a * (1.0f - t) + target * t);
			const float angle = std::acos(std::min(cosine, 1.0f));
			const float sine = std::sin(angle);
			return glm::normalize(a * (std::sin((1.0f - t) * angle) / sine) + target * (std::sin(t * angle) / sine));
		}

		glm::quat Nlerp(const glm::quat& a, const glm::quat& b, float t)
		{
			const glm::quat target = glm::dot(a, b) < 0.0f ? -b : b;
			const glm::quat blended = a * (1.0f - t) + target * t;
			const float length = glm::length(blended);
			return length > 1e-12f && std::isfinite(length) ? blended / length : a;
		}

		TransformPose Blend(const TransformPose& a, const TransformPose& b, float weight)
		{
			TransformPose result;
			result.Translation = glm::mix(a.Translation, b.Translation, weight);
			result.Rotation = Nlerp(a.Rotation, b.Rotation, weight);
			result.Scale = glm::mix(a.Scale, b.Scale, weight);
			return result;
		}

		glm::quat Twist(const glm::quat& rotation, const glm::vec3& axis)
		{
			const glm::vec3 projection = axis * glm::dot(glm::vec3(rotation.x, rotation.y, rotation.z), axis);
			const glm::quat twist(rotation.w, projection.x, projection.y, projection.z);
			const float length = glm::length(twist);
			return length > 1e-9f && std::isfinite(length) ? twist / length : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		}

		float YawAngle(const glm::quat& rotation)
		{
			const glm::quat twist = Twist(rotation, glm::vec3(0.0f, 1.0f, 0.0f));
			float angle = 2.0f * std::atan2(twist.y, twist.w);
			if (angle > glm::pi<float>())
				angle -= glm::two_pi<float>();
			else if (angle < -glm::pi<float>())
				angle += glm::two_pi<float>();
			return angle;
		}

	}

}
