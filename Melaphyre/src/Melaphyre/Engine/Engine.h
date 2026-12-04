#pragma once

#include "Melaphyre/Core/Layer.h"
#include "Melaphyre/Core/Result.h"

namespace Melaphyre {

	// Which asset database serves the active project.
	enum class AssetDatabaseMode
	{
		Auto = 0, // Runtime when the project folder holds an AssetRegistry.yaml (an exported game), else Editor
		Editor,   // scan Assets/, create and repair .meta files, hot-reload changed files
		Runtime   // read AssetRegistry.yaml only; never write
	};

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
		bool Scripting = true;
		// Used when a project is active at Initialize() (built-in assets are always available).
		AssetDatabaseMode Assets = AssetDatabaseMode::Auto;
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

		// Creates the asset manager for Project::GetActive() (or the project-less one when no project
		// is active). Initialize() calls it; the editor calls it again after opening a project.
		static Result<void> OpenProjectAssets();
	};

	// Initializes the engine when attached and shuts it down when detached. Push it first (the
	// bottom of the layer stack) so it attaches before and detaches after every other layer.
	class EngineLayer : public Layer
	{
	public:
		explicit EngineLayer(const EngineSpecification& specification = {});

		void OnAttach() override;
		void OnDetach() override;
		// Per-frame engine services: processes asset file changes (hot reload).
		void OnUpdate(Timestep timestep) override;
	private:
		EngineSpecification m_Specification;
		bool m_Initialized = false;
	};

}
