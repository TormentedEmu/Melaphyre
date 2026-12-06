#pragma once

#include <string>
#include <string_view>

namespace Melaphyre {

	// Conversions between UTF-8 (std::string, the engine's text encoding) and wide strings
	// (UTF-16 on Windows, UTF-32 elsewhere). They never throw and never depend on the system code
	// page: invalid input (malformed UTF-8, unpaired UTF-16 surrogates) becomes U+FFFD.
	class Unicode
	{
	public:
		static std::string ToUTF8(std::wstring_view text);
		static std::wstring ToWide(std::string_view text);
		// Strict validation: no overlong forms, surrogates or code points beyond U+10FFFF. For text from
		// outside (scripts, the network) that ends up in YAML and JSON files or reaches other peers.
		static bool IsValidUTF8(std::string_view text);

		static constexpr char32_t ReplacementCharacter = 0xFFFD;
	};

}
