#include "mppch.h"
#include "ScriptPhysicsBridge.h"

#include "Melaphyre/Scripting/ScriptSystem.h"

namespace Melaphyre {

	namespace {

		ScriptContactPhase ToScriptPhase(ContactPhase phase)
		{
			switch (phase)
			{
				case ContactPhase::Enter: return ScriptContactPhase::Enter;
				case ContactPhase::Stay: return ScriptContactPhase::Stay;
				case ContactPhase::Exit: return ScriptContactPhase::Exit;
			}
			return ScriptContactPhase::Exit;
		}

		// The receivers of one side: the collider owner and, when different, the rigidbody owner.
		template<typename F>
		void ForEachReceiver(Entity collider, Entity body, F&& function)
		{
			if (collider)
				function(collider);
			if (body && body != collider)
				function(body);
		}

	}

	ScriptPhysicsBridge::ScriptPhysicsBridge(ScriptSystem& scripts)
		: m_Scripts(scripts)
	{
	}

	void ScriptPhysicsBridge::OnCollision(const CollisionEvent& event)
	{
		const ScriptContactPhase phase = ToScriptPhase(event.Phase);

		// Side A: the normal points away from the other collider (B), so it is flipped; B's impulse
		// acts on A in the opposite direction; the other body moves at RelativeVelocity relative to A.
		ForEachReceiver(event.EntityA, event.BodyEntityA, [&](Entity self) {
			ScriptCollision collision;
			collision.Phase = phase;
			collision.Self = self.GetHandle();
			collision.Other = event.EntityB.GetHandle();
			collision.Point = event.Point;
			collision.Normal = -event.Normal;
			collision.Impulse = -event.Impulse;
			collision.RelativeVelocity = event.RelativeVelocity;
			m_Scripts.DispatchCollision(collision);
		});

		ForEachReceiver(event.EntityB, event.BodyEntityB, [&](Entity self) {
			ScriptCollision collision;
			collision.Phase = phase;
			collision.Self = self.GetHandle();
			collision.Other = event.EntityA.GetHandle();
			collision.Point = event.Point;
			collision.Normal = event.Normal;
			collision.Impulse = event.Impulse;
			collision.RelativeVelocity = -event.RelativeVelocity;
			m_Scripts.DispatchCollision(collision);
		});
	}

	void ScriptPhysicsBridge::OnJointBreak(const JointBreakEvent& event)
	{
		ScriptJointBreak jointBreak;
		jointBreak.Self = event.JointEntity.GetHandle();
		jointBreak.Joint = JointTypeToComponentName(event.Type);
		jointBreak.Connected = event.ConnectedEntity ? event.ConnectedEntity.GetHandle() : entt::null;
		jointBreak.Force = event.Force;
		jointBreak.Torque = event.Torque;
		m_Scripts.DispatchJointBreak(jointBreak);
	}

	void ScriptPhysicsBridge::OnTrigger(const TriggerEvent& event)
	{
		const ScriptContactPhase phase = ToScriptPhase(event.Phase);

		ForEachReceiver(event.TriggerEntity, event.TriggerBodyEntity, [&](Entity self) {
			ScriptTrigger trigger;
			trigger.Phase = phase;
			trigger.Self = self.GetHandle();
			trigger.Other = event.OtherEntity.GetHandle();
			m_Scripts.DispatchTrigger(trigger);
		});

		ForEachReceiver(event.OtherEntity, event.OtherBodyEntity, [&](Entity self) {
			ScriptTrigger trigger;
			trigger.Phase = phase;
			trigger.Self = self.GetHandle();
			trigger.Other = event.TriggerEntity.GetHandle();
			m_Scripts.DispatchTrigger(trigger);
		});
	}

}
