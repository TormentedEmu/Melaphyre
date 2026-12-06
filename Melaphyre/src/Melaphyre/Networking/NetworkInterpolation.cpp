#include "mppch.h"
#include "NetworkInterpolation.h"

#include "Melaphyre/Networking/NetworkProtocol.h"

#include <cmath>

namespace Melaphyre {

	void TransformBuffer::Push(const TransformSample& sample)
	{
		if (m_Count > 0 && sample.Time <= At(m_Count - 1).Time)
			return;
		if (m_Count == Capacity)
		{
			m_Start = (m_Start + 1) % Capacity;
			m_Count--;
		}
		m_Samples[(m_Start + m_Count) % Capacity] = sample;
		m_Count++;
	}

	std::optional<TransformSample> TransformBuffer::GetNewest() const
	{
		if (m_Count == 0)
			return std::nullopt;
		return At(m_Count - 1);
	}

	std::optional<TransformSample> TransformBuffer::Sample(double time) const
	{
		if (m_Count == 0)
			return std::nullopt;
		if (time <= At(0).Time)
			return At(0);
		if (time >= At(m_Count - 1).Time)
			return At(m_Count - 1);
		size_t next = 1;
		while (At(next).Time < time)
			next++;
		const TransformSample& a = At(next - 1);
		const TransformSample& b = At(next);
		const float t = static_cast<float>((time - a.Time) / (b.Time - a.Time));
		TransformSample result = b;
		result.Time = time;
		// A value blends only when both samples have it; otherwise the newer one's stands.
		const uint8_t both = a.Mask & b.Mask;
		if (both & NetworkTransformState::HasPosition)
			result.Position = glm::mix(a.Position, b.Position, t);
		if (both & NetworkTransformState::HasRotation)
			result.Rotation = glm::slerp(a.Rotation, b.Rotation, t);
		if (both & NetworkTransformState::HasScale)
			result.Scale = glm::mix(a.Scale, b.Scale, t);
		return result;
	}

	void NetworkClock::OnServerTime(double serverTime, double localTime)
	{
		const double offset = serverTime - localTime;
		if (!m_HasOffset || std::abs(offset - m_Offset) > SnapDistance)
		{
			m_Offset = offset;
			m_HasOffset = true;
			return;
		}
		m_Offset += (offset - m_Offset) * Correction;
	}

}
