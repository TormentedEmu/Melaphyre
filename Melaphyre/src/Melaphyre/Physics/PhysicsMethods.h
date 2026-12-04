#pragma once

namespace Melaphyre {

	// Adds the scripting/remote-control methods of the physics components to the ComponentRegistry
	// (Rigidbody.AddForce, CharacterController.Move, ...). Call after RegisterAllComponents(); calling
	// it again replaces the methods. Methods fail with an error when the scene has no running physics.
	//
	// Rigidbody: AddForce(force, mode?), AddForceAtPosition(force, position, mode?), AddTorque(torque,
	//   mode?) with mode "Force" (default), "Acceleration", "Impulse" or "VelocityChange" (or its index);
	//   GetVelocity(), SetVelocity(velocity), GetAngularVelocity(), SetAngularVelocity(velocity),
	//   MovePosition(position), MoveRotation(rotation), Sleep(), WakeUp(), IsSleeping().
	// CharacterController: Move(motion, deltaTime?) -> CollisionFlags bits (Sides 1, Above 2, Below 4),
	//   IsGrounded(), GetVelocity().
	void RegisterPhysicsMethods();

}
