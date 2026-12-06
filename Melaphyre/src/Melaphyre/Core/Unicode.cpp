#include "mppch.h"
#include "Unicode.h"

#include <cstdint>

namespace Melaphyre {

	namespace {

		constexpr char32_t MaxCodePoint = 0x10FFFF;
		constexpr char32_t HighSurrogateFirst = 0xD800;
		constexpr char32_t HighSurrogateLast = 0xDBFF;
		constexpr char32_t LowSurrogateFirst = 0xDC00;
		constexpr char32_t LowSurrogateLast = 0xDFFF;

		constexpr bool IsSurrogate(char32_t codePoint)
		{
			return codePoint >= HighSurrogateFirst && codePoint <= LowSurrogateLast;
		}

		void AppendUTF8(std::string& output, char32_t codePoint)
		{
			if (codePoint < 0x80)
			{
				output.push_back(static_cast<char>(codePoint));
			}
			else if (codePoint < 0x800)
			{
				output.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
				output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
			}
			else if (codePoint < 0x10000)
			{
				output.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
				output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
				output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
			}
			else
			{
				output.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
				output.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
				output.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
				output.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
			}
		}

		// Decodes the code point starting at text[index] and advances `index` past it. An invalid
		// sequence (bad lead or continuation byte, truncation, overlong form, surrogate, value
		// beyond U+10FFFF) yields U+FFFD and advances by one byte.
		char32_t DecodeUTF8(std::string_view text, size_t& index)
		{
			const uint8_t lead = static_cast<uint8_t>(text[index]);
			if (lead < 0x80)
			{
				index++;
				return lead;
			}

			size_t length = 0;
			char32_t codePoint = 0;
			char32_t minimum = 0;
			if ((lead & 0xE0) == 0xC0)
			{
				length = 2;
				codePoint = lead & 0x1F;
				minimum = 0x80;
			}
			else if ((lead & 0xF0) == 0xE0)
			{
				length = 3;
				codePoint = lead & 0x0F;
				minimum = 0x800;
			}
			else if ((lead & 0xF8) == 0xF0)
			{
				length = 4;
				codePoint = lead & 0x07;
				minimum = 0x10000;
			}
			else
			{
				index++;
				return Unicode::ReplacementCharacter;
			}

			if (length > text.size() - index)
			{
				index++;
				return Unicode::ReplacementCharacter;
			}

			for (size_t offset = 1; offset < length; offset++)
			{
				const uint8_t continuation = static_cast<uint8_t>(text[index + offset]);
				if ((continuation & 0xC0) != 0x80)
				{
					index++;
					return Unicode::ReplacementCharacter;
				}
				codePoint = (codePoint << 6) | (continuation & 0x3F);
			}

			if (codePoint < minimum || codePoint > MaxCodePoint || IsSurrogate(codePoint))
			{
				index++;
				return Unicode::ReplacementCharacter;
			}

			index += length;
			return codePoint;
		}

	}

	std::string Unicode::ToUTF8(std::wstring_view text)
	{
		std::string result;
		result.reserve(text.size());

		for (size_t index = 0; index < text.size(); index++)
		{
			char32_t codePoint = 0;
			if constexpr (sizeof(wchar_t) == 2)
			{
				// UTF-16: combine surrogate pairs; a lone surrogate is invalid.
				const char32_t unit = static_cast<char16_t>(text[index]);
				if (unit >= HighSurrogateFirst && unit <= HighSurrogateLast && index + 1 < text.size())
				{
					const char32_t next = static_cast<char16_t>(text[index + 1]);
					if (next >= LowSurrogateFirst && next <= LowSurrogateLast)
					{
						codePoint = 0x10000 + ((unit - HighSurrogateFirst) << 10) + (next - LowSurrogateFirst);
						index++;
					}
					else
					{
						codePoint = ReplacementCharacter;
					}
				}
				else
				{
					codePoint = IsSurrogate(unit) ? ReplacementCharacter : unit;
				}
			}
			else
			{
				// UTF-32
				const char32_t unit = static_cast<char32_t>(text[index]);
				codePoint = (unit > MaxCodePoint || IsSurrogate(unit)) ? ReplacementCharacter : unit;
			}
			AppendUTF8(result, codePoint);
		}
		return result;
	}

	std::wstring Unicode::ToWide(std::string_view text)
	{
		std::wstring result;
		result.reserve(text.size());

		size_t index = 0;
		while (index < text.size())
		{
			const char32_t codePoint = DecodeUTF8(text, index);
			if constexpr (sizeof(wchar_t) == 2)
			{
				if (codePoint >= 0x10000)
				{
					const char32_t offset = codePoint - 0x10000;
					result.push_back(static_cast<wchar_t>(HighSurrogateFirst + (offset >> 10)));
					result.push_back(static_cast<wchar_t>(LowSurrogateFirst + (offset & 0x3FF)));
				}
				else
				{
					result.push_back(static_cast<wchar_t>(codePoint));
				}
			}
			else
			{
				result.push_back(static_cast<wchar_t>(codePoint));
			}
		}
		return result;
	}

	bool Unicode::IsValidUTF8(std::string_view text)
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
