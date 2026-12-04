#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Log.h"

#include <string>
#include <string_view>
#include <utility>

// Assertions check programmer errors and invariants, never invalid input (files, scripts, user
// data, remote requests), which is reported through return values instead.
//
//   MP_CORE_ASSERT(condition)                     engine code
//   MP_CORE_ASSERT(condition, "format {}", args)  with a formatted message
//   MP_ASSERT(...)                                client code (editor, runtime, games)
//   MP_CORE_VERIFY(...), MP_VERIFY(...)           the condition is evaluated in every build
//
// A failed assertion logs the condition, location and message, flushes the logs, and then breaks
// into the debugger when one is attached; otherwise it terminates the process (without any UI).
// Assertions are compiled out of Dist builds: the condition of MP_CORE_ASSERT is then not
// evaluated, the condition of MP_CORE_VERIFY still is.

namespace Melaphyre::Detail {

	enum class AssertSource
	{
		Core = 0,
		Client
	};

	// Reports a failed assertion. Returns true when a debugger is attached (the caller breaks into
	// it); otherwise terminates the process and does not return.
	bool OnAssertionFailed(AssertSource source, std::string_view condition, std::string_view message, std::string_view file, int line);

	inline std::string FormatAssertMessage()
	{
		return {};
	}

	template<typename... Args>
	std::string FormatAssertMessage(fmt::format_string<Args...> format, Args&&... args)
	{
		return fmt::format(format, std::forward<Args>(args)...);
	}

	// Names its arguments in an unevaluated context (see the Dist definitions below).
	template<typename... Args>
	constexpr bool IgnoreAssertArguments(Args&&...)
	{
		return true;
	}

}

#if defined(MP_ENABLE_ASSERTS)
	#define MP_INTERNAL_ASSERT_IMPL(source, condition, conditionText, ...) \
		do \
		{ \
			if (!(condition)) \
			{ \
				if (::Melaphyre::Detail::OnAssertionFailed(source, conditionText, ::Melaphyre::Detail::FormatAssertMessage(__VA_ARGS__), __FILE__, __LINE__)) \
					MP_DEBUGBREAK(); \
			} \
		} while (false)

	#define MP_CORE_ASSERT(condition, ...) MP_INTERNAL_ASSERT_IMPL(::Melaphyre::Detail::AssertSource::Core, condition, #condition, __VA_ARGS__)
	#define MP_ASSERT(condition, ...) MP_INTERNAL_ASSERT_IMPL(::Melaphyre::Detail::AssertSource::Client, condition, #condition, __VA_ARGS__)
	#define MP_CORE_VERIFY(condition, ...) MP_INTERNAL_ASSERT_IMPL(::Melaphyre::Detail::AssertSource::Core, condition, #condition, __VA_ARGS__)
	#define MP_VERIFY(condition, ...) MP_INTERNAL_ASSERT_IMPL(::Melaphyre::Detail::AssertSource::Client, condition, #condition, __VA_ARGS__)
#else
	// sizeof() names the condition and message arguments without evaluating them, so variables
	// used only in assertions do not trigger unused-variable warnings in Dist builds.
	// clang-format off: clang-format would glue __VA_OPT__ to the preceding token
	#define MP_INTERNAL_ASSERT_DISCARD(condition, ...) \
		do \
		{ \
			static_cast<void>(sizeof(::Melaphyre::Detail::IgnoreAssertArguments(!(condition) __VA_OPT__(,) __VA_ARGS__))); \
		} while (false)
	// clang-format on
	#define MP_INTERNAL_VERIFY_DISCARD(condition, ...) \
		do \
		{ \
			static_cast<void>(sizeof(::Melaphyre::Detail::IgnoreAssertArguments(__VA_ARGS__))); \
			static_cast<void>(condition); \
		} while (false)

	#define MP_CORE_ASSERT(condition, ...) MP_INTERNAL_ASSERT_DISCARD(condition, __VA_ARGS__)
	#define MP_ASSERT(condition, ...) MP_INTERNAL_ASSERT_DISCARD(condition, __VA_ARGS__)
	#define MP_CORE_VERIFY(condition, ...) MP_INTERNAL_VERIFY_DISCARD(condition, __VA_ARGS__)
	#define MP_VERIFY(condition, ...) MP_INTERNAL_VERIFY_DISCARD(condition, __VA_ARGS__)
#endif
