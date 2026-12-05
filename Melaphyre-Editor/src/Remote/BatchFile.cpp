#include "BatchFile.h"

#include "Commands/CommandRegistry.h"

#include "Melaphyre/Core/FileSystem.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre {

	Expected<Json> BatchFile::ToBatchParams(std::string_view text)
	{
		JsonUtils::ParseFailure failure;
		Result<Json> document = JsonUtils::Parse(text, &failure);
		if (document.IsError())
			return CommandError::Make(ErrorCode::InvalidFile, fmt::format("The batch file is not valid JSON: {}", failure.Message)).WithData("byte", failure.Byte);
		if (!document->is_object())
			return CommandError::Make(ErrorCode::InvalidFile, "A batch file is a JSON object with \"steps\"", "Example: {\"fileVersion\": 1, \"steps\": [{\"method\": \"entity.create\", \"params\": {\"name\": \"Player\"}}]}");
		if (const Json* version = JsonUtils::Find(*document, "fileVersion"))
		{
			if (!version->is_number_integer() || version->get<int64_t>() < 1)
				return CommandError::Make(ErrorCode::InvalidFile, "\"fileVersion\" must be a positive integer");
			if (version->get<int64_t>() > CurrentFileVersion)
				return CommandError::Make(ErrorCode::InvalidFile, fmt::format("The batch file needs a newer editor (fileVersion {})", version->get<int64_t>()));
			document->erase("fileVersion");
		}
		return std::move(*document);
	}

	Expected<Json> BatchFile::Load(const std::filesystem::path& file)
	{
		Result<std::string> text = FileSystem::ReadText(file);
		if (text.IsError())
			return CommandError::Make(ErrorCode::IoError, text.GetError()).WithData("path", FileSystem::ToUTF8(file));
		Expected<Json> params = ToBatchParams(*text);
		if (!params)
		{
			CommandError error = params.GetError();
			error.Message = fmt::format("{}: {}", FileSystem::ToUTF8(file), error.Message);
			return error;
		}
		return params;
	}

	BatchFile::Outcome BatchFile::Run(CommandRegistry& registry, const std::filesystem::path& file)
	{
		Outcome outcome;
		Expected<Json> params = Load(file);
		if (!params)
		{
			outcome.Document = Json{ { "error", params.GetError().ToJson() } };
			return outcome;
		}
		CommandOptions options;
		options.Source = CommandSource::Batch;
		CommandResult result = registry.Execute("editor.batch", *params, options);
		if (!result.IsOk())
		{
			outcome.Document = Json{ { "error", result.GetError().ToJson() } };
			return outcome;
		}
		outcome.Succeeded = result.GetValue().value("failed", 0) == 0;
		outcome.Document = std::move(result.GetValue());
		return outcome;
	}

}
