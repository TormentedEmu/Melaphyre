# Helpers shared by Melaphyre's own targets (engine, editor, runtime, CLI, tests).

include(MelaphyreWarnings)

# Collects the C and C++ sources below each given directory into <out_var>. Globbing with
# CONFIGURE_DEPENDS lets every module add files without touching a shared source list; the build
# re-runs the glob when files are added or removed.
#   mp_glob_sources(<out_var> <directory>...)
function(mp_glob_sources out_var)
	if(ARGC LESS 2)
		message(FATAL_ERROR "mp_glob_sources: expected at least one directory")
	endif()

	set(sources "")
	foreach(directory IN LISTS ARGN)
		if(NOT IS_DIRECTORY "${directory}")
			message(FATAL_ERROR "mp_glob_sources: '${directory}' is not a directory")
		endif()
		file(GLOB_RECURSE directory_sources CONFIGURE_DEPENDS
			"${directory}/*.h"
			"${directory}/*.hpp"
			"${directory}/*.inl"
			"${directory}/*.c"
			"${directory}/*.cpp")
		list(APPEND sources ${directory_sources})
	endforeach()
	list(SORT sources)
	set(${out_var} "${sources}" PARENT_SCOPE)
endfunction()

# Applies the engine-wide compile settings to one of our own targets: C++20 without extensions,
# the MSVC conformance flags, warnings (mp_target_warnings) and the IDE folder. SOURCE_ROOT mirrors
# the directory layout below it in IDE source groups.
#   mp_configure_target(<target> FOLDER <folder> [SOURCE_ROOT <directory>])
function(mp_configure_target target)
	cmake_parse_arguments(PARSE_ARGV 1 arg "" "FOLDER;SOURCE_ROOT" "")
	if(arg_UNPARSED_ARGUMENTS)
		message(FATAL_ERROR "mp_configure_target: unexpected arguments '${arg_UNPARSED_ARGUMENTS}'")
	endif()
	if(NOT arg_FOLDER)
		message(FATAL_ERROR "mp_configure_target: FOLDER is required")
	endif()

	target_compile_features(${target} PRIVATE cxx_std_20)
	set_target_properties(${target} PROPERTIES
		CXX_EXTENSIONS OFF
		FOLDER "${arg_FOLDER}")

	if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
		# /utf-8: sources and string literals are UTF-8. /Zc:__cplusplus and /Zc:preprocessor: a
		# conforming __cplusplus value and preprocessor (__VA_OPT__). /permissive-: standard
		# conformance. /bigobj: binding and test translation units exceed the default section
		# limit. Headers included with angle brackets are third-party or system headers and never
		# produce warnings in engine code.
		target_compile_options(${target} PRIVATE
			/utf-8
			/Zc:__cplusplus
			/Zc:preprocessor
			/permissive-
			/bigobj
			/external:anglebrackets
			/external:W0)
		if(CMAKE_GENERATOR MATCHES "^Visual Studio")
			target_compile_options(${target} PRIVATE /MP)
		endif()
	endif()

	mp_target_warnings(${target})

	if(arg_SOURCE_ROOT)
		get_target_property(sources ${target} SOURCES)
		set(grouped_sources "")
		foreach(source IN LISTS sources)
			cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE absolute_source)
			cmake_path(IS_PREFIX arg_SOURCE_ROOT "${absolute_source}" NORMALIZE is_inside_root)
			if(is_inside_root)
				list(APPEND grouped_sources "${absolute_source}")
			endif()
		endforeach()
		source_group(TREE "${arg_SOURCE_ROOT}" FILES ${grouped_sources})
	endif()
endfunction()

# Settings for every Melaphyre executable: the Windows application manifest (UTF-8 code page, long
# paths), a PDB for Release builds, an 8 MiB main-thread stack, and the Visual Studio debugger working
# directory. The stack matches Linux and macOS: Lua scripts run on the main thread and may nest up to
# LUAI_MAXCCALLS (200) C calls, which overflows Windows' default 1 MiB in Debug builds
# (Docs/Design/Scripting.md §6.2).
#   mp_configure_executable(<target>)
function(mp_configure_executable target)
	if(WIN32)
		target_sources(${target} PRIVATE "${MP_ROOT_DIR}/Melaphyre/src/Platform/Windows/Melaphyre.manifest")
	endif()
	if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
		target_link_options(${target} PRIVATE "$<$<CONFIG:Release>:/DEBUG;/OPT:REF;/OPT:ICF>" /STACK:8388608)
	endif()
	set_target_properties(${target} PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:${target}>")
	# AddressSanitizer builds with MSVC: the ASan runtime DLLs next to the executable.
	if(TARGET Melaphyre-AsanRuntime)
		add_dependencies(${target} Melaphyre-AsanRuntime)
	endif()
endfunction()
