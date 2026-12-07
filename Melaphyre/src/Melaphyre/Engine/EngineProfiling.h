#pragma once

#include "Melaphyre/Core/Base.h"

namespace Melaphyre {

	class Scene;

	// The engine's side of the profiler (Docs/Design/Profiler.md §4): the counters recorded with every
	// frame (the game view's render statistics, the profiled scene's entities, physics bodies, script
	// instances, Lua memory, navigation agents and network peers, audio voices, GPU memory) and the names
	// of the entities script samples ran for. Engine::Initialize installs it. Main thread only.
	class EngineProfiling
	{
	public:
		static void Install();
		static void Uninstall();

		// The scene whose counters and entity names the profiler records: the runtime's scene, the editor's
		// play scene (or its edit scene). Held weakly: a scene that goes away records nothing.
		static void SetScene(const Ref<Scene>& scene);
		static Ref<Scene> GetScene();

		// Reads the counters now (the profiler calls it at the end of every recorded frame).
		static void CollectCounters();
	};

}
