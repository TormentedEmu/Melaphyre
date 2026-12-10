#include "EditorOptions.h"

#include "Editor/EditorContext.h"

#include "Melaphyre/Core/FileSystem.h"

namespace Melaphyre {

	void EditorOptions::Declare(CommandLine& commandLine)
	{
		commandLine.AddOption("project", "DIR", "Open this project (its folder or .mproj file)");
		commandLine.AddOption("new-project", "DIR", "Create a project in DIR (new or empty) and open it");
		commandLine.AddOption("template", "NAME", "Template of --new-project: 3DStarter (default), 3DPlatformer or Empty");
		commandLine.AddOption("name", "NAME", "Name of --new-project (default: the folder name)");
		commandLine.AddFlag("serve", "Serve remote control (JSON-RPC) for the project; the windowed editor always does unless --no-rpc");
		commandLine.AddFlag("no-rpc", "Windowed editor: do not serve remote control");
		commandLine.AddOption("port", "N", "Remote-control port (default: a free one, written to Library/EditorSession.json)");
		commandLine.AddOption("exec", "FILE", "Run a batch file (editor.batch parameters plus fileVersion); without --serve, exit with its result");
		commandLine.AddOption("exec-output", "FILE", "Write the --exec result to FILE instead of stdout");
		commandLine.AddOption("idle-timeout", "SECONDS", "Exit after SECONDS without connections or requests (unsaved scenes go to Library/Recovery)");
		commandLine.AddOption("parent-pid", "PID", "Exit when process PID ends (unsaved scenes go to Library/Recovery)");
		commandLine.AddOption("max-message-mb", "N", "Largest remote-control message in MiB (default 32)");
		commandLine.AddOption("dump-commands", "FILE", "Write the command catalogue as JSON and exit");
		commandLine.AddOption("dump-commands-md", "FILE", "Write the command reference (Docs/EditorCommands.md) and exit");
	}

	Result<EditorOptions> EditorOptions::Read(const CommandLine& commandLine)
	{
		EditorOptions options;
		options.Headless = commandLine.Has("headless");
		if (std::optional<std::string> project = commandLine.GetValue("project"))
			options.Project = FileSystem::FromUTF8(*project);
		if (std::optional<std::string> project = commandLine.GetValue("new-project"))
			options.NewProject = FileSystem::FromUTF8(*project);
		if (!options.Project.empty() && !options.NewProject.empty())
			return Error("--project and --new-project cannot be combined");
		if (std::optional<std::string> name = commandLine.GetValue("template"))
		{
			if (!ProjectTemplateFromString(*name))
				return Error("--template must be 3DStarter, 3DPlatformer or Empty, not '{}'", *name);
			options.Template = *name;
		}
		if ((commandLine.Has("template") || commandLine.Has("name")) && options.NewProject.empty())
			return Error("--template and --name need --new-project");
		options.Name = commandLine.GetValue("name").value_or("");
		options.Serve = commandLine.Has("serve");
		options.NoRpc = commandLine.Has("no-rpc");
		if (options.Serve && options.NoRpc)
			return Error("--serve and --no-rpc cannot be combined");
		if (std::optional<std::string> port = commandLine.GetValue("port"))
		{
			Result<uint16_t> value = CommandLine::ParseInteger<uint16_t>(*port);
			if (value.IsError() || *value == 0)
				return Error("--port: '{}' is not a port number (1-65535)", *port);
			options.Port = *value;
		}
		if (std::optional<std::string> exec = commandLine.GetValue("exec"))
			options.Exec = FileSystem::FromUTF8(*exec);
		if (std::optional<std::string> output = commandLine.GetValue("exec-output"))
		{
			if (options.Exec.empty())
				return Error("--exec-output needs --exec");
			options.ExecOutput = FileSystem::FromUTF8(*output);
		}
		if (std::optional<std::string> idle = commandLine.GetValue("idle-timeout"))
		{
			Result<uint32_t> seconds = CommandLine::ParseInteger<uint32_t>(*idle);
			if (seconds.IsError() || *seconds == 0)
				return Error("--idle-timeout: '{}' is not a positive number of seconds", *idle);
			options.IdleTimeoutSeconds = static_cast<double>(*seconds);
		}
		if (std::optional<std::string> parent = commandLine.GetValue("parent-pid"))
		{
			Result<uint32_t> pid = CommandLine::ParseInteger<uint32_t>(*parent);
			if (pid.IsError() || *pid == 0)
				return Error("--parent-pid: '{}' is not a process id", *parent);
			options.ParentPid = *pid;
		}
		if (std::optional<std::string> size = commandLine.GetValue("max-message-mb"))
		{
			Result<uint32_t> megabytes = CommandLine::ParseInteger<uint32_t>(*size);
			if (megabytes.IsError() || *megabytes == 0 || *megabytes > 1024)
				return Error("--max-message-mb must be 1 to 1024");
			options.MaxMessageBytes = static_cast<size_t>(*megabytes) * 1024 * 1024;
		}
		if (std::optional<std::string> file = commandLine.GetValue("dump-commands"))
			options.DumpCommands = FileSystem::FromUTF8(*file);
		if (std::optional<std::string> file = commandLine.GetValue("dump-commands-md"))
			options.DumpCommandsMarkdown = FileSystem::FromUTF8(*file);

		if (options.Headless && options.Serve && options.Project.empty() && options.NewProject.empty())
			return Error("--serve needs --project or --new-project (the session file lives in the project)");
		return options;
	}

}
