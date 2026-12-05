#include "RuntimeLayer.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Engine/Engine.h"

namespace Melaphyre {

	class RuntimeApplication : public Application
	{
	public:
		RuntimeApplication(const ApplicationSpecification& specification, const EngineSpecification& engine, bool demoScene)
			: Application(specification)
		{
			PushLayer<EngineLayer>(engine);
			PushLayer<RuntimeLayer>(demoScene);
		}
	};

	ApplicationLaunch CreateApplication(const ApplicationCommandLineArgs& args)
	{
		ApplicationSpecification specification;
		specification.Name = "Melaphyre Runtime";

		CommandLine commandLine("Melaphyre-Runtime", "Runs a Melaphyre game.");
		commandLine.AddFlag("vk-validation", "Enable the Vulkan validation layers (on by default in Debug builds)");
		commandLine.AddFlag("demo-scene", "Show the renderer's built-in demo scene");
		if (std::optional<int> exitCode = ParseApplicationCommandLine(commandLine, args, specification))
			return { nullptr, *exitCode };

		EngineSpecification engine;
		engine.Headless = specification.Headless;
		// A window needs the GPU; headless runs (servers, smoke tests) also work without one.
		engine.GraphicsRequired = !specification.Headless;
		if (commandLine.Has("vk-validation"))
			engine.GraphicsValidation = true;

		return { CreateScope<RuntimeApplication>(specification, engine, commandLine.Has("demo-scene")), 0 };
	}

}

#include "Melaphyre/Core/EntryPoint.h"
