#pragma once

#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Scene/Entity.h"

#include <cstdint>
#include <span>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	class Scene;

	// The edit-mode preview of particle systems (Docs/Design/Particles.md §7.2): the selected systems (and
	// systems below them) plus those started by a command simulate with the editor's frame time. It only adds
	// and removes the runtime ParticleSystemState of their entities, so the scene, its files, its dirty flag
	// and its undo history never change. Main thread only.
	class ParticlePreview
	{
	public:
		// Previews the systems of `selection` and of the started entities, drops the others' particles, and
		// advances every previewed system by `deltaTime` seconds. A newly selected system starts playing.
		void Update(Scene& scene, std::span<const UUID> selection, float deltaTime);

		// Commands and the Inspector: they start previewing an unselected entity too (until Stop with
		// clearing ends it). The entity must have a ParticleSystem.
		void Play(Entity entity);
		void Pause(Entity entity);
		void Stop(Entity entity, bool clear);
		// Stop, clear, reseed and play, then simulate `time` seconds in fixed steps (the same call always gives
		// the same particles), optionally paused there.
		void Restart(Entity entity, float time, bool paused);

		bool IsPreviewing(UUID entity) const { return m_Previewed.contains(entity); }
		// Ends every preview and removes its particles from `scene` (play mode starts, the scene changes).
		void Clear(Scene& scene);
		// Forgets the previewed entities without touching a scene (it was replaced).
		void Reset();
	private:
		void Start(Entity entity, bool pinned);
	private:
		std::unordered_set<UUID> m_Previewed; // entities with a preview simulation
		std::unordered_set<UUID> m_Pinned;    // started by a command or the Inspector: kept while unselected
		std::vector<Entity> m_Scratch;
		std::unordered_set<UUID> m_Wanted;
	};

}
