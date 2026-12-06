#pragma once

#include <cstdint>

namespace Melaphyre {

	// Makes an entity networked (Docs/Design/Networking.md §6.1): the server spawns it on clients
	// (Network.Spawn), or binds it when the scene already holds it, and owns it unless it gives it to a
	// client. NetworkId and Owner are set by the network system while a session runs (read-only fields).
	struct NetworkIdentityComponent
	{
		uint32_t NetworkId = 0; // 0: not networked (yet)
		uint32_t Owner = 0;     // the peer that may speak for it; 0 = the server
		bool DestroyWithOwner = true; // the server destroys it when its owner disconnects
		bool ReplicateActive = true;  // snapshots carry the entity's active state
	};

	// Replicates the local transform of a networked entity from the server to the clients, which show it
	// InterpolationDelay behind the server, interpolated between snapshots.
	struct NetworkTransformComponent
	{
		bool SyncPosition = true;
		bool SyncRotation = true;
		bool SyncScale = false;
		bool Interpolate = true; // false: clients jump to each snapshot
	};

}
