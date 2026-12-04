#include "RuntimeLayer.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Engine/Engine.h"

namespace Melaphyre {

	class RuntimeApplication : public Application
	{
	public:
		explicit RuntimeApplication(const ApplicationSpecification& specification)
			: Application(specification)
		{
			EngineSpecification engine;
			engine.Headless = specification.Headless;
			PushLayer<EngineLayer>(engine);
			PushLayer<RuntimeLayer>();
		}
	};

	ApplicationLaunch CreateApplication(const ApplicationCommandLineArgs& args)
	{
		ApplicationSpecification specification;
		specification.Name = "Melaphyre Runtime";

		CommandLine commandLine("Melaphyre-Runtime", "Runs a Melaphyre game.");
		if (std::optional<int> exitCode = ParseApplicationCommandLine(commandLine, args, specification))
			return { nullptr, *exitCode };

		return { CreateScope<RuntimeApplication>(specification), 0 };
	}

}

#include "Melaphyre/Core/EntryPoint.h"
