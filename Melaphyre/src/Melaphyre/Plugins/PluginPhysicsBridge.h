#pragma once

#include "Melaphyre/Physics/PhysicsTypes.h"

namespace Melaphyre {

	class Scene;

	// Forwards a playing scene's joint breaks to the loaded C# plugins (ManagedApi::OnEngineEvent "JointBreak"
	// with {"Entity", "Joint", "ConnectedBody", "Force", "Torque"}; entities as ID strings), with the scene as
	// their context scene. Contacts are not forwarded (Docs/Design/Joints.md §7). Costs nothing while no plugin
	// is loaded.
	class PluginPhysicsBridge final : public IPhysicsContactHandler
	{
	public:
		explicit PluginPhysicsBridge(Scene& scene);

		void OnCollision(const CollisionEvent& event) override;
		void OnTrigger(const TriggerEvent& event) override;
		void OnJointBreak(const JointBreakEvent& event) override;
		bool WantsContacts() const override { return false; }
	private:
		Scene& m_Scene;
	};

}
