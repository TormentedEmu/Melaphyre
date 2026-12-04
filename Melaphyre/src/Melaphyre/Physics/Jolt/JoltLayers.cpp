#include "mppch.h"
#include "JoltLayers.h"

namespace Melaphyre {

	JPH::BroadPhaseLayer JoltBroadPhaseLayerInterface::GetBroadPhaseLayer(JPH::ObjectLayer layer) const
	{
		switch (GetBodyClass(layer))
		{
			case BodyClass::Static: return BroadPhaseLayers::NonMoving;
			case BodyClass::Moving: return BroadPhaseLayers::Moving;
			case BodyClass::StaticSensor: return BroadPhaseLayers::StaticSensor;
		}
		return BroadPhaseLayers::NonMoving;
	}

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
	const char* JoltBroadPhaseLayerInterface::GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const
	{
		switch (static_cast<JPH::BroadPhaseLayer::Type>(layer))
		{
			case 0: return "NonMoving";
			case 1: return "Moving";
			case 2: return "StaticSensor";
			default: return "Invalid";
		}
	}
#endif

	bool JoltObjectVsBroadPhaseLayerFilter::ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer tree) const
	{
		switch (GetBodyClass(layer))
		{
			case BodyClass::Moving: return true;
			case BodyClass::Static:
			case BodyClass::StaticSensor: return tree == BroadPhaseLayers::Moving;
		}
		return false;
	}

	bool JoltObjectLayerPairFilter::ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const
	{
		if (!m_Matrix.Collides(GetUserLayer(a), GetUserLayer(b)))
			return false;
		return GetBodyClass(a) == BodyClass::Moving || GetBodyClass(b) == BodyClass::Moving;
	}

}
