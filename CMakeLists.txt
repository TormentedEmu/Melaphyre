cmake_minimum_required(VERSION 3.28)

project(Melaphyre
	VERSION 0.1.0
	DESCRIPTION "A Unity-style 3D game engine"
	LANGUAGES C CXX)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

# --- Options (Docs/Architecture.md §3) ------------------------------------------------------------
option(MP_BUILD_EDITOR "Build the editor (Melaphyre-Editor)" ON)
option(MP_BUILD_TESTS "Build the unit tests (Melaphyre-Tests) and register them with CTest" ON)
set(MP_ENABLE_DOTNET "AUTO" CACHE STRING "C# plugin support: AUTO (when a .NET 8+ SDK is found), ON or OFF")
set_property(CACHE MP_ENABLE_DOTNET PROPERTY STRINGS AUTO ON OFF)
option(MP_ENABLE_PROFILING "Compile the MP_PROFILE_* instrumentation in (never in Dist)" OFF)
option(MP_WARNINGS_AS_ERRORS "Treat compiler warnings in engine code as errors" ON)
option(MP_ENABLE_ASAN "Instrument every target with AddressSanitizer (MSVC /fsanitize=address, GCC/Clang -fsanitize=address)" OFF)

# --- Configurations: Debug, Release, Dist ---------------------------------------------------------
# Dist is Release optimization for shipped games: MP_DIST is defined (asserts and profiling are
# compiled out, logs go to the file only) and no debug information is generated.
get_property(MP_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(MP_MULTI_CONFIG)
	set(CMAKE_CONFIGURATION_TYPES "Debug;Release;Dist" CACHE STRING "Build configurations" FORCE)
else()
	if(NOT CMAKE_BUILD_TYPE)
		set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Build configuration (Debug, Release or Dist)" FORCE)
	endif()
	set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release Dist)
	if(NOT CMAKE_BUILD_TYPE MATCHES "^(Debug|Release|Dist)$")
		message(FATAL_ERROR "CMAKE_BUILD_TYPE must be Debug, Release or Dist (got '${CMAKE_BUILD_TYPE}').")
	endif()
endif()

foreach(language C CXX)
	set(CMAKE_${language}_FLAGS_DIST "${CMAKE_${language}_FLAGS_RELEASE}" CACHE STRING
		"Flags used by the ${language} compiler during Dist builds.")
	mark_as_advanced(CMAKE_${language}_FLAGS_DIST)
endforeach()
foreach(kind EXE SHARED MODULE STATIC)
	set(CMAKE_${kind}_LINKER_FLAGS_DIST "${CMAKE_${kind}_LINKER_FLAGS_RELEASE}" CACHE STRING
		"Flags used by the linker during Dist builds.")
	mark_as_advanced(CMAKE_${kind}_LINKER_FLAGS_DIST)
endforeach()
set(CMAKE_MAP_IMPORTED_CONFIG_DIST Release)

# Debug information: Debug and Release builds have it, Dist does not.
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,Release>:ProgramDatabase>")
if(NOT MSVC)
	string(APPEND CMAKE_C_FLAGS_RELEASE " -g")
	string(APPEND CMAKE_CXX_FLAGS_RELEASE " -g")
endif()

# --- Language, runtime and output layout ----------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# No C++20 modules are used: skip the per-file module dependency scan (it slows every build down).
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

set(MP_ROOT_DIR "${PROJECT_SOURCE_DIR}")
set(MP_OUTPUT_DIR "${PROJECT_BINARY_DIR}/bin/$<CONFIG>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${MP_OUTPUT_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${MP_OUTPUT_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${MP_OUTPUT_DIR}")

include(MelaphyreSanitizers)
include(MelaphyreTargets)
include(MelaphyreBuildInfo)
include(MelaphyreResources)
include(MelaphyreDotNet)
include(MelaphyreShaders)

if(MP_BUILD_TESTS)
	enable_testing()
endif()

# --- Targets --------------------------------------------------------------------------------------
add_subdirectory(Melaphyre/vendor)
if(MP_DOTNET_ENABLED)
	add_subdirectory(Melaphyre-ScriptCore)
endif()
add_subdirectory(Melaphyre)
if(MP_BUILD_EDITOR)
	add_subdirectory(Melaphyre-Editor)
endif()
add_subdirectory(Melaphyre-Runtime)
if(MP_BUILD_EDITOR)
	# The CLI uses the editor library (command catalogue, JSON-RPC client, MCP server).
	add_subdirectory(Melaphyre-Cli)
endif()
if(MP_BUILD_TESTS)
	add_subdirectory(Melaphyre-Tests)
endif()

# Executables that host C# plugins need Melaphyre.ScriptCore next to them.
if(MP_DOTNET_ENABLED)
	foreach(mp_dotnet_host IN ITEMS Melaphyre-Editor Melaphyre-Runtime Melaphyre-Tests)
		if(TARGET ${mp_dotnet_host})
			add_dependencies(${mp_dotnet_host} Melaphyre-ScriptCore)
		endif()
	endforeach()
endif()

message(STATUS "Melaphyre ${PROJECT_VERSION}: editor=${MP_BUILD_EDITOR} tests=${MP_BUILD_TESTS} profiling=${MP_ENABLE_PROFILING} warnings-as-errors=${MP_WARNINGS_AS_ERRORS} dotnet=${MP_DOTNET_ENABLED} asan=${MP_ENABLE_ASAN}")
