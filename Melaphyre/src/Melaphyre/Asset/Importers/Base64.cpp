#include "mppch.h"
#include "Base64.h"

namespace Melaphyre {

	namespace {

		int DecodeCharacter(char character)
		{
			if (character >= 'A' && character <= 'Z')
				return character - 'A';
			if (character >= 'a' && character <= 'z')
				return character - 'a' + 26;
			if (character >= '0' && character <= '9')
				return character - '0' + 52;
			if (character == '+')
				return 62;
			if (character == '/')
				return 63;
			return -1;
		}

		bool IsWhitespace(char character)
		{
			return character == ' ' || character == '\t' || character == '\r' || character == '\n';
		}

	}

	Result<std::vector<uint8_t>> Base64::Decode(std::string_view text)
	{
		std::vector<uint8_t> bytes;
		bytes.reserve(text.size() / 4 * 3);

		uint32_t accumulator = 0;
		int bits = 0;
		size_t symbols = 0;
		size_t padding = 0;
		for (size_t i = 0; i < text.size(); i++)
		{
			const char character = text[i];
			if (IsWhitespace(character))
				continue;
			if (character == '=')
			{
				padding++;
				continue;
			}
			if (padding > 0)
				return Error("base64: data after the '=' padding at offset {}", i);
			const int value = DecodeCharacter(character);
			if (value < 0)
				return Error("base64: invalid character at offset {}", i);

			symbols++;
			accumulator = (accumulator << 6) | static_cast<uint32_t>(value);
			bits += 6;
			if (bits >= 8)
			{
				bits -= 8;
				bytes.push_back(static_cast<uint8_t>((accumulator >> bits) & 0xFF));
			}
		}

		if (symbols % 4 == 1)
			return Error("base64: truncated data");
		if (padding > 2 || (padding > 0 && (symbols + padding) % 4 != 0))
			return Error("base64: invalid padding");
		// Leftover bits must be zero (canonical encoding).
		if (bits > 0 && (accumulator & ((1u << bits) - 1)) != 0)
			return Error("base64: non-zero bits after the last byte");
		return bytes;
	}

}
