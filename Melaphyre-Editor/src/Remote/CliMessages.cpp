#include "CliMessages.h"

#include "Melaphyre/Core/FileSystem.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre::CliMessages {

	std::string DescribeStartedEditor(const StartedEditor& editor)
	{
		std::string stop = "melaphyre stop";
		if (!editor.Project.empty())
			stop += fmt::format(" --project \"{}\"", FileSystem::ToUTF8(editor.Project));
		if (editor.Windowed)
		{
			const std::string started = editor.CreatedProject ? fmt::format("Created the project and opened it in the editor window (pid {})", editor.Pid) : fmt::format("Started the editor window (pid {})", editor.Pid);
			return fmt::format("{}; it runs until its window is closed. Stop it from here with: {}", started, stop);
		}
		const char* started = editor.CreatedProject ? "Created the project and started" : "Started";
		return fmt::format("{} a headless editor (pid {}); it exits after {} minutes without requests. Stop it with: {}", started, editor.Pid, HeadlessIdleTimeoutSeconds / 60, stop);
	}

}
