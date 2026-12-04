#include "EditorLayer.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

namespace Melaphyre {

	class EditorApplication : public Application
	{
	public:
		explicit EditorApplication(const ApplicationSpecification& specification)
			: Application(specification)
		{
			PushLayer<EditorLayer>();
		}
	};

	ApplicationLaunch CreateApplication(const ApplicationCommandLineArgs& args)
	{
		ApplicationSpecification specification;
		specification.Name = "Melaphyre Editor";

		CommandLine commandLine("Melaphyre-Editor", "The Melaphyre editor.");
		if (std::optional<int> exitCode = ParseApplicationCommandLine(commandLine, args, specification))
			return { nullptr, *exitCode };

		RegisterAllComponents();
		return { CreateScope<EditorApplication>(specification), 0 };
	}

}

#include "Melaphyre/Core/EntryPoint.h"
