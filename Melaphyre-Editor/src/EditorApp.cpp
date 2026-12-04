#include "EditorLayer.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Engine/Engine.h"
#include "Melaphyre/ImGui/ImGuiLayer.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"

#include <IconsFontAwesome6.h>

namespace Melaphyre {

	namespace {

		ImGuiLayerSpecification CreateImGuiSpecification()
		{
			ImGuiLayerSpecification specification;
			if (Result<std::filesystem::path> userData = FileSystem::GetUserDataDirectory(); userData)
				specification.IniFile = *userData / "Editor" / "imgui.ini";
			if (Result<std::filesystem::path> resources = FileSystem::GetResourcesDirectory(); resources)
				specification.IconFont = *resources / "Editor" / "Fonts" / "FontAwesome" / "fa-solid-900.ttf";
			specification.IconRangeFirst = ICON_MIN_FA;
			specification.IconRangeLast = ICON_MAX_16_FA;
			return specification;
		}

	}

	class EditorApplication : public Application
	{
	public:
		EditorApplication(const ApplicationSpecification& specification, const EngineSpecification& engine)
			: Application(specification)
		{
			PushLayer<EngineLayer>(engine);
			if (HasWindow() && GraphicsDevice::Exists())
				PushOverlay<ImGuiLayer>(CreateImGuiSpecification());
			PushLayer<EditorLayer>();
		}
	};

	ApplicationLaunch CreateApplication(const ApplicationCommandLineArgs& args)
	{
		ApplicationSpecification specification;
		specification.Name = "Melaphyre Editor";

		CommandLine commandLine("Melaphyre-Editor", "The Melaphyre editor.");
		commandLine.AddFlag("vk-validation", "Enable the Vulkan validation layers (on by default in Debug builds)");
		if (std::optional<int> exitCode = ParseApplicationCommandLine(commandLine, args, specification))
			return { nullptr, *exitCode };

		EngineSpecification engine;
		engine.Headless = specification.Headless;
		// A window needs the GPU; headless runs (batch jobs, smoke tests) also work without one.
		engine.GraphicsRequired = !specification.Headless;
		if (commandLine.Has("vk-validation"))
			engine.GraphicsValidation = true;

		return { CreateScope<EditorApplication>(specification, engine), 0 };
	}

}

#include "Melaphyre/Core/EntryPoint.h"
