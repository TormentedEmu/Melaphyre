#pragma once

#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// Strict RFC 4648 base64 (the standard alphabet) for data URIs. ASCII whitespace is skipped (data
	// URIs are sometimes line-wrapped); every other character outside the alphabet is an error, and
	// so is padding anywhere but at the end.
	class Base64
	{
	public:
		static Result<std::vector<uint8_t>> Decode(std::string_view text);
	};

}
