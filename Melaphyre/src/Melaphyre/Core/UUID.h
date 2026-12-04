#pragma once

#include <cstdint>
#include <functional>

namespace Melaphyre {

	// A random 64-bit identifier. 0 is reserved as the invalid ("null") value and is never generated.
	class UUID
	{
	public:
		// Generates a new random identifier. Thread-safe.
		UUID();
		constexpr UUID(uint64_t value)
			: m_Value(value)
		{
		}

		constexpr operator uint64_t() const { return m_Value; }
		constexpr bool IsValid() const { return m_Value != 0; }
	private:
		uint64_t m_Value = 0;
	};

}

template<>
struct std::hash<Melaphyre::UUID>
{
	size_t operator()(const Melaphyre::UUID& uuid) const noexcept
	{
		// Identifiers are uniformly random, so the value itself is a good hash.
		return static_cast<size_t>(static_cast<uint64_t>(uuid));
	}
};
