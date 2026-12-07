#include "mppch.h"
#include "Components.h"

#include "Melaphyre/Math/Math.h"

#include <atomic>

namespace Melaphyre {

	uint64_t NextLODLevelsVersion()
	{
		static std::atomic<uint64_t> s_Next{ 1 };
		return s_Next.fetch_add(1, std::memory_order_relaxed);
	}

	glm::mat4 TransformComponent::GetLocalMatrix() const
	{
		return Math::ComposeTransform(Translation, Rotation, Scale);
	}

	glm::vec3 TransformComponent::GetRotationEuler() const
	{
		// The hint is valid only while Rotation is exactly what it was computed for; any direct write
		// to Rotation falls back to a decomposition.
		if (Rotation == m_RotationHintSource)
			return m_RotationEulerHint;
		return Math::QuatToEulerDegrees(Rotation);
	}

	void TransformComponent::SetRotationEuler(const glm::vec3& degrees)
	{
		m_RotationEulerHint = degrees;
		Rotation = Math::EulerDegreesToQuat(degrees);
		m_RotationHintSource = Rotation;
	}

	void TransformComponent::SetRotation(const glm::quat& rotation)
	{
		Rotation = glm::normalize(rotation);
		m_RotationEulerHint = Math::QuatToEulerDegrees(Rotation);
		m_RotationHintSource = Rotation;
	}

}
