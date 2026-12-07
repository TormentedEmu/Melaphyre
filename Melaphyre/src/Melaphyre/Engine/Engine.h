#pragma once

#include "Melaphyre/Core/Layer.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>

namespace Melaphyre {

	class CommandLine;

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
		// GPU device (windowed when the application has a window, else headless). False creates none even
		// when the machine has a GPU (dedicated servers: Melaphyre-Runtime --no-graphics, the editor's
		// --no-gpu); the "Engine initialized" line then says "graphics: disabled".
		bool Graphics = true;
		// Fail to start when the GPU device cannot be created. When false (headless runs), the engine
		// starts without graphics and logs why.
		bool GraphicsRequired = true;
		// Vulkan validation layer and NVRHI checks; messages are logged and counted. On by default in
		// Debug builds; the MP_VK_VALIDATION environment variable (1 or 0) overrides it.
#if defined(MP_DEBUG)
		bool GraphicsValidation = true;
#else
		bool GraphicsValidation = false;
#endif
		bool VSync = true;
		bool Audio = true;    // audio device (a silent "no device" engine when false or unavailable)
		bool Physics = true;
		// Jolt worker threads: -1 picks a count for the machine, 0 runs physics on the main thread only
		// (--physics-threads <N>, at most MaxPhysicsWorkerThreads).
		int32_t PhysicsWorkerThreads = -1;
		bool Scripting = true;
		// C# plugins of the active project: built (editor asset mode) or prebuilt (runtime asset mode)
		// and loaded at Initialize(). The .NET runtime starts only when the project has plugins.
		bool Plugins = true;
		// Import worker threads of the editor asset manager (Docs/Design/AssetPipeline.md §3): 0 imports
		// everything on the main thread when it is needed (tests, headless tools, games).
		uint32_t AssetImportThreads = 0;
		// Used when a project is active at Initialize() (built-in assets are always available).
		AssetDatabaseMode Assets = AssetDatabaseMode::Auto;

		// More physics workers than this are a mistake (small game scenes gain nothing past a few).
		static constexpr int32_t MaxPhysicsWorkerThreads = 64;
	};

	// The command-line options every engine executable shares, for its CommandLine: declare them
	// before parsing, read them into the EngineSpecification after. Today: --physics-threads <N>.
	void DeclareEngineCommandLineOptions(CommandLine& commandLine);
	// Applies the given options to `specification`; fails with a message naming the invalid option.
	Result<void> ReadEngineCommandLineOptions(const CommandLine& commandLine, EngineSpecification& specification);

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
		// is active) and applies the project's scripting limits (ScriptEngine::ApplyProjectSettings) and
		// rendering settings (ApplyProjectRenderSettings).
		// Initialize() calls it; the editor calls it again after opening a project.
		static Result<void> OpenProjectAssets();
		// Makes the active project's Rendering settings the renderer's quality settings (instancing, LOD bias,
		// the most detailed LOD level); without a project the defaults. OpenProjectAssets calls it, and the
		// editor when the settings change and when Play stops (scripts may have changed them).
		static void ApplyProjectRenderSettings();
	};

	// Initializes the engine when attached and shuts it down when detached. Push it first (the
	// bottom of the layer stack) so it attaches before and detaches after every other layer.
	class EngineLayer : public Layer
	{
	public:
		explicit EngineLayer(const EngineSpecification& specification = {});

		void OnAttach() override;
		// Per-frame engine services: the offline audio pump, asset file changes (hot reload) and changed
		// C# plugin sources (rebuilt and reloaded while no scene plays).
		void OnUpdate(Timestep timestep) override;
		void OnDetach() override;
	private:
		EngineSpecification m_Specification;
		bool m_Initialized = false;
	};

}
