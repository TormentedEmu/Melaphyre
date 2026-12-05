#pragma once

#include "Commands/CommandError.h"

#include <filesystem>
#include <string_view>

namespace Melaphyre {

	class CommandRegistry;

	// Batch files (`Melaphyre-Editor --exec`, `melaphyre batch`): the parameters of editor.batch plus
	// "fileVersion": 1 (Docs/Design/RemoteControl.md §7.4).
	class BatchFile
	{
	public:
		static constexpr int CurrentFileVersion = 1;

		// The editor.batch parameters of a batch document (fileVersion checked and removed).
		static Expected<Json> ToBatchParams(std::string_view text);
		static Expected<Json> Load(const std::filesystem::path& file);

		struct Outcome
		{
			Json Document;   // the editor.batch result, or { "error": {...} }
			bool Succeeded = false; // no step failed
		};

		// Loads and runs a batch file through the registry.
		static Outcome Run(CommandRegistry& registry, const std::filesystem::path& file);
	};

}
