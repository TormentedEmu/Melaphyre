#pragma once

// Platform, compiler and architecture detection. Only Windows, Linux and macOS on x86-64 and ARM64
// are supported; everything else fails at compile time with a clear message.

// Platform
#if defined(_WIN32)
	#if defined(_WIN64)
		#define MP_PLATFORM_WINDOWS
	#else
		#error "Melaphyre requires a 64-bit Windows target."
	#endif
#elif defined(__APPLE__) && defined(__MACH__)
	#define MP_PLATFORM_MACOS
	#define MP_PLATFORM_POSIX
#elif defined(__linux__)
	#define MP_PLATFORM_LINUX
	#define MP_PLATFORM_POSIX
#else
	#error "Unsupported platform: Melaphyre supports Windows, Linux and macOS."
#endif

// Compiler (clang-cl reports both __clang__ and _MSC_VER and counts as Clang)
#if defined(__clang__)
	#define MP_COMPILER_CLANG
#elif defined(_MSC_VER)
	#define MP_COMPILER_MSVC
#elif defined(__GNUC__)
	#define MP_COMPILER_GCC
#else
	#error "Unsupported compiler: Melaphyre supports MSVC, GCC and Clang."
#endif

// Architecture
#if defined(_M_X64) || defined(__x86_64__)
	#define MP_ARCH_X64
#elif defined(_M_ARM64) || defined(__aarch64__)
	#define MP_ARCH_ARM64
#else
	#error "Unsupported architecture: Melaphyre supports x86-64 and ARM64."
#endif
