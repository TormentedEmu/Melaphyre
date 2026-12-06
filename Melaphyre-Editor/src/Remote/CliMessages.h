#pragma once

#include "Melaphyre/Core/Platform.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace Melaphyre {

	// What the `melaphyre` CLI tells the user about an editor it started (Docs/Design/RemoteControl.md §8).
	namespace CliMessages {

		// A headless editor the CLI starts exits after this many seconds without requests (--idle-timeout).
		inline constexpr uint32_t HeadlessIdleTimeoutSeconds = 900;

		struct StartedEditor
		{
			ProcessID Pid = 0;
			// --gui: the editor window, which runs until it is closed (no idle timeout).
			bool Windowed = false;
			// `new` / `call project.create`: the editor created the project.
			bool CreatedProject = false;
			// Named in the stop hint when set (the user may not be inside the project folder).
			std::filesystem::path Project;
		};

		// One line for stderr: which kind of editor runs, how long it lives and how to stop it.
		std::string DescribeStartedEditor(const StartedEditor& editor);

	}

}
