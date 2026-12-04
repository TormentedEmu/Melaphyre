#pragma once

#include <string_view>

namespace Melaphyre {

	// Locale-independent string helpers. Case folding is ASCII-only, which is what identifiers,
	// command-line options and enumerator names need.
	class StringUtils
	{
	public:
		static constexpr char ToLowerASCII(char character)
		{
			return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
		}

		static constexpr bool EqualsIgnoreCase(std::string_view left, std::string_view right)
		{
			if (left.size() != right.size())
				return false;
			for (size_t i = 0; i < left.size(); i++)
			{
				if (ToLowerASCII(left[i]) != ToLowerASCII(right[i]))
					return false;
			}
			return true;
		}
	};

}
