#pragma once

#include "Melaphyre/Scene/Entity.h"

#include <string>
#include <vector>

namespace Melaphyre {

	// Something about an entity's physics components that the simulation accepts and that is rarely what was
	// meant: a body nothing can touch, components that are ignored, a shape that is replaced. The simulation
	// decides these the same way when the scene runs (JoltScene::PlanOwner, BuildShape); the notes say it
	// before that, next to the component an editor shows.
	struct PhysicsSetupNote
	{
		// The component the note is about, by its reflected name ("Rigidbody").
		std::string Component;
		// A whole sentence or two for the person setting the entity up: what happens and what to change.
		std::string Message;
	};

	// The notes of one entity's own components, in a fixed order; empty for an invalid entity and for one
	// whose physics components are fine. Reads components only: usable in edit mode and while playing.
	std::vector<PhysicsSetupNote> GetPhysicsSetupNotes(Entity entity);

}
