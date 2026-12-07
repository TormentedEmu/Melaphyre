#pragma once

#include "Melaphyre/Physics/PhysicsTypes.h"

namespace Melaphyre {

	class ScriptSystem;

	// Forwards physics contacts to Lua behaviours (OnCollisionEnter/Stay/Exit, OnTriggerEnter/Exit),
	// Unity style: each side receives the contact from its own point of view, and the rigidbody owner
	// receives it too when the collider belongs to a child entity.
	class ScriptPhysicsBridge final : public IPhysicsContactHandler
	{
	public:
		explicit ScriptPhysicsBridge(ScriptSystem& scripts);

		void OnCollision(const CollisionEvent& event) override;
		void OnTrigger(const TriggerEvent& event) override;
		// OnJointBreak(info) on the joint entity's behaviours.
		void OnJointBreak(const JointBreakEvent& event) override;
	private:
		ScriptSystem& m_Scripts;
	};

}
