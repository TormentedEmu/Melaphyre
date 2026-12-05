#pragma once

#include "Commands/CommandError.h"

#include "Melaphyre/Core/Result.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace Melaphyre {

	// The parameters of `melaphyre call <method> [params...]` (Docs/Design/RemoteControl.md §8.2):
	//   '{"name":"Player"}'          one JSON object
	//   @params.json                 a file holding the object
	//   -                            the object on stdin
	//   name=Player position=[0,1,0] key=value pairs: values that parse as JSON keep their type,
	//                                anything else is a string; dotted keys nest (values.Intensity=3)
	class CliParams
	{
	public:
		using ReadFile = std::function<Result<std::string>(const std::filesystem::path& file)>;
		using ReadInput = std::function<Result<std::string>()>;

		static Expected<Json> Parse(const std::vector<std::string>& arguments, const ReadFile& readFile, const ReadInput& readStdin);
	};

}
