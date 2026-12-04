#pragma once

#include <cstdint>
#include <string_view>

namespace Melaphyre {

	// Strict UTF-8 validation (no overlong forms, surrogates or values beyond U+10FFFF) for text that
	// scripts hand to the engine: it ends up in YAML and JSON files.
	inline bool IsValidUTF8(std::string_view text)
	{
		size_t i = 0;
		while (i < text.size())
		{
			const auto byte = static_cast<unsigned char>(text[i]);
			if (byte < 0x80)
			{
				i++;
				continue;
			}
			size_t length = 0;
			uint32_t codePoint = 0;
			if ((byte & 0xE0) == 0xC0)
			{
				length = 2;
				codePoint = byte & 0x1Fu;
			}
			else if ((byte & 0xF0) == 0xE0)
			{
				length = 3;
				codePoint = byte & 0x0Fu;
			}
			else if ((byte & 0xF8) == 0xF0)
			{
				length = 4;
				codePoint = byte & 0x07u;
			}
			else
				return false;
			if (i + length > text.size())
				return false;
			for (size_t k = 1; k < length; k++)
			{
				const auto continuation = static_cast<unsigned char>(text[i + k]);
				if ((continuation & 0xC0) != 0x80)
					return false;
				codePoint = (codePoint << 6) | (continuation & 0x3Fu);
			}
			constexpr uint32_t Minimum[] = { 0, 0, 0x80, 0x800, 0x10000 };
			if (codePoint < Minimum[length] || (codePoint >= 0xD800 && codePoint <= 0xDFFF) || codePoint > 0x10FFFF)
				return false;
			i += length;
		}
		return true;
	}

}
