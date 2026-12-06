#pragma once

#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// RFC 4648 base64 with the standard alphabet, the only implementation in the program (glTF data
	// URIs, the editor's binary payloads). Encode pads. Decode skips ASCII whitespace (data URIs are
	// sometimes line-wrapped) and accepts missing padding; any other character outside the alphabet,
	// padding anywhere but at the end and non-zero bits after the last byte are errors.
	//
	// Keep it the only Melaphyre::Base64: the editor once had its own class of that name whose Decode
	// returned another type. libc++ (macOS) mangles both to one symbol, so the linker kept one and its
	// other callers read a std::string as a vector (AGENTS.md, "One definition per name").
	class Base64
	{
	public:
		static std::string Encode(std::string_view bytes);
		static Result<std::vector<uint8_t>> Decode(std::string_view text);
	};

}
