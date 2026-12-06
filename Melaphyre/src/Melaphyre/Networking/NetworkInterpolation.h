#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace Melaphyre {

	// One replicated transform at a server time (seconds). Mask: NetworkTransformState's position,
	// rotation and scale bits (which values the server sent).
	struct TransformSample
	{
		double Time = 0.0;
		glm::vec3 Position = glm::vec3(0.0f);
		glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		glm::vec3 Scale = glm::vec3(1.0f);
		uint8_t Mask = 0;
	};

	// The newest samples of one entity on a client (Docs/Design/Networking.md §6.5): Sample(time) blends
	// the two around `time` (positions and scales linearly, rotations spherically) and holds the oldest or
	// newest outside them; it never extrapolates.
	class TransformBuffer
	{
	public:
		static constexpr size_t Capacity = 32;

		// Adds a sample newer than every other (an older or equal time replaces nothing and is ignored, so
		// late packets cannot rewind an entity). The oldest goes when the buffer is full.
		void Push(const TransformSample& sample);
		std::optional<TransformSample> Sample(double time) const;
		std::optional<TransformSample> GetNewest() const;
		size_t GetSize() const { return m_Count; }
		void Clear() { m_Count = 0; }
	private:
		const TransformSample& At(size_t index) const { return m_Samples[(m_Start + index) % Capacity]; }
	private:
		std::array<TransformSample, Capacity> m_Samples = {};
		size_t m_Start = 0;
		size_t m_Count = 0;
	};

	// A client's estimate of the server's clock from the snapshots' times: the offset to the local clock
	// follows each snapshot by a fraction (smooth under jitter) and jumps when it is far off (a stall, a new
	// session).
	class NetworkClock
	{
	public:
		static constexpr double SnapDistance = 0.25; // seconds
		static constexpr double Correction = 0.1;    // of the error, per snapshot

		void OnServerTime(double serverTime, double localTime);
		bool HasTime() const { return m_HasOffset; }
		double GetServerTime(double localTime) const { return localTime + m_Offset; }
		void Reset()
		{
			m_HasOffset = false;
			m_Offset = 0.0;
		}
	private:
		double m_Offset = 0.0;
		bool m_HasOffset = false;
	};

}
