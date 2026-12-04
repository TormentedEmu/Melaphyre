#pragma once

#include "Melaphyre/Core/Layer.h"
#include "Melaphyre/Core/Result.h"

namespace Melaphyre {

	// What the process needs from the engine. Tests and command-line tools start only the parts they
	// use; the editor and the runtime start everything.
	struct EngineSpecification
	{
		// No operating-system devices: no audio output (a silent engine), no gamepads. Tests and
		// headless tools set it; the GPU may still be used (headless rendering).
		bool Headless = false;
		bool Graphics = true; // GPU device (windowed when the application has a window, else headless)
		bool Audio = true;    // audio device (a silent "no device" engine when false or unavailable)
		bool Physics = true;
		// Jolt worker threads: -1 picks a count for the machine, 0 runs physics on the main thread only.
		int32_t PhysicsWorkerThreads = -1;
		bool Scripting = true;
	};

	// Process-wide start-up and shut-down of the engine modules, in dependency order. This is the
	// one place where modules are wired together (Docs/Architecture.md §4): adding a module means
	// adding its initialization and shutdown here, nowhere else.
	class Engine
	{
	public:
		// Registers components and scene systems and initializes the enabled modules. Safe to call
		// again after Shutdown().
		static Result<void> Initialize(const EngineSpecification& specification = {});
		static void Shutdown();

		static bool IsInitialized();
		static const EngineSpecification& GetSpecification();
	};

	// Initializes the engine when attached and shuts it down when detached. Push it first (the
	// bottom of the layer stack) so it attaches before and detaches after every other layer.
	class EngineLayer : public Layer
	{
	public:
		explicit EngineLayer(const EngineSpecification& specification = {});

		void OnAttach() override;
		void OnDetach() override;
	private:
		EngineSpecification m_Specification;
		bool m_Initialized = false;
	};

}
