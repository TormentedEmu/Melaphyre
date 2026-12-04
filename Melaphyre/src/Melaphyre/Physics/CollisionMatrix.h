#pragma once

#include "Melaphyre/Project/Project.h"

#include <array>
#include <cstdint>

namespace Melaphyre {

	// Which of the 32 user layers collide with each other. Always symmetric: Jolt requires
	// ShouldCollide(a, b) == ShouldCollide(b, a). All layers collide by default.
	class CollisionMatrix
	{
	public:
		CollisionMatrix();

		// The project's matrix. Asymmetric input (a hand-edited file) is made symmetric with a
		// logical AND and reported with a warning.
		static CollisionMatrix FromSettings(const PhysicsSettings& settings);

		bool Collides(uint32_t a, uint32_t b) const
		{
			return a < PhysicsLayerCount && b < PhysicsLayerCount && (m_Rows[a] & (1u << b)) != 0;
		}

		// Sets both (a, b) and (b, a); out-of-range layers are ignored.
		void SetCollides(uint32_t a, uint32_t b, bool collide);

		// Bit j of row i: layers i and j collide.
		uint32_t GetRow(uint32_t layer) const { return layer < PhysicsLayerCount ? m_Rows[layer] : 0u; }
	private:
		std::array<uint32_t, PhysicsLayerCount> m_Rows;
	};

}
