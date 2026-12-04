#include "mppch.h"
#include "CollisionMatrix.h"

namespace Melaphyre {

	CollisionMatrix::CollisionMatrix()
	{
		m_Rows.fill(0xFFFFFFFFu);
	}

	CollisionMatrix CollisionMatrix::FromSettings(const PhysicsSettings& settings)
	{
		CollisionMatrix matrix;
		bool asymmetric = false;
		for (uint32_t a = 0; a < PhysicsLayerCount; a++)
		{
			for (uint32_t b = a; b < PhysicsLayerCount; b++)
			{
				const bool ab = (settings.CollisionMasks[a] & (1u << b)) != 0;
				const bool ba = (settings.CollisionMasks[b] & (1u << a)) != 0;
				asymmetric |= ab != ba;
				matrix.SetCollides(a, b, ab && ba);
			}
		}
		if (asymmetric)
			MP_CORE_WARN("Physics: the layer collision matrix of the project settings is not symmetric; layer pairs that collide in one direction only do not collide");
		return matrix;
	}

	void CollisionMatrix::SetCollides(uint32_t a, uint32_t b, bool collide)
	{
		if (a >= PhysicsLayerCount || b >= PhysicsLayerCount)
			return;

		if (collide)
		{
			m_Rows[a] |= 1u << b;
			m_Rows[b] |= 1u << a;
		}
		else
		{
			m_Rows[a] &= ~(1u << b);
			m_Rows[b] &= ~(1u << a);
		}
	}

}
