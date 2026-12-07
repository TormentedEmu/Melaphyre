#include "EditorLayer.h"

#include "Commands/Builtin/BuiltinCommands.h"
#include "Commands/CommandCatalog.h"
#include "Commands/CommandRegistry.h"
#include "Remote/EditorOptions.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Engine/Engine.h"
#include "Melaphyre/Engine/VerificationReport.h"
#include "Melaphyre/ImGui/ImGuiLayer.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"

#include <IconsFontAwesome6.h>

#include <algorithm>
#include <cstdio>
#include <thread>

namespace Melaphyre {

	namespace {

		ImGuiLayerSpecification CreateImGuiSpecification()
		{
			ImGuiLayerSpecification specification;
			// The dock layout is saved per project (Library/EditorLayout.ini) by the editor UI.
			specification.FontSize = 14.0f;
			specification.ClearColor = glm::vec4(0.098f, 0.098f, 0.098f, 1.0f);
			if (Result<std::filesystem::path> resources = FileSystem::GetResourcesDirectory(); resources)
				specification.IconFont = *resources / "Editor" / "Fonts" / "FontAwesome" / "fa-solid-900.ttf";
			specification.IconRangeFirst = ICON_MIN_FA;
			specification.IconRangeLast = ICON_MAX_16_FA;
			return specification;
		}

		// --dump-commands / --dump-commands-md: the catalogue needs no project and no engine.
		int DumpCatalog(const EditorOptions& options)
		{
			CommandRegistry registry;
			RegisterBuiltinCommands(registry);
			const std::pair<const std::filesystem::path*, std::string> outputs[] = {
				{ &options.DumpCommands, JsonUtils::DumpPretty(CommandCatalog::ToJson(registry)) + "\n" },
				{ &options.DumpCommandsMarkdown, CommandCatalog::ToMarkdown(registry) },
			};
			for (const auto& [path, text] : outputs)
			{
				if (path->empty())
					continue;
				if (Result<void> written = FileSystem::WriteTextAtomic(*path, text); written.IsError())
				{
					std::fprintf(stderr, "Melaphyre-Editor: %s\n", written.GetError().c_str());
					return EditorExitCode::InvalidArguments;
				}
			}
			return EditorExitCode::Success;
		}

	}

	class EditorApplication : public Application
	{
	public:
		EditorApplication(const ApplicationSpecification& specification, const EngineSpecification& engine, EditorOptions options)
			: Application(specification)
		{
			PushLayer<EngineLayer>(engine);
			if (HasWindow() && GraphicsDevice::Exists())
				PushOverlay<ImGuiLayer>(CreateImGuiSpecification());
			PushLayer<EditorLayer>(std::move(options));
		}
	};

	ApplicationLaunch CreateApplication(const ApplicationCommandLineArgs& args)
	{
		ApplicationSpecification specification;
		specification.Name = "Melaphyre Editor";

		CommandLine commandLine("Melaphyre-Editor", "The Melaphyre editor. Remote control: Docs/Design/RemoteControl.md, the editor-control skill.");
		commandLine.AddFlag("vk-validation", "Enable the Vulkan validation layers (on by default in Debug builds)");
		commandLine.AddFlag("no-gpu", "Headless: start without a GPU device");
		commandLine.AddFlag("version", "Print the build identity as one line of JSON and exit (exports need a runtime with the same identity)");
		EditorOptions::Declare(commandLine);
		DeclareEngineCommandLineOptions(commandLine);
		if (std::optional<int> exitCode = ParseApplicationCommandLine(commandLine, args, specification))
			return { nullptr, *exitCode };
		if (commandLine.Has("version"))
		{
			std::fputs((FormatVersionLine("Melaphyre-Editor") + "\n").c_str(), stdout);
			std::fflush(stdout);
			return { nullptr, EditorExitCode::Success };
		}

		Result<EditorOptions> options = EditorOptions::Read(commandLine);
		if (options.IsError())
		{
			std::fprintf(stderr, "Melaphyre-Editor: %s\nRun 'Melaphyre-Editor --help' for the list of options.\n", options.GetError().c_str());
			return { nullptr, EditorExitCode::InvalidArguments };
		}
		if (!options->DumpCommands.empty() || !options->DumpCommandsMarkdown.empty())
			return { nullptr, DumpCatalog(*options) };

		EngineSpecification engine;
		if (Result<void> engineOptions = ReadEngineCommandLineOptions(commandLine, engine); engineOptions.IsError())
		{
			std::fprintf(stderr, "Melaphyre-Editor: %s\nRun 'Melaphyre-Editor --help' for the list of options.\n", engineOptions.GetError().c_str());
			return { nullptr, EditorExitCode::InvalidArguments };
		}
		engine.Headless = specification.Headless;
		// A window needs the GPU; headless runs (batch jobs, servers, smoke tests) also work without one.
		engine.GraphicsRequired = !specification.Headless;
		// The windowed editor stays responsive while assets import (Docs/Design/AssetPipeline.md §3);
		// headless runs import on the main thread, so batch jobs see every asset at once.
		if (!specification.Headless)
			engine.AssetImportThreads = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u);
		if (commandLine.Has("vk-validation"))
			engine.GraphicsValidation = true;
		if (commandLine.Has("no-gpu"))
		{
			if (!specification.Headless)
			{
				std::fprintf(stderr, "Melaphyre-Editor: --no-gpu needs --headless (the window needs the GPU)\n");
				return { nullptr, EditorExitCode::InvalidArguments };
			}
			engine.Graphics = false;
		}

		return { CreateScope<EditorApplication>(specification, engine, std::move(*options)), 0 };
	}

}

#include "Melaphyre/Core/EntryPoint.h"
