#pragma once

#include "Melaphyre/Core/PlatformDetection.h"

#include <memory>
#include <utility>

// Assertions are compiled into Debug and Release builds and compiled out of Dist.
#if defined(MP_DEBUG) || defined(MP_RELEASE)
	#define MP_ENABLE_ASSERTS
#endif

#if defined(MP_COMPILER_MSVC)
	#define MP_DEBUGBREAK() __debugbreak()
	#define MP_FUNCTION_SIGNATURE __FUNCSIG__
#elif defined(MP_COMPILER_CLANG)
	#define MP_DEBUGBREAK() __builtin_debugtrap()
	#define MP_FUNCTION_SIGNATURE __PRETTY_FUNCTION__
#else
	#include <csignal>
	#define MP_DEBUGBREAK() std::raise(SIGTRAP)
	#define MP_FUNCTION_SIGNATURE __PRETTY_FUNCTION__
#endif

#define MP_EXPAND_MACRO(x) x
#define MP_STRINGIFY_MACRO(x) #x

#define BIT(x) (1u << (x))

#define MP_BIND_EVENT_FN(fn) [this](auto&&... args) -> decltype(auto) { return this->fn(std::forward<decltype(args)>(args)...); }

namespace Melaphyre {

	template<typename T>
	using Scope = std::unique_ptr<T>;

	template<typename T, typename... Args>
	constexpr Scope<T> CreateScope(Args&&... args)
	{
		return std::make_unique<T>(std::forward<Args>(args)...);
	}

	template<typename T>
	using Ref = std::shared_ptr<T>;

	template<typename T, typename... Args>
	constexpr Ref<T> CreateRef(Args&&... args)
	{
		return std::make_shared<T>(std::forward<Args>(args)...);
	}

}
